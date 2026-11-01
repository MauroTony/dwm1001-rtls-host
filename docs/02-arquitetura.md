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
    main["main<br/>app_main: boot + init do HAL ✅"]:::ok
    subgraph COMP["components/"]
        hal["rtls_hal<br/>SPI mestre · DRDY · nRESET 🧪"]:::bench
        proto["rtls_proto<br/>constantes · codec com CRC ✅"]:::ok
        link["rtls_link 📐 (H3)"]:::stub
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
| [`main/main.cpp`](../main/main.cpp) | `app_main`: log de boot com versões, chip e pinagem; inicializa o HAL | ✅ (H0, H1) |
| [`components/rtls_hal/`](../components/rtls_hal) | `SpiMaster`, `Drdy`, `GatewayReset` e `error.hpp` | 🧪 (H1: testado na placa por *loopback* interno; falta o gateway) |
| [`test/hal/`](../test/hal) | app Unity do HAL (TH1.1–TH1.7) com *loopback* pela matriz de GPIO | ✅ (H1) |
| [`components/rtls_hal/include/rtls_hal/pins.hpp`](../components/rtls_hal/include/rtls_hal/pins.hpp) | pinagem com o gateway (SPI3, CS, DRDY, nRESET) | ✅ (H0) |
| [`components/rtls_proto/include/rtls_proto/protocol.hpp`](../components/rtls_proto/include/rtls_proto/protocol.hpp) | constantes do protocolo v1 e `TagRecord` (26 B, `static_assert`) | ✅ (H0) |
| [`components/rtls_proto/include/rtls_proto/codec.hpp`](../components/rtls_proto/include/rtls_proto/codec.hpp), [`src/codec.cpp`](../components/rtls_proto/src/codec.cpp) | codec: requests, meta-header, envelope, `INFO`, página com CRC | ✅ (H2) |
| [`test/proto/`](../test/proto) | app Unity com os testes do codec (TH2.x), roda no ESP32 | ✅ (H2) |
| [`tools/console.py`](../tools/console.py) | console da bancada: reinicia (DTR + RTS) e captura; lê o resumo do Unity | ✅ |
| [`tools/gen_proto_vectors.py`](../tools/gen_proto_vectors.py) | gera os vetores de página dos testes, independente do codec | ✅ |
| `components/rtls_link`, `rtls_reader`, `uplink` | — | 📐 (H3–H5) |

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
    link["rtls_link (H3)"]:::stub -- "transfer(tx, rx)" --> spi["SpiMaster<br/>CS manual · intervalo mínimo<br/>DMA · polling"]:::bench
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

---

## 2. Boot

```text
I (xxx) main: RTLS host v0.2.0 (IDF v6.0)
I (xxx) main: chip ESP32 rev v1.0, 2 nucleos; protocolo SPI v1, 9 registros por pagina
I (xxx) main: gateway: SCLK 18, MOSI 23, MISO 19, CS 5, DRDY 4, nRESET 25
I (xxx) spi: SPI3 pronto: SCLK 18, MOSI 23, MISO 19, CS 5, 1000000 Hz, intervalo 100 us
I (xxx) drdy: DRDY no GPIO 4 (borda de subida), nivel atual 0
I (xxx) main: HAL pronto; a leitura do gateway entra no H3
```

---

## 3. Parâmetros

### 3.1 Versão

| Item | Valor | Onde | Impacto ao alterar |
|------|-------|------|--------------------|
| versão do firmware | 0.2.0 (H1) | [`version.txt`](../version.txt) | aparece no boot e (no H5) no tópico de status; suba a cada etapa que mudar comportamento |

### 3.1.1 HAL

| Parâmetro | Padrão | Onde | Impacto ao alterar |
|-----------|--------|------|--------------------|
| `SpiConfig::clock_hz` | 1 MHz | `spi_master.hpp` | até 8 MHz (máximo do SPIS do nRF52832); mais rápido encurta a leitura, mas exige fios curtos e GND bom |
| `SpiConfig::min_gap_us` | 100 µs | `spi_master.hpp` | o gateway pede ≥ 50 µs para rearmar o SPIS; abaixo disso o host lê `0x00` e precisa repetir |
| `SpiMaster::kMaxTransfer` | 256 B | `spi_master.hpp` | maior transação (a resposta do gateway tem ≤ 255 B); define o tamanho dos buffers de DMA |
| `kCsSetupUs` / `kCsHoldUs` | 2 / 1 µs | `spi_master.cpp` | folga do CS em volta do relógio |
| `GatewayReset::kDefaultPulseMs` | 2 ms | `gateway_reset.hpp` | o nRF52832 pede ≥ 1 ms; o `vTaskDelay` soma 1 tick |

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
