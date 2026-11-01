#pragma once

// Pinagem do ESP32-DevKitC V4 ligado ao header de 26 pinos da DWM1001-DEV
// (gateway). Tabela completa e justificativas: docs/01-planejamento.md, §3.2.

#include "hal/gpio_types.h"
#include "hal/spi_types.h"

namespace rtls::hal::pins {

// SPI mestre no VSPI (SPI3), pinos nativos do IO_MUX.
inline constexpr spi_host_device_t kSpiHost = SPI3_HOST;
inline constexpr gpio_num_t kSclk = GPIO_NUM_18; // header 23 (P0.04)
inline constexpr gpio_num_t kMosi = GPIO_NUM_23; // header 19 (P0.06)
inline constexpr gpio_num_t kMiso = GPIO_NUM_19; // header 21 (P0.07)

// CS por GPIO, fora do driver: 1 transação = 1 pulso. O pull-up de boot do
// GPIO5 mantém o gateway desselecionado enquanto o ESP32 inicia.
inline constexpr gpio_num_t kCs = GPIO_NUM_5; // header 24 (P0.03)

// DRDY do gateway: entrada com pull-down, borda de subida = snapshot novo.
inline constexpr gpio_num_t kDrdy = GPIO_NUM_4; // header 15 (P0.26)

// nRESET do gateway: dreno aberto, pulso baixo >= 1 ms.
inline constexpr gpio_num_t kGatewayReset = GPIO_NUM_25; // header 12

} // namespace rtls::hal::pins
