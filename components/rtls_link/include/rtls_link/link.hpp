#pragma once

// Enlace com o gateway: a transação em três fases do protocolo v1
// (docs/05 do dwm1001-rtls-fw, §2) sobre um transporte SPI:
//   1. request TLV;
//   2. polling do meta-header [SIZE][NUM] até ficar pronto, com timeout;
//   3. leitura da resposta (SIZE bytes; no v1, NUM = 1).
// Falhas de transmissão (SPI, timeout, meta-header impossível, envelope ou
// CRC errados) disparam a recuperação (3 transações de 1 byte 0xFF) e uma nova
// tentativa do comando inteiro. Recusas do gateway (comando desconhecido,
// parâmetro inválido) não são repetidas.
//
// Template sobre o transporte, para os testes usarem um gateway simulado.

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <type_traits>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#pragma GCC diagnostic pop

#include "rtls_proto/codec.hpp"

namespace rtls::link {

// Transporte: uma transação de max(tx, rx) bytes por chamada, com o que
// faltar de tx saindo como 0xFF (é o contrato de rtls::hal::SpiMaster).
template <typename T>
concept Transport = requires(T t, std::span<const uint8_t> tx, std::span<uint8_t> rx) {
    { t.transfer(tx, rx).has_value() } -> std::convertible_to<bool>;
};

struct LinkConfig {
    uint32_t poll_timeout_us = 10'000; // docs/05 §2: 10 ms para o meta-header
    uint32_t poll_interval_us = 100;   // espera extra entre leituras do meta-header
    uint8_t retries = 2;               // novas tentativas depois da primeira
};

enum class ErrorKind : uint8_t {
    kTransport, // o SPI falhou
    kTimeout,   // o meta-header não ficou pronto no prazo
    kBadMeta,   // meta-header impossível: o gateway está em outro passo
    kProto,     // resposta inválida ou recusada; o detalhe está em proto
};

struct Error {
    ErrorKind kind;
    proto::Error proto; // só vale com kind == kProto
};

template <typename T = void>
using Result = std::expected<T, Error>;

struct LinkStats {
    uint32_t commands;
    uint32_t failures; // comandos que falharam mesmo depois das novas tentativas
    uint32_t retries;
    uint32_t recoveries;
    uint32_t timeouts;
    uint32_t bad_meta;
    uint32_t crc_errors;
    uint32_t transport_errors;
    uint32_t rejected;
    uint32_t max_polls; // mais leituras do meta-header num comando
};

inline const char *error_name(const Error &error)
{
    switch (error.kind) {
    case ErrorKind::kTransport:
        return "falha no SPI";
    case ErrorKind::kTimeout:
        return "timeout do meta-header";
    case ErrorKind::kBadMeta:
        return "meta-header invalido";
    case ErrorKind::kProto:
        return proto::error_name(error.proto);
    }
    return "?";
}

template <Transport T>
class Link {
public:
    explicit Link(T &transport, const LinkConfig &config = {}) : t_(transport), config_(config) {}

    Result<proto::GatewayInfo> info()
    {
        std::array<uint8_t, proto::kInfoGetLen> req{};
        (void)proto::build_info_get(req);
        return run<proto::GatewayInfo>(
            req, [](std::span<const uint8_t> rsp) { return proto::parse_info(rsp); });
    }

    Result<proto::TagPage> tags_page(uint8_t page)
    {
        std::array<uint8_t, proto::kTagsGetLen> req{};
        (void)proto::build_tags_get(req, page);
        return run<proto::TagPage>(req, [page](std::span<const uint8_t> rsp) {
            auto parsed = proto::parse_tags_page(rsp);
            // A página que voltou precisa ser a pedida.
            if (parsed && parsed->page != page) {
                return proto::Result<proto::TagPage>(std::unexpected(proto::Error::kBadPage));
            }
            return parsed;
        });
    }

    Result<void> set_drdy(bool enable)
    {
        std::array<uint8_t, proto::kDrdyCfgSetLen> req{};
        (void)proto::build_drdy_cfg_set(req, enable);
        return run<void>(req, [](std::span<const uint8_t> rsp) { return proto::parse_ack(rsp); });
    }

    // Leva o gateway de volta ao IDLE: META e DATA consomem uma transação
    // cada, e no IDLE o NOP não tem resposta.
    void recover()
    {
        uint8_t dummy = 0;
        for (int i = 0; i < 3; i++) {
            (void)t_.transfer({}, std::span<uint8_t>(&dummy, 1));
        }
        stats_.recoveries++;
    }

    const LinkConfig &config() const { return config_; }
    const LinkStats &stats() const { return stats_; }
    void reset_stats() { stats_ = {}; }

private:
    // Erros de transmissão valem nova tentativa; recusas do gateway, não.
    static bool retryable(const Error &error)
    {
        if (error.kind != ErrorKind::kProto) {
            return true;
        }
        return error.proto != proto::Error::kRejectedUnknown &&
               error.proto != proto::Error::kRejectedInvalid &&
               error.proto != proto::Error::kBufferTooSmall;
    }

    void count(const Error &error)
    {
        switch (error.kind) {
        case ErrorKind::kTransport:
            stats_.transport_errors++;
            break;
        case ErrorKind::kTimeout:
            stats_.timeouts++;
            break;
        case ErrorKind::kBadMeta:
            stats_.bad_meta++;
            break;
        case ErrorKind::kProto:
            if (error.proto == proto::Error::kBadCrc) {
                stats_.crc_errors++;
            } else if (error.proto == proto::Error::kRejectedUnknown ||
                       error.proto == proto::Error::kRejectedInvalid ||
                       error.proto == proto::Error::kRejectedBusy) {
                stats_.rejected++;
            }
            break;
        }
    }

    // Um comando inteiro, com novas tentativas. Parse: span -> proto::Result<Value>.
    template <typename Value, typename Parse>
    Result<Value> run(std::span<const uint8_t> request, Parse parse)
    {
        stats_.commands++;
        for (uint8_t attempt = 0;; attempt++) {
            Error error{};
            auto rsp = exchange(request);
            if (rsp) {
                auto parsed = parse(*rsp);
                if (parsed) {
                    if constexpr (std::is_void_v<Value>) {
                        return {};
                    } else {
                        return *parsed;
                    }
                }
                error = Error{ErrorKind::kProto, parsed.error()};
            } else {
                error = rsp.error();
            }

            count(error);
            if (!retryable(error) || attempt >= config_.retries) {
                stats_.failures++;
                return std::unexpected(error);
            }
            stats_.retries++;
            recover();
        }
    }

    // As três fases. A resposta fica em rsp_ até o próximo comando.
    Result<std::span<const uint8_t>> exchange(std::span<const uint8_t> request)
    {
        uint8_t meta_bytes[2];

        // 1. request: o que o gateway devolve nesta transação não interessa.
        if (!t_.transfer(request, std::span<uint8_t>(rsp_.data(), request.size())).has_value()) {
            return std::unexpected(Error{ErrorKind::kTransport, {}});
        }

        // 2. polling: 00 00 (gateway processando) ou FF FF (no IDLE) = de novo.
        const int64_t start = esp_timer_get_time();
        uint32_t polls = 0;
        proto::Meta meta{};
        for (;;) {
            if (!t_.transfer({}, meta_bytes).has_value()) {
                return std::unexpected(Error{ErrorKind::kTransport, {}});
            }
            polls++;
            meta = proto::parse_meta(meta_bytes[0], meta_bytes[1]);
            if (meta.state == proto::MetaState::kReady) {
                break;
            }
            if (meta.state == proto::MetaState::kInvalid) {
                return std::unexpected(Error{ErrorKind::kBadMeta, {}});
            }
            if (esp_timer_get_time() - start > static_cast<int64_t>(config_.poll_timeout_us)) {
                stats_.max_polls = std::max(stats_.max_polls, polls);
                return std::unexpected(Error{ErrorKind::kTimeout, {}});
            }
            if (config_.poll_interval_us > 0) {
                esp_rom_delay_us(config_.poll_interval_us);
            }
        }
        stats_.max_polls = std::max(stats_.max_polls, polls);
        // No protocolo v1 toda resposta cabe numa transação.
        if (meta.num != 1) {
            return std::unexpected(Error{ErrorKind::kBadMeta, {}});
        }

        // 3. resposta.
        const std::span<uint8_t> rsp(rsp_.data(), meta.size);
        if (!t_.transfer({}, rsp).has_value()) {
            return std::unexpected(Error{ErrorKind::kTransport, {}});
        }
        return std::span<const uint8_t>(rsp);
    }

    T &t_;
    LinkConfig config_;
    LinkStats stats_{};
    std::array<uint8_t, proto::kMaxXfer> rsp_{};
};

} // namespace rtls::link
