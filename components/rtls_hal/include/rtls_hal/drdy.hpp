#pragma once

// DRDY do gateway: sobe quando há um snapshot novo e desce quando o host lê
// a última página dele. Entrada com pull-down; a interrupção da borda de
// subida libera um semáforo que a task leitora espera.

#include <atomic>
#include <cstdint>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/gpio_types.h"
#pragma GCC diagnostic pop

#include "rtls_hal/error.hpp"
#include "rtls_hal/pins.hpp"

namespace rtls::hal {

// Instala o serviço de ISR por pino do IDF uma vez só. Chame de uma task,
// antes de registrar handlers; outra instalação faria o IDF logar erro.
Result<void> ensure_gpio_isr_service();

class Drdy {
public:
    Result<void> init(gpio_num_t pin = pins::kDrdy);
    void deinit();

    // Espera o DRDY alto: volta na hora se já estiver alto; senão espera a
    // borda de subida. Retorna o nível no fim (false = timeout).
    bool wait(uint32_t timeout_ms);

    bool level() const;
    uint32_t edges() const { return edges_.load(std::memory_order_relaxed); }

private:
    static void isr(void *arg);

    gpio_num_t pin_ = GPIO_NUM_NC;
    SemaphoreHandle_t sem_ = nullptr;
    StaticSemaphore_t sem_storage_{};
    std::atomic<uint32_t> edges_{0};
};

} // namespace rtls::hal
