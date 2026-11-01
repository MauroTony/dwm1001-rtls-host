#pragma once

// Codec do protocolo SPI host <-> gateway, versão 1 (docs/05 do
// dwm1001-rtls-fw, seções 2 e 3): monta os requests e decodifica as
// respostas, conferindo envelope, tipo, tamanho e CRC.
//
// Puro: só a biblioteca padrão, sem SPI nem IDF. Erros por std::expected.

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

#include "rtls_proto/protocol.hpp"

namespace rtls::proto {

enum class Error : uint8_t {
    kBufferTooSmall,  // buffer de saída pequeno demais para o request
    kTruncated,       // resposta menor que o anunciado
    kBadEnvelope,     // não começa com [0x40][0x01]
    kRejectedUnknown, // envelope com status 1: comando desconhecido
    kRejectedInvalid, // status 2: parâmetro inválido
    kRejectedBusy,    // status 3: ocupado
    kBadStatus,       // status fora da tabela
    kUnexpectedType,  // TLV de resposta de outro tipo
    kBadLength,       // len do TLV incoerente com o conteúdo
    kBadCrc,          // CRC da página não confere
    kBadPage,         // cabeçalho da página incoerente (page >= n_pages)
};

template <typename T = void>
using Result = std::expected<T, Error>;

// Tamanho de cada request (só o TLV; o enlace pode completar com 0xFF).
inline constexpr size_t kInfoGetLen = 2;
inline constexpr size_t kTagsGetLen = 3;
inline constexpr size_t kDrdyCfgSetLen = 3;

// Requests. Devolvem quantos bytes foram escritos em @p out.
Result<size_t> build_info_get(std::span<uint8_t> out);
Result<size_t> build_tags_get(std::span<uint8_t> out, uint8_t page);
Result<size_t> build_drdy_cfg_set(std::span<uint8_t> out, bool enable);

// CRC-16/CCITT-FALSE: polinômio 0x1021, semente 0xFFFF, sem reflexão.
uint16_t crc16_ccitt_false(std::span<const uint8_t> data);

// Meta-header [SIZE][NUM] lido no polling depois do request.
enum class MetaState : uint8_t {
    kPending, // 0x00 0x00 (gateway processando) ou 0xFF 0xFF: ler de novo
    kReady,   // SIZE bytes, em NUM transações
    kInvalid, // combinação impossível: perdeu o passo, fazer a recuperação
};

struct Meta {
    MetaState state;
    uint8_t size;
    uint8_t num;
};

Meta parse_meta(uint8_t size, uint8_t num);

// Resposta de RTLS_INFO_GET (TLV 0xB0).
struct GatewayInfo {
    uint8_t proto_version;
    std::array<uint8_t, 3> fw_version; // major, minor, patch
    uint16_t gateway_id;
    uint8_t capacity;
    uint8_t active_tags;
    uint16_t superframe_ms;
    uint8_t records_per_page;
};

// Resposta de RTLS_TAGS_GET (TLV 0xB1). Só os count primeiros registros valem.
struct TagPage {
    uint8_t page;
    uint8_t n_pages;
    uint8_t count;
    uint8_t snapshot;
    std::array<TagRecord, kRecordsPerPage> records;
};

// Confere o envelope e devolve o que vem depois dele (TLV de dados ou vazio).
Result<std::span<const uint8_t>> parse_envelope(std::span<const uint8_t> rsp);

// Resposta só de envelope com status OK (ex.: RTLS_DRDY_CFG_SET).
Result<void> parse_ack(std::span<const uint8_t> rsp);

Result<GatewayInfo> parse_info(std::span<const uint8_t> rsp);
Result<TagPage> parse_tags_page(std::span<const uint8_t> rsp);

// Nome curto do erro, para log (sem acentos).
const char *error_name(Error error);

} // namespace rtls::proto
