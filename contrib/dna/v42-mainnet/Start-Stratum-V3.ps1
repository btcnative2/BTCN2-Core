$ErrorActionPreference = 'Stop'
$defaultData = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1'
$dataDir = Read-Host "Qt data directory [Enter = $defaultData]"
if ([string]::IsNullOrWhiteSpace($dataDir)) { $dataDir = $defaultData }
if (-not (Test-Path -LiteralPath (Join-Path $dataDir '.cookie'))) { throw 'RPC cookie missing. Start Qt with Start-Qt-Mainnet.cmd and use its actual data directory.' }
$address = Read-Host 'BTCN2 mainnet coinbase reward address'
if ([string]::IsNullOrWhiteSpace($address)) { throw 'Reward address is required' }
$secret = Read-Host 'Worker password [Enter = x]' -AsSecureString
$passwordText = [System.Net.NetworkCredential]::new('worker', $secret).Password
if ([string]::IsNullOrEmpty($passwordText)) { $passwordText = 'x' }
$env:BTCN2_STRATUM_PASSWORD = $passwordText
try {
    & (Join-Path $PSScriptRoot 'BTCN2-Stratum-V3.exe') --network main --datadir $dataDir --rpc-port 19431 --address $address --listen 0.0.0.0 --port 3333 --share-difficulty 64 --allow-stalled-chain
} finally {
    Remove-Item Env:\BTCN2_STRATUM_PASSWORD -ErrorAction SilentlyContinue
}
Read-Host 'Press Enter to close'

