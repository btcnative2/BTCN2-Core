# Copyright (c) 2026 BTC Native2 contributors
# Build a self-contained Windows ZIP of the isolated V3 same-attempt CPU miner.
param(
    [string]$OutputDir = '',
    [string]$SourceBin = '',
    [ValidateSet('Local', 'Open')][string]$NetworkMode = 'Local',
    [string]$BootstrapPeersFile = '',
    [ValidatePattern('^(-[A-Za-z0-9]+)*$')][string]$PackageSuffix = '',
    [switch]$FirstSeedNode
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if ($NetworkMode -eq 'Open') {
    if (!$BootstrapPeersFile -and !$FirstSeedNode) {
        throw 'Provide -BootstrapPeersFile with a verified public V3 node, or -FirstSeedNode for the first public node.'
    }
    . (Join-Path $PSScriptRoot 'v3-open-peers.ps1')
    if ($BootstrapPeersFile) {
        $null = @(Get-V3OpenPeerArguments -PeerFile $BootstrapPeersFile)
    }
} elseif ($BootstrapPeersFile -or $FirstSeedNode) {
    throw 'Bootstrap peers and -FirstSeedNode require -NetworkMode Open.'
}
if (!$SourceBin) { $SourceBin = Join-Path $repo 'build-dna-wallet-release\bin' }
$sourceBin = [IO.Path]::GetFullPath($SourceBin)
$packageName = if ($NetworkMode -eq 'Open') { 'BTCN2-Solo-Miner-V3-Open-Windows-x64' } else { 'BTCN2-Solo-Miner-V3-Windows-x64' }
$packageName += $PackageSuffix
if (!$OutputDir) { $OutputDir = Join-Path $repo 'dist' }
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
$stage = Join-Path $OutputDir $packageName
$zip = Join-Path $OutputDir "$packageName.zip"

$binaries = @('bitcoin-cli.exe', 'btcnative2d.exe', 'event_core.dll', 'event_extra.dll', 'sqlite3.dll')
$scripts = @('miner-ui.ps1', 'miner-ui-controller.ps1', 'miner-ui-v3-worker.ps1', 'miner-ui-launch.ps1')
if ($NetworkMode -eq 'Open') { $scripts += 'v3-open-peers.ps1' }
$daemonName = if (Test-Path -LiteralPath (Join-Path $sourceBin 'bitcoind-v3.exe') -PathType Leaf) { 'bitcoind-v3.exe' } else { 'btcnative2d.exe' }
foreach ($file in $binaries) {
    $sourceFile = if ($file -eq 'btcnative2d.exe') { $daemonName } else { $file }
    if (!(Test-Path -LiteralPath (Join-Path $sourceBin $sourceFile) -PathType Leaf)) {
        throw "Missing wallet-enabled V3 build artifact: $sourceFile. Build the wallet-enabled V3 binary first."
    }
}

# Reject development binaries that require non-redistributable MSVC Debug CRT.
foreach ($file in @($daemonName, 'bitcoin-cli.exe')) {
    $exeBytes = [IO.File]::ReadAllBytes((Join-Path $sourceBin $file))
    $exeText = [Text.Encoding]::ASCII.GetString($exeBytes)
    if ($exeText -match '(?i)(?:MSVCP140\w*D|VCRUNTIME140\w*D|ucrtbased|concrt140D)\.dll') {
        throw "Refusing to package Debug CRT binary $file. Run build-windows-wallet-release.cmd first."
    }
}

# Ship the legally redistributable Release VC runtime beside bitcoind and CLI.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio vswhere.exe is required to locate redistributable Release runtime DLLs.' }
$vsRoot = (& $vswhere -latest -products '*' -property installationPath | Select-Object -First 1).Trim()
$crtFolders = @(Get-ChildItem (Join-Path $vsRoot 'VC\Redist\MSVC') -Directory |
    Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC145.CRT' } |
    Where-Object { Test-Path -LiteralPath $_ -PathType Container })
if (!$crtFolders) { throw 'Microsoft VC Release CRT redist directory is missing.' }
$crtDlls = @(Get-ChildItem -LiteralPath $crtFolders[0] -Filter '*.dll' -File)
if (!$crtDlls) { throw 'Release CRT DLLs are missing.' }
foreach ($file in $scripts) {
    if (!(Test-Path -LiteralPath (Join-Path $PSScriptRoot $file) -PathType Leaf)) {
        throw "Missing miner script: $file"
    }
}

New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $stage 'bin') -Force | Out-Null
foreach ($file in $binaries) {
    $sourceFile = if ($file -eq 'btcnative2d.exe') { $daemonName } else { $file }
    Copy-Item -LiteralPath (Join-Path $sourceBin $sourceFile) -Destination (Join-Path (Join-Path $stage 'bin') $file)
}
foreach ($dll in $crtDlls) { Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $stage 'bin') }
foreach ($file in $scripts) {
    $source = Join-Path $PSScriptRoot $file
    $destination = Join-Path $stage $file
    # UTF-8 BOM is required for Windows PowerShell 5.1 on ANSI-codepage machines.
    $content = [IO.File]::ReadAllText($source, [Text.Encoding]::UTF8)
    [IO.File]::WriteAllText($destination, $content, [Text.UTF8Encoding]::new($true))
}
foreach ($file in @('Configure-V3-P2P-VPN.ps1', 'Test-V3-P2P.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $stage
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'BTCN2-Miner-UI.cmd') `
    -Destination (Join-Path $stage 'BTCN2-Solo-Miner.cmd')
& (Join-Path $PSScriptRoot 'build-windows-solo-miner-launcher.ps1') `
    -OutputPath (Join-Path $stage 'BTCN2-Solo-Miner.exe') | Out-Null
$readmeName = if ($NetworkMode -eq 'Open') { 'README-SOLO-MINER-OPEN-EN.md' } else { 'README-SOLO-MINER-EN.md' }
Copy-Item -LiteralPath (Join-Path $PSScriptRoot $readmeName) `
    -Destination (Join-Path $stage 'README.md')
if ($NetworkMode -eq 'Open') {
    $edition = [ordered]@{ rpc_port = 39443; p2p_port = 39444; data_name = 'solo-miner-v3-open'; network_mode = 'open-testnet'; first_seed_node = [bool]$FirstSeedNode }
    if ($BootstrapPeersFile) {
        Copy-Item -LiteralPath $BootstrapPeersFile -Destination (Join-Path $stage 'v3-open-peers.txt')
    } else {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'v3-open-peers.example.txt') -Destination (Join-Path $stage 'v3-open-peers.txt')
    }
    $edition | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $stage 'miner-edition.json') -Encoding UTF8
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Test-V3-Open-P2P.ps1') -Destination $stage
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Configure-V3-Open-Firewall.ps1') -Destination $stage
} else {
    # Local V3 uses an isolated regtest node and data directory.
    $edition = [ordered]@{ rpc_port = 30271; p2p_port = 30272; data_name = 'solo-miner-v3-en' }
    $edition | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $stage 'miner-edition.json') -Encoding UTF8
}
Copy-Item -LiteralPath (Join-Path $repo 'COPYING') -Destination $stage

Compress-Archive -LiteralPath $stage -DestinationPath $zip -CompressionLevel Optimal -Force
$archiveHash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
[pscustomobject]@{
    zip = $zip
    size_mb = [math]::Round((Get-Item $zip).Length / 1MB, 2)
    sha256 = $archiveHash
    launcher = (Join-Path $stage 'BTCN2-Solo-Miner.exe')
} | Format-List
