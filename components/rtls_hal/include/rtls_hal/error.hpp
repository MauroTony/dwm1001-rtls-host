#pragma once

// Erros do HAL. Os esp_err_t do IDF são traduzidos aqui e não sobem para as
// camadas de cima.

#include <cstdint>
#include <expected>

namespace rtls::hal {

enum class Error : uint8_t {
    kInitFailed,     // driver do IDF recusou a configuração
    kNotInitialized, // uso antes do init()
    kTooLong,        // transação maior que o buffer de DMA
    kTransferFailed, // driver do IDF falhou na transação
};

template <typename T = void>
using Result = std::expected<T, Error>;

const char *error_name(Error error);

} // namespace rtls::hal
