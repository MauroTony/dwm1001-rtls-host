// Ponto de entrada do host do RTLS.
//
// H0: log de boot com versões (firmware, IDF, protocolo), chip e pinagem.
// H1: inicializa o HAL (SPI mestre, DRDY, nRESET).
// H3: pede o RTLS_INFO_GET ao gateway até ele responder e confere a versão do
// protocolo.
// H4: entrega o enlace à task leitora (reader_task.cpp), que lê a tabela a
// cada snapshot.

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#pragma GCC diagnostic pop

#include "reader_task.hpp"
#include "rtls_hal/drdy.hpp"
#include "rtls_hal/gateway_reset.hpp"
#include "rtls_hal/pins.hpp"
#include "rtls_hal/spi_master.hpp"
#include "rtls_link/link.hpp"
#include "rtls_proto/protocol.hpp"

namespace {

constexpr const char *kTag = "main";

// Intervalo entre tentativas de falar com o gateway enquanto ele não responde.
constexpr uint32_t kInfoRetryMs = 5000;

// Globais: os buffers de DMA do SPI ficam na RAM interna.
rtls::hal::SpiMaster spi;
rtls::hal::Drdy drdy;
rtls::hal::GatewayReset gateway_reset;
app::GatewayLink gateway_link(spi);

void log_boot()
{
    namespace pins = rtls::hal::pins;
    const esp_app_desc_t *app = esp_app_get_description();
    esp_chip_info_t chip;

    esp_chip_info(&chip);
    ESP_LOGI(kTag, "RTLS host v%s (IDF %s)", app->version, esp_get_idf_version());
    // revision = MXX: M = versão maior do wafer, XX = menor.
    ESP_LOGI(kTag, "chip ESP32 rev v%d.%d, %d nucleos; protocolo SPI v%u, %u registros por pagina",
             chip.revision / 100, chip.revision % 100, chip.cores,
             static_cast<unsigned>(rtls::proto::kProtoVersion),
             static_cast<unsigned>(rtls::proto::kRecordsPerPage));
    ESP_LOGI(kTag, "gateway: SCLK %d, MOSI %d, MISO %d, CS %d, DRDY %d, nRESET %d",
             static_cast<int>(pins::kSclk), static_cast<int>(pins::kMosi),
             static_cast<int>(pins::kMiso), static_cast<int>(pins::kCs),
             static_cast<int>(pins::kDrdy), static_cast<int>(pins::kGatewayReset));
}

bool init_hal()
{
    bool ok = true;

    if (auto r = spi.init(rtls::hal::SpiConfig{}); !r) {
        ESP_LOGE(kTag, "SPI: %s", rtls::hal::error_name(r.error()));
        ok = false;
    }
    if (auto r = drdy.init(); !r) {
        ESP_LOGE(kTag, "DRDY: %s", rtls::hal::error_name(r.error()));
        ok = false;
    }
    if (auto r = gateway_reset.init(); !r) {
        ESP_LOGE(kTag, "nRESET: %s", rtls::hal::error_name(r.error()));
        ok = false;
    }
    return ok;
}

// Pede o INFO até o gateway responder. Devolve a resposta.
rtls::proto::GatewayInfo wait_gateway()
{
    for (;;) {
        auto info = gateway_link.info();
        if (info) {
            return *info;
        }
        const auto &st = gateway_link.stats();
        ESP_LOGW(kTag, "gateway nao responde: %s (%u tentativas; timeouts %u, CRC %u); de novo "
                       "em %u s",
                 rtls::link::error_name(info.error()),
                 static_cast<unsigned>(gateway_link.config().retries + 1),
                 static_cast<unsigned>(st.timeouts), static_cast<unsigned>(st.crc_errors),
                 static_cast<unsigned>(kInfoRetryMs / 1000));
        vTaskDelay(pdMS_TO_TICKS(kInfoRetryMs));
    }
}

} // namespace

extern "C" void app_main(void)
{
    log_boot();
    if (!init_hal()) {
        return;
    }

    const rtls::proto::GatewayInfo info = wait_gateway();
    ESP_LOGI(kTag, "gateway 0x%04x v%u.%u.%u: protocolo v%u, %u de %u tags ativas, superquadro "
                   "%u ms, %u registros por pagina",
             info.gateway_id, info.fw_version[0], info.fw_version[1], info.fw_version[2],
             info.proto_version, info.active_tags, info.capacity, info.superframe_ms,
             info.records_per_page);
    if (info.proto_version != rtls::proto::kProtoVersion ||
        info.records_per_page != rtls::proto::kRecordsPerPage) {
        ESP_LOGE(kTag, "protocolo incompativel: o host entende v%u com %u registros por pagina",
                 static_cast<unsigned>(rtls::proto::kProtoVersion),
                 static_cast<unsigned>(rtls::proto::kRecordsPerPage));
        return;
    }
    // Novas tentativas e recuperações > 0 aqui mostram que o host tirou o
    // gateway de um passo errado (TH3.2).
    const auto &st = gateway_link.stats();
    ESP_LOGI(kTag, "enlace pronto (polling maximo %u, novas tentativas %u, recuperacoes %u)",
             static_cast<unsigned>(st.max_polls), static_cast<unsigned>(st.retries),
             static_cast<unsigned>(st.recoveries));

    // Daqui em diante, só a task leitora usa o enlace.
    app::start_reader_task(gateway_link, drdy, app::ReaderTaskConfig{});
}
