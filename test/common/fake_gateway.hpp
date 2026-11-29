#pragma once

// Gateway simulado: o transporte SPIS do gateway real (docs/05 do
// dwm1001-rtls-fw, §6) com respostas prontas e falhas que dá para injetar.
//
//  - IDLE: armado só para receber; MISO sai 0xFF; o NOP (0xFF) não responde.
//  - META: devolve [SIZE][1]; enquanto "processa", a transação é ignorada e
//    o MISO sai 0x00 (def-char do SPIS sem buffers).
//  - DATA: devolve a resposta; qualquer transação consome a fase.
//
// Sem tabela, responde com páginas prontas (testes do enlace). Com uma
// FakeTable ligada, monta as páginas de um snapshot como o gateway real,
// com DRDY e snapshots novos no meio da leitura (testes do leitor).

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <expected>
#include <span>

#include "rtls_proto/codec.hpp"
#include "rtls_proto/protocol.hpp"

namespace test {

// Respostas do protocolo v1 (vetores dos testes do codec).
inline constexpr uint8_t kInfo[] = {
    0x40, 0x01, 0x00, 0xB0, 11, 1, 0, 6, 0, 0x01, 0x00, 16, 2, 100, 0, 9,
};

// Página 2 de 3 (registros 18 e 19 do padrão do T6.0), snapshot 42.
inline constexpr uint8_t kPage2[] = {
    0x40, 0x01, 0x00, 0xB1, 0x3A, 0x02, 0x03, 0x02, 0x2A, 0x13, 0x10, 0xB4,
    0x04, 0x01, 0xB0, 0x5A, 0x00, 0x50, 0x46, 0x00, 0x00, 0x6C, 0xEE, 0xFF,
    0xFF, 0xE8, 0x03, 0x00, 0x00, 0x1E, 0x00, 0x23, 0x00, 0x00, 0x00, 0x14,
    0x10, 0xBE, 0x04, 0x01, 0xB0, 0x5F, 0x00, 0x38, 0x4A, 0x00, 0x00, 0x72,
    0xED, 0xFF, 0xFF, 0xE8, 0x03, 0x00, 0x00, 0x1E, 0x00, 0x23, 0x00, 0x00,
    0x00, 0x74, 0x91,
};

inline constexpr uint8_t kAck[] = {0x40, 0x01, 0x00};
inline constexpr uint8_t kRejectInvalid[] = {0x40, 0x01, 0x02};
inline constexpr uint8_t kRejectUnknown[] = {0x40, 0x01, 0x01};

// Tabela de tags do gateway simulado: snapshot com sequência, paginação de
// 9 registros, CRC e DRDY (sobe com snapshot novo e desce quando o host lê
// inteira a última página dele), como em lib/host_if do gateway.
class FakeTable {
public:
    // Eventos injetáveis: snapshot novo logo depois de montar uma página.
    int publish_after_page = -1;   // uma vez, depois dessa página
    uint16_t publish_count = 0;    // tags do snapshot novo
    bool publish_every_page = false;

    bool drdy_enabled = true;
    uint32_t pages_served = 0;

    void reset() { *this = FakeTable{}; }

    // Snapshot novo com @p count tags sintéticas (0x1F00 + i, como o SIM_TAGS).
    void publish(uint16_t count)
    {
        count_ = count;
        seq_++;
        unread_ = true;
    }

    void set_seq(uint8_t seq) { seq_ = seq; }
    uint8_t seq() const { return seq_; }
    uint16_t count() const { return count_; }
    bool drdy() const { return drdy_enabled && unread_; }

    uint8_t n_pages() const
    {
        const size_t pages =
            (count_ + rtls::proto::kRecordsPerPage - 1) / rtls::proto::kRecordsPerPage;
        return static_cast<uint8_t>(std::clamp<size_t>(pages, 1, UINT8_MAX));
    }

    // Registro i do snapshot seq: o round é a sequência, para os testes
    // conferirem que todas as páginas vieram do mesmo snapshot.
    static rtls::proto::TagRecord record(uint16_t i, uint8_t seq)
    {
        return rtls::proto::TagRecord{
            .tag_id = static_cast<uint16_t>(0x1F00 + i),
            .round = seq,
            .n_ranges = 4,
            .flags = rtls::proto::kFlagValid | rtls::proto::kFlag3d,
            .rssi_dbm = -80,
            .age_ms = 10,
            .pos_mm = {1000 + i, 2000 - i, 1500},
            .std_mm = {30, 35, 50},
        };
    }

    // Monta a resposta de RTLS_TAGS_GET em @p rsp. Devolve o tamanho.
    size_t page(uint8_t page, uint8_t *rsp, bool &last, uint8_t &seq)
    {
        constexpr size_t kRecLen = sizeof(rtls::proto::TagRecord);
        const uint8_t pages = n_pages();

        last = false;
        seq = seq_;
        if (page >= pages) {
            std::memcpy(rsp, kRejectInvalid, sizeof(kRejectInvalid));
            return sizeof(kRejectInvalid);
        }

        const uint16_t first = page * rtls::proto::kRecordsPerPage;
        const uint8_t count = static_cast<uint8_t>(
            std::min<size_t>(count_ - std::min(count_, first), rtls::proto::kRecordsPerPage));
        uint8_t *v = rsp + 5;
        v[0] = page;
        v[1] = pages;
        v[2] = count;
        v[3] = seq_;
        for (uint8_t i = 0; i < count; i++) {
            const auto rec = record(first + i, seq_);
            std::memcpy(&v[4 + i * kRecLen], &rec, kRecLen);
        }
        const size_t len = 4 + count * kRecLen;
        const uint16_t crc = rtls::proto::crc16_ccitt_false(std::span<const uint8_t>(v, len));
        v[len] = static_cast<uint8_t>(crc);
        v[len + 1] = static_cast<uint8_t>(crc >> 8);

        rsp[0] = rtls::proto::kRspEnvelope;
        rsp[1] = 1;
        rsp[2] = 0;
        rsp[3] = rtls::proto::kRspTags;
        rsp[4] = static_cast<uint8_t>(len + 2);

        last = (page == pages - 1);
        pages_served++;
        // O snapshot novo chega depois de a página ser montada, como no
        // gateway (a thread main publica entre as transações).
        if (publish_every_page) {
            publish(count_);
        } else if (publish_after_page == page) {
            publish_after_page = -1;
            publish(publish_count);
        }
        return 5 + len + 2;
    }

    // O host leu inteira a última página do snapshot @p seq.
    void mark_read(uint8_t seq)
    {
        if (seq == seq_) {
            unread_ = false;
        }
    }

private:
    uint16_t count_ = 0;
    uint8_t seq_ = 0;
    bool unread_ = false;
};

class FakeGateway {
public:
    enum class State : uint8_t { kIdle, kMeta, kData };

    // Com tabela, as páginas e o DRDY_CFG vêm dela; sem, das respostas prontas.
    FakeTable *table = nullptr;

    // Falhas injetáveis.
    int processing_polls = 0;       // transações ignoradas antes de armar o META
    bool never_ready = false;       // o META nunca fica pronto
    bool drop_next_request = false; // o próximo request chega sem buffers armados
    int corrupt_next_byte = -1;     // troca um bit desse byte da próxima resposta
    int fail_after_requests = -1;   // a partir desse request, o META nunca fica pronto
    int corrupt_request = -1;       // corrompe a resposta desse request (contando de 1)

    // Contadores para os testes.
    uint32_t transactions = 0;
    uint32_t requests = 0;
    uint32_t nops = 0;

    void reset()
    {
        *this = FakeGateway{};
    }

    // Põe o gateway num passo do meio, com uma resposta velha (fora de passo).
    void desync(State state, std::span<const uint8_t> stale)
    {
        set_response(stale);
        last_page_ = false;
        state_ = state;
        busy_ = 0;
    }

    State state() const { return state_; }

    std::expected<void, int> transfer(std::span<const uint8_t> tx, std::span<uint8_t> rx)
    {
        const size_t len = std::max(tx.size(), rx.size());
        uint8_t in[256];
        uint8_t out[256];

        std::memset(in, 0xFF, sizeof(in));
        std::memcpy(in, tx.data(), tx.size());
        transactions++;

        switch (state_) {
        case State::kIdle:
            std::memset(out, 0xFF, len); // ORC: armado só para receber
            if (in[0] == 0xFF) {
                nops++;
                break;
            }
            if (drop_next_request) {
                // Sem buffers armados: o gateway nem vê a transação.
                drop_next_request = false;
                std::memset(out, 0x00, len);
                break;
            }
            requests++;
            answer(in);
            state_ = State::kMeta;
            if (fail_after_requests >= 0 && requests > static_cast<uint32_t>(fail_after_requests)) {
                never_ready = true;
            }
            if (corrupt_request > 0 && requests == static_cast<uint32_t>(corrupt_request)) {
                corrupt_next_byte = 20; // dentro do primeiro registro de uma página
            }
            busy_ = processing_polls;
            break;

        case State::kMeta:
            if (never_ready || busy_ > 0) {
                busy_ = std::max(busy_ - 1, 0);
                std::memset(out, 0x00, len); // def-char: ainda processando
                break;
            }
            std::memset(out, 0xFF, len);
            out[0] = static_cast<uint8_t>(rsp_len_);
            out[1] = 1;
            state_ = State::kData;
            break;

        case State::kData:
            std::memset(out, 0xFF, len);
            std::memcpy(out, rsp_, std::min(rsp_len_, len));
            if (corrupt_next_byte >= 0 && static_cast<size_t>(corrupt_next_byte) < len) {
                out[corrupt_next_byte] ^= 0x01;
                corrupt_next_byte = -1;
            }
            // Só conta como lida se o host leu a resposta inteira.
            if (table != nullptr && last_page_ && len >= rsp_len_) {
                table->mark_read(rsp_seq_);
            }
            state_ = State::kIdle;
            break;
        }

        std::memcpy(rx.data(), out, rx.size());
        return {};
    }

private:
    void set_response(std::span<const uint8_t> rsp)
    {
        rsp_len_ = std::min(rsp.size(), sizeof(rsp_));
        std::memcpy(rsp_, rsp.data(), rsp_len_);
    }

    // Respostas prontas: INFO, página 2, DRDY_CFG; o resto é recusado. Com
    // tabela, as páginas e o DRDY_CFG vão para ela.
    void answer(const uint8_t *req)
    {
        last_page_ = false;
        switch (req[0]) {
        case 0xA0:
            set_response(kInfo);
            break;
        case 0xA1:
            if (table != nullptr) {
                rsp_len_ = table->page(req[2], rsp_, last_page_, rsp_seq_);
            } else if (req[2] == 2) {
                set_response(kPage2);
            } else {
                set_response(kRejectInvalid);
            }
            break;
        case 0xA2:
            if (table != nullptr) {
                table->drdy_enabled = (req[2] != 0);
            }
            set_response(kAck);
            break;
        default:
            set_response(kRejectUnknown);
            break;
        }
    }

    State state_ = State::kIdle;
    int busy_ = 0;
    uint8_t rsp_[255] = {};
    size_t rsp_len_ = 0;
    bool last_page_ = false; // a resposta armada é a última página de rsp_seq_
    uint8_t rsp_seq_ = 0;
};

} // namespace test
