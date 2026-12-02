# Launch an isolated V4 Qt full node on machine B.
param(
    [Parameter(Mandatory = $true)][string]$LocalIP,
    [Parameter(Mandatory = $true)][string]$PeerIP,
    [switch]$ShowArguments
)
$ErrorActionPreference = 'Stop'
$dataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2\capacity-v4-tailscale-b-qt'
$qt = Join-Path $PSScriptRoot 'btcnative2-qt.exe'
if (!(Test-Path -LiteralPath $qt -PathType Leaf)) { throw "Missing $qt" }
$argsList = @('-regtest', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
    "-datadir=$dataDir", '-server=1', '-rpcbind=127.0.0.1',
    '-rpcallowip=127.0.0.1', '-rpcport=30581', '-port=30582', '-listen=1',
    "-bind=$($localIP):30582", "-connect=$($peerIP):30572",
    '-listenonion=0', '-natpmp=0', '-dnsseed=0', '-discover=0')
if ($ShowArguments) { Write-Output ($argsList -join ' '); return }
$assigned = @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop |
    Where-Object { $_.IPAddress -eq $localIP -and $_.InterfaceAlias -like '*Tailscale*' })
if ($assigned.Count -ne 1) { throw "Tailscale address $localIP is not assigned to this PC." }
if (Get-NetTCPConnection -LocalPort 30581 -State Listen -ErrorAction SilentlyContinue) {
    throw 'RPC port 30581 is already occupied; close the other V4 Qt instance.'
}
if (Get-NetTCPConnection -LocalPort 30582 -State Listen -ErrorAction SilentlyContinue) {
    throw 'P2P port 30582 is already occupied.'
}
New-Item -ItemType Directory -Path $dataDir -Force | Out-Null
Write-Host "Starting BTC Native2 Qt V4 with $($peerIP):30572"
& $qt @argsList
exit $LASTEXITCODE
