# 03 — Bancada

Roteiro para compilar, gravar e testar o host. Os testes de cada etapa estão
em [01 §9](01-planejamento.md#9-testes-e-bancada).

## 1. Ambiente

| Item | Onde |
|------|------|
| ESP-IDF v6.0 | `C:\esp\v6.0\esp-idf` (instalador EIM) |
| Ativação | `scripts\env.ps1`, que carrega o perfil do EIM |
| Placa | ESP32-DevKitC V4, USB da UART0 (CP2102 ou CH340) |

Num PowerShell novo, na raiz do repositório:

```powershell
. .\scripts\env.ps1
```

Se o perfil do EIM estiver em outro lugar, defina `$env:RTLS_IDF_PROFILE`
antes.

## 2. Compilar, gravar e ver o console

```powershell
idf.py set-target esp32      # só na primeira vez (ou depois de fullclean)
idf.py build
idf.py -p COM7 flash monitor # troque COM7 pela porta da DevKitC
```

Para sair do monitor: `Ctrl+]`. Para achar a porta, veja no Gerenciador de
Dispositivos o "Silicon Labs CP210x" ou "USB-SERIAL CH340", ou rode:

```powershell
python -m serial.tools.list_ports -v
```

> [!NOTE]
> A porta do J-Link da DWM1001-DEV também aparece na lista ("JLink CDC UART
> Port"). Não grave o ESP32 nela.

### 2.1 A placa da bancada: BOOT na mão, reset com DTR + RTS

A DevKit da bancada (conversor WCH CH9102, `VID:PID 1A86:55D4`, COM14 em
01/11/2026) não tem o GPIO0 ligado ao conversor USB, e o EN só desce com DTR
e RTS juntos. Os testes com cada combinação deram:

| Sequência no PC | Efeito na placa |
|-----------------|-----------------|
| só RTS (o `hard reset` do esptool) | nada |
| só DTR | nada |
| DTR + RTS juntos | reinicia (EN), mas **não é confiável logo depois de gravar** |
| qualquer sequência para o modo de download | sobe o app normal: o GPIO0 não é controlável |

Consequências:

| Para | Faça |
|------|------|
| **gravar** | segure o **BOOT** enquanto aparece `Connecting...`; solte quando começar a gravar. Se cair com `Serial data stream stopped`, grave a 230400 bps (`idf.py -p COM14 -b 230400 flash`) |
| **depois de gravar** | a placa fica no modo de download: abra o console sem reset e aperte **EN** (ou reconecte o USB) |
| **ver o console** | `python tools/console.py -p COM14 --reset none` e aperte EN; com a placa já rodando, o `--reset both` costuma reiniciar sozinho |
| **console cai** com `ClearCommError failed` | soluço do USB (visto uma vez em 29/11/2026, e a placa reiniciou junto); a COM14 volta sozinha: abra o console de novo |

Com uma DevKitC original (circuito de auto-gravação completo), nada disso é
necessário: o `idf.py flash monitor` resolve tudo.

### 2.2 `tools/console.py`

```powershell
python tools/console.py -p COM14                          # reinicia e mostra 5 s
python tools/console.py -p COM14 --until "Tests" -s 60    # espera o resumo do Unity
python tools/console.py -p COM14 --reset none -s 30       # só escuta
```

| Opção | O que faz |
|-------|-----------|
| `--reset both` (padrão) / `rts` / `none` | como reiniciar: DTR + RTS (esta placa), só RTS (circuito padrão) ou não reiniciar |
| `--until TEXTO` | termina ao ver o texto |
| código de saída | com o resumo do Unity: 0 sem falhas, 1 com falhas; 2 se o `--until` não apareceu |

## 3. H0 — Ambiente e estrutura

| ID | Passo | Esperado |
|----|-------|----------|
| TH0.1 | `idf.py build` | termina sem nenhuma linha `warning:` dos arquivos do projeto |
| TH0.2 | gravar e abrir o monitor; apertar EN (reset) | linhas `RTLS host v0.1.0 ...`, chip, protocolo v1 e pinagem (ver [02 §2](02-arquitetura.md#2-boot)) |

Resultado (01/11/2026, ESP32-D0WDQ6 rev v1.0): TH0.1 e TH0.2 aprovados.

## 4. H2 — Codec do protocolo

Os testes Unity do codec ficam num app próprio, `test/proto`, que roda no
ESP32 e imprime o resumo `N Tests M Failures K Ignored`.

```powershell
cd test\proto
idf.py build
idf.py -p COM14 flash          # segure BOOT em "Connecting..." (§2.1)
cd ..\..
python tools/console.py -p COM14 --reset none --until "Tests" -s 120   # e aperte EN
```

| ID | Caso | Esperado |
|----|------|----------|
| TH2.1 | CRC-16/CCITT-FALSE de `"123456789"` (vetor do T6.0) e de vazio | `0x29B1` e `0xFFFF` |
| TH2.2 | requests `INFO`, `TAGS(p)`, `DRDY_CFG(e)`; buffer pequeno | bytes certos; `kBufferTooSmall` |
| TH2.3 | meta-header: `00 00`, `FF FF`, `245 1`, combinações impossíveis | pendente, pendente, pronto, inválido |
| TH2.4 | `INFO` do vetor do T6.0 | firmware 0.6.1, ID `0x0001`, 16 tags, 3 ativas, 100 ms, 9 por página |
| TH2.5 | página 2 de 3 com 2 registros (vetor gerado em Python) | cabeçalho e registros iguais ao padrão do T6.0 |
| TH2.6 | tabela vazia | 1 página, 0 registros |
| TH2.7 | página com bit trocado, truncada, `count` incoerente, tipo errado, `page ≥ n_pages` | `kBadCrc`, `kTruncated`, `kBadLength`, `kUnexpectedType`, `kBadPage` |
| TH2.8 | envelope com status 0–3, status estranho, `0x00` do SPIS, ACK com dados | OK, `kRejected*`, `kBadStatus`, `kBadEnvelope`, `kBadLength` |

Os vetores de página saem de um script Python independente (`struct` +
`binascii.crc_hqx` com semente `0xFFFF`), para não testar o codec contra ele
mesmo: `python tools/gen_proto_vectors.py`.

Resultado (01/11/2026, ESP32-D0WDQ6 rev v1.0): `8 Tests 0 Failures 0
Ignored`, TH2.1 a TH2.8 aprovados.

## 5. H1 — HAL

Duas partes: testes na placa **sem fios externos**, pela matriz de GPIO do
ESP32, e testes com o gateway e o analisador lógico, quando os fios
estiverem ligados.

```powershell
cd test\hal
idf.py build
idf.py -p COM14 flash          # segure BOOT em "Connecting..." (§2.1)
cd ..\..
python tools/console.py -p COM14 --reset none --until "Tests" -s 120   # e aperte EN
```

| ID | Caso (sem fios) | Esperado |
|----|-----------------|----------|
| TH1.1 | *loopback* interno (o MISO lê o MOSI), 245 B a 1 MHz | recebido = enviado |
| TH1.2 | o mesmo a 8 MHz | recebido = enviado |
| TH1.3 | 10 transações de 16 B; bordas do CS por interrupção | 20 bordas alternadas (1 pulso por transação), intervalo ≥ 95 µs, pulso ≥ 128 µs |
| TH1.4 | `tx` de 3 B e `rx` de 10 B | os 7 bytes que faltam saem como `0xFF` |
| TH1.5 | transação de 257 B; uso sem `init` | `kTooLong`; `kNotInitialized` |
| TH1.6 | o teste aciona o próprio pino do DRDY | `wait` acorda na subida, dá timeout em baixo; uma borda contada por subida |
| TH1.7 | `pulse(2)` no nRESET, bordas por interrupção | um pulso baixo de 2 a 4 ms; volta ao nível alto |

| ID | Caso (com o gateway) | Esperado |
|----|----------------------|----------|
| TH1.8 | analisador no SCK, CSn, MOSI e MISO | modo 0, um pulso de CS por transação, 1 e 8 MHz |
| TH1.9 | DRDY com o gateway em `SIM_TAGS` | uma interrupção por snapshot |
| TH1.10 | `pulse()` no nRESET | o gateway reinicia (log de boot dele) |

Resultado sem fios (01/11/2026): `7 Tests 0 Failures 0 Ignored`. Medidas do
TH1.3 e do TH1.7:

| Medida | Valor |
|--------|-------|
| menor intervalo entre transações | 105 µs (configurado: 100 µs) |
| pulso de CS para 16 B a 1 MHz | 162 µs: 128 µs de dados + ~34 µs do driver e das folgas do CS |
| pulso do nRESET | 2,9 ms (pedido: 2 ms + 1 tick) |

## 6. Ligação com o gateway

Para o TH1.8–TH1.10 e daqui em diante (H3), o ESP32 fala com o gateway por
sete fios até o header J10 da DWM1001-DEV. Referências: tabela 2 do
*datasheet* da DWM1001-DEV e o J10 ("RPI Header") do esquemático dela.

![Ligações entre a ESP32-DevKitC V4 e o J10 da DWM1001-DEV](img/ligacao-esp32-dwm1001.svg)

| Sinal (net do esquemático) | ESP32 | J10 | Lado do J10 |
|----------------------------|-------|-----|-------------|
| `SPI1_CLK` (SCK) | IO18 | 23 | ímpares |
| `SPI1_MOSI` | IO23 | 19 | ímpares |
| `SPI1_MISO` | IO19 | 21 | ímpares |
| `GPIO_RPI` (DRDY) | IO4 | 15 | ímpares |
| GND | GND (J3, o do topo) | 9 | ímpares |
| `CS_RPI` (CSn) | IO5 | 24 | pares |
| `RESET` (nRESET) | IO25 (J2) | 12 | pares |

| Cuidado | Por quê |
|---------|---------|
| ache o pino 1 do J10 pela marca da serigrafia (o pad quadrado) | a fileira do 1 é a dos ímpares; vale o número do pino, não a posição no desenho |
| no ESP32, siga o nome na serigrafia (IO23 ou D23) | clones de 30 pinos têm outra ordem que a DevKitC V4 desenhada |
| **não** ligue os pinos 2 e 4 do J10 | são o +5V0 (VRPI), a entrada de 5 V da DWM1001-DEV; cada placa fica no próprio USB |
| o 3V3 do ESP32 não vai a lugar nenhum | os pinos 1 e 17 (+3V3) do J10 não são ligados na placa, nem o 7, 11, 13, 16, 18, 22 e 26 |
| jumpers fêmea-fêmea, < 20 cm | os dois headers têm pinos machos; fio curto para os 8 MHz |

O desenho é o arquivo [`img/ligacao-esp32-dwm1001.svg`](img/ligacao-esp32-dwm1001.svg).

## 7. H3 — Enlace com o gateway

Duas partes, como no H1: testes contra um **gateway simulado**, que não
precisam de fios, e testes com o gateway real, ligado como na §6.

```powershell
cd test\link
idf.py build
idf.py -p COM14 flash          # segure BOOT em "Connecting..." (§2.1)
cd ..\..
python tools/console.py -p COM14 --reset none --until "Tests" -s 120   # e aperte EN
```

O simulado (`test/link/main/fake_gateway.hpp`) segue o transporte do
gateway real: no IDLE o SPIS está armado só para receber (MISO `0xFF`, NOP
sem resposta); enquanto processa, a transação é ignorada e o MISO sai `0x00`;
META e DATA andam uma fase por transação.

| ID | Caso (simulado) | Esperado |
|----|-----------------|----------|
| TH3.3 | `INFO` | 3 transações (request, 1 polling, resposta); campos certos |
| TH3.4 | gateway processando por 5 leituras | sucesso; 6 leituras do meta-header, sem nova tentativa |
| TH3.5 | gateway que nunca fica pronto | `kTimeout` depois de 3 tentativas (≥ 30 ms), 2 recuperações |
| TH3.6 | request perdido (gateway sem buffers) | timeout, recuperação e sucesso na 2ª tentativa |
| TH3.7 | bit trocado na página | `kBadCrc`, nova tentativa e a página certa |
| TH3.8 | gateway fora de passo (parado no META com resposta velha) | a recuperação resolve; termina no IDLE |
| TH3.9 | página fora da faixa (status 2) | `kRejectedInvalid` sem nova tentativa |
| TH3.10 | `DRDY_CFG_SET`; recuperação no IDLE | ACK; os 3 NOPs não mudam o estado |

**Resultado (29/11/2026, ESP32-D0WDQ6 rev v1.0):** `8 Tests 0 Failures`.
No TH3.5, as 3 tentativas levaram 30,1 ms, o que bate com 3 × 10 ms de
timeout mais as recuperações.

**Boot do firmware v0.3.0 sem o gateway** (só o USB ligado): o aviso
`gateway nao responde: timeout do meta-header` sai a cada 5,03 s; cada
rodada de 3 tentativas leva cerca de 36 ms. A placa rodou mais de 85 s
sem reiniciar, com o contador de timeouts subindo de 3 em 3.

| ID | Caso (gateway real) | Esperado |
|----|---------------------|----------|
| TH3.1 | boot do firmware principal com o gateway ligado | linha `gateway 0x0001 v0.6.0: protocolo v1, ... 16 tags ...` |
| TH3.2 | apertar EN no meio de uma leitura, deixando o gateway fora de passo | no boot seguinte, `enlace pronto` com `recuperacoes` > 0 e o `INFO` certo |

## 8. H4 — Leitura da tabela

Também em duas partes. O gateway simulado ganhou uma tabela (`FakeTable`
em [`test/common/fake_gateway.hpp`](../test/common/fake_gateway.hpp)):
pagina de 9 em 9, calcula o CRC, sobe e desce o DRDY como o gateway real e
publica snapshots novos no meio da leitura quando o teste pede.

```powershell
cd test\reader
idf.py build
idf.py -p COM14 flash          # segure BOOT em "Connecting..." (§2.1)
cd ..\..
python tools/console.py -p COM14 --reset none --until "Tests" -s 600   # só depois aperte EN
```

Os testes duram menos de 1 s: abra o console **antes** de apertar o EN. Se
o EN vier antes de o console abrir a porta, nada aparece; abra de novo e
aperte o EN outra vez.

| ID | Caso (simulado) | Esperado |
|----|-----------------|----------|
| TH4.3 | 20 tags | 3 páginas, mesma sequência, tags `0x1F00..` em ordem; DRDY baixo no fim |
| TH4.4 | tabela vazia | 1 página sem registros; DRDY baixo |
| TH4.5 | snapshot novo depois da página 1 | 1 recomeço; tudo do snapshot novo (6 páginas lidas) |
| TH4.6 | tabela encolhe de 20 para 5 tags depois da página 0 | a página 1 é recusada (status 2), sem nova tentativa; recomeço com 5 tags |
| TH4.7 | snapshot muda em toda página | `kUnstable` depois de 1 + 3 recomeços |
| TH4.8 | mesmo snapshot, com e sem `skip_unchanged`; sequência 255 → 0 | só a página 0 com `skip`; 3 páginas sem; a volta da sequência conta como novo |
| TH4.9 | 20 tags num leitor de 16 | guarda 16, conta 1 estouro, lê as 3 páginas; DRDY baixo |
| TH4.10 | CRC errado na página 1 | nova tentativa do enlace, sem recomeço |
| TH4.11 | o enlace cai na página 1 e volta | `kLink` (timeout) com o DRDY ainda alto; a leitura seguinte pega tudo |
| TH4.12 | `DRDY_CFG_SET` 0 e 1 | o sinal desce com o snapshot ainda não lido e volta |

**Resultado (29/11/2026):** `10 Tests 0 Failures`. As 3 páginas de 20 tags
saem do simulado em 0,54 ms, sem o tempo do SPI. O `test/link` foi regravado
com o simulado novo e continua com `8 Tests 0 Failures`.

Com o gateway real, ligado como na §6 e gravado com 20 tags simuladas
(comando do T6.3, em `docs/08` do fw):

```powershell
west build -b decawave_dwm1001_dev apps/gateway -d build/gateway_sim -- "-DCONFIG_RTLS_GATEWAY_SIM_TAGS=20"
```

| ID | Caso (gateway real) | Esperado no log do host |
|----|---------------------|-------------------------|
| TH4.1 | primeiro snapshot | `20 tags em 3 paginas`, todas com a mesma `rodada` |
| TH4.2 | 10 min a 10 Hz | em todos os resumos: `CRC 0`, `0 falhas`, `0 recomecos` (ou poucos) |
| TH4.13 | DRDY (T6.5 do gateway) | `bordas` ≈ `snapshots` ≈ `leituras pelo DRDY`; `0 preso`; `pelo tempo` perto de 0 |

