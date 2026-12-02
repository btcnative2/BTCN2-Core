# Copyright (c) 2026 BTC Native2 contributors
# Join the experimental V3 open testnet as a full Qt node.
param(
    [string]$DataDir = '',
    [ValidateRange(1, 65535)][int]$P2PPort = 39445,
    [ValidateRange(1, 65535)][int]$RpcPort = 39453,
    [switch]$ShowArguments
)
$ErrorActionPreference = 'Stop'
$qt = Join-Path $PSScriptRoot 'btcnative2-qt.exe'
if (!(Test-Path -LiteralPath $qt -PathType Leaf)) { throw "Qt wallet executable not found: $qt" }
. (Join-Path $PSScriptRoot 'v3-open-peers.ps1')
$peers = @(Get-V3OpenPeerArguments -Directory $PSScriptRoot)
if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V3-Open-Qt-Wallet' }
$dataDir = [IO.Path]::GetFullPath($DataDir)
$argsList = @('-regtest', '-server=1', '-dnaprivatetestnet=1', '-dnarequiresameattempt=1',
    "-datadir=$dataDir", "-rpcport=$RpcPort", '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1',
    "-port=$P2PPort", '-listen=1', '-discover=1', '-natpmp=1', '-listenonion=0', '-dnsseed=0')
$argsList += $peers
if ($ShowArguments) { Write-Output ($argsList -join ' '); return }

$running = @(Get-CimInstance Win32_Process -Filter "Name='btcnative2-qt.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -and $_.CommandLine.Contains($dataDir) })
if ($running.Count -gt 0) { throw 'The V3 open-testnet wallet is already running with this data directory.' }
New-Item -Path $dataDir -ItemType Directory -Force | Out-Null
& $qt @argsList
exit $LASTEXITCODE
