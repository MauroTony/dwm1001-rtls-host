// Testes do HAL (H1, TH1.x em docs/03 §5) sem fios até o gateway.
//
// A matriz de GPIO do ESP32 liga sinais por dentro do chip:
//  - SPI: a entrada MISO (spiq_in) passa a ler o pino do MOSI (loopback);
//  - CS e nRESET: a entrada do próprio pino gera interrupções, e o teste
//    mede as bordas;
//  - DRDY: o teste liga a saída do próprio pino e o aciona.

#include <cstdint>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/spi_periph.h"
#include "unity.h"
#pragma GCC diagnostic pop

#include "rtls_hal/drdy.hpp"
#include "rtls_hal/gateway_reset.hpp"
#include "rtls_hal/spi_master.hpp"

namespace hal = rtls::hal;
namespace pins = rtls::hal::pins;

namespace {

// Global: os buffers de DMA ficam na RAM interna.
hal::SpiMaster spi;

// Registro de bordas de um pino, preenchido pela ISR.
struct EdgeLog {
    static constexpr int kMax = 64;
    gpio_num_t pin;
    volatile int n;
    int64_t t_us[kMax];
    int level[kMax];
};

EdgeLog edges;

void IRAM_ATTR edge_isr(void *arg)
{
    auto *log = static_cast<EdgeLog *>(arg);
    const int i = log->n;

    if (i < EdgeLog::kMax) {
        log->t_us[i] = esp_timer_get_time();
        log->level[i] = gpio_get_level(log->pin);
        log->n = i + 1;
    }
}

void watch_edges(gpio_num_t pin)
{
    edges.pin = pin;
    edges.n = 0;
    TEST_ASSERT_TRUE(hal::ensure_gpio_isr_service().has_value());
    gpio_input_enable(pin);
    gpio_set_intr_type(pin, GPIO_INTR_ANYEDGE);
    TEST_ASSERT_EQUAL(ESP_OK, gpio_isr_handler_add(pin, edge_isr, &edges));
    gpio_intr_enable(pin);
}

void unwatch_edges()
{
    gpio_isr_handler_remove(edges.pin);
    gpio_set_intr_type(edges.pin, GPIO_INTR_DISABLE);
}

// SPI com o MISO lendo o MOSI por dentro do chip.
void spi_loopback(int clock_hz, uint32_t min_gap_us = 100)
{
    hal::SpiConfig cfg;
    cfg.clock_hz = clock_hz;
    cfg.min_gap_us = min_gap_us;
    TEST_ASSERT_TRUE(spi.init(cfg).has_value());
    gpio_input_enable(pins::kMosi);
    esp_rom_gpio_connect_in_signal(pins::kMosi, spi_periph_signal[pins::kSpiHost].spiq_in, false);
}

void check_loopback(int clock_hz)
{
    uint8_t tx[245];
    uint8_t rx[245] = {};

    for (int i = 0; i < 245; i++) {
        tx[i] = static_cast<uint8_t>(i * 7 + 3);
    }
    spi_loopback(clock_hz);
    auto r = spi.transfer(tx, rx);
    TEST_ASSERT_TRUE_MESSAGE(r.has_value(), r ? "" : hal::error_name(r.error()));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, rx, sizeof(tx));
    TEST_ASSERT_EQUAL(1, spi.transactions());
    spi.deinit();
}

} // namespace

// TH1.1
TEST_CASE("SPI loopback de 245 B a 1 MHz", "[rtls_hal]")
{
    check_loopback(1'000'000);
}

// TH1.2
TEST_CASE("SPI loopback de 245 B a 8 MHz", "[rtls_hal]")
{
    check_loopback(8'000'000);
}

// TH1.3
TEST_CASE("um pulso de CS por transacao e intervalo minimo", "[rtls_hal]")
{
    constexpr int kTransfers = 10;
    constexpr uint32_t kGapUs = 100;
    uint8_t tx[16] = {0xA1, 0x01, 0x00};
    uint8_t rx[16];

    spi_loopback(1'000'000, kGapUs);
    gpio_input_enable(pins::kCs); // pino só de saída lê sempre 0
    TEST_ASSERT_EQUAL(1, gpio_get_level(pins::kCs)); // repouso: desselecionado
    watch_edges(pins::kCs);
    for (int k = 0; k < kTransfers; k++) {
        TEST_ASSERT_TRUE(spi.transfer(tx, rx).has_value());
    }
    unwatch_edges();
    TEST_ASSERT_EQUAL(1, gpio_get_level(pins::kCs));

    // Bordas alternadas: desce (início) e sobe (fim), uma vez por transação.
    TEST_ASSERT_EQUAL(2 * kTransfers, edges.n);
    int64_t min_gap = INT64_MAX;
    int64_t min_low = INT64_MAX;
    for (int k = 0; k < kTransfers; k++) {
        TEST_ASSERT_EQUAL(0, edges.level[2 * k]);
        TEST_ASSERT_EQUAL(1, edges.level[2 * k + 1]);
        const int64_t low = edges.t_us[2 * k + 1] - edges.t_us[2 * k];
        min_low = low < min_low ? low : min_low;
        if (k > 0) {
            const int64_t gap = edges.t_us[2 * k] - edges.t_us[2 * k - 1];
            min_gap = gap < min_gap ? gap : min_gap;
        }
    }
    printf("CS: menor intervalo %lld us, menor pulso %lld us (16 B a 1 MHz = 128 us)\n",
           static_cast<long long>(min_gap), static_cast<long long>(min_low));
    // a ISR atrasa alguns us cada borda: margem de 5 us no intervalo
    TEST_ASSERT_GREATER_OR_EQUAL(kGapUs - 5, min_gap);
    TEST_ASSERT_GREATER_OR_EQUAL(128, min_low);
    spi.deinit();
}

// TH1.4
TEST_CASE("tx menor que rx completa com 0xFF", "[rtls_hal]")
{
    const uint8_t tx[] = {0xA1, 0x01, 0x02};
    uint8_t rx[10] = {};
    const uint8_t expected[] = {0xA1, 0x01, 0x02, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

    spi_loopback(1'000'000);
    TEST_ASSERT_TRUE(spi.transfer(tx, rx).has_value());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, rx, sizeof(rx));
    spi.deinit();
}

// TH1.5
TEST_CASE("transacao longa demais e uso sem init", "[rtls_hal]")
{
    static uint8_t big[hal::SpiMaster::kMaxTransfer + 1];

    spi_loopback(1'000'000);
    const auto too_long = spi.transfer({}, big);
    TEST_ASSERT_FALSE(too_long.has_value());
    TEST_ASSERT_TRUE(too_long.error_or(hal::Error::kInitFailed) == hal::Error::kTooLong);
    spi.deinit();

    const auto no_init = spi.transfer({}, std::span<uint8_t>(big, 4));
    TEST_ASSERT_FALSE(no_init.has_value());
    TEST_ASSERT_TRUE(no_init.error_or(hal::Error::kInitFailed) == hal::Error::kNotInitialized);
}

// TH1.6
TEST_CASE("DRDY: borda de subida acorda o wait", "[rtls_hal]")
{
    hal::Drdy drdy;

    TEST_ASSERT_TRUE(drdy.init().has_value());
    // O teste aciona o próprio pino: saída ligada sobre a entrada.
    gpio_set_direction(pins::kDrdy, GPIO_MODE_INPUT_OUTPUT);
    gpio_set_level(pins::kDrdy, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    const uint32_t before = drdy.edges();

    TEST_ASSERT_FALSE(drdy.wait(10)); // baixo: timeout
    gpio_set_level(pins::kDrdy, 1);
    TEST_ASSERT_TRUE(drdy.wait(10));
    TEST_ASSERT_TRUE(drdy.level());
    TEST_ASSERT_EQUAL(before + 1, drdy.edges());

    gpio_set_level(pins::kDrdy, 0);
    TEST_ASSERT_FALSE(drdy.wait(5));
    gpio_set_level(pins::kDrdy, 1);
    TEST_ASSERT_TRUE(drdy.wait(10));
    TEST_ASSERT_EQUAL(before + 2, drdy.edges());

    gpio_set_level(pins::kDrdy, 0);
    gpio_set_direction(pins::kDrdy, GPIO_MODE_INPUT);
    drdy.deinit();
}

// TH1.7
TEST_CASE("nRESET: pulso baixo de 2 ms em dreno aberto", "[rtls_hal]")
{
    hal::GatewayReset reset;

    TEST_ASSERT_TRUE(reset.init().has_value());
    TEST_ASSERT_EQUAL(1, gpio_get_level(pins::kGatewayReset)); // solto
    watch_edges(pins::kGatewayReset);
    reset.pulse(2);
    vTaskDelay(pdMS_TO_TICKS(1));
    unwatch_edges();

    TEST_ASSERT_EQUAL(2, edges.n);
    TEST_ASSERT_EQUAL(0, edges.level[0]);
    TEST_ASSERT_EQUAL(1, edges.level[1]);
    const int64_t low_us = edges.t_us[1] - edges.t_us[0];
    printf("nRESET: pulso de %lld us\n", static_cast<long long>(low_us));
    TEST_ASSERT_GREATER_OR_EQUAL(2000, low_us);
    TEST_ASSERT_LESS_OR_EQUAL(4000, low_us);
    TEST_ASSERT_EQUAL(1, gpio_get_level(pins::kGatewayReset));
}
