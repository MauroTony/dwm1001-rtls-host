#pragma once

// Gateway simulado: o transporte SPIS do gateway real (docs/05 do
// dwm1001-rtls-fw, §6) com respostas prontas e falhas que dá para injetar.
//
//  - IDLE: armado só para receber; MISO sai 0xFF; o NOP (0xFF) não responde.
//  - META: devolve [SIZE][1]; enquanto "processa", a transação é ignorada e
//    o MISO sai 0x00 (def-char do SPIS sem buffers).
//  - DATA: devolve a resposta; qualquer transação consome a fase.

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <expected>
#include <span>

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

class FakeGateway {
public:
    enum class State : uint8_t { kIdle, kMeta, kData };

    // Falhas injetáveis.
    int processing_polls = 0;       // transações ignoradas antes de armar o META
    bool never_ready = false;       // o META nunca fica pronto
    bool drop_next_request = false; // o próximo request chega sem buffers armados
    int corrupt_next_byte = -1;     // troca um bit desse byte da próxima resposta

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
            busy_ = never_ready ? INT_MAX : processing_polls;
            break;

        case State::kMeta:
            if (busy_ > 0) {
                busy_--;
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

    // Respostas prontas: INFO, página 2, DRDY_CFG; o resto é recusado.
    void answer(const uint8_t *req)
    {
        switch (req[0]) {
        case 0xA0:
            set_response(kInfo);
            break;
        case 0xA1:
            if (req[2] == 2) {
                set_response(kPage2);
            } else {
                set_response(kRejectInvalid);
            }
            break;
        case 0xA2:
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
};

} // namespace test
