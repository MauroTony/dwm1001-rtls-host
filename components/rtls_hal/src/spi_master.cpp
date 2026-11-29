#include "rtls_hal/spi_master.hpp"

#include <algorithm>
#include <cstring>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#pragma GCC diagnostic pop

#include "rtls_proto/protocol.hpp"

namespace rtls::hal {

namespace {

constexpr const char *kTag = "spi";

// CS baixo -> 1o SCK e último SCK -> CS alto: folga sobre o SPIS do nRF52832.
constexpr uint32_t kCsSetupUs = 2;
constexpr uint32_t kCsHoldUs = 1;

} // namespace

Result<void> SpiMaster::init(const SpiConfig &config)
{
    if (device_ != nullptr) {
        deinit();
    }
    config_ = config;

    // CS alto (gateway desselecionado) antes de ligar o barramento.
    const gpio_config_t cs_cfg{
        .pin_bit_mask = 1ULL << static_cast<unsigned>(config.cs),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_set_level(config.cs, 1);
    if (esp_err_t err = gpio_config(&cs_cfg); err != ESP_OK) {
        ESP_LOGE(kTag, "gpio_config(CS %d): %s", config.cs, esp_err_to_name(err));
        return std::unexpected(Error::kInitFailed);
    }
    gpio_set_level(config.cs, 1);

    const spi_bus_config_t bus_cfg{
        .mosi_io_num = config.mosi,
        .miso_io_num = config.miso,
        .sclk_io_num = config.sclk,
        .data2_io_num = -1,
        .data3_io_num = -1,
        .data4_io_num = -1,
        .data5_io_num = -1,
        .data6_io_num = -1,
        .data7_io_num = -1,
        .data_io_default_level = 0,
        .max_transfer_sz = kMaxTransfer,
        .flags = SPICOMMON_BUSFLAG_MASTER,
        .isr_cpu_id = ESP_INTR_CPU_AFFINITY_AUTO,
        .intr_flags = 0,
    };
    if (esp_err_t err = spi_bus_initialize(config.host, &bus_cfg, SPI_DMA_CH_AUTO);
        err != ESP_OK) {
        ESP_LOGE(kTag, "spi_bus_initialize: %s", esp_err_to_name(err));
        return std::unexpected(Error::kInitFailed);
    }
    // Sem o gateway, o MISO flutuaria e viraria lixo no meta-header; com
    // pull-up ele lê 0xFF ("processando") e a falta do gateway vira timeout.
    gpio_pullup_en(config.miso);

    // Modo 0, MSB primeiro, sem CS do driver (spics_io_num = -1).
    const spi_device_interface_config_t dev_cfg{
        .command_bits = 0,
        .address_bits = 0,
        .dummy_bits = 0,
        .mode = 0,
        .clock_source = SPI_CLK_SRC_DEFAULT,
        .duty_cycle_pos = 0,
        .cs_ena_pretrans = 0,
        .cs_ena_posttrans = 0,
        .clock_speed_hz = config.clock_hz,
        .input_delay_ns = 0,
        .sample_point = SPI_SAMPLING_POINT_PHASE_0,
        .spics_io_num = -1,
        .flags = 0,
        .queue_size = 1,
        .pre_cb = nullptr,
        .post_cb = nullptr,
    };
    if (esp_err_t err = spi_bus_add_device(config.host, &dev_cfg, &device_); err != ESP_OK) {
        ESP_LOGE(kTag, "spi_bus_add_device: %s", esp_err_to_name(err));
        spi_bus_free(config.host);
        device_ = nullptr;
        return std::unexpected(Error::kInitFailed);
    }

    last_end_us_ = 0;
    transactions_ = 0;
    ESP_LOGI(kTag, "SPI%d pronto: SCLK %d, MOSI %d, MISO %d, CS %d, %d Hz, intervalo %u us",
             static_cast<int>(config.host) + 1, config.sclk, config.mosi, config.miso, config.cs,
             config.clock_hz, static_cast<unsigned>(config.min_gap_us));
    return {};
}

void SpiMaster::deinit()
{
    if (device_ == nullptr) {
        return;
    }
    spi_bus_remove_device(device_);
    spi_bus_free(config_.host);
    device_ = nullptr;
    gpio_set_level(config_.cs, 1);
}

void SpiMaster::wait_gap() const
{
    const int64_t elapsed = esp_timer_get_time() - last_end_us_;

    if (elapsed < static_cast<int64_t>(config_.min_gap_us)) {
        esp_rom_delay_us(static_cast<uint32_t>(config_.min_gap_us - elapsed));
    }
}

Result<void> SpiMaster::transfer(std::span<const uint8_t> tx, std::span<uint8_t> rx)
{
    const size_t len = std::max(tx.size(), rx.size());

    if (device_ == nullptr) {
        return std::unexpected(Error::kNotInitialized);
    }
    if (len > kMaxTransfer) {
        return std::unexpected(Error::kTooLong);
    }
    if (len == 0) {
        return {};
    }

    // O que não vem do chamador sai como NOP (0xFF), neutro para o gateway.
    std::memset(tx_buf_, proto::kReqNop, len);
    if (!tx.empty()) {
        std::memcpy(tx_buf_, tx.data(), tx.size());
    }

    spi_transaction_t t{};
    t.length = len * 8; // em bits
    t.tx_buffer = tx_buf_;
    t.rx_buffer = rx_buf_;

    wait_gap();
    gpio_set_level(config_.cs, 0);
    esp_rom_delay_us(kCsSetupUs);
    const esp_err_t err = spi_device_polling_transmit(device_, &t);
    esp_rom_delay_us(kCsHoldUs);
    gpio_set_level(config_.cs, 1);
    last_end_us_ = esp_timer_get_time();

    if (err != ESP_OK) {
        ESP_LOGE(kTag, "transacao de %u B: %s", static_cast<unsigned>(len), esp_err_to_name(err));
        return std::unexpected(Error::kTransferFailed);
    }
    if (!rx.empty()) {
        std::memcpy(rx.data(), rx_buf_, rx.size());
    }
    transactions_++;
    return {};
}

} // namespace rtls::hal
