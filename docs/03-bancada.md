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

## 3. H0 — Ambiente e estrutura

| ID | Passo | Esperado |
|----|-------|----------|
| TH0.1 | `idf.py build` | termina sem nenhuma linha `warning:` dos arquivos do projeto |
| TH0.2 | gravar e abrir o monitor; apertar EN (reset) | linhas `RTLS host v0.1.0 ...`, chip, protocolo v1 e pinagem (ver [02 §2](02-arquitetura.md#2-boot)) |
