#include "rtls_hal/error.hpp"

namespace rtls::hal {

const char *error_name(Error error)
{
    switch (error) {
    case Error::kInitFailed:
        return "falha no init";
    case Error::kNotInitialized:
        return "nao inicializado";
    case Error::kTooLong:
        return "transacao longa demais";
    case Error::kTransferFailed:
        return "falha na transacao";
    }
    return "?";
}

} // namespace rtls::hal
