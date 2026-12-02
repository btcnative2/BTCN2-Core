# Explicit, elevated one-click Windows Firewall setup for a BTCN2 V4.1 mainnet P2P port.
# Only a TCP inbound rule for this release's bitcoind executable is managed.
param(
    [ValidateSet('Enable', 'Remove')][string]$Mode = 'Enable',
    [Parameter(Mandatory = $true)][string]$NodeBinary,
    [ValidateRange(1, 65535)][int]$P2PPort = 19532
)

$ErrorActionPreference = 'Stop'
$NodeBinary = [IO.Path]::GetFullPath($NodeBinary)
if (!(Test-Path -LiteralPath $NodeBinary -PathType Leaf)) { throw "Node binary missing: $NodeBinary" }
if ([IO.Path]::GetFileName($NodeBinary) -ine 'btcnative2d.exe') { throw 'Only btcnative2d.exe can use the BTCN2 P2P firewall rule.' }

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Windows administrator approval is required for the P2P firewall rule.'
}

$sha256 = [Security.Cryptography.SHA256]::Create()
try { $hash = $sha256.ComputeHash([Text.Encoding]::UTF8.GetBytes($NodeBinary.ToLowerInvariant())) }
finally { $sha256.Dispose() }
$suffix = -join ($hash[0..5] | ForEach-Object { $_.ToString('x2') })
$ruleName = "BTCNative2-V4.1-P2P-TCP-$P2PPort-$suffix"
$current = Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue

if ($Mode -eq 'Remove') {
    if ($current) { $current | Remove-NetFirewallRule -ErrorAction Stop }
    Write-Output "Removed V4.1 mainnet inbound TCP $P2PPort rule for $NodeBinary"
    exit 0
}

if ($current) {
    $program = ($current | Get-NetFirewallApplicationFilter -ErrorAction Stop).Program
    $port = $current | Get-NetFirewallPortFilter -ErrorAction Stop
    if ($program -ine $NodeBinary -or $port.Protocol -ne 'TCP' -or [string]$port.LocalPort -ne [string]$P2PPort -or
        $current.Direction -ne 'Inbound' -or $current.Action -ne 'Allow') {
        throw "An unexpected firewall rule already uses $ruleName. Inspect it manually."
    }
    $current | Enable-NetFirewallRule -ErrorAction Stop
} else {
    New-NetFirewallRule -Name $ruleName -DisplayName "BTC Native2 V4.1 Mainnet P2P TCP $P2PPort" `
        -Description 'BTC Native2 V4.1 mainnet P2P inbound; RPC remains localhost only.' `
        -Direction Inbound -Action Allow -Protocol TCP -LocalPort $P2PPort -Program $NodeBinary `
        -Profile Any -Enabled True -ErrorAction Stop | Out-Null
}
Write-Output "Enabled V4.1 mainnet inbound TCP $P2PPort rule for $NodeBinary"
