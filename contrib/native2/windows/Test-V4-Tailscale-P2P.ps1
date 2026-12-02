# Read-only V4 chain and peer check.
param(
    [Parameter(Mandatory = $true)][ValidateSet('A','B')][string]$Role,
    [Parameter(Mandatory = $true)][string]$PeerIP
)
$ErrorActionPreference = 'Stop'
$port = if ($Role -eq 'A') { 30571 } else { 30581 }
$dataName = if ($Role -eq 'A') { 'capacity-v4-tailscale-a' } else { 'capacity-v4-tailscale-b-qt' }
$dataDir = Join-Path $env:LOCALAPPDATA "BTCNative2\$dataName"
$cli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
if (!(Test-Path -LiteralPath $cli -PathType Leaf)) { throw "Missing $cli" }
$common = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$dataDir", "-rpcport=$port", '-rpcclienttimeout=30')
function Call-Json([string]$Method) {
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $output = & $cli @common $Method 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $oldPreference }
    if ($code -ne 0) { throw "$Method failed: $($output -join ' ')" }
    return ($output -join [Environment]::NewLine | ConvertFrom-Json)
}
$chain = Call-Json 'getblockchaininfo'
$peers = @(Call-Json 'getpeerinfo')
$utxo = Call-Json 'gettxoutsetinfo'
Write-Output ([pscustomobject]@{
    Role = $Role
    Height = $chain.blocks
    BestBlockHash = $chain.bestblockhash
    UtxoHash = $utxo.hash_serialized_3
    PeerCount = $peers.Count
    PeerAddresses = @($peers | ForEach-Object { $_.addr })
}) | Format-List
if (!@($peers | Where-Object { $_.addr -like "$($peerIP):*" }).Count) {
    throw "No V4 P2P peer at $peerIP"
}
Write-Host "V4 P2P connection to $peerIP established." -ForegroundColor Green
