#pragma once

// Leitor da tabela de tags (H4): lê todas as páginas de um snapshot do
// gateway (docs/05 do dwm1001-rtls-fw, §4 e §5) e recomeça da página 0 se o
// snapshot mudar no meio da leitura.
//
// Template sobre o enlace, para os testes usarem um gateway simulado. Quem
// espera o DRDY e decide quando ler é a task do app.

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_timer.h"
#pragma GCC diagnostic pop

#include "rtls_link/link.hpp"
#include "rtls_proto/codec.hpp"

namespace rtls::reader {

// O mesmo limite padrão do gateway (CONFIG_RTLS_HOST_IF_MAX_RECORDS).
inline constexpr size_t kDefaultMaxTags = 64;

template <size_t MaxTags = kDefaultMaxTags>
struct Snapshot {
    uint8_t seq;          // sequência do snapshot no gateway
    uint8_t n_pages;
    uint16_t total;       // tags que o gateway anunciou
    uint16_t count;       // tags guardadas aqui (≤ MaxTags)
    int64_t read_us;      // esp_timer no fim da leitura
    uint32_t duration_us; // do início da leitura (com recomeços) até a última página
    std::array<proto::TagRecord, MaxTags> records;
};

enum class ErrorKind : uint8_t {
    kLink,     // o enlace falhou mesmo depois das novas tentativas
    kUnstable, // o snapshot mudou no meio de todas as tentativas
};

struct Error {
    ErrorKind kind;
    link::Error link; // só vale com kind == kLink
};

template <typename T = void>
using Result = std::expected<T, Error>;

struct ReaderConfig {
    uint8_t max_restarts = 3; // recomeços por leitura antes de desistir
};

struct ReaderStats {
    uint32_t reads;     // chamadas de read()
    uint32_t snapshots; // snapshots novos
    uint32_t unchanged; // leituras que acharam o mesmo snapshot da anterior
    uint32_t pages;     // páginas lidas
    uint32_t restarts;  // recomeços porque o snapshot mudou no meio
    uint32_t failures;  // leituras que falharam
    uint32_t overflows; // snapshots com mais tags do que o host guarda
    uint32_t last_us;   // duração da última leitura que deu certo
    uint32_t max_us;
};

inline const char *error_name(const Error &error)
{
    if (error.kind == ErrorKind::kUnstable) {
        return "snapshot instavel";
    }
    return link::error_name(error.link);
}

// Fonte de páginas: o Link do enlace (ou qualquer coisa com a mesma cara).
template <typename L>
concept PageSource = requires(L l, uint8_t page) {
    { l.tags_page(page) } -> std::same_as<link::Result<proto::TagPage>>;
};

template <PageSource L, size_t MaxTags = kDefaultMaxTags>
class Reader {
public:
    using Snap = Snapshot<MaxTags>;

    explicit Reader(L &source, const ReaderConfig &config = {}) : src_(source), config_(config) {}

    // Lê um snapshot inteiro. Devolve true se ele é novo (está em
    // snapshot()) e false se é o mesmo da leitura anterior.
    //
    // Com skip_unchanged, para na página 0 quando a sequência não mudou. Use
    // só com o DRDY baixo: com ele alto, o gateway espera a leitura da última
    // página para baixá-lo.
    Result<bool> read(bool skip_unchanged = false)
    {
        const int64_t start = esp_timer_get_time();
        stats_.reads++;

        for (uint8_t attempt = 0;; attempt++) {
            link::Error error{};
            const Step step = read_pages(skip_unchanged, error);

            if (step == Step::kChanged) {
                stats_.restarts++;
                if (attempt >= config_.max_restarts) {
                    stats_.failures++;
                    return std::unexpected(Error{ErrorKind::kUnstable, {}});
                }
                continue;
            }
            if (step == Step::kFailed) {
                stats_.failures++;
                return std::unexpected(Error{ErrorKind::kLink, error});
            }

            const int64_t now = esp_timer_get_time();
            stats_.last_us = static_cast<uint32_t>(now - start);
            stats_.max_us = std::max(stats_.max_us, stats_.last_us);
            if (step == Step::kUnchanged) {
                stats_.unchanged++;
                return false;
            }
            snap_.read_us = now;
            snap_.duration_us = stats_.last_us;
            stats_.snapshots++;
            return true;
        }
    }

    // Só vale depois de um read() que devolveu true: as leituras seguintes
    // escrevem aqui mesmo.
    const Snap &snapshot() const { return snap_; }

    const ReaderStats &stats() const { return stats_; }
    void reset_stats() { stats_ = {}; }

    // Esquece o último snapshot: a próxima leitura sempre conta como nova.
    void forget() { have_last_ = false; }

private:
    enum class Step : uint8_t { kNew, kUnchanged, kChanged, kFailed };

    // Uma passada pelas páginas 0 .. n_pages - 1.
    Step read_pages(bool skip_unchanged, link::Error &error)
    {
        uint8_t seq = 0;
        uint8_t n_pages = 1;
        uint32_t total = 0;

        for (uint8_t page = 0; page < n_pages; page++) {
            auto p = src_.tags_page(page);
            if (!p) {
                // Página que deixou de existir: a tabela encolheu entre as
                // páginas e o gateway recusou o número (status 2).
                if (page > 0 && p.error().kind == link::ErrorKind::kProto &&
                    p.error().proto == proto::Error::kRejectedInvalid) {
                    return Step::kChanged;
                }
                error = p.error();
                return Step::kFailed;
            }
            stats_.pages++;

            if (page == 0) {
                seq = p->snapshot;
                n_pages = p->n_pages;
                if (skip_unchanged && have_last_ && seq == last_seq_) {
                    return Step::kUnchanged;
                }
            } else if (p->snapshot != seq || p->n_pages != n_pages) {
                return Step::kChanged;
            }

            for (uint8_t i = 0; i < p->count; i++, total++) {
                if (total < MaxTags) {
                    snap_.records[total] = p->records[i];
                }
            }
        }

        snap_.seq = seq;
        snap_.n_pages = n_pages;
        snap_.total = static_cast<uint16_t>(total);
        snap_.count = static_cast<uint16_t>(std::min<uint32_t>(total, MaxTags));
        if (total > MaxTags) {
            stats_.overflows++;
        }

        const bool fresh = !have_last_ || seq != last_seq_;
        last_seq_ = seq;
        have_last_ = true;
        return fresh ? Step::kNew : Step::kUnchanged;
    }

    L &src_;
    ReaderConfig config_;
    ReaderStats stats_{};
    Snap snap_{};
    uint8_t last_seq_ = 0;
    bool have_last_ = false;
};

} // namespace rtls::reader
