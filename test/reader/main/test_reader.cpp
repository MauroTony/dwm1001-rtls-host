// Testes do leitor da tabela (H4, TH4.3–TH4.12 em docs/03 §8) contra o
// gateway simulado com uma tabela: paginação, snapshot que muda no meio da
// leitura, tabela que encolhe, DRDY e falhas do enlace.

#include <cstdint>
#include <cstdio>
#include <optional>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "unity.h"
#pragma GCC diagnostic pop

#include "fake_gateway.hpp"
#include "rtls_link/link.hpp"
#include "rtls_reader/reader.hpp"

using rtls::reader::ErrorKind;
using test::FakeGateway;
using test::FakeTable;

namespace {

using GwLink = rtls::link::Link<FakeGateway>;
using GwReader = rtls::reader::Reader<GwLink>;
using SmallReader = rtls::reader::Reader<GwLink, 16>;

constexpr rtls::link::LinkConfig kLinkConfig{
    .poll_timeout_us = 10'000,
    .poll_interval_us = 50,
    .retries = 2,
};

// Globais: o snapshot tem 64 x 26 B e não cabe folgado na pilha do teste.
FakeGateway gw;
FakeTable table;
std::optional<GwLink> gw_link;
std::optional<GwReader> gw_reader;
std::optional<SmallReader> small_reader;

// Gateway com @p tags tags num snapshot novo, ainda não lido (DRDY alto).
GwReader &setup(uint16_t tags)
{
    gw.reset();
    table.reset();
    gw.table = &table;
    table.publish(tags);
    gw_link.emplace(gw, kLinkConfig);
    gw_reader.emplace(*gw_link);
    return *gw_reader;
}

// As tags 0x1F00.. em ordem, todas do snapshot lido (round = seq).
template <typename Snap>
void check_records(const Snap &snap, uint16_t count)
{
    TEST_ASSERT_EQUAL(count, snap.count);
    for (uint16_t i = 0; i < snap.count; i++) {
        TEST_ASSERT_EQUAL_HEX16(0x1F00 + i, snap.records[i].tag_id);
        TEST_ASSERT_EQUAL(snap.seq, snap.records[i].round);
    }
}

template <typename R>
void assert_new(R &rd, bool skip_unchanged = false)
{
    auto r = rd.read(skip_unchanged);
    TEST_ASSERT_TRUE_MESSAGE(r.has_value(), r ? "" : rtls::reader::error_name(r.error()));
    TEST_ASSERT_TRUE_MESSAGE(*r, "esperava um snapshot novo");
}

} // namespace

// TH4.3
TEST_CASE("20 tags em 3 paginas do mesmo snapshot", "[rtls_reader]")
{
    auto &rd = setup(20);
    TEST_ASSERT_TRUE(table.drdy());

    assert_new(rd);
    const auto &s = rd.snapshot();
    TEST_ASSERT_EQUAL(table.seq(), s.seq);
    TEST_ASSERT_EQUAL(3, s.n_pages);
    TEST_ASSERT_EQUAL(20, s.total);
    check_records(s, 20);
    TEST_ASSERT_EQUAL(3, rd.stats().pages);
    TEST_ASSERT_EQUAL(1, rd.stats().snapshots);
    TEST_ASSERT_EQUAL(0, rd.stats().restarts);
    TEST_ASSERT_FALSE(table.drdy()); // desceu com a última página
    printf("3 paginas em %lu us\n", static_cast<unsigned long>(s.duration_us));
}

// TH4.4
TEST_CASE("tabela vazia: uma pagina sem registros", "[rtls_reader]")
{
    auto &rd = setup(0);

    assert_new(rd);
    TEST_ASSERT_EQUAL(1, rd.snapshot().n_pages);
    TEST_ASSERT_EQUAL(0, rd.snapshot().total);
    TEST_ASSERT_EQUAL(0, rd.snapshot().count);
    TEST_ASSERT_EQUAL(1, rd.stats().pages);
    TEST_ASSERT_FALSE(table.drdy());
}

// TH4.5
TEST_CASE("snapshot novo no meio da leitura: recomeca", "[rtls_reader]")
{
    auto &rd = setup(20);
    table.publish_after_page = 1; // a página 2 já vem do snapshot seguinte
    table.publish_count = 20;

    assert_new(rd);
    const auto &s = rd.snapshot();
    TEST_ASSERT_EQUAL(table.seq(), s.seq);
    check_records(s, 20);
    TEST_ASSERT_EQUAL(1, rd.stats().restarts);
    TEST_ASSERT_EQUAL(6, rd.stats().pages); // 3 da passada perdida + 3
    TEST_ASSERT_FALSE(table.drdy());
}

// TH4.6
TEST_CASE("tabela encolhe no meio da leitura: recomeca", "[rtls_reader]")
{
    auto &rd = setup(20);
    table.publish_after_page = 0; // depois da página 0, só 5 tags (1 página)
    table.publish_count = 5;

    assert_new(rd);
    TEST_ASSERT_EQUAL(1, rd.snapshot().n_pages);
    TEST_ASSERT_EQUAL(5, rd.snapshot().total);
    check_records(rd.snapshot(), 5);
    TEST_ASSERT_EQUAL(1, rd.stats().restarts);
    TEST_ASSERT_EQUAL(1, gw_link->stats().rejected); // a página 1 deixou de existir
    TEST_ASSERT_EQUAL(0, gw_link->stats().retries);  // recusa não se repete
    TEST_ASSERT_FALSE(table.drdy());
}

// TH4.7
TEST_CASE("snapshot muda em toda pagina: desiste", "[rtls_reader]")
{
    auto &rd = setup(20);
    table.publish_every_page = true;

    auto r = rd.read();
    TEST_ASSERT_FALSE(r.has_value());
    TEST_ASSERT_TRUE(r.error().kind == ErrorKind::kUnstable);
    TEST_ASSERT_EQUAL(4, rd.stats().restarts); // 1 + 3 recomeços
    TEST_ASSERT_EQUAL(1, rd.stats().failures);
    TEST_ASSERT_EQUAL(0, rd.stats().snapshots);
}

// TH4.8
TEST_CASE("mesmo snapshot: so a pagina 0 com o DRDY baixo", "[rtls_reader]")
{
    gw.reset();
    table.reset();
    gw.table = &table;
    table.set_seq(254);
    table.publish(20); // sequência 255
    gw_link.emplace(gw, kLinkConfig);
    auto &rd = gw_reader.emplace(*gw_link);

    assert_new(rd);
    TEST_ASSERT_EQUAL(255, rd.snapshot().seq);

    // Nada mudou: com skip_unchanged, para na página 0.
    auto r = rd.read(true);
    TEST_ASSERT_TRUE(r.has_value());
    TEST_ASSERT_FALSE(*r);
    TEST_ASSERT_EQUAL(4, rd.stats().pages);

    // Sem skip_unchanged, lê tudo e continua "o mesmo".
    r = rd.read(false);
    TEST_ASSERT_TRUE(r.has_value());
    TEST_ASSERT_FALSE(*r);
    TEST_ASSERT_EQUAL(7, rd.stats().pages);
    TEST_ASSERT_EQUAL(2, rd.stats().unchanged);

    // A sequência dá a volta (255 -> 0) e ainda conta como nova.
    table.publish(20);
    assert_new(rd, true);
    TEST_ASSERT_EQUAL(0, rd.snapshot().seq);
    check_records(rd.snapshot(), 20);
    TEST_ASSERT_EQUAL(2, rd.stats().snapshots);
}

// TH4.9
TEST_CASE("mais tags do que o host guarda: trunca e le tudo", "[rtls_reader]")
{
    setup(20);
    auto &rd = small_reader.emplace(*gw_link); // guarda só 16

    assert_new(rd);
    TEST_ASSERT_EQUAL(20, rd.snapshot().total);
    check_records(rd.snapshot(), 16);
    TEST_ASSERT_EQUAL(1, rd.stats().overflows);
    TEST_ASSERT_EQUAL(3, rd.stats().pages);
    TEST_ASSERT_FALSE(table.drdy()); // a última página foi lida mesmo assim
}

// TH4.10
TEST_CASE("CRC errado numa pagina: nova tentativa sem recomecar", "[rtls_reader]")
{
    auto &rd = setup(20);
    gw.corrupt_request = 2; // a página 1

    assert_new(rd);
    check_records(rd.snapshot(), 20);
    TEST_ASSERT_EQUAL(1, gw_link->stats().crc_errors);
    TEST_ASSERT_EQUAL(1, gw_link->stats().retries);
    TEST_ASSERT_EQUAL(0, rd.stats().restarts);
    TEST_ASSERT_FALSE(table.drdy());
}

// TH4.11
TEST_CASE("enlace cai no meio do snapshot e volta", "[rtls_reader]")
{
    auto &rd = setup(20);
    gw.fail_after_requests = 1; // a página 1 nunca fica pronta

    auto r = rd.read();
    TEST_ASSERT_FALSE(r.has_value());
    TEST_ASSERT_TRUE(r.error().kind == ErrorKind::kLink);
    TEST_ASSERT_TRUE(r.error().link.kind == rtls::link::ErrorKind::kTimeout);
    TEST_ASSERT_EQUAL(1, rd.stats().failures);
    TEST_ASSERT_TRUE(table.drdy()); // a última página não foi lida

    // O gateway volta: a leitura seguinte pega o snapshot inteiro.
    gw.never_ready = false;
    gw.fail_after_requests = -1;
    assert_new(rd);
    check_records(rd.snapshot(), 20);
    TEST_ASSERT_FALSE(table.drdy());
}

// TH4.12
TEST_CASE("DRDY_CFG_SET desliga e religa o DRDY", "[rtls_reader]")
{
    setup(20);

    TEST_ASSERT_TRUE(gw_link->set_drdy(false).has_value());
    TEST_ASSERT_FALSE(table.drdy()); // snapshot não lido, mas o sinal fica baixo
    TEST_ASSERT_TRUE(gw_link->set_drdy(true).has_value());
    TEST_ASSERT_TRUE(table.drdy());
}
