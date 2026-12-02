# Copyright (c) 2026 BTC Native2 contributors
# Real Windows/Tor integration checks. Existing Tor processes are preserved.
# Scratch data is retained for inspection; no existing runtime directory is used.
param(
    [Parameter(Mandatory = $true)][string]$PackageDir,
    [string]$ScratchDir = ''
)
$ErrorActionPreference = 'Stop'
$Stage = (Resolve-Path -LiteralPath $PackageDir).Path
foreach ($File in @('miner-ui-v4-controller.ps1','tor\tor.exe')) {
    if (!(Test-Path -LiteralPath (Join-Path $Stage $File) -PathType Leaf)) { throw "Missing package file: $File" }
}
if (!$ScratchDir) { $ScratchDir = Join-Path ([IO.Path]::GetTempPath()) ('btcn2-tor-tests-' + [Guid]::NewGuid().ToString('N')) }
$Root = [IO.Path]::GetFullPath($ScratchDir)
if (Test-Path -LiteralPath $Root) { throw 'Choose a new, nonexistent scratch directory.' }
New-Item -ItemType Directory -Path $Root | Out-Null
$Text = [IO.File]::ReadAllText((Join-Path $Stage 'miner-ui-v4-controller.ps1'))
$Prefix = $Text.Substring(0, $Text.IndexOf('function Invoke-Rpc(')).Replace('$PSScriptRoot', ("'" + $Stage.Replace("'", "''") + "'"))
$Loader = [scriptblock]::Create($Prefix)
$DefaultBlocker = $null
try {
    $DefaultBlocker = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 39060)
    $DefaultBlocker.Server.ExclusiveAddressUse = $true
    $DefaultBlocker.Start()
} catch [Net.Sockets.SocketException] {
    if ($DefaultBlocker) { $DefaultBlocker.Stop() }
    $DefaultBlocker = $null
}
$Before = @(Get-NetTCPConnection -LocalPort 39060,39061 -State Listen -ErrorAction SilentlyContinue | Sort-Object LocalPort | Select-Object LocalPort,OwningProcess)
$Created = @()
$Blocker = $null
$Results = [ordered]@{}
try {
    . $Loader -DataDir (Join-Path $Root 'A')
    if (!(Ensure-BundledTor)) { throw 'Tor A did not start' }
    $First = Get-Content $torPortsPath -Raw | ConvertFrom-Json
    $OwnerA = @(Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort $First.socks_port,$First.control_port -State Listen)
    $Created += [pscustomobject]@{ Id = $OwnerA[0].OwningProcess; State = (Join-Path $DataDir 'tor') }
    if ($First.socks_port -eq 39060 -or $First.control_port -eq 39061) { throw 'Did not avoid occupied default ports' }
    if (!(Test-OwnedBundledTor)) { throw 'New Tor ownership not recognized' }
    if (!(Ensure-BundledTor)) { throw 'Owned Tor not reused' }
    $OwnerAgain = @(Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort $First.socks_port,$First.control_port -State Listen)
    if ($OwnerAgain[0].OwningProcess -ne $OwnerA[0].OwningProcess) { throw 'Duplicate Tor spawned' }
    . $Loader -DataDir (Join-Path $Root 'A')
    if ($torSocksPort -ne $First.socks_port -or !(Test-OwnedBundledTor)) { throw 'Saved ports were not restored' }
    $SavedDataDir = $DataDir
    $DataDir += '-different'
    if (Test-OwnedBundledTor) { throw 'Another datadir was incorrectly trusted' }
    $DataDir = $SavedDataDir
    $Results.occupied_defaults = 'PASS'
    $Results.persist_and_reuse = 'PASS'
    $Results.reject_other_datadir = 'PASS'

    # Exercise the old XOR failure: only one of a preferred pair is occupied.
    $Blocker = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $Blocker.Server.ExclusiveAddressUse = $true
    $Blocker.Start()
    $BlockedPort = $Blocker.LocalEndpoint.Port
    $OtherProbe = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
    $OtherProbe.Start(); $FreeControl = $OtherProbe.LocalEndpoint.Port; $OtherProbe.Stop()
    $DataB = Join-Path $Root 'B'
    New-Item -ItemType Directory -Path $DataB -Force | Out-Null
    @{version=1;socks_port=$BlockedPort;control_port=$FreeControl} | ConvertTo-Json | Set-Content (Join-Path $DataB 'miner-ui-v4-tor-ports.json') -Encoding UTF8
    . $Loader -DataDir $DataB
    if (!(Ensure-BundledTor)) { throw 'Single occupied port was not handled' }
    $Second = Get-Content $torPortsPath -Raw | ConvertFrom-Json
    $OwnerB = @(Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort $Second.socks_port,$Second.control_port -State Listen)
    $Created += [pscustomobject]@{ Id = $OwnerB[0].OwningProcess; State = (Join-Path $DataDir 'tor') }
    if ($Second.socks_port -eq $BlockedPort -or $Second.socks_port -eq $First.socks_port) { throw 'Port collision not avoided' }
    $Results.single_busy_port = 'PASS'
    $Results.independent_datadirs = 'PASS'
    $After = @(Get-NetTCPConnection -LocalPort 39060,39061 -State Listen -ErrorAction SilentlyContinue | Sort-Object LocalPort | Select-Object LocalPort,OwningProcess)
    if (($Before | ConvertTo-Json -Compress) -ne ($After | ConvertTo-Json -Compress)) { throw 'Existing Tor ownership changed' }
    $Results.existing_tor_untouched = 'PASS'
    $Results.ports_a = @($First.socks_port,$First.control_port)
    $Results.ports_b = @($Second.socks_port,$Second.control_port)
    $Results | ConvertTo-Json | Set-Content (Join-Path $Root 'results.json') -Encoding UTF8
    $Results | ConvertTo-Json -Compress
} finally {
    if ($DefaultBlocker) { $DefaultBlocker.Stop() }
    if ($Blocker) { $Blocker.Stop() }
    foreach ($Item in $Created) {
        $Process = Get-CimInstance Win32_Process -Filter "ProcessId=$($Item.Id)"
        if ($Process -and $Process.CommandLine.Contains($Item.State)) { Stop-Process -Id $Item.Id }
    }
}
