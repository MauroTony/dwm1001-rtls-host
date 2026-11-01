# Ativa o ESP-IDF v6.0 na sessão atual do PowerShell e entra no repositório.
#
# Uso (na raiz do repositório):
#     . .\scripts\env.ps1
#
# O perfil de ativação vem do instalador EIM da Espressif. Se ele estiver em
# outro lugar, defina $env:RTLS_IDF_PROFILE antes.

$RtlsHostRepo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$RtlsIdfProfile = if ($env:RTLS_IDF_PROFILE) { $env:RTLS_IDF_PROFILE } else {
    'C:\Espressif\tools\Microsoft.v6.0.PowerShell_profile.ps1'
}

# O IDF_PATH pode já existir no ambiente do Windows sem o perfil carregado;
# o que importa é o alias idf.py -> Invoke-idfpy que o perfil cria.
if (-not (Get-Command Invoke-idfpy -ErrorAction SilentlyContinue)) {
    if (-not (Test-Path $RtlsIdfProfile)) {
        Write-Warning "ESP-IDF v6.0 nao encontrado ($RtlsIdfProfile). Instale pelo EIM da Espressif."
        return
    }
    . $RtlsIdfProfile
}

Set-Location $RtlsHostRepo
Write-Host "Ambiente do host RTLS ativo (IDF em $env:IDF_PATH)" -ForegroundColor Green
Write-Host '  idf.py build'
Write-Host '  idf.py -p COMx flash monitor     (sair do monitor: Ctrl+])'
