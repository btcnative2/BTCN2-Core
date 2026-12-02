# Copyright (c) 2026 BTC Native2 contributors
# Inspect a local experimental V3 open-testnet node without changing its state.
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Miner', 'Wallet')][string]$Role,
    [string]$DataDir = '',
    [ValidateRange(0, 65535)][int]$RpcPort = 0
)
$ErrorActionPreference = 'Stop'
$cli = if ($Role -eq 'Miner') { Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe' } else {
    Join-Path $PSScriptRoot 'bitcoin-cli.exe'
}
if (!(Test-Path -LiteralPath $cli -PathType Leaf)) { throw "bitcoin-cli.exe not found: $cli" }
if (!$DataDir) {
    $DataDir = if ($Role -eq 'Miner') { Join-Path $env:LOCALAPPDATA 'BTCNative2\solo-miner-v3-open' } else {
        Join-Path $env:LOCALAPPDATA 'BTCNative2-V3-Open-Qt-Wallet'
    }
}
if ($RpcPort -eq 0) { $RpcPort = if ($Role -eq 'Miner') { 39443 } else { 39453 } }
$common = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$DataDir", "-rpcport=$RpcPort")
function Get-NodeResult([string]$Method) {
    $raw = & $cli @common $Method 2>&1
    if ($LASTEXITCODE -ne 0) { throw "bitcoin-cli $Method failed: $($raw -join ' ')" }
    return (($raw -join "`n") | ConvertFrom-Json)
}
$chain = Get-NodeResult 'getblockchaininfo'
$network = Get-NodeResult 'getnetworkinfo'
$peers = @(Get-NodeResult 'getpeerinfo' | Where-Object { $null -ne $_ })
$genesis = & $cli @common getblockhash 0
if ($LASTEXITCODE -ne 0 -or $genesis -ne '5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e') {
    throw 'This node is not on the expected BTC Native2 V3 private-regtest genesis.'
}
[pscustomobject]@{
    Role = $Role
    Height = $chain.blocks
    BestBlockHash = $chain.bestblockhash
    Peers = $peers.Count
    Inbound = @($peers | Where-Object { $_.inbound }).Count
    Outbound = @($peers | Where-Object { !$_.inbound }).Count
    PeerAddresses = @($peers | ForEach-Object { $_.addr })
    AdvertisedAddresses = @($network.localaddresses | ForEach-Object { "$($_.address):$($_.port)" })
} | Format-List
