# Read-only check of local BTC Native2 V3 blockchain and P2P peers.
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Miner', 'Wallet')][string]$Role,
    [string]$DataDir = '',
    [ValidateRange(0, 65535)][int]$RpcPort = 0,
    [string]$ExpectedPeerVpnIP = ''
)
$ErrorActionPreference = 'Stop'
$binaryDir = if ($Role -eq 'Miner') { Join-Path $PSScriptRoot 'bin' } else { $PSScriptRoot }
$cli = Join-Path $binaryDir 'bitcoin-cli.exe'
if (!(Test-Path -LiteralPath $cli -PathType Leaf)) {
    throw "bitcoin-cli.exe was not found: $cli"
}
if (!$DataDir) {
    $DataDir = if ($Role -eq 'Miner') { Join-Path $env:LOCALAPPDATA 'BTCNative2\solo-miner-v3' } else {
        Join-Path $env:LOCALAPPDATA 'BTCNative2-V3-Qt-Wallet'
    }
}
$rpcPort = if ($RpcPort) { $RpcPort } elseif ($Role -eq 'Miner') { 30171 } else { 30371 }
$common = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$DataDir", "-rpcport=$rpcPort", '-rpcclienttimeout=20')
function Invoke-NodeJson([string]$Method) {
    $output = & $cli @common $Method 2>&1
    if ($LASTEXITCODE -ne 0) { throw "bitcoin-cli $Method failed: $($output -join ' ')" }
    return ($output -join "`n" | ConvertFrom-Json)
}

$chain = Invoke-NodeJson 'getblockchaininfo'
$peers = @(Invoke-NodeJson 'getpeerinfo')
$utxo = Invoke-NodeJson 'gettxoutsetinfo'

Write-Output ([pscustomobject]@{
    Role = $Role
    Height = $chain.blocks
    BestBlockHash = $chain.bestblockhash
    UtxoHash = $utxo.hash_serialized_3
    PeerCount = $peers.Count
    PeerAddresses = @($peers | ForEach-Object { $_.addr })
}) | Format-List

if ($ExpectedPeerVpnIP) {
    $matching = @($peers | Where-Object {
        $_.addr -eq $ExpectedPeerVpnIP -or $_.addr -like "$($ExpectedPeerVpnIP):*"
    })
    if (!$matching) { throw "No active P2P connection to $ExpectedPeerVpnIP" }
    Write-Host "P2P VPN connection to $ExpectedPeerVpnIP established." -ForegroundColor Green
}
