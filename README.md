# dwm1001-rtls-host

Firmware do **host** do RTLS por UWB: um **ESP32** que lê a tabela de
posições do gateway DWM1001 pelo SPI e a publica num broker **MQTT**. Projeto
de TCC.

```
 Tags + Âncoras ──UWB──> Gateway DWM1001 ──SPI + DRDY──> Host ESP32 ──Wi-Fi/MQTT──> Broker
                         (dwm1001-rtls-fw)                (este repositório)
```

O gateway, as tags e as âncoras estão em
[`dwm1001-rtls-fw`](https://github.com/MauroTony/dwm1001-rtls-fw). O
protocolo SPI é o do `docs/05-interface-spi-gateway.md` de lá (versão 1).

## Estado

| Etapa | Situação |
|-------|----------|
| H0: ambiente e estrutura | feito e validado na placa (build sem warnings, boot) |
| H1: HAL (SPI mestre, DRDY, nRESET) | feito e testado na placa sem fios (7 testes); falta o teste com o gateway |
| H2: codec do protocolo (puro, testado) | feito: 8 testes Unity aprovados no ESP32 |
| H3: enlace + `RTLS_INFO_GET` | feito; 8 testes aprovados no ESP32 contra um gateway simulado; falta o gateway real |
| H4: leitura da tabela completa | feito; 10 testes aprovados no ESP32 contra um gateway simulado; falta o gateway real |
| H5: Wi-Fi + MQTT | a fazer |
| H6: configuração e robustez | a fazer |
| H7: integração e avaliação | a fazer |

| Documento | Conteúdo |
|-----------|----------|
| [docs/01-planejamento.md](docs/01-planejamento.md) | objetivo, pinagem, arquitetura, etapas H0–H7, testes, riscos |
| [docs/02-arquitetura.md](docs/02-arquitetura.md) | guia vivo do código: componentes, boot, parâmetros |
| [docs/03-bancada.md](docs/03-bancada.md) | ambiente, build, gravação e testes de cada etapa |

## Hardware

ESP32-DevKitC V4 (ESP32-WROOM-32E) ligado ao header J10 (26 pinos, padrão
Raspberry Pi) da DWM1001-DEV que roda o firmware do gateway:

![Ligações entre a ESP32-DevKitC V4 e o J10 da DWM1001-DEV](docs/img/ligacao-esp32-dwm1001.svg)

| Sinal | J10 da DWM1001-DEV | ESP32 |
|-------|--------------------|-------|
| SCK | 23 | GPIO18 |
| MOSI | 19 | GPIO23 |
| MISO | 21 | GPIO19 |
| CSn | 24 | GPIO5 |
| DRDY | 15 | GPIO4 |
| nRESET | 12 | GPIO25 |
| GND | 9 | GND |

Não ligue os pinos 2 e 4 (5 V): cada placa fica no próprio USB. Detalhes em
[docs/03 §6](docs/03-bancada.md#6-ligação-com-o-gateway).

## Início rápido

ESP-IDF v6.0 (`C:\esp\v6.0\esp-idf`), target `esp32`. Num PowerShell:

```powershell
. .\scripts\env.ps1
idf.py set-target esp32
idf.py build
idf.py -p COM7 flash monitor
```

Troque `COM7` pela porta da DevKitC ([docs/03 §2](docs/03-bancada.md#2-compilar-gravar-e-ver-o-console)).
