// Testes do enlace (H3, TH3.3–TH3.10 em docs/03 §7) contra o gateway
// simulado: a transação em três fases, o polling, o timeout, a recuperação e
// as novas tentativas.

#include <cstdint>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "esp_timer.h"
#include "unity.h"
#pragma GCC diagnostic pop

#include "fake_gateway.hpp"
#include "rtls_link/link.hpp"

using rtls::link::ErrorKind;
using rtls::link::Link;
using test::FakeGateway;

namespace {

FakeGateway gw;

// Intervalo de polling curto: o simulado responde na hora.
constexpr rtls::link::LinkConfig kConfig{
    .poll_timeout_us = 10'000,
    .poll_interval_us = 50,
    .retries = 2,
};

} // namespace

// TH3.3
TEST_CASE("INFO em tres transacoes", "[rtls_link]")
{
    gw.reset();
    Link link(gw, kConfig);

    auto info = link.info();
    TEST_ASSERT_TRUE_MESSAGE(info.has_value(), info ? "" : rtls::link::error_name(info.error()));
    TEST_ASSERT_EQUAL(1, info->proto_version);
    TEST_ASSERT_EQUAL(6, info->fw_version[1]);
    TEST_ASSERT_EQUAL_HEX16(0x0001, info->gateway_id);
    TEST_ASSERT_EQUAL(16, info->capacity);
    TEST_ASSERT_EQUAL(2, info->active_tags);

    // request + 1 polling + resposta
    TEST_ASSERT_EQUAL(3, gw.transactions);
    TEST_ASSERT_TRUE(gw.state() == FakeGateway::State::kIdle);
    TEST_ASSERT_EQUAL(1, link.stats().commands);
    TEST_ASSERT_EQUAL(0, link.stats().retries);
}

// TH3.4
TEST_CASE("polling enquanto o gateway processa", "[rtls_link]")
{
    gw.reset();
    gw.processing_polls = 5;
    Link link(gw, kConfig);

    TEST_ASSERT_TRUE(link.tags_page(2).has_value());
    TEST_ASSERT_EQUAL(6, link.stats().max_polls); // 5 x 00 00 + 1 pronto
    TEST_ASSERT_EQUAL(0, link.stats().retries);
}

// TH3.5
TEST_CASE("timeout com recuperacao e novas tentativas", "[rtls_link]")
{
    gw.reset();
    gw.never_ready = true;
    Link link(gw, kConfig);

    const int64_t start = esp_timer_get_time();
    auto info = link.info();
    const int64_t elapsed = esp_timer_get_time() - start;

    TEST_ASSERT_FALSE(info.has_value());
    TEST_ASSERT_TRUE(info.error().kind == ErrorKind::kTimeout);
    TEST_ASSERT_EQUAL(3, link.stats().timeouts); // 1 + 2 novas tentativas
    TEST_ASSERT_EQUAL(2, link.stats().retries);
    TEST_ASSERT_EQUAL(2, link.stats().recoveries);
    TEST_ASSERT_EQUAL(1, link.stats().failures);
    printf("timeout: 3 tentativas em %lld us\n", static_cast<long long>(elapsed));
    TEST_ASSERT_GREATER_OR_EQUAL(30'000, elapsed);
    TEST_ASSERT_LESS_THAN(60'000, elapsed);
}

// TH3.6
TEST_CASE("request perdido: timeout e nova tentativa", "[rtls_link]")
{
    gw.reset();
    gw.drop_next_request = true;
    Link link(gw, kConfig);

    auto info = link.info();
    TEST_ASSERT_TRUE(info.has_value());
    TEST_ASSERT_EQUAL(1, link.stats().timeouts);
    TEST_ASSERT_EQUAL(1, link.stats().retries);
    TEST_ASSERT_EQUAL(1, gw.requests); // só o segundo request chegou
}

// TH3.7
TEST_CASE("bit trocado na pagina: CRC e nova tentativa", "[rtls_link]")
{
    gw.reset();
    gw.corrupt_next_byte = 20; // dentro de um registro
    Link link(gw, kConfig);

    auto page = link.tags_page(2);
    TEST_ASSERT_TRUE(page.has_value());
    TEST_ASSERT_EQUAL(2, page->count);
    TEST_ASSERT_EQUAL(42, page->snapshot);
    TEST_ASSERT_EQUAL_HEX16(0x1013, page->records[0].tag_id);
    TEST_ASSERT_EQUAL(1, link.stats().crc_errors);
    TEST_ASSERT_EQUAL(1, link.stats().retries);
}

// TH3.8
TEST_CASE("gateway fora de passo: recuperacao resolve", "[rtls_link]")
{
    gw.reset();
    // O host anterior parou no meio: o gateway espera a leitura do META.
    gw.desync(FakeGateway::State::kMeta, test::kInfo);
    Link link(gw, kConfig);

    auto page = link.tags_page(2);
    TEST_ASSERT_TRUE_MESSAGE(page.has_value(), page ? "" : rtls::link::error_name(page.error()));
    TEST_ASSERT_EQUAL(2, page->page);
    TEST_ASSERT_GREATER_OR_EQUAL(1, link.stats().retries);
    TEST_ASSERT_EQUAL(link.stats().retries, link.stats().recoveries);
    TEST_ASSERT_TRUE(gw.state() == FakeGateway::State::kIdle);
}

// TH3.9
TEST_CASE("recusa do gateway nao e repetida", "[rtls_link]")
{
    gw.reset();
    Link link(gw, kConfig);

    auto page = link.tags_page(5); // fora da faixa: status 2
    TEST_ASSERT_FALSE(page.has_value());
    TEST_ASSERT_TRUE(page.error().kind == ErrorKind::kProto);
    TEST_ASSERT_TRUE(page.error().proto == rtls::proto::Error::kRejectedInvalid);
    TEST_ASSERT_EQUAL(0, link.stats().retries);
    TEST_ASSERT_EQUAL(1, link.stats().rejected);
    TEST_ASSERT_EQUAL(1, gw.requests);
}

// TH3.10
TEST_CASE("DRDY_CFG_SET e recuperacao no IDLE", "[rtls_link]")
{
    gw.reset();
    Link link(gw, kConfig);

    TEST_ASSERT_TRUE(link.set_drdy(false).has_value());
    TEST_ASSERT_TRUE(gw.state() == FakeGateway::State::kIdle);

    // No IDLE, os 3 NOPs não mudam nada.
    link.recover();
    TEST_ASSERT_EQUAL(3, gw.nops);
    TEST_ASSERT_TRUE(gw.state() == FakeGateway::State::kIdle);
    TEST_ASSERT_TRUE(link.info().has_value());
}
