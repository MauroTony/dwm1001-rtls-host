#include "rtls_hal/drdy.hpp"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#pragma GCC diagnostic pop

namespace rtls::hal {

namespace {

constexpr const char *kTag = "drdy";

bool isr_service_ready = false;

} // namespace

Result<void> ensure_gpio_isr_service()
{
    if (isr_service_ready) {
        return {};
    }
    // INVALID_STATE: outro módulo fora do HAL já instalou; serve igual.
    const esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(kTag, "gpio_install_isr_service: %s", esp_err_to_name(err));
        return std::unexpected(Error::kInitFailed);
    }
    isr_service_ready = true;
    return {};
}

Result<void> Drdy::init(gpio_num_t pin)
{
    deinit();
    pin_ = pin;
    sem_ = xSemaphoreCreateBinaryStatic(&sem_storage_);

    // Pull-down: com o gateway desligado ou desconectado, o DRDY fica baixo.
    const gpio_config_t cfg{
        .pin_bit_mask = 1ULL << static_cast<unsigned>(pin),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    if (esp_err_t err = gpio_config(&cfg); err != ESP_OK) {
        ESP_LOGE(kTag, "gpio_config(%d): %s", pin, esp_err_to_name(err));
        return std::unexpected(Error::kInitFailed);
    }

    if (auto r = ensure_gpio_isr_service(); !r) {
        return r;
    }
    if (esp_err_t err = gpio_isr_handler_add(pin, &Drdy::isr, this); err != ESP_OK) {
        ESP_LOGE(kTag, "gpio_isr_handler_add(%d): %s", pin, esp_err_to_name(err));
        return std::unexpected(Error::kInitFailed);
    }

    ESP_LOGI(kTag, "DRDY no GPIO %d (borda de subida), nivel atual %d", pin, level() ? 1 : 0);
    return {};
}

void Drdy::deinit()
{
    if (pin_ == GPIO_NUM_NC) {
        return;
    }
    gpio_isr_handler_remove(pin_);
    gpio_set_intr_type(pin_, GPIO_INTR_DISABLE);
    pin_ = GPIO_NUM_NC;
}

void IRAM_ATTR Drdy::isr(void *arg)
{
    auto *self = static_cast<Drdy *>(arg);
    BaseType_t woken = pdFALSE;

    self->edges_.fetch_add(1, std::memory_order_relaxed);
    xSemaphoreGiveFromISR(self->sem_, &woken);
// portYIELD_FROM_ISR é uma expressão-bloco ({ ... }), extensão GNU.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
    portYIELD_FROM_ISR(woken);
#pragma GCC diagnostic pop
}

bool Drdy::level() const
{
    return pin_ != GPIO_NUM_NC && gpio_get_level(pin_) != 0;
}

bool Drdy::wait(uint32_t timeout_ms)
{
    if (level()) {
        // Já alto: descarta uma borda antiga pendente.
        xSemaphoreTake(sem_, 0);
        return true;
    }
    xSemaphoreTake(sem_, pdMS_TO_TICKS(timeout_ms));
    return level();
}

} // namespace rtls::hal
