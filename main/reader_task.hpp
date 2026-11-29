#pragma once

// Task leitora (H4): espera o DRDY (com polling de reserva), lê o snapshot
// inteiro do gateway e registra no log. No H5, os snapshots vão para a fila
// do uplink.

#include <cstdint>

#include "rtls_hal/drdy.hpp"
#include "rtls_hal/spi_master.hpp"
#include "rtls_link/link.hpp"

namespace app {

using GatewayLink = rtls::link::Link<rtls::hal::SpiMaster>;

struct ReaderTaskConfig {
    bool use_drdy = true;             // false: só polling, com o DRDY desligado no gateway
    uint32_t drdy_fallback_ms = 200;  // com DRDY: sem borda nesse tempo, lê assim mesmo
    uint32_t poll_ms = 50;            // sem DRDY: período das leituras
    uint32_t error_backoff_ms = 100;  // pausa depois de uma leitura que falhou
    uint32_t report_ms = 5000;        // período do resumo no log
};

// Configura o DRDY no gateway e cria a task leitora no núcleo 1. A partir
// daqui, só a task usa o enlace.
bool start_reader_task(GatewayLink &link, rtls::hal::Drdy &drdy, const ReaderTaskConfig &config);

} // namespace app
