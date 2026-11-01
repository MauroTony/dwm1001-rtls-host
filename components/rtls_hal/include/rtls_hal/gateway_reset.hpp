#pragma once

// nRESET do gateway (RESETn do módulo DWM1001, que tem pull-up próprio):
// saída em dreno aberto, solta em repouso; um pulso baixo >= 1 ms reinicia
// o nRF52832.

#include <cstdint>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "hal/gpio_types.h"
#pragma GCC diagnostic pop

#include "rtls_hal/error.hpp"
#include "rtls_hal/pins.hpp"

namespace rtls::hal {

class GatewayReset {
public:
    // Pulso padrão: o dobro do mínimo de 1 ms.
    static constexpr uint32_t kDefaultPulseMs = 2;

    Result<void> init(gpio_num_t pin = pins::kGatewayReset);
    void pulse(uint32_t low_ms = kDefaultPulseMs) const;

private:
    gpio_num_t pin_ = GPIO_NUM_NC;
};

} // namespace rtls::hal
