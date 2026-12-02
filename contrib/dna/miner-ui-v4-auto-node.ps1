# Start a V4 full node at Windows user logon. The node stays running after this script exits.
# Registered only when the user opts in using Mining Studio's Windows startup checkbox.
param(
    [string]$DataDir = '',
    [ValidateRange(1, 65535)][int]$RpcPort = 19531,
    [ValidateRange(1, 65535)][int]$P2PPort = 19532
)
$ErrorActionPreference = 'Stop'
if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio' }
$DataDir = [IO.Path]::GetFullPath($DataDir)
$networkPath = Join-Path $DataDir 'miner-ui-v4-network.json'
$logPath = Join-Path $DataDir 'auto-node-startup.log'

try {
    $listen = 1
    if (Test-Path -LiteralPath $networkPath) {
        $settings = Get-Content -LiteralPath $networkPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($null -ne $settings.listen) { $listen = [int]$settings.listen }
    }
    $controller = Join-Path $PSScriptRoot 'miner-ui-v4-controller.ps1'
    $result = & $controller -Action StartNode -Listen $listen -DataDir $DataDir -RpcPort $RpcPort -P2PPort $P2PPort 2>&1
    if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) { throw "Node controller exited $LASTEXITCODE" }
    New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
    Add-Content -LiteralPath $logPath -Encoding UTF8 -Value "[$(Get-Date -Format o)] Started at login. $($result -join ' ')"
} catch {
    New-Item -ItemType Directory -Path $DataDir -Force -ErrorAction SilentlyContinue | Out-Null
    Add-Content -LiteralPath $logPath -Encoding UTF8 -Value "[$(Get-Date -Format o)] ERROR: $($_.Exception.Message)" -ErrorAction SilentlyContinue
    exit 1
}
