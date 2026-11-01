#pragma once

// SPI mestre para o gateway: modo 0, MSB primeiro, CS por GPIO (1 transação
// = 1 pulso de CS) e intervalo mínimo entre transações, para o SPIS do
// nRF52832 rearmar os buffers (docs/05 do gateway, §1: >= 50 us).

#include <cstddef>
#include <cstdint>
#include <span>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "driver/spi_master.h"
#pragma GCC diagnostic pop

#include "rtls_hal/error.hpp"
#include "rtls_hal/pins.hpp"

namespace rtls::hal {

struct SpiConfig {
    spi_host_device_t host = pins::kSpiHost;
    gpio_num_t sclk = pins::kSclk;
    gpio_num_t mosi = pins::kMosi;
    gpio_num_t miso = pins::kMiso;
    gpio_num_t cs = pins::kCs;
    int clock_hz = 1'000'000; // começa em 1 MHz; meta 8 MHz (máximo do SPIS)
    uint32_t min_gap_us = 100; // entre o fim de uma transação e o início da próxima
};

class SpiMaster {
public:
    // Maior transação: a resposta do gateway tem no máximo 255 B.
    static constexpr size_t kMaxTransfer = 256;

    Result<void> init(const SpiConfig &config);
    void deinit();

    // Uma transação de max(tx, rx) bytes. O que faltar de tx sai como 0xFF
    // (NOP do protocolo); rx recebe os primeiros rx.size() bytes do MISO.
    Result<void> transfer(std::span<const uint8_t> tx, std::span<uint8_t> rx);

    const SpiConfig &config() const { return config_; }
    uint32_t transactions() const { return transactions_; }

private:
    void wait_gap() const;

    SpiConfig config_{};
    spi_device_handle_t device_ = nullptr;
    int64_t last_end_us_ = 0;
    uint32_t transactions_ = 0;
    // Buffers do DMA: RAM interna, alinhados a 4 B, sem cópia extra no driver.
    alignas(4) uint8_t tx_buf_[kMaxTransfer]{};
    alignas(4) uint8_t rx_buf_[kMaxTransfer]{};
};

} // namespace rtls::hal
