// Testes do codec do protocolo (H2, TH2.x em docs/01 §9).
//
// Vetores: os do T6.0 do gateway (CRC de "123456789", resposta do INFO,
// padrão de registros de fill_records()) e páginas geradas por um script
// Python independente (struct + binascii.crc_hqx), para não testar o codec
// contra ele mesmo.

#include <array>
#include <cstdint>
#include <cstring>

#include "unity.h"

#include "rtls_proto/codec.hpp"

using namespace rtls::proto;

namespace {

// Página 2 de 3 (registros 18 e 19 do padrão do T6.0), snapshot 42.
const uint8_t kPageLast[] = {
    0x40, 0x01, 0x00, 0xB1, 0x3A, 0x02, 0x03, 0x02, 0x2A, 0x13, 0x10, 0xB4,
    0x04, 0x01, 0xB0, 0x5A, 0x00, 0x50, 0x46, 0x00, 0x00, 0x6C, 0xEE, 0xFF,
    0xFF, 0xE8, 0x03, 0x00, 0x00, 0x1E, 0x00, 0x23, 0x00, 0x00, 0x00, 0x14,
    0x10, 0xBE, 0x04, 0x01, 0xB0, 0x5F, 0x00, 0x38, 0x4A, 0x00, 0x00, 0x72,
    0xED, 0xFF, 0xFF, 0xE8, 0x03, 0x00, 0x00, 0x1E, 0x00, 0x23, 0x00, 0x00,
    0x00, 0x74, 0x91,
};

// Tabela vazia: página 0 de 1, snapshot 1.
const uint8_t kPageEmpty[] = {
    0x40, 0x01, 0x00, 0xB1, 0x06, 0x00, 0x01, 0x00, 0x01, 0xD1, 0xA3,
};

// Página fora da faixa (page 3 de 3) com CRC certo.
const uint8_t kPageOutOfRange[] = {
    0x40, 0x01, 0x00, 0xB1, 0x06, 0x03, 0x03, 0x00, 0x2A, 0x64, 0xC3,
};

// Resposta do INFO do T6.0: firmware 0.6.1, ID 0x0001, 16 tags, 3 ativas.
const uint8_t kInfo[] = {
    0x40, 0x01, 0x00, 0xB0, 11, 1, 0, 6, 1, 0x01, 0x00, 16, 3, 100, 0, 9,
};

// Registro i do padrão fill_records() do T6.0 do gateway.
TagRecord t60_record(int i)
{
    return TagRecord{
        .tag_id = static_cast<uint16_t>(0x1001 + i),
        .round = static_cast<uint8_t>(10 * i),
        .n_ranges = 4,
        .flags = kFlagValid,
        .rssi_dbm = -80,
        .age_ms = static_cast<uint16_t>(5 * i),
        .pos_mm = {1000 * i, -250 * i, 1000},
        .std_mm = {30, 35, 0},
    };
}

template <size_t N>
std::span<const uint8_t> as_span(const uint8_t (&a)[N])
{
    return {a, N};
}

} // namespace

// TH2.1
TEST_CASE("CRC-16/CCITT-FALSE do vetor padrao", "[rtls_proto]")
{
    const auto *text = reinterpret_cast<const uint8_t *>("123456789");

    TEST_ASSERT_EQUAL_HEX16(0x29B1, crc16_ccitt_false({text, 9}));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc16_ccitt_false({}));
}

// TH2.2
TEST_CASE("requests INFO, TAGS e DRDY_CFG", "[rtls_proto]")
{
    std::array<uint8_t, 16> buf{};
    std::array<uint8_t, 2> small{};

    auto n = build_info_get(buf);
    TEST_ASSERT_TRUE(n.has_value());
    TEST_ASSERT_EQUAL(2, *n);
    TEST_ASSERT_EQUAL_HEX8(0xA0, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, buf[1]);

    n = build_tags_get(buf, 2);
    TEST_ASSERT_EQUAL(3, *n);
    const uint8_t tags[] = {0xA1, 0x01, 0x02};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tags, buf.data(), 3);

    n = build_drdy_cfg_set(buf, false);
    const uint8_t drdy[] = {0xA2, 0x01, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(drdy, buf.data(), 3);

    n = build_tags_get(small, 0);
    TEST_ASSERT_FALSE(n.has_value());
    TEST_ASSERT_TRUE(n.error() == Error::kBufferTooSmall);
}

// TH2.3
TEST_CASE("meta-header do polling", "[rtls_proto]")
{
    TEST_ASSERT_TRUE(parse_meta(0x00, 0x00).state == MetaState::kPending);
    TEST_ASSERT_TRUE(parse_meta(0xFF, 0xFF).state == MetaState::kPending);

    const Meta ready = parse_meta(245, 1);
    TEST_ASSERT_TRUE(ready.state == MetaState::kReady);
    TEST_ASSERT_EQUAL(245, ready.size);
    TEST_ASSERT_EQUAL(1, ready.num);

    TEST_ASSERT_TRUE(parse_meta(0x00, 0x01).state == MetaState::kInvalid);
    TEST_ASSERT_TRUE(parse_meta(0x02, 0x01).state == MetaState::kInvalid);
    TEST_ASSERT_TRUE(parse_meta(0x10, 0x00).state == MetaState::kInvalid);
}

// TH2.4
TEST_CASE("INFO do vetor do T6.0", "[rtls_proto]")
{
    auto info = parse_info(as_span(kInfo));

    TEST_ASSERT_TRUE(info.has_value());
    TEST_ASSERT_EQUAL(1, info->proto_version);
    TEST_ASSERT_EQUAL(0, info->fw_version[0]);
    TEST_ASSERT_EQUAL(6, info->fw_version[1]);
    TEST_ASSERT_EQUAL(1, info->fw_version[2]);
    TEST_ASSERT_EQUAL_HEX16(0x0001, info->gateway_id);
    TEST_ASSERT_EQUAL(16, info->capacity);
    TEST_ASSERT_EQUAL(3, info->active_tags);
    TEST_ASSERT_EQUAL(100, info->superframe_ms);
    TEST_ASSERT_EQUAL(9, info->records_per_page);
}

// TH2.5
TEST_CASE("pagina com 2 registros e CRC", "[rtls_proto]")
{
    auto page = parse_tags_page(as_span(kPageLast));

    TEST_ASSERT_TRUE_MESSAGE(page.has_value(), page ? "" : error_name(page.error()));
    TEST_ASSERT_EQUAL(2, page->page);
    TEST_ASSERT_EQUAL(3, page->n_pages);
    TEST_ASSERT_EQUAL(2, page->count);
    TEST_ASSERT_EQUAL(42, page->snapshot);

    for (int k = 0; k < 2; k++) {
        const TagRecord expected = t60_record(18 + k);
        TEST_ASSERT_EQUAL_MEMORY(&expected, &page->records[k], sizeof(TagRecord));
    }
    TEST_ASSERT_EQUAL_HEX16(0x1013, page->records[0].tag_id);
    TEST_ASSERT_EQUAL_INT32(-4750, page->records[1].pos_mm[1]);
}

// TH2.6
TEST_CASE("tabela vazia", "[rtls_proto]")
{
    auto page = parse_tags_page(as_span(kPageEmpty));

    TEST_ASSERT_TRUE(page.has_value());
    TEST_ASSERT_EQUAL(0, page->count);
    TEST_ASSERT_EQUAL(1, page->n_pages);
}

// TH2.7
TEST_CASE("pagina corrompida, truncada ou incoerente", "[rtls_proto]")
{
    uint8_t buf[sizeof(kPageLast)];

    // um bit trocado num registro
    std::memcpy(buf, kPageLast, sizeof(buf));
    buf[20] ^= 0x01;
    TEST_ASSERT_TRUE(parse_tags_page(buf).error() == Error::kBadCrc);

    // menos bytes que o len anuncia
    TEST_ASSERT_TRUE(parse_tags_page(std::span<const uint8_t>(kPageLast, 30)).error() ==
                     Error::kTruncated);

    // count incoerente com o len
    std::memcpy(buf, kPageLast, sizeof(buf));
    buf[7] = 10;
    TEST_ASSERT_TRUE(parse_tags_page(buf).error() == Error::kBadLength);

    // tipo de outra resposta
    std::memcpy(buf, kPageLast, sizeof(buf));
    buf[3] = kRspInfo;
    TEST_ASSERT_TRUE(parse_tags_page(buf).error() == Error::kUnexpectedType);

    // page >= n_pages, com CRC certo
    TEST_ASSERT_TRUE(parse_tags_page(as_span(kPageOutOfRange)).error() == Error::kBadPage);
}

// TH2.8
TEST_CASE("envelope: status e ACK", "[rtls_proto]")
{
    const uint8_t ok[] = {0x40, 0x01, 0x00};
    const uint8_t unknown[] = {0x40, 0x01, 0x01};
    const uint8_t invalid[] = {0x40, 0x01, 0x02};
    const uint8_t busy[] = {0x40, 0x01, 0x03};
    const uint8_t weird[] = {0x40, 0x01, 0x07};
    const uint8_t not_env[] = {0x41, 0x01, 0x00};
    const uint8_t not_ready[] = {0x00, 0x00, 0x00}; // def-char do SPIS

    TEST_ASSERT_TRUE(parse_ack(ok).has_value());
    TEST_ASSERT_TRUE(parse_ack(unknown).error() == Error::kRejectedUnknown);
    TEST_ASSERT_TRUE(parse_ack(invalid).error() == Error::kRejectedInvalid);
    TEST_ASSERT_TRUE(parse_ack(busy).error() == Error::kRejectedBusy);
    TEST_ASSERT_TRUE(parse_ack(weird).error() == Error::kBadStatus);
    TEST_ASSERT_TRUE(parse_ack(not_env).error() == Error::kBadEnvelope);
    TEST_ASSERT_TRUE(parse_ack(not_ready).error() == Error::kBadEnvelope);
    TEST_ASSERT_TRUE(parse_ack(std::span<const uint8_t>(ok, 2)).error() == Error::kTruncated);
    TEST_ASSERT_TRUE(parse_ack(as_span(kInfo)).error() == Error::kBadLength);
}
