# Launch the V4 Qt full node with the existing A/B wallet profile when present.
# A new machine receives its own isolated private-regtest profile.
param([switch]$ShowArguments)
$ErrorActionPreference = 'Stop'

function Get-SHA256File([string]$Path) {
    $stream = [IO.File]::OpenRead($Path)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '') }
    finally { $sha.Dispose(); $stream.Dispose() }
}

$qt = Join-Path $PSScriptRoot 'btcnative2-qt.exe'
$cli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
foreach ($file in @($qt, $cli)) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing package file: $file" }
}

$profile = 'capacity-v4-onefile'
$rpcPort = 30571
$p2pPort = 30572
$localBind = '0.0.0.0'
$peerFiles = @(
    (Join-Path $PSScriptRoot 'btcn2-peers.txt'),
    (Join-Path $env:LOCALAPPDATA 'BTCNative2\btcn2-peers.txt')
)
$peers = @()
foreach ($peerFile in $peerFiles) {
if (Test-Path -LiteralPath $peerFile -PathType Leaf) {
    foreach ($line in Get-Content -LiteralPath $peerFile) {
        $peer = $line.Trim()
        if (!$peer -or $peer.StartsWith('#')) { continue }
        if ($peer -notmatch '^(\[[0-9a-fA-F:]+\]|[A-Za-z0-9.-]+):[0-9]{1,5}$') {
            throw "Invalid peer in btcn2-peers.txt: $peer"
        }
        $peers += $peer
    }
}
}
$peers = @($peers | Select-Object -Unique)
$dataDir = Join-Path $env:LOCALAPPDATA "BTCNative2\$profile"
$walletDir = Join-Path $dataDir 'dna-private-testnet\wallets\miner'
$argsList = @('-regtest', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
    ('"-datadir=' + $dataDir + '"'), '-server=1', '-rpcbind=127.0.0.1',
    '-rpcallowip=127.0.0.1', "-rpcport=$rpcPort", "-port=$p2pPort",
    '-listen=1', "-bind=${localBind}:$p2pPort", '-listenonion=0',
    '-natpmp=0', '-dnsseed=0', '-discover=1')
foreach ($peer in $peers) { $argsList += "-addnode=$peer" }
if (Test-Path -LiteralPath $walletDir -PathType Container) { $argsList += '-wallet=miner' }
if ($ShowArguments) {
    Write-Output "Profile=$profile"
    Write-Output "PeerFiles=$($peerFiles -join ';')"
    Write-Output "Peer=$($peers -join ',')"
    Write-Output "Arguments=$($argsList -join ' ')"
    return
}

New-Item -ItemType Directory -Path $dataDir -Force | Out-Null
$rpcListener = Get-NetTCPConnection -LocalPort $rpcPort -State Listen -ErrorAction SilentlyContinue |
    Select-Object -First 1
if ($rpcListener) {
    $owner = Get-CimInstance Win32_Process -Filter "ProcessId=$($rpcListener.OwningProcess)"
    $sameProfile = $owner -and $owner.CommandLine -and
        $owner.CommandLine.IndexOf($dataDir, [StringComparison]::OrdinalIgnoreCase) -ge 0 -and
        $owner.CommandLine.Contains('-dnarequirecapacityticket=1')
    if (!$sameProfile) { throw "RPC port $rpcPort belongs to another process." }
    if ($owner.Name -eq 'btcnative2-qt.exe') {
        $existing = Get-Process -Id $owner.ProcessId -ErrorAction Stop
        $sameBinary = $owner.ExecutablePath -and (Test-Path -LiteralPath $owner.ExecutablePath -PathType Leaf) -and
            ((Get-SHA256File $owner.ExecutablePath) -eq (Get-SHA256File $qt))
        if ($sameBinary) {
            if (!$existing.MainWindowHandle) { throw 'V4 Qt is running without a visible main window. Check the system tray.' }
            Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class BTCN2OneFileWindow {
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr handle, int command);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr handle);
}
'@
            [BTCN2OneFileWindow]::ShowWindowAsync($existing.MainWindowHandle, 9) | Out-Null
            [BTCN2OneFileWindow]::SetForegroundWindow($existing.MainWindowHandle) | Out-Null
            Write-Output "AlreadyRunning profile=$profile pid=$($existing.Id)"
            return
        }
        Write-Output "Replacing an older V4 Qt wallet for profile $profile..."
    } elseif ($owner.Name -eq 'btcnative2d.exe') {
        Write-Output "Stopping the V4 background node for profile $profile..."
    } else {
        throw "RPC port $rpcPort belongs to $($owner.Name)."
    }
    $result = & $cli -regtest '-dnaprivatetestnet=1' "-datadir=$dataDir" "-rpcport=$rpcPort" stop 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Could not stop V4 node: $($result -join ' ')" }
    for ($i = 0; $i -lt 120; ++$i) {
        $rpcOpen = Get-NetTCPConnection -LocalPort $rpcPort -State Listen -ErrorAction SilentlyContinue
        $p2pOpen = Get-NetTCPConnection -LocalPort $p2pPort -State Listen -ErrorAction SilentlyContinue
        if (!$rpcOpen -and !$p2pOpen -and !(Get-Process -Id $owner.ProcessId -ErrorAction SilentlyContinue)) { break }
        Start-Sleep -Milliseconds 500
    }
}
if (Get-NetTCPConnection -LocalPort $rpcPort,$p2pPort -State Listen -ErrorAction SilentlyContinue) {
    throw "V4 RPC/P2P ports $rpcPort/$p2pPort are still occupied."
}

Write-Output "Opening BTCN2 Core V4 without Tailscale; peer(s): $($peers -join ', ')"
$walletProcess = Start-Process -FilePath $qt -ArgumentList $argsList -PassThru
for ($i = 0; $i -lt 120; ++$i) {
    if ($walletProcess.HasExited) {
        throw "Qt exited with code $($walletProcess.ExitCode). See $dataDir\dna-private-testnet\debug.log"
    }
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $height = & $cli -regtest '-dnaprivatetestnet=1' "-datadir=$dataDir" "-rpcport=$rpcPort" getblockcount 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $oldPreference }
    if ($code -eq 0) {
        Write-Output "Ready profile=$profile height=$height pid=$($walletProcess.Id) p2p=$localBind`:$p2pPort"
        return
    }
    Start-Sleep -Milliseconds 500
}
throw "Qt RPC did not become ready. See $dataDir\dna-private-testnet\debug.log"
