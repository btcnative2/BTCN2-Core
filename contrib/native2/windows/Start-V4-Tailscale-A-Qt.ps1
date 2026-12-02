# Switch the machine A V4 node from bitcoind to the Qt wallet on the same profile.
param([Parameter(Mandatory = $true)][string]$LocalIP)
$ErrorActionPreference = 'Stop'
$dataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2\capacity-v4-tailscale-a'
$qt = Join-Path $PSScriptRoot 'btcnative2-qt.exe'
$cli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
foreach ($file in @($qt, $cli)) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing $file" }
}
$assigned = @(Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop |
    Where-Object { $_.IPAddress -eq $localIP -and $_.InterfaceAlias -like '*Tailscale*' })
if ($assigned.Count -ne 1) { throw "Tailscale address $localIP is not assigned to this PC." }
if (!(Test-Path -LiteralPath (Join-Path $dataDir 'dna-private-testnet\wallets\miner'))) {
    throw "Existing A wallet not found in $dataDir"
}
$rpcListener = Get-NetTCPConnection -LocalPort 30571 -State Listen -ErrorAction SilentlyContinue |
    Select-Object -First 1
if ($rpcListener) {
    $ownerProcess = Get-CimInstance Win32_Process -Filter "ProcessId=$($rpcListener.OwningProcess)"
    if ($ownerProcess -and $ownerProcess.Name -eq 'btcnative2-qt.exe' -and
        $ownerProcess.ExecutablePath -eq $qt -and
        $ownerProcess.CommandLine.Contains($dataDir) -and
        $ownerProcess.CommandLine.Contains('-dnarequirecapacityticket=1')) {
        $existingQt = Get-Process -Id $ownerProcess.ProcessId -ErrorAction Stop
        if (!$existingQt.MainWindowHandle) {
            throw 'The V4 Qt wallet is running but has no main window. Check the system tray.'
        }
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class BTCN2QtWindow {
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr handle, int command);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr handle);
}
'@
        [BTCN2QtWindow]::ShowWindowAsync($existingQt.MainWindowHandle, 9) | Out-Null
        [BTCN2QtWindow]::SetForegroundWindow($existingQt.MainWindowHandle) | Out-Null
        Write-Host "BTC Native2 V4 Qt wallet is already running (PID $($existingQt.Id)); showing its window."
        return
    }
    if (!$ownerProcess -or $ownerProcess.Name -ne 'btcnative2d.exe' -or
        !$ownerProcess.CommandLine.Contains($dataDir)) {
        throw 'RPC port 30571 is used by another process; close it before opening Qt.'
    }
    Write-Host 'Stopping the A background node before opening the same wallet in Qt...'
    $result = & $cli -regtest '-dnaprivatetestnet=1' "-datadir=$dataDir" '-rpcport=30571' stop 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Could not stop A node: $($result -join ' ')" }
    for ($i = 0; $i -lt 120; ++$i) {
        $rpcOpen = Get-NetTCPConnection -LocalPort 30571 -State Listen -ErrorAction SilentlyContinue
        $p2pOpen = Get-NetTCPConnection -LocalPort 30572 -State Listen -ErrorAction SilentlyContinue
        if (!$rpcOpen -and !$p2pOpen -and
            !(Get-Process -Id $ownerProcess.ProcessId -ErrorAction SilentlyContinue)) { break }
        Start-Sleep -Milliseconds 500
    }
}
if (Get-NetTCPConnection -LocalPort 30571,30572 -State Listen -ErrorAction SilentlyContinue) {
    throw 'A node did not release RPC/P2P ports 30571/30572.'
}
$argsList = @('-regtest', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
    ('"-datadir=' + $dataDir + '"'), '-wallet=miner', '-server=1',
    '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1', '-rpcport=30571',
    '-port=30572', '-listen=1', "-bind=$($localIP):30572", '-connect=0',
    '-listenonion=0', '-natpmp=0', '-dnsseed=0', '-discover=0')
Write-Host 'Opening BTC Native2 V4 Qt wallet on machine A...'
$walletProcess = Start-Process -FilePath $qt -ArgumentList $argsList -PassThru
for ($i = 0; $i -lt 120; ++$i) {
    if ($walletProcess.HasExited) { throw "Qt exited with code $($walletProcess.ExitCode). Check $dataDir\dna-private-testnet\debug.log" }
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $height = & $cli -regtest '-dnaprivatetestnet=1' "-datadir=$dataDir" '-rpcport=30571' getblockcount 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $oldPreference }
    if ($code -eq 0) {
        Write-Host "A Qt wallet ready. Height=$height P2P=$($localIP):30572"
        return
    }
    Start-Sleep -Milliseconds 500
}
throw "Qt RPC did not become ready. Check $dataDir\dna-private-testnet\debug.log"
