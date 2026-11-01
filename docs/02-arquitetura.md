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
    main["main<br/>app_main: boot ✅"]:::ok
    subgraph COMP["components/"]
        hal["rtls_hal<br/>pinagem ✅ · driver 📐 (H1)"]:::ok
        proto["rtls_proto<br/>constantes e registro ✅ · codec 📐 (H2)"]:::ok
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
    classDef stub fill:#eceff1,stroke:#78909c,color:#111,stroke-dasharray:4 3
    classDef ext fill:#e3f2fd,stroke:#1565c0,color:#111
```

| Caminho | O que tem | Situação |
|---------|-----------|----------|
| [`main/main.cpp`](../main/main.cpp) | `app_main`: log de boot com versões, chip e pinagem | ✅ (H0) |
| [`components/rtls_hal/include/rtls_hal/pins.hpp`](../components/rtls_hal/include/rtls_hal/pins.hpp) | pinagem com o gateway (SPI3, CS, DRDY, nRESET) | ✅ (H0) |
| [`components/rtls_proto/include/rtls_proto/protocol.hpp`](../components/rtls_proto/include/rtls_proto/protocol.hpp) | constantes do protocolo v1 e `TagRecord` (26 B, `static_assert`) | ✅ (H0) |
| `components/rtls_link`, `rtls_reader`, `uplink` | — | 📐 (H3–H5) |

`rtls_proto` é **puro** (só a biblioteca padrão): o codec do H2 será testado
com os mesmos vetores do T6.0 do gateway.

---

## 2. Boot

```text
I (xxx) main: RTLS host v0.1.0 (IDF v6.0)
I (xxx) main: chip ESP32 rev v3.1, 2 nucleos; protocolo SPI v1, 9 registros por pagina
I (xxx) main: gateway: SCLK 18, MOSI 23, MISO 19, CS 5, DRDY 4, nRESET 25
I (xxx) main: H0: so o boot; a leitura do gateway entra a partir do H3
```

---

## 3. Parâmetros

### 3.1 Versão

| Item | Valor | Onde | Impacto ao alterar |
|------|-------|------|--------------------|
| versão do firmware | 0.1.0 | [`version.txt`](../version.txt) | aparece no boot e (no H5) no tópico de status; suba a cada etapa que mudar comportamento |

### 3.2 `sdkconfig.defaults`

| Opção | Valor | Por quê | Impacto ao alterar |
|-------|-------|---------|--------------------|
| `CONFIG_IDF_TARGET` | `esp32` | ESP32 clássico | outro chip exige revisar a pinagem |
| `CONFIG_ESPTOOLPY_FLASHSIZE_4MB` | `y` | WROOM-32E de 4 MB | menor que o real só desperdiça flash; maior que o real não grava |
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
