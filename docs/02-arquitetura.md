# 02 — Arquitetura e guia do código

> **Documento vivo.** Mapa do que existe no código hoje: onde está, o que faz
> e a situação de cada parte. É atualizado a cada etapa. O plano e as
> decisões estão em [01-planejamento.md](01-planejamento.md).

**Legenda:** ✅ implementado e testado · 🧪 implementado, falta a bancada ·
📐 planejado

---

## 1. Componentes

```mermaid
flowchart TB
    main["main<br/>boot · HAL · INFO do gateway 🧪"]:::bench
    subgraph COMP["components/"]
        hal["rtls_hal<br/>SPI mestre · DRDY · nRESET 🧪"]:::bench
        proto["rtls_proto<br/>constantes · codec com CRC ✅"]:::ok
        link["rtls_link<br/>3 fases · recuperação 🧪"]:::bench
        reader["rtls_reader 📐 (H4)"]:::stub
        up["uplink 📐 (H5)"]:::stub
    end
    idf["ESP-IDF v6.0<br/>FreeRTOS · drivers · Wi-Fi · MQTT"]:::ext
    main --> hal & proto
    reader --> link --> hal
    reader & link --> proto
    reader --> up
    hal & up --> idf
    classDef ok fill:#d4edda,stroke:#2e7d32,color:#111
    classDef bench fill:#fff3cd,stroke:#b8860b,color:#111
    classDef stub fill:#eceff1,stroke:#78909c,color:#111,stroke-dasharray:4 3
    classDef ext fill:#e3f2fd,stroke:#1565c0,color:#111
```

| Caminho | O que tem | Situação |
|---------|-----------|----------|
| [`main/main.cpp`](../main/main.cpp) | `app_main`: log de boot, HAL, `RTLS_INFO_GET` até o gateway responder, conferência da versão do protocolo | 🧪 (H3: falta o gateway real) |
| [`components/rtls_hal/`](../components/rtls_hal) | `SpiMaster`, `Drdy`, `GatewayReset` e `error.hpp` | 🧪 (H1: testado na placa por *loopback* interno; falta o gateway) |
| [`test/hal/`](../test/hal) | app Unity do HAL (TH1.1–TH1.7) com *loopback* pela matriz de GPIO | ✅ (H1) |
| [`components/rtls_hal/include/rtls_hal/pins.hpp`](../components/rtls_hal/include/rtls_hal/pins.hpp) | pinagem com o gateway (SPI3, CS, DRDY, nRESET) | ✅ (H0) |
| [`components/rtls_proto/include/rtls_proto/protocol.hpp`](../components/rtls_proto/include/rtls_proto/protocol.hpp) | constantes do protocolo v1 e `TagRecord` (26 B, `static_assert`) | ✅ (H0) |
| [`components/rtls_proto/include/rtls_proto/codec.hpp`](../components/rtls_proto/include/rtls_proto/codec.hpp), [`src/codec.cpp`](../components/rtls_proto/src/codec.cpp) | codec: requests, meta-header, envelope, `INFO`, página com CRC | ✅ (H2) |
| [`test/proto/`](../test/proto) | app Unity com os testes do codec (TH2.x), roda no ESP32 | ✅ (H2) |
| [`tools/console.py`](../tools/console.py) | console da bancada: reinicia (DTR + RTS) e captura; lê o resumo do Unity | ✅ |
| [`tools/gen_proto_vectors.py`](../tools/gen_proto_vectors.py) | gera os vetores de página dos testes, independente do codec | ✅ |
| [`components/rtls_link/include/rtls_link/link.hpp`](../components/rtls_link/include/rtls_link/link.hpp) | enlace: transação em três fases, polling com timeout, recuperação, novas tentativas, estatísticas | 🧪 (H3: testado contra o gateway simulado) |
| [`test/link/`](../test/link) | app Unity do enlace (TH3.3–TH3.10) com o gateway simulado `fake_gateway.hpp` | ✅ (H3: 8 testes aprovados no ESP32) |
| `components/rtls_reader`, `uplink` | — | 📐 (H4–H5) |

`rtls_proto` é **puro** (só a biblioteca padrão): testado com os vetores do
T6.0 do gateway e com páginas geradas em Python.

### 1.1 Codec · `rtls_proto` ✅

```mermaid
flowchart LR
    req["build_info_get()<br/>build_tags_get(p)<br/>build_drdy_cfg_set(e)"]:::ok -- "request TLV" --> gw[("gateway")]:::ext
    gw -- "[SIZE][NUM]" --> meta["parse_meta()<br/>pendente · pronto · inválido"]:::ok
    gw -- "resposta" --> env["parse_envelope()<br/>[0x40][1][status]"]:::ok
    env --> info["parse_info()<br/>TLV 0xB0"]:::ok
    env --> page["parse_tags_page()<br/>TLV 0xB1 · tamanho · CRC · página"]:::ok
    env --> ack["parse_ack()<br/>só envelope"]:::ok
    classDef ok fill:#d4edda,stroke:#2e7d32,color:#111
    classDef ext fill:#e3f2fd,stroke:#1565c0,color:#111
```

| Função | O que faz |
|--------|-----------|
| `build_info_get()`, `build_tags_get()`, `build_drdy_cfg_set()` | escrevem o TLV do request (2 ou 3 B); `kBufferTooSmall` se não couber |
| `parse_meta()` | `00 00` e `FF FF` = pendente; `SIZE ≥ 3` e `NUM ≥ 1` = pronto; o resto = inválido (perdeu o passo) |
| `parse_envelope()` | confere `[0x40][0x01]` e traduz o status 1/2/3 em `kRejectedUnknown/Invalid/Busy` |
| `parse_info()` | decodifica o `INFO` (versões, ID, capacidade, tags ativas, superquadro, registros por página) |
| `parse_tags_page()` | confere tipo, tamanho (`4 + 26·count + 2`), **CRC** e `page < n_pages`; copia os registros |
| `crc16_ccitt_false()` | polinômio `0x1021`, semente `0xFFFF`, sem reflexão |
| `error_name()` | texto curto do erro para log |

A ordem de conferência da página é: tipo → tamanho → CRC → cabeçalho. Um
erro de transmissão sai como `kBadCrc`, e não como um cabeçalho incoerente.

### 1.2 HAL · `rtls_hal` 🧪

```mermaid
flowchart LR
    link["rtls_link"]:::bench -- "transfer(tx, rx)" --> spi["SpiMaster<br/>CS manual · intervalo mínimo<br/>DMA · polling"]:::bench
    spi --> bus(["SPI3: SCLK 18 · MOSI 23 · MISO 19<br/>CS 5 (GPIO)"]):::ext
    gw[("gateway")]:::ext -- "DRDY ↑" --> isr["Drdy::isr()<br/>semáforo + contador"]:::bench --> reader["rtls_reader (H4)<br/>Drdy::wait()"]:::stub
    app["app (H6)"]:::stub -- "pulse()" --> rst["GatewayReset<br/>dreno aberto, 2 ms"]:::bench --> gw
    classDef bench fill:#fff3cd,stroke:#b8860b,color:#111
    classDef stub fill:#eceff1,stroke:#78909c,color:#111,stroke-dasharray:4 3
    classDef ext fill:#e3f2fd,stroke:#1565c0,color:#111
```

| Classe / função | O que faz |
|-----------------|-----------|
| `SpiMaster::init(SpiConfig)` | CS alto antes de ligar o barramento; SPI3 com DMA, modo 0, sem CS do driver |
| `SpiMaster::transfer(tx, rx)` | uma transação de `max(tx, rx)` bytes (≤ 256): espera o intervalo mínimo, baixa o CS, transmite por *polling*, sobe o CS; o que falta de `tx` sai como `0xFF` |
| `Drdy::init()` / `wait(ms)` / `level()` / `edges()` | entrada com *pull-down* e interrupção na borda de subida; `wait` volta na hora se o DRDY já estiver alto |
| `GatewayReset::init()` / `pulse(ms)` | dreno aberto, solto em repouso; pulso baixo de 2 ms por padrão |
| `error_name()` | texto curto do erro do HAL |

| Detalhe | Por quê |
|---------|---------|
| buffers de DMA dentro do `SpiMaster`, alinhados a 4 B, com o objeto global | RAM interna: o driver não precisa de cópia temporária |
| `spi_device_polling_transmit` | menor latência para transações curtas; a task leitora roda no núcleo 1 |
| 2 µs entre o CS baixo e o 1º SCK; 1 µs entre o último SCK e o CS alto | folga sobre o SPIS do nRF52832 |
| `portYIELD_FROM_ISR` cercado por `#pragma` | a macro do FreeRTOS é uma expressão-bloco (extensão GNU) e dispara `-Wpedantic` |
| *pull-up* no MISO | sem o gateway, o host lê `0xFF 0xFF` ("processando") em vez de lixo, e a falta do gateway vira um timeout limpo |

### 1.3 Enlace · `rtls_link` 🧪

```mermaid
flowchart LR
    cmd["info() · tags_page(p)<br/>set_drdy(e)"]:::bench --> req["1 · request TLV"]:::bench --> poll{"2 · [SIZE][NUM]"}
    poll -- "00 00 / FF FF" --> wait["espera 100 µs"]:::bench --> poll
    poll -- "pronto, NUM = 1" --> rsp["3 · lê SIZE bytes"]:::bench --> parse["rtls_proto<br/>envelope · tipo · CRC"]:::ok
    poll -- "timeout 10 ms<br/>ou inválido" --> fail{"vale repetir?"}
    parse -- erro --> fail
    fail -- "sim (até 2×)" --> rec["recover()<br/>3 × NOP de 1 B"]:::bench --> req
    fail -- "não: recusa" --> err["erro para o chamador"]:::stub
    classDef ok fill:#d4edda,stroke:#2e7d32,color:#111
    classDef bench fill:#fff3cd,stroke:#b8860b,color:#111
    classDef stub fill:#eceff1,stroke:#78909c,color:#111,stroke-dasharray:4 3
```

| Função | O que faz |
|--------|-----------|
| `Link<T>(transport, LinkConfig)` | template sobre o transporte: `SpiMaster` no firmware, `FakeGateway` nos testes |
| `info()`, `tags_page(p)`, `set_drdy(e)` | um comando inteiro, com novas tentativas; a página devolvida precisa ser a pedida |
| `recover()` | 3 transações de 1 byte `0xFF`: o gateway volta ao IDLE de qualquer passo |
| `stats()` | comandos, falhas, novas tentativas, recuperações, timeouts, meta-header inválido, CRC, SPI, recusas, maior número de leituras do meta-header |
| `error_name()` | texto curto do erro do enlace (`ErrorKind` + o erro do codec) |

| Erro | Repete? | Por quê |
|------|---------|---------|
| SPI, timeout, meta-header inválido | sim | transmissão ou gateway fora de passo: a recuperação resolve |
| envelope inválido, truncado, CRC, tipo, tamanho | sim | bit trocado no fio |
| `kRejectedBusy` (status 3) | sim | o gateway pediu para tentar depois |
| `kRejectedUnknown` / `kRejectedInvalid` (status 1 e 2) | não | repetir daria a mesma recusa |

---

## 2. Boot

```text
I (xxx) main: RTLS host v0.3.0 (IDF v6.0)
I (xxx) main: chip ESP32 rev v1.0, 2 nucleos; protocolo SPI v1, 9 registros por pagina
I (xxx) main: gateway: SCLK 18, MOSI 23, MISO 19, CS 5, DRDY 4, nRESET 25
I (xxx) spi: SPI3 pronto: SCLK 18, MOSI 23, MISO 19, CS 5, 1000000 Hz, intervalo 100 us
I (xxx) drdy: DRDY no GPIO 4 (borda de subida), nivel atual 0
I (xxx) main: gateway 0x0001 v0.6.0: protocolo v1, 0 de 16 tags ativas, superquadro 100 ms, 9 registros por pagina
I (xxx) main: enlace pronto (polling maximo 1, novas tentativas 0, recuperacoes 0); a leitura da tabela entra no H4
```

Sem o gateway, o `app_main` repete a cada 5 s:
`W (xxx) main: gateway nao responde: timeout do meta-header (3 tentativas; timeouts 3, CRC 0); de novo em 5 s`.

---

## 3. Parâmetros

### 3.1 Versão

| Item | Valor | Onde | Impacto ao alterar |
|------|-------|------|--------------------|
| versão do firmware | 0.3.0 (H3) | [`version.txt`](../version.txt) | aparece no boot e (no H5) no tópico de status; suba a cada etapa que mudar comportamento |

### 3.1.1 HAL

| Parâmetro | Padrão | Onde | Impacto ao alterar |
|-----------|--------|------|--------------------|
| `SpiConfig::clock_hz` | 1 MHz | `spi_master.hpp` | até 8 MHz (máximo do SPIS do nRF52832); mais rápido encurta a leitura, mas exige fios curtos e GND bom |
| `SpiConfig::min_gap_us` | 100 µs | `spi_master.hpp` | o gateway pede ≥ 50 µs para rearmar o SPIS; abaixo disso o host lê `0x00` e precisa repetir |
| `SpiMaster::kMaxTransfer` | 256 B | `spi_master.hpp` | maior transação (a resposta do gateway tem ≤ 255 B); define o tamanho dos buffers de DMA |
| `kCsSetupUs` / `kCsHoldUs` | 2 / 1 µs | `spi_master.cpp` | folga do CS em volta do relógio |
| `GatewayReset::kDefaultPulseMs` | 2 ms | `gateway_reset.hpp` | o nRF52832 pede ≥ 1 ms; o `vTaskDelay` soma 1 tick |

### 3.1.2 Enlace

| Parâmetro | Padrão | Onde | Impacto ao alterar |
|-----------|--------|------|--------------------|
| `LinkConfig::poll_timeout_us` | 10 ms | `link.hpp` | prazo do meta-header (docs/05 do gateway); menor desiste antes de um gateway lento, maior demora a detectar um gateway ausente |
| `LinkConfig::poll_interval_us` | 100 µs | `link.hpp` | espera extra entre leituras do meta-header, além do intervalo mínimo do SPI; menor gasta mais transações |
| `LinkConfig::retries` | 2 | `link.hpp` | novas tentativas depois da primeira, cada uma com recuperação; o pior caso de um comando é (1 + retries) × timeout |
| `kInfoRetryMs` | 5 s | `main.cpp` | intervalo entre pedidos de `INFO` enquanto o gateway não responde |

### 3.2 `sdkconfig.defaults`

| Opção | Valor | Por quê | Impacto ao alterar |
|-------|-------|---------|--------------------|
| `CONFIG_IDF_TARGET` | `esp32` | ESP32 clássico | outro chip exige revisar a pinagem |
| `CONFIG_ESPTOOLPY_FLASHSIZE_4MB` | `y` | WROOM-32E de 4 MB | menor que o real só desperdiça flash; maior que o real não grava |
| `CONFIG_SPI_FLASH_SUPPORT_BOYA_CHIP` | `y` | a placa da bancada tem flash Boya | desligado, o IDF usa o driver genérico e avisa no boot; ligado custa um pouco de IRAM |
| `CONFIG_COMPILER_CXX_EXCEPTIONS` | `n` | erros por `std::expected` | ligar aumenta o binário |
| `CONFIG_COMPILER_CXX_RTTI` | `n` | polimorfismo do HAL por CRTP | ligar aumenta o binário |
| `CONFIG_COMPILER_OPTIMIZATION_PERF` | `y` | `-O2`: tamanho e tempo de uso real | `-Og` facilita depurar com GDB |
| `CONFIG_FREERTOS_HZ` | 1000 | tick de 1 ms para timeouts finos | menor engrossa os atrasos do SPI |
| `CONFIG_ESP_TASK_WDT_TIMEOUT_S` | 10 | folga de desenvolvimento | o H6 ajusta |
| `CONFIG_ESP_CONSOLE_UART_DEFAULT` | `y` | UART0 no conversor USB da DevKitC | outra porta exige outra placa |

O `sdkconfig` gerado **não** é versionado: mudou uma opção, ponha no
`sdkconfig.defaults` e rode `idf.py fullclean`.

### 3.3 Pinagem

Em [`pins.hpp`](../components/rtls_hal/include/rtls_hal/pins.hpp); tabela
completa e motivos em [01 §3.2](01-planejamento.md#32-ligação-com-a-dwm1001-dev).

| Sinal | GPIO | Impacto ao alterar |
|-------|------|--------------------|
| SCLK / MOSI / MISO | 18 / 23 / 19 | fora do IO_MUX do VSPI passa pela matriz de GPIO (até 40 MHz, sobra para 8 MHz) |
| CS | 5 | precisa ficar alto no boot; evitar *strapping* que nasce baixo |
| DRDY | 4 | precisa de interrupção; os GPIO 34–39 servem, mas sem *pull-down* interno |
| nRESET | 25 | precisa de saída em dreno aberto |

### 3.4 Build

| Item | Valor | Onde |
|------|-------|------|
| Warnings | `-Wall -Wextra -Wpedantic` nos componentes do projeto com fontes; o IDF já põe `-Werror`, mas rebaixa alguns (`extra`, `unused-*`, `pedantic`). Critério: **nenhuma** linha `warning:` no build | [`CMakeLists.txt`](../CMakeLists.txt) |
| C++ | `gnu++26` | fixo no IDF v6.0 |
