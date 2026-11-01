#include "rtls_proto/codec.hpp"

#include <cstring>

namespace rtls::proto {

namespace {

// Envelope [0x40][0x01][status] e cabeçalho [tipo][len] do TLV de dados.
constexpr size_t kEnvelopeLen = 3;
constexpr size_t kTlvHeaderLen = 2;
// Value do 0xB1: page, n_pages, count, snapshot, registros, CRC.
constexpr size_t kTagsHeaderLen = 4;
constexpr size_t kCrcLen = 2;

uint16_t get_le16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

// Request de opcode + value de até um byte.
Result<size_t> build_request(std::span<uint8_t> out, uint8_t opcode, const uint8_t *value,
                             uint8_t len)
{
    if (out.size() < kTlvHeaderLen + len) {
        return std::unexpected(Error::kBufferTooSmall);
    }
    out[0] = opcode;
    out[1] = len;
    if (len > 0) {
        std::memcpy(&out[kTlvHeaderLen], value, len);
    }
    return kTlvHeaderLen + len;
}

// TLV de dados depois do envelope: confere o tipo e devolve o value.
Result<std::span<const uint8_t>> data_tlv(std::span<const uint8_t> rsp, uint8_t type)
{
    auto payload = parse_envelope(rsp);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    if (payload->size() < kTlvHeaderLen) {
        return std::unexpected(Error::kTruncated);
    }
    if ((*payload)[0] != type) {
        return std::unexpected(Error::kUnexpectedType);
    }
    const size_t len = (*payload)[1];
    if (payload->size() < kTlvHeaderLen + len) {
        return std::unexpected(Error::kTruncated);
    }
    return payload->subspan(kTlvHeaderLen, len);
}

} // namespace

Result<size_t> build_info_get(std::span<uint8_t> out)
{
    return build_request(out, kReqInfoGet, nullptr, 0);
}

Result<size_t> build_tags_get(std::span<uint8_t> out, uint8_t page)
{
    return build_request(out, kReqTagsGet, &page, 1);
}

Result<size_t> build_drdy_cfg_set(std::span<uint8_t> out, bool enable)
{
    const uint8_t value = enable ? 1 : 0;

    return build_request(out, kReqDrdyCfgSet, &value, 1);
}

uint16_t crc16_ccitt_false(std::span<const uint8_t> data)
{
    uint16_t crc = 0xFFFF;

    for (uint8_t byte : data) {
        crc ^= static_cast<uint16_t>(byte << 8);
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021)
                                 : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

Meta parse_meta(uint8_t size, uint8_t num)
{
    if ((size == 0x00 && num == 0x00) || (size == 0xFF && num == 0xFF)) {
        return {MetaState::kPending, size, num};
    }
    // A menor resposta é o envelope (3 B); NUM conta transações de SIZE bytes.
    if (size < kEnvelopeLen || num == 0) {
        return {MetaState::kInvalid, size, num};
    }
    return {MetaState::kReady, size, num};
}

Result<std::span<const uint8_t>> parse_envelope(std::span<const uint8_t> rsp)
{
    if (rsp.size() < kEnvelopeLen) {
        return std::unexpected(Error::kTruncated);
    }
    if (rsp[0] != kRspEnvelope || rsp[1] != 1) {
        return std::unexpected(Error::kBadEnvelope);
    }

    switch (static_cast<Status>(rsp[2])) {
    case Status::kOk:
        return rsp.subspan(kEnvelopeLen);
    case Status::kUnknown:
        return std::unexpected(Error::kRejectedUnknown);
    case Status::kInvalid:
        return std::unexpected(Error::kRejectedInvalid);
    case Status::kBusy:
        return std::unexpected(Error::kRejectedBusy);
    }
    return std::unexpected(Error::kBadStatus);
}

Result<void> parse_ack(std::span<const uint8_t> rsp)
{
    auto payload = parse_envelope(rsp);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    if (!payload->empty()) {
        return std::unexpected(Error::kBadLength);
    }
    return {};
}

Result<GatewayInfo> parse_info(std::span<const uint8_t> rsp)
{
    auto value = data_tlv(rsp, kRspInfo);
    if (!value) {
        return std::unexpected(value.error());
    }
    if (value->size() != kInfoLen) {
        return std::unexpected(Error::kBadLength);
    }

    const uint8_t *v = value->data();
    return GatewayInfo{
        .proto_version = v[0],
        .fw_version = {v[1], v[2], v[3]},
        .gateway_id = get_le16(&v[4]),
        .capacity = v[6],
        .active_tags = v[7],
        .superframe_ms = get_le16(&v[8]),
        .records_per_page = v[10],
    };
}

Result<TagPage> parse_tags_page(std::span<const uint8_t> rsp)
{
    auto value = data_tlv(rsp, kRspTags);
    if (!value) {
        return std::unexpected(value.error());
    }

    const size_t len = value->size();
    const uint8_t *v = value->data();
    if (len < kTagsHeaderLen + kCrcLen) {
        return std::unexpected(Error::kBadLength);
    }

    const uint8_t count = v[2];
    if (count > kRecordsPerPage || len != kTagsHeaderLen + count * sizeof(TagRecord) + kCrcLen) {
        return std::unexpected(Error::kBadLength);
    }
    if (get_le16(&v[len - kCrcLen]) != crc16_ccitt_false(value->first(len - kCrcLen))) {
        return std::unexpected(Error::kBadCrc);
    }

    TagPage page{
        .page = v[0],
        .n_pages = v[1],
        .count = count,
        .snapshot = v[3],
        .records = {},
    };
    if (page.n_pages == 0 || page.page >= page.n_pages) {
        return std::unexpected(Error::kBadPage);
    }
    // O ESP32 é little-endian como o barramento: o registro copia direto.
    std::memcpy(page.records.data(), &v[kTagsHeaderLen], count * sizeof(TagRecord));
    return page;
}

const char *error_name(Error error)
{
    switch (error) {
    case Error::kBufferTooSmall:
        return "buffer pequeno";
    case Error::kTruncated:
        return "resposta truncada";
    case Error::kBadEnvelope:
        return "envelope invalido";
    case Error::kRejectedUnknown:
        return "comando desconhecido";
    case Error::kRejectedInvalid:
        return "parametro invalido";
    case Error::kRejectedBusy:
        return "gateway ocupado";
    case Error::kBadStatus:
        return "status invalido";
    case Error::kUnexpectedType:
        return "tipo inesperado";
    case Error::kBadLength:
        return "tamanho incoerente";
    case Error::kBadCrc:
        return "CRC errado";
    case Error::kBadPage:
        return "pagina invalida";
    }
    return "?";
}

} // namespace rtls::proto
