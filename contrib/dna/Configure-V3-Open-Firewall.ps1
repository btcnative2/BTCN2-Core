# Copyright (c) 2026 BTC Native2 contributors
# Allow inbound P2P for an explicitly selected V3 open-testnet package.
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Miner', 'Wallet')][string]$Role,
    [switch]$ShowRule
)
$ErrorActionPreference = 'Stop'
$port = if ($Role -eq 'Miner') { 39444 } else { 39445 }
$binary = if ($Role -eq 'Miner') { Join-Path $PSScriptRoot 'bin\btcnative2d.exe' } else {
    Join-Path $PSScriptRoot 'btcnative2-qt.exe'
}
if (!(Test-Path -LiteralPath $binary -PathType Leaf)) { throw "V3 node binary not found: $binary" }
$ruleName = "BTCN2-V3-Open-$Role-P2P"
if ($ShowRule) {
    Write-Output ([pscustomobject]@{ Name = $ruleName; Program = $binary; Protocol = 'TCP'; LocalPort = $port })
    return
}
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$admin = (New-Object Security.Principal.WindowsPrincipal($identity)).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (!$admin) { throw 'Run PowerShell as Administrator to allow inbound V3 P2P.' }
$existing = Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue
if ($existing) {
    $existing | Set-NetFirewallRule -Enabled True -Direction Inbound -Action Allow -Profile Any -Program $binary
    $existing | Get-NetFirewallPortFilter | Set-NetFirewallPortFilter -Protocol TCP -LocalPort $port -RemotePort Any
} else {
    New-NetFirewallRule -Name $ruleName -DisplayName "BTC Native2 V3 open testnet $Role P2P" `
        -Enabled True -Direction Inbound -Action Allow -Profile Any -Protocol TCP `
        -LocalPort $port -Program $binary | Out-Null
}
Write-Host "Allowed inbound TCP $port for $binary. RPC remains localhost-only."
