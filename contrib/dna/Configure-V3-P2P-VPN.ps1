# Configure two BTC Native2 V3 private-regtest nodes on separate Tailscale networks.
# This script never reads, exports, or modifies wallet databases.
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Miner', 'Wallet')][string]$Role,
    [Parameter(Mandatory = $true)][string]$PeerVpnIP,
    [string]$LocalVpnIP = '',
    [string]$DataDir = '',
    [ValidateRange(1, 65535)][int]$P2PPort = 0,
    [ValidateRange(1, 65535)][int]$PeerP2PPort = 30172,
    [switch]$JoinPeer,
    [switch]$OpenFirewall,
    [switch]$ValidateOnly
)

$ErrorActionPreference = 'Stop'

function Assert-TailscaleIPv4([string]$Value, [string]$Label) {
    $ip = $null
    if (![Net.IPAddress]::TryParse($Value, [ref]$ip) -or
        $ip.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
        throw "$Label must be an IPv4 address."
    }
    $parts = $ip.GetAddressBytes()
    if ($parts[0] -ne 100 -or $parts[1] -lt 64 -or $parts[1] -gt 127) {
        throw "$Label must be a Tailscale IPv4 address from 100.64.0.0/10."
    }
    return $ip.ToString()
}

if (!$LocalVpnIP -and !$ValidateOnly) {
    $adapters = @(Get-NetAdapter -ErrorAction Stop | Where-Object {
        $_.Name -like '*Tailscale*' -or $_.InterfaceDescription -like '*Tailscale*'
    })
    $localCandidates = @($adapters | ForEach-Object {
        Get-NetIPAddress -InterfaceIndex $_.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue
    } | Where-Object { $_.IPAddress -match '^100\.' })
    if ($localCandidates.Count -ne 1) {
        throw 'Tailscale IPv4 was not found. Install Tailscale, sign in on this PC, and connect to the same tailnet as the peer.'
    }
    $LocalVpnIP = [string]$localCandidates[0].IPAddress
}
if (!$LocalVpnIP) { throw 'Provide -LocalVpnIP in validation mode.' }

$local = Assert-TailscaleIPv4 $LocalVpnIP 'LocalVpnIP'
$peer = Assert-TailscaleIPv4 $PeerVpnIP 'PeerVpnIP'
if ($local -eq $peer) { throw 'LocalVpnIP and PeerVpnIP must belong to different machines.' }

if (!$ValidateOnly) {
    $adapters = @(Get-NetAdapter -ErrorAction Stop | Where-Object {
        $_.Name -like '*Tailscale*' -or $_.InterfaceDescription -like '*Tailscale*'
    })
    $assigned = @($adapters | ForEach-Object {
        Get-NetIPAddress -InterfaceIndex $_.ifIndex -AddressFamily IPv4 -ErrorAction SilentlyContinue
    } | Where-Object { $_.IPAddress -eq $local })
    if ($assigned.Count -ne 1) { throw "The Tailscale adapter does not own $local on this machine." }
}

if (!$DataDir) {
    $DataDir = if ($Role -eq 'Miner') {
        Join-Path $env:LOCALAPPDATA 'BTCNative2\solo-miner-v3'
    } else {
        Join-Path $env:LOCALAPPDATA 'BTCNative2-V3-Qt-Wallet'
    }
}
$DataDir = [IO.Path]::GetFullPath($DataDir)
if ($JoinPeer -and $Role -ne 'Miner') { throw 'JoinPeer is only supported for the Miner role.' }
$p2pPort = if ($P2PPort) { $P2PPort } elseif ($Role -eq 'Miner') { 30172 } else { 30372 }
$settingsPath = Join-Path $DataDir 'p2p-vpn.json'

if ($OpenFirewall -and $Role -ne 'Miner') {
    throw 'Only the Miner host accepts inbound P2P connections in this two-node layout.'
}
if ($OpenFirewall -and !$ValidateOnly) {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $admin = (New-Object Security.Principal.WindowsPrincipal($identity)).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
    if (!$admin) { throw 'OpenFirewall requires an elevated Administrator PowerShell session.' }
}

$settings = [ordered]@{
    role = $Role
    local_vpn_ip = $local
    peer_vpn_ip = $peer
    p2p_port = $p2pPort
    peer_p2p_port = $PeerP2PPort
    connect_to_peer = [bool]$JoinPeer
}

if ($ValidateOnly) {
    Write-Output ([pscustomobject]@{ validation = 'OK'; settings = $settings })
    return
}

New-Item -Path $DataDir -ItemType Directory -Force | Out-Null
if (Test-Path -LiteralPath $settingsPath -PathType Leaf) {
    Copy-Item -LiteralPath $settingsPath -Destination "$settingsPath.previous" -Force
}
$temp = "$settingsPath.$PID.tmp"
try {
    $settings | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $temp -Encoding UTF8
    Move-Item -LiteralPath $temp -Destination $settingsPath -Force
} finally {
    Remove-Item -LiteralPath $temp -ErrorAction SilentlyContinue
}

if ($OpenFirewall) {
    $ruleName = if ($p2pPort -eq 30172) { 'BTCN2-V3-Tailscale-P2P' } else { "BTCN2-V3-Tailscale-P2P-$p2pPort" }
    $existing = Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue
    if ($existing) {
        $existing | Set-NetFirewallRule -Enabled True -Direction Inbound -Action Allow -Profile Any
        $existing | Get-NetFirewallAddressFilter | Set-NetFirewallAddressFilter -LocalAddress $local -RemoteAddress $peer
        $existing | Get-NetFirewallPortFilter | Set-NetFirewallPortFilter -Protocol TCP -LocalPort $p2pPort -RemotePort Any
    } else {
        New-NetFirewallRule -Name $ruleName -DisplayName "BTC Native2 V3 P2P TCP $p2pPort (Tailscale only)" `
            -Enabled True -Direction Inbound -Action Allow -Profile Any -Protocol TCP `
            -LocalPort $p2pPort -LocalAddress $local -RemoteAddress $peer | Out-Null
    }
}

Write-Host "Saved $settingsPath" -ForegroundColor Green
Write-Host "Local VPN $local | Remote VPN $peer | Role $Role"
if ($JoinPeer) { Write-Host "Outbound peer $($peer):$PeerP2PPort" }
if ($Role -eq 'Miner') {
    Write-Host 'Stop mining, stop the Solo Miner node, then start the node again to apply VPN binding.'
    if (!$OpenFirewall) { Write-Warning "Run again with -OpenFirewall in elevated PowerShell to allow TCP $p2pPort from the peer VPN IP." }
} else {
    Write-Host 'Close the V3 Qt wallet and launch Native2-Start-V3-Remote-Testnet.cmd.'
}
