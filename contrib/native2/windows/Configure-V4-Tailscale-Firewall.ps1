# Limit inbound V4 P2P to the other Tailscale node. Run elevated on each PC.
param(
    [Parameter(Mandatory = $true)][ValidateSet('A','B')][string]$Role,
    [Parameter(Mandatory = $true)][string]$LocalIP,
    [Parameter(Mandatory = $true)][string]$RemoteIP
)
$ErrorActionPreference = 'Stop'
$port = if ($Role -eq 'A') { 30572 } else { 30582 }
$ruleName = "BTCN2-V4-Tailscale-P2P-$Role"
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this script in Administrator PowerShell.'
}
$assigned = @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop |
    Where-Object { $_.IPAddress -eq $localIP -and $_.InterfaceAlias -like '*Tailscale*' })
if ($assigned.Count -ne 1) { throw "Tailscale address $localIP is not assigned to this PC." }
$existing = Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue
if ($existing) {
    $existing | Set-NetFirewallRule -Enabled True -Direction Inbound -Action Allow -Profile Any
    $existing | Get-NetFirewallAddressFilter | Set-NetFirewallAddressFilter -LocalAddress $localIP -RemoteAddress $remoteIP
    $existing | Get-NetFirewallPortFilter | Set-NetFirewallPortFilter -Protocol TCP -LocalPort $port -RemotePort Any
} else {
    New-NetFirewallRule -Name $ruleName -DisplayName "BTC Native2 V4 Tailscale P2P $Role" -Enabled True -Direction Inbound -Action Allow -Profile Any -Protocol TCP -LocalPort $port -LocalAddress $localIP -RemoteAddress $remoteIP | Out-Null
}
Write-Output "Firewall $ruleName allows $remoteIP to reach $($localIP):$port"
