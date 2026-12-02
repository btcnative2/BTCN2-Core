# Starts a BTC Native2 V3 wallet as an outbound-only Tailscale P2P peer.
param(
    [string]$DataDir = '',
    [switch]$ShowArguments
)
$ErrorActionPreference = 'Stop'
$qt = Join-Path $PSScriptRoot 'btcnative2-qt.exe'
if (!(Test-Path -LiteralPath $qt -PathType Leaf)) { throw "Qt wallet executable not found at $qt" }

if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V3-Qt-Wallet' }
$dataDir = [IO.Path]::GetFullPath($DataDir)
$settingsPath = Join-Path $dataDir 'p2p-vpn.json'
if (!(Test-Path -LiteralPath $settingsPath -PathType Leaf)) {
    throw "P2P VPN settings missing: $settingsPath. Run Configure-V3-P2P-VPN.ps1 -Role Wallet first."
}
$settings = Get-Content -LiteralPath $settingsPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($settings.role -ne 'Wallet') { throw 'VPN settings were not created for the Wallet role.' }
$peerIp = $null
if (![Net.IPAddress]::TryParse([string]$settings.peer_vpn_ip, [ref]$peerIp) -or
    $peerIp.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
    throw 'Invalid miner VPN IPv4 address.'
}
$parts = $peerIp.GetAddressBytes()
if ($parts[0] -ne 100 -or $parts[1] -lt 64 -or $parts[1] -gt 127) {
    throw 'Miner VPN IPv4 address must be within Tailscale 100.64.0.0/10.'
}

$argsList = @('-regtest', '-server=1', '-dnaprivatetestnet=1', '-dnarequiresameattempt=1',
    "-datadir=$dataDir", '-rpcbind=127.0.0.1', '-rpcport=30371', '-port=30372',
    '-listen=0', '-listenonion=0', '-natpmp=0', '-dnsseed=0', '-discover=0',
    "-connect=$($peerIp.ToString()):30172")
if ($ShowArguments) {
    Write-Output ($argsList -join ' ')
    return
}
$running = @(Get-CimInstance Win32_Process -Filter "Name='btcnative2-qt.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -and $_.CommandLine.Contains($dataDir) -and
        $_.CommandLine.Contains('-rpcport=30371') })
if ($running.Count -gt 0) {
    throw 'The V3 Qt wallet is already running with this data directory. Close it before switching P2P mode.'
}

New-Item -Path $dataDir -ItemType Directory -Force | Out-Null
Write-Host "Connecting BTC Native2 Qt wallet to $peerIp`:30172 over Tailscale..."
& $qt @argsList
exit $LASTEXITCODE
