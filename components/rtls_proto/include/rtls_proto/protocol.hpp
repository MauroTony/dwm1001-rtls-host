#pragma once

// Constantes e formato binário do protocolo SPI host <-> gateway, versão 1.
//
// Espelho de dwm1001-rtls-fw/include/rtls/host_if.h e da seção 3 de
// dwm1001-rtls-fw/docs/05-interface-spi-gateway.md, que são a fonte da
// verdade. Mudou lá, muda aqui (e os testes do codec junto).
//
// Puro: só a biblioteca padrão, para os testes do codec.

#include <cstddef>
#include <cstdint>

namespace rtls::proto {

// Versão do protocolo que este host entende (campo 0 do INFO).
inline constexpr uint8_t kProtoVersion = 1;

// Opcodes de request.
inline constexpr uint8_t kReqInfoGet = 0xA0;
inline constexpr uint8_t kReqTagsGet = 0xA1;
inline constexpr uint8_t kReqDrdyCfgSet = 0xA2;
inline constexpr uint8_t kReqNop = 0xFF;

// Tipos de resposta (TLV).
inline constexpr uint8_t kRspEnvelope = 0x40;
inline constexpr uint8_t kRspInfo = 0xB0;
inline constexpr uint8_t kRspTags = 0xB1;

// Status do envelope [0x40][0x01][status].
enum class Status : uint8_t {
    kOk = 0,
    kUnknown = 1, // comando desconhecido
    kInvalid = 2, // parâmetro inválido
    kBusy = 3,    // ocupado
};

// Flags do registro: os mesmos do quadro POSITION (RTLS_POS_FLAG_* em frames.h).
inline constexpr uint8_t kFlagValid = 1U << 0;
inline constexpr uint8_t kFlagInit = 1U << 1;    // só multilateração (filtro inicializando)
inline constexpr uint8_t kFlagOutlier = 1U << 2; // alguma distância rejeitada
inline constexpr uint8_t kFlag3d = 1U << 3;      // solução 3D (senão 2D com z fixo)

// Limites do barramento.
inline constexpr size_t kRecordsPerPage = 9;
inline constexpr size_t kMaxXfer = 255; // maior transação do SPIS do nRF52832
inline constexpr size_t kInfoLen = 11;  // value do TLV 0xB0

// Registro de uma tag no formato do barramento (26 B, little-endian; o
// ESP32 também é little-endian, então o layout é o mesmo na memória).
struct [[gnu::packed]] TagRecord {
    uint16_t tag_id;
    uint8_t round;
    uint8_t n_ranges;
    uint8_t flags; // kFlag*
    int8_t rssi_dbm;
    uint16_t age_ms;
    int32_t pos_mm[3];
    uint16_t std_mm[3];
};

static_assert(sizeof(TagRecord) == 26, "TagRecord deve ter 26 B (rtls_tag_record do gateway)");

// Página cheia: envelope (3) + TLV 0xB1 (2 + 4 + 9 x 26 + 2) = 245 B.
inline constexpr size_t kFullPageResponse = 3 + 2 + 4 + kRecordsPerPage * sizeof(TagRecord) + 2;
static_assert(kFullPageResponse <= kMaxXfer, "uma página precisa caber numa transação");

} // namespace rtls::proto
