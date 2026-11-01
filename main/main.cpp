// Ponto de entrada do host do RTLS.
//
// H0: só o boot. Imprime as versões (firmware, IDF, protocolo), o chip e a
// pinagem com o gateway, para conferir a placa e o build antes do H1.

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#pragma GCC diagnostic pop

#include "rtls_hal/pins.hpp"
#include "rtls_proto/protocol.hpp"

namespace {

constexpr const char *kTag = "main";

} // namespace

extern "C" void app_main(void)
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
    ESP_LOGI(kTag, "H0: so o boot; a leitura do gateway entra a partir do H3");
}
