// Ponto de entrada do host do RTLS.
//
// H0: log de boot com versões (firmware, IDF, protocolo), chip e pinagem.
// H1: inicializa o HAL (SPI mestre, DRDY, nRESET) sem falar com o gateway;
// a leitura entra no H3.

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#pragma GCC diagnostic pop

#include "rtls_hal/drdy.hpp"
#include "rtls_hal/gateway_reset.hpp"
#include "rtls_hal/pins.hpp"
#include "rtls_hal/spi_master.hpp"
#include "rtls_proto/protocol.hpp"

namespace {

constexpr const char *kTag = "main";

// Globais: os buffers de DMA do SPI ficam na RAM interna.
rtls::hal::SpiMaster spi;
rtls::hal::Drdy drdy;
rtls::hal::GatewayReset gateway_reset;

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

} // namespace

extern "C" void app_main(void)
{
    log_boot();
    if (init_hal()) {
        ESP_LOGI(kTag, "HAL pronto; a leitura do gateway entra no H3");
    }
}
