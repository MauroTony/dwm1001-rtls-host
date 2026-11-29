# 01 — Planejamento do firmware do host (ESP32)

Firmware de um **ESP32 clássico** que faz o papel de **host** do RTLS: lê a
tabela de posições do gateway DWM1001 pelo SPI e a publica na rede. O
gateway, as tags e as âncoras ficam no repositório
[`dwm1001-rtls-fw`](https://github.com/MauroTony/dwm1001-rtls-fw).

> [!IMPORTANT]
> A fonte da verdade do protocolo é o firmware do gateway:
> `docs/05-interface-spi-gateway.md` e `include/rtls/host_if.h` do
> `dwm1001-rtls-fw` (protocolo v1, gateway 0.6.0). Mudou lá, muda aqui.

---

## 1. Objetivo e escopo

**Objetivo:** entregar as posições das tags a um *broker* MQTT, a 10 Hz por
tag, com perda e latência medidas.

| Dentro do escopo | Fora do escopo |
|------------------|----------------|
| SPI mestre com o gateway (protocolo v1: `INFO`, `TAGS`, `DRDY_CFG`) | ranging, EKF e TDMA (ficam no `dwm1001-rtls-fw`) |
| leitura do snapshot completo, paginada, com CRC | interface gráfica / *dashboard* |
| Wi-Fi + MQTT, com reconexão | nuvem, TLS com certificados de produção |
| configuração em NVS pelo console serial | provisionamento por BLE (opcional, §8) |
| estatísticas de entrega, erros e latência | comandos de configuração do M12 (opcional, §8) |

---

## 2. O host no sistema

```mermaid
flowchart LR
    subgraph UWB["Rede UWB (dwm1001-rtls-fw)"]
        T["Tags<br/>DS-TWR + EKF"] -- POSITION --> G["Gateway DWM1001<br/>SPI escravo + DRDY"]
        A["4 × Âncora"] <--> T
    end
    G -- "SPI modo 0, ≤ 8 MHz<br/>DRDY · nRESET" --> H["Host ESP32<br/>(este repositório)"]
    H -- "Wi-Fi 2,4 GHz<br/>MQTT" --> B["Broker MQTT<br/>(mosquitto no PC)"]
    B --> C["Consumidores<br/>Python · Node-RED · análise do TCC"]
    classDef here fill:#fff3cd,stroke:#b8860b,color:#111
    class H here
```

| Responsabilidade | Onde |
|------------------|------|
| medir distâncias e estimar a posição | tag (`dwm1001-rtls-fw`) |
| juntar as posições numa tabela, com idade e RSSI | gateway (`dwm1001-rtls-fw`) |
| ler a tabela pelo SPI e validar o CRC | **host** |
| publicar na rede e reportar saúde | **host** |

---

## 3. Hardware

### 3.1 Placa

**ESP32-DevKitC V4** com módulo **ESP32-WROOM-32E** (Xtensa LX6 dual-core,
240 MHz, 520 KB de SRAM, 4 MB de flash, Wi-Fi 2,4 GHz). Qualquer placa com
ESP32 clássico serve; a pinagem abaixo assume essa.

### 3.2 Ligação com a DWM1001-DEV

O gateway expõe o SPI no header J10 da DWM1001-DEV, de 26 pinos no padrão
Raspberry Pi (*datasheet* da DWM1001-DEV, tabela 2, e esquemático, J10 "RPI
Header"). O desenho das ligações está em
[03 §6](03-bancada.md#6-ligação-com-o-gateway).

| Sinal (net do esquemático) | J10 | nRF52832 | ESP32 | Observação |
|----------------------------|-----|----------|-------|------------|
| SCK (`SPI1_CLK`) | 23 | P0.04 | GPIO18 (VSPI) | modo 0; começa em 1 MHz, meta 8 MHz |
| MOSI (`SPI1_MOSI`) | 19 | P0.06 | GPIO23 (VSPI) | |
| MISO (`SPI1_MISO`) | 21 | P0.07 | GPIO19 (VSPI) | |
| CSn (`CS_RPI`) | 24 | P0.03 | GPIO5 | por GPIO, não pelo driver: 1 transação = 1 pulso. O *pull-up* de boot do GPIO5 mantém o gateway desselecionado |
| DRDY (`GPIO_RPI`) | 15 | P0.26 | GPIO4 | entrada com *pull-down*, interrupção na borda de subida |
| nRESET (`RESET`) | 12 | nRESET | GPIO25 | dreno aberto; pulso baixo ≥ 1 ms reinicia o gateway |
| GND | 9 (ou 6, 14, 20, 25) | — | GND | **obrigatório**; o 9 fica do mesmo lado dos fios de SPI e DRDY |

No J10, os pinos 1 e 17 (+3V3) e os pinos 7, 11, 13, 16, 18, 22 e 26 não são
ligados na placa. Os pinos 2 e 4 são o +5V0 (VRPI), a entrada de 5 V da
DWM1001-DEV.

> [!WARNING]
> Os dois lados são 3,3 V: não precisa de conversor de nível. Alimente cada
> placa pelo próprio USB e **não** use os pinos de 5 V do header. Fios
> curtos (< 20 cm) para os 8 MHz.

GPIOs evitados no ESP32: 0, 2, 12 e 15 (*strapping*), 6–11 (flash interna),
1 e 3 (console UART0).

---

## 4. Pilha de software (proposta)

| Camada | Proposta | Por quê | Alternativa |
|--------|----------|---------|-------------|
| Framework | **ESP-IDF v6.0** (já instalado em `C:\esp\v6.0\esp-idf`) | Wi-Fi, MQTT, NVS e console maduros; FreeRTOS; mesmo framework do host S3 | Zephyr (mesmas ferramentas do gateway, mas Wi-Fi do ESP32 menos maduro); Arduino (rápido, pouco controle e teste) |
| Linguagem | **C++** (`gnu++26`, padrão do IDF v6) | reaproveita o HAL CRTP, o `std::expected` e o estilo do `dwm1001-gateway-esp` | C, igual ao firmware do gateway |
| Rede | **Wi-Fi STA + MQTT** (`esp-mqtt`) | padrão de IoT; broker local no PC | HTTP REST; UDP |
| Formato | **JSON** por tag | legível; fácil de consumir em Python e Node-RED | CBOR ou binário (menos bytes) |
| Configuração | **NVS + console serial** (`esp_console`) | troca SSID e broker sem recompilar | só `menuconfig` (exige rebuild) |
| Testes | **Unity na própria placa** + vetores do T6.0 do gateway | o target `linux` do IDF não roda no Windows; espelha o ztest na DWM1001 | `pytest-embedded` |

---

## 5. Arquitetura do firmware

```mermaid
flowchart TB
    subgraph APP["main / app"]
        cfg["config<br/>NVS + console"]
        stats["estatísticas<br/>tópico status"]
    end
    subgraph RTLS["Leitura do gateway"]
        reader["rtls_reader<br/>snapshot completo<br/>(DRDY ou polling)"]
        link["rtls_link<br/>request → poll → resposta<br/>timeout · recuperação"]
        proto["rtls_proto (puro)<br/>requests · envelope<br/>INFO · página + CRC"]
    end
    hal["rtls_hal<br/>SPI mestre (CS manual)<br/>DRDY (ISR) · nRESET"]
    up["uplink<br/>Wi-Fi + MQTT<br/>fila · reconexão"]
    reader --> link --> hal
    reader --> proto
    link --> proto
    reader -- "fila de snapshots" --> up
    stats --> up
    cfg --> up & reader
    classDef pure fill:#d4edda,stroke:#2e7d32,color:#111
    classDef io fill:#fff3cd,stroke:#b8860b,color:#111
    class proto pure
    class hal,link,reader,up,cfg,stats io
```

| Componente | O que faz | Reaproveita do host S3 |
|------------|-----------|------------------------|
| `rtls_hal` | SPI mestre com CS por GPIO e intervalo mínimo entre transações; DRDY por interrupção (notifica a task); pulso de reset | `SpiHal` (CRTP) e `GpioController`, com os pinos do ESP32 |
| `rtls_proto` | monta os requests (`0xA0`, `0xA1`, `0xA2`, NOP) e decodifica envelope, `INFO` e páginas, conferindo o CRC-16/CCITT-FALSE | o padrão do `TlvCodec` e do `error.hpp` |
| `rtls_link` | transação em 3 fases, *polling* do `[SIZE][NUM]` com timeout, recuperação com 3 × `0xFF`, novas tentativas | a lógica de `run_get_command()` / `poll_for_meta()` |
| `rtls_reader` | lê todas as páginas de um snapshot; recomeça se a sequência mudar no meio; desliga ou liga o DRDY | — (novo) |
| `uplink` | Wi-Fi STA, cliente MQTT, publicação por tag, status com *Last Will* | — (novo) |
| `app` | tasks, configuração, estatísticas, logs | — |

**Tasks (FreeRTOS):**

| Task | Núcleo | Prioridade | Papel |
|------|--------|------------|-------|
| `rtls_reader` | 1 | alta | espera o DRDY (ou o período de *polling*), lê o snapshot, põe na fila |
| `mqtt` / Wi-Fi | 0 | do IDF | pilha de rede |
| `uplink` | 0 | média | tira da fila, monta o JSON, publica |
| `console` | 0 | baixa | comandos de configuração e diagnóstico |

---

## 6. Protocolo do lado do host

Resumo do `docs/05` do gateway, do ponto de vista de quem é mestre.

```mermaid
sequenceDiagram
    participant H as Host ESP32
    participant G as Gateway
    G-->>H: DRDY ↑ (snapshot novo)
    loop página p = 0 .. n_pages − 1
        H->>G: [0xA1][0x01][p]
        loop até SIZE ≠ 0 (0x00 0x00 ou 0xFF 0xFF = processando)
            H->>G: lê 2 bytes
            G-->>H: [SIZE][1]
        end
        H->>G: lê SIZE bytes
        G-->>H: [0x40][1][0] [0xB1][len] página + CRC
    end
    G-->>H: DRDY ↓ (última página lida)
```

| Regra | Valor |
|-------|-------|
| Modo e relógio | modo 0, MSB primeiro; 1 MHz na bancada inicial, 8 MHz como meta |
| Intervalo entre transações | ≥ 50 µs (o gateway rearma o SPIS); começar com 100 µs |
| *Polling* do meta-header | `0x00 0x00` ou `0xFF 0xFF` = repetir; timeout de 10 ms |
| Resposta | sempre `NUM` = 1 e ≤ 245 B |
| Página | `page`, `n_pages`, `count`, `snapshot`, 26 B por tag, CRC-16/CCITT-FALSE |
| Consistência | se `snapshot` mudar entre páginas, recomeça da página 0 |
| Recuperação | 3 transações de 1 byte `0xFF` levam o gateway ao IDLE |

---

## 7. Formato na rede (proposta)

| Tópico | Conteúdo | QoS | Retido |
|--------|----------|-----|--------|
| `rtls/<gw>/tag/<tag>` | posição de uma tag (abaixo) | 0 | não |
| `rtls/<gw>/status` | versões, tags ativas, taxa, erros de CRC, falhas de leitura, *uptime* | 1 | sim |
| `rtls/<gw>/status` (*Last Will*) | `{"online": false}` | 1 | sim |

```json
{"ts_ms": 123456, "snap": 42, "round": 17, "pos_mm": [3012, 1987, 1000],
 "std_mm": [35, 41, 0], "n": 4, "flags": 1, "rssi": -79, "age_ms": 12}
```

Com 8 tags a 10 Hz, são ~80 mensagens/s de ~150 B (~12 KB/s), folgado para
o Wi-Fi do ESP32.

---

## 8. Etapas

```mermaid
flowchart LR
    H0["H0<br/>Ambiente"] --> H1["H1<br/>HAL"] --> H3["H3<br/>Enlace + INFO"]
    H0 --> H2["H2<br/>Codec (puro)"] --> H3
    H3 --> H4["H4<br/>Tabela completa"] --> H5["H5<br/>Wi-Fi + MQTT"] --> H6["H6<br/>Config. e robustez"] --> H7["H7<br/>Integração e avaliação"]
    H7 -.-> H8["H8<br/>Opcionais"]:::opt
    classDef opt fill:#eceff1,stroke:#78909c,color:#111,stroke-dasharray:4 3
```

### H0 — Ambiente e estrutura · ~2 dias

- **Tarefas:** projeto ESP-IDF (`idf.py set-target esp32`), `sdkconfig.defaults`,
  log de boot `RTLS host vX.Y.Z`, script de ativação do IDF, `docs/` e README.
  Os componentes nascem com conteúdo real: `rtls_hal` com a pinagem e
  `rtls_proto` com as constantes do protocolo; os demais entram nas etapas
  deles.
- **Aceite:** build sem warnings; boot na placa.
- **Situação (01/11/2026):** feito; build sem warnings (TH0.1) e boot na
  placa da bancada, um ESP32-D0WDQ6 rev v1.0 (TH0.2).

### H1 — HAL · ~3 dias

- **Tarefas:** SPI mestre (VSPI) com CS por GPIO e intervalo mínimo; DRDY por
  interrupção com notificação de task; pulso de reset em dreno aberto.
- **Aceite:** no analisador lógico, modo 0 correto a 1 e a 8 MHz, um pulso de
  CS por transação; DRDY contado; o reset reinicia o gateway (log de boot
  dele).
- **Situação (01/11/2026):** `SpiMaster`, `Drdy` e `GatewayReset` feitos e
  testados na placa sem fios, por *loopback* interno na matriz de GPIO
  (TH1.1–TH1.7, [03 §5](03-bancada.md#5-h1--hal)). Falta a parte com o
  gateway e o analisador (TH1.8–TH1.10).

### H2 — Codec do protocolo (puro) · ~3 dias, em paralelo ao H1

- **Tarefas:** requests, envelope, `INFO`, página com CRC; tipos espelhando
  `struct rtls_tag_record` (26 B, *little-endian*).
- **Aceite:** testes Unity na placa com os **mesmos vetores do T6.0** do
  gateway (CRC de `"123456789"` = `0x29B1`; 20 tags em 3 páginas; tabela
  vazia; status 1 e 2).
- **Situação (01/11/2026):** feito. Codec em `rtls_proto`; 8 testes Unity
  (TH2.1–TH2.8) aprovados no ESP32, com os vetores do T6.0 e páginas geradas
  em Python (`tools/gen_proto_vectors.py`).

### H3 — Enlace + `RTLS_INFO_GET` · ~3 dias

- **Tarefas:** transação em 3 fases, timeout do *polling*, recuperação,
  novas tentativas; comando `INFO` no boot.
- **Aceite:** o host lê do gateway real a versão 0.6.0, o ID `0x0001` e a
  capacidade 16 (T6.1 do gateway); volta a funcionar depois de uma transação
  abortada (T6.2).
- **Situação (29/11/2026):** `rtls_link` feito (template sobre o transporte)
  e testado no ESP32 contra um gateway simulado com falhas injetadas
  (TH3.3–TH3.10 aprovados,
  [03 §7](03-bancada.md#7-h3--enlace-com-o-gateway)); o firmware v0.3.0 pede
  o `INFO` no boot e, sem o gateway, avisa a cada 5 s sem travar (validado).
  Falta o gateway real (TH3.1, TH3.2).

### H4 — Leitura da tabela · ~1 semana

- **Tarefas:** leitura disparada pelo DRDY com *polling* de reserva; todas as
  páginas; recomeço quando o `snapshot` muda; `RTLS_DRDY_CFG_SET`;
  estatísticas (snapshots, páginas, erros de CRC, recomeços).
- **Aceite:** com o gateway em `CONFIG_RTLS_GATEWAY_SIM_TAGS=20`, 3 páginas
  (9 + 9 + 2) com o mesmo `snapshot` (T6.3); 10 min sem erro de CRC (T6.4);
  DRDY desce depois da última página (T6.5).
- **Situação (29/11/2026):** `rtls_reader` feito (template sobre o enlace)
  e a task leitora no `main` (v0.4.0), por DRDY com leitura de reserva a
  cada 200 ms. Testado no ESP32 contra o gateway simulado, agora com uma
  tabela (TH4.3–TH4.12 aprovados,
  [03 §8](03-bancada.md#8-h4--leitura-da-tabela)). Falta o gateway real
  (TH4.1, TH4.2, TH4.13).

### H5 — Wi-Fi + MQTT · ~1 semana

- **Tarefas:** Wi-Fi STA com reconexão, cliente MQTT, JSON por tag, tópico
  de status com *Last Will*, fila entre o leitor e a rede.
- **Aceite:** `mosquitto_sub -t 'rtls/#'` mostra 10 Hz por tag; o host
  reconecta sozinho depois de derrubar o broker e o Wi-Fi.

### H6 — Configuração e robustez · ~1 semana

- **Tarefas:** NVS + console (`wifi`, `mqtt`, `spi`, `stats`); *watchdog*;
  reset do gateway depois de N falhas seguidas; status a cada 10 s.
- **Aceite:** troca de broker e de rede sem recompilar; gateway reiniciado
  volta a ser lido sem intervenção.

### H7 — Integração e avaliação · ~1 semana

- **Tarefas:** sistema completo com tags reais; latência tag → host e
  tag → broker; documentação para o TCC.
- **Aceite:** T6.6 do gateway (latência tag → host ≤ 50 ms) e entrega
  ≥ 99 % no broker (E11).

### H8 — Opcionais

| Item | Quando faz sentido |
|------|--------------------|
| comandos de configuração do M12 (`0xA3`–`0xA7`) | depois que o gateway implementar o M12 |
| OTA pela rede | quando o host ficar instalado longe do PC |
| provisionamento do Wi-Fi por BLE | se a troca de rede ficar frequente |

---

## 9. Testes e bancada

| ID | Etapa | Caso | Esperado |
|----|-------|------|----------|
| TH0.1 | H0 | build `esp32` | sem warnings |
| TH1.1–TH1.7 | H1 | sem fios: *loopback* SPI a 1 e 8 MHz, pulsos de CS, intervalo, preenchimento, erros, DRDY e nRESET pela matriz de GPIO | ver [03 §5](03-bancada.md#5-h1--hal) |
| TH1.8 | H1 | analisador no SCK/CS/MOSI/MISO | modo 0, um pulso de CS por transação, 1 e 8 MHz |
| TH1.9 | H1 | DRDY com o gateway em `SIM_TAGS` | uma interrupção por snapshot |
| TH1.10 | H1 | pulso no nRESET | gateway reinicia |
| TH2.1–TH2.8 | H2 | Unity: CRC, requests, meta-header, INFO, páginas, erros (detalhe em [03 §4](03-bancada.md#4-h2--codec-do-protocolo)) | todos batem |
| TH3.1 | H3 | `INFO` no gateway real | 0.6.0, `0x0001`, 16 |
| TH3.2 | H3 | transação abortada + 3 × NOP | volta ao normal |
| TH3.3–TH3.10 | H3 | gateway simulado: 3 fases, polling, timeout, request perdido, CRC, fora de passo, recusa, DRDY_CFG (detalhe em [03 §7](03-bancada.md#7-h3--enlace-com-o-gateway)) | todos passam |
| TH4.1 | H4 | `SIM_TAGS=20` | 3 páginas, mesmo `snapshot` |
| TH4.2 | H4 | 10 min a 10 Hz | zero erros de CRC |
| TH4.3–TH4.12 | H4 | gateway simulado com tabela: paginação, tabela vazia, snapshot novo ou menor no meio, instável, igual, estouro, CRC, enlace caindo, DRDY_CFG (detalhe em [03 §8](03-bancada.md#8-h4--leitura-da-tabela)) | todos passam |
| TH4.13 | H4 | DRDY com o gateway real (T6.5) | sobe a cada snapshot, desce com a última página |
| TH5.1 | H5 | `mosquitto_sub` | 10 Hz por tag |
| TH5.2 | H5 | derruba broker e Wi-Fi | reconecta sozinho |
| TH6.1 | H6 | troca de broker pelo console | sem recompilar |
| TH6.2 | H6 | reinicia o gateway | leitura volta sozinha |
| TH7.1 | H7 | latência tag → host | ≤ 50 ms |
| TH7.2 | H7 | entrega no broker, 10 min | ≥ 99 % |

**Bancada:** gateway da montagem do M5/M6, ESP32-DevKitC, analisador lógico
de 4 canais (SCK, CSn, MISO, DRDY), broker `mosquitto` no PC, mesma rede
Wi-Fi.

---

## 10. Riscos

| Risco | Efeito | Mitigação |
|-------|--------|-----------|
| host lê a fase seguinte antes de o gateway rearmar | recebe `0x00` no lugar da resposta | intervalo mínimo entre transações; repetir o comando |
| CS controlado pelo driver do IDF em várias transações | gateway vê transações coladas | CS por GPIO, como no host S3 |
| Wi-Fi e SPI disputando a CPU | atraso na leitura | leitor no núcleo 1 com prioridade alta; rede no núcleo 0 |
| broker fora do ar | fila enche | fila limitada, descarta a mais antiga (posição velha não vale nada) |
| GND não comum ou fios longos | CRC errado intermitente | GND obrigatório, fios curtos, começar em 1 MHz |
| protocolo mudar no gateway | host para de entender | checar a versão no `INFO`; testes com os vetores do T6.0 |

---

## 11. Decisões a confirmar

| Decisão | Proposta |
|---------|----------|
| Framework | ESP-IDF v6.0 |
| Linguagem | C++ (reaproveitando o HAL do host S3) |
| Rede | Wi-Fi + MQTT, broker `mosquitto` no PC |
| Formato | JSON por tag + status retido |
| Placa | ESP32-DevKitC V4 (WROOM-32E) |

---

## 12. Cronograma estimado

| Etapa | Duração | Acumulado |
|-------|---------|-----------|
| H0 | 2 dias | 2 dias |
| H1 + H2 (em paralelo) | 3 dias | 1 semana |
| H3 | 3 dias | ~1,5 semana |
| H4 | 1 semana | ~2,5 semanas |
| H5 | 1 semana | ~3,5 semanas |
| H6 | 1 semana | ~4,5 semanas |
| H7 | 1 semana | **~5,5 semanas** |

---

## 13. Estrutura do repositório (proposta)

```text
dwm1001-rtls-host/
├── CMakeLists.txt          projeto ESP-IDF
├── version.txt             versão do firmware (lida pelo IDF)
├── sdkconfig.defaults      fonte das opções (o sdkconfig não é versionado)
├── scripts/env.ps1         ativa o ESP-IDF v6.0 no PowerShell
├── main/                   app_main: tasks, boot, console
├── components/
│   ├── rtls_hal/           SPI mestre, DRDY, nRESET
│   ├── rtls_proto/         codec puro (requests, páginas, CRC)
│   ├── rtls_link/          transação em 3 fases e recuperação
│   ├── rtls_reader/        snapshot completo
│   └── uplink/             Wi-Fi + MQTT
├── test/                   apps de teste Unity (rodam na placa)
├── tools/                  assinante MQTT em Python para medir taxa e latência
└── docs/                   01 planejamento · 02 arquitetura · 03 bancada
```
