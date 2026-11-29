#include "reader_task.hpp"

#include <optional>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#pragma GCC diagnostic pop

#include "rtls_reader/reader.hpp"

namespace app {

namespace {

constexpr const char *kTag = "reader";

constexpr uint32_t kStackSize = 4096;
constexpr UBaseType_t kPriority = 10; // acima das tasks do app; o Wi-Fi fica no núcleo 0
constexpr BaseType_t kCore = 1;
constexpr uint16_t kReportTags = 3;   // tags do último snapshot em cada resumo

using GatewayReader = rtls::reader::Reader<GatewayLink>;

// Contadores da própria task, além dos do leitor e do enlace.
struct TaskStats {
    uint32_t drdy_wakeups;  // acordou pelo DRDY alto
    uint32_t timer_wakeups; // acordou pelo tempo (reserva ou só polling)
    uint32_t drdy_stuck;    // DRDY alto, mas o snapshot era o mesmo
    uint32_t drdy_edges;
};

struct Context {
    GatewayLink *link;
    rtls::hal::Drdy *drdy;
    ReaderTaskConfig config;
    TaskStats stats;
};

// Globais: o snapshot tem 64 x 26 B, fora da pilha da task.
Context ctx;
std::optional<GatewayReader> reader;

void log_tag(const rtls::proto::TagRecord &r)
{
    // Cópias: os campos do registro empacotado não podem virar referência.
    const int32_t x = r.pos_mm[0], y = r.pos_mm[1], z = r.pos_mm[2];
    const unsigned sx = r.std_mm[0], sy = r.std_mm[1], sz = r.std_mm[2];

    ESP_LOGI(kTag, "  tag 0x%04x: (%ld, %ld, %ld) mm, sigma (%u, %u, %u), %u distancias, "
                   "flags 0x%02x, %d dBm, rodada %u, idade %u ms",
             r.tag_id, static_cast<long>(x), static_cast<long>(y), static_cast<long>(z), sx, sy,
             sz, r.n_ranges, r.flags, r.rssi_dbm, r.round, r.age_ms);
}

void log_snapshot(const GatewayReader::Snap &s, uint16_t max_tags)
{
    ESP_LOGI(kTag, "snapshot %u: %u tags em %u paginas, lido em %lu us", s.seq, s.total,
             s.n_pages, static_cast<unsigned long>(s.duration_us));
    for (uint16_t i = 0; i < s.count && i < max_tags; i++) {
        log_tag(s.records[i]);
    }
    if (s.count > max_tags) {
        ESP_LOGI(kTag, "  ... mais %u tags", s.count - max_tags);
    }
}

// Resumo da janela desde o último: taxas pelas diferenças dos contadores.
void report(uint32_t window_ms)
{
    static rtls::reader::ReaderStats prev_rd{};
    static rtls::link::LinkStats prev_ln{};
    static TaskStats prev_tk{};

    const auto &rd = reader->stats();
    const auto &ln = ctx.link->stats();
    auto &tk = ctx.stats;
    tk.drdy_edges = ctx.drdy->edges();

    const uint32_t snaps = rd.snapshots - prev_rd.snapshots;
    const uint32_t rate_x10 = window_ms > 0 ? snaps * 10'000 / window_ms : 0;
    ESP_LOGI(kTag, "%lu s: %lu snapshots (%lu.%lu/s), %lu paginas, %lu recomecos, %lu iguais, %lu "
                   "falhas; leitura %lu us (max %lu)",
             static_cast<unsigned long>(window_ms / 1000), static_cast<unsigned long>(snaps),
             static_cast<unsigned long>(rate_x10 / 10), static_cast<unsigned long>(rate_x10 % 10),
             static_cast<unsigned long>(rd.pages - prev_rd.pages),
             static_cast<unsigned long>(rd.restarts - prev_rd.restarts),
             static_cast<unsigned long>(rd.unchanged - prev_rd.unchanged),
             static_cast<unsigned long>(rd.failures - prev_rd.failures),
             static_cast<unsigned long>(rd.last_us), static_cast<unsigned long>(rd.max_us));
    ESP_LOGI(kTag, "  enlace: CRC %lu, timeouts %lu, novas tentativas %lu; DRDY: %lu bordas, "
                   "%lu leituras pelo DRDY, %lu pelo tempo, %lu preso",
             static_cast<unsigned long>(ln.crc_errors - prev_ln.crc_errors),
             static_cast<unsigned long>(ln.timeouts - prev_ln.timeouts),
             static_cast<unsigned long>(ln.retries - prev_ln.retries),
             static_cast<unsigned long>(tk.drdy_edges - prev_tk.drdy_edges),
             static_cast<unsigned long>(tk.drdy_wakeups - prev_tk.drdy_wakeups),
             static_cast<unsigned long>(tk.timer_wakeups - prev_tk.timer_wakeups),
             static_cast<unsigned long>(tk.drdy_stuck - prev_tk.drdy_stuck));
    if (rd.snapshots > 0) {
        log_snapshot(reader->snapshot(), kReportTags);
    }

    prev_rd = rd;
    prev_ln = ln;
    prev_tk = tk;
}

void reader_task(void *)
{
    const auto &cfg = ctx.config;
    auto &tk = ctx.stats;
    uint32_t failures_in_row = 0;
    bool first = true;
    int64_t last_report = esp_timer_get_time();

    for (;;) {
        bool drdy_high = false;
        if (cfg.use_drdy) {
            drdy_high = ctx.drdy->wait(cfg.drdy_fallback_ms);
        } else {
            vTaskDelay(pdMS_TO_TICKS(cfg.poll_ms));
        }
        drdy_high ? tk.drdy_wakeups++ : tk.timer_wakeups++;

        // DRDY alto: lê tudo, porque a última página é que baixa o sinal.
        // Sem ele, a página 0 já diz se o snapshot mudou.
        auto r = reader->read(!drdy_high);
        if (!r) {
            if (failures_in_row++ == 0) {
                ESP_LOGW(kTag, "leitura falhou: %s", rtls::reader::error_name(r.error()));
            }
            vTaskDelay(pdMS_TO_TICKS(cfg.error_backoff_ms));
        } else {
            if (failures_in_row > 0) {
                ESP_LOGI(kTag, "leitura voltou depois de %lu falhas",
                         static_cast<unsigned long>(failures_in_row));
                failures_in_row = 0;
            }
            if (*r && first) {
                log_snapshot(reader->snapshot(), UINT16_MAX);
                first = false;
            }
            if (!*r && drdy_high) {
                // O DRDY devia ter descido com a última página: não gira em
                // falso enquanto ele estiver preso em alto.
                tk.drdy_stuck++;
                vTaskDelay(pdMS_TO_TICKS(cfg.poll_ms));
            }
        }

        const int64_t now = esp_timer_get_time();
        if (now - last_report >= static_cast<int64_t>(cfg.report_ms) * 1000) {
            report(static_cast<uint32_t>((now - last_report) / 1000));
            last_report = now;
        }
    }
}

} // namespace

bool start_reader_task(GatewayLink &link, rtls::hal::Drdy &drdy, const ReaderTaskConfig &config)
{
    ctx.link = &link;
    ctx.drdy = &drdy;
    ctx.config = config;
    ctx.stats = {};
    reader.emplace(link);

    // Um host anterior pode ter desligado o DRDY: deixa como esta config pede.
    if (auto r = link.set_drdy(config.use_drdy); !r) {
        ESP_LOGW(kTag, "DRDY_CFG_SET(%d): %s", config.use_drdy ? 1 : 0,
                 rtls::link::error_name(r.error()));
    }
    if (config.use_drdy) {
        ESP_LOGI(kTag, "leitura pelo DRDY, com reserva a cada %lu ms",
                 static_cast<unsigned long>(config.drdy_fallback_ms));
    } else {
        ESP_LOGI(kTag, "leitura por polling a cada %lu ms (DRDY desligado)",
                 static_cast<unsigned long>(config.poll_ms));
    }

    if (xTaskCreatePinnedToCore(reader_task, "rtls_reader", kStackSize, nullptr, kPriority,
                                nullptr, kCore) != pdPASS) {
        ESP_LOGE(kTag, "xTaskCreatePinnedToCore falhou");
        return false;
    }
    return true;
}

} // namespace app
