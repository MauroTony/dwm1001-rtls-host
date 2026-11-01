#include "rtls_hal/gateway_reset.hpp"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#pragma GCC diagnostic pop

namespace rtls::hal {

namespace {

constexpr const char *kTag = "reset";

} // namespace

Result<void> GatewayReset::init(gpio_num_t pin)
{
    pin_ = pin;

    // Dreno aberto e solto (nível 1 = alta impedância); a entrada fica ligada
    // para ler o nível de volta. O pull-up interno só garante o 1 sem o
    // gateway: o módulo DWM1001 tem pull-up próprio no RESETn.
    const gpio_config_t cfg{
        .pin_bit_mask = 1ULL << static_cast<unsigned>(pin),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_set_level(pin, 1);
    if (esp_err_t err = gpio_config(&cfg); err != ESP_OK) {
        ESP_LOGE(kTag, "gpio_config(%d): %s", pin, esp_err_to_name(err));
        return std::unexpected(Error::kInitFailed);
    }
    gpio_set_level(pin, 1);
    return {};
}

void GatewayReset::pulse(uint32_t low_ms) const
{
    if (pin_ == GPIO_NUM_NC) {
        return;
    }
    gpio_set_level(pin_, 0);
    // +1 tick: o vTaskDelay pode acordar até 1 tick (1 ms) antes do pedido.
    vTaskDelay(pdMS_TO_TICKS(low_ms) + 1);
    gpio_set_level(pin_, 1);
    ESP_LOGI(kTag, "pulso de %u ms no nRESET do gateway (GPIO %d)", static_cast<unsigned>(low_ms),
             pin_);
}

} // namespace rtls::hal
