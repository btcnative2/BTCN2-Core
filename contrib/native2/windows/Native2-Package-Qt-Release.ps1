# Copyright (c) 2026 BTC Native2 contributors
# Package the Release Qt wallet and its deployed Qt runtime as a portable ZIP.
param([string]$OutputDir = '', [string]$V3BootstrapPeersFile = '', [string]$TorDir = '')

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
if (!$TorDir) { $TorDir = Join-Path $repo '..\BTCN2-V4.1-data\tor-runtime-16.0.3' }
$TorDir = [IO.Path]::GetFullPath($TorDir)
if ($V3BootstrapPeersFile) {
    . (Join-Path $repo 'contrib\dna\v3-open-peers.ps1')
    $null = @(Get-V3OpenPeerArguments -PeerFile $V3BootstrapPeersFile)
}
$sourceBin = Join-Path $env:LOCALAPPDATA 'BTCNative2\qt-release\bin'
if (!(Test-Path -LiteralPath (Join-Path $sourceBin 'btcnative2-qt.exe') -PathType Leaf)) {
    throw 'Release Qt wallet is missing. Run Native2-Build-Qt-Release.cmd first.'
}
if (!$OutputDir) { $OutputDir = Join-Path $repo 'dist' }
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
$name = 'BTCNative2-Qt-Preview-Windows-x64-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
$stage = Join-Path $OutputDir $name
$zip = Join-Path $OutputDir ($name + '.zip')
if ((Test-Path -LiteralPath $stage) -or (Test-Path -LiteralPath $zip)) {
    throw 'Package output already exists; rerun after one second.'
}
New-Item -ItemType Directory -Path $stage | Out-Null
$torExe = Join-Path $TorDir 'tor\tor.exe'
foreach ($required in @($torExe, (Join-Path $TorDir 'data\geoip'), (Join-Path $TorDir 'data\geoip6'))) {
    if (!(Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing Tor runtime file: $required" }
}
New-Item -ItemType Directory -Path (Join-Path $stage 'tor') | Out-Null
Copy-Item -LiteralPath $torExe -Destination (Join-Path $stage 'tor')
Copy-Item -LiteralPath (Join-Path $TorDir 'data') -Destination (Join-Path $stage 'tor') -Recurse
Copy-Item -LiteralPath (Join-Path $TorDir 'docs') -Destination (Join-Path $stage 'tor') -Recurse

$executables = @('btcnative2-qt.exe', 'btcnative2d.exe', 'bitcoin-cli.exe', 'bitcoin-wallet.exe')
foreach ($file in $executables) {
    $source = Join-Path $sourceBin $file
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing Release executable: $file" }
    Copy-Item -LiteralPath $source -Destination $stage
}
$dlls = Get-ChildItem -LiteralPath $sourceBin -File -Filter '*.dll'
if ($dlls.Count -eq 0) { throw 'No deployed DLLs found beside the Release wallet.' }
foreach ($file in $dlls) { Copy-Item -LiteralPath $file.FullName -Destination $stage }
foreach ($folder in @('platforms', 'styles', 'imageformats', 'networkinformation', 'tls', 'generic')) {
    $source = Join-Path $sourceBin $folder
    if (Test-Path -LiteralPath $source -PathType Container) {
        Copy-Item -LiteralPath $source -Destination $stage -Recurse
    }
}
if (!(Test-Path -LiteralPath (Join-Path $stage 'platforms\qwindows.dll') -PathType Leaf)) {
    throw 'Qt Windows platform plugin qwindows.dll is missing.'
}
foreach ($debugDll in @('Qt6Cored.dll', 'vcruntime140d.dll', 'msvcp140d.dll')) {
    if (Test-Path -LiteralPath (Join-Path $stage $debugDll)) {
        throw "Debug runtime leaked into Release package: $debugDll"
    }
}
$qtConf = Join-Path $sourceBin 'qt.conf'
if (Test-Path -LiteralPath $qtConf -PathType Leaf) { Copy-Item -LiteralPath $qtConf -Destination $stage }
$redist = Join-Path $sourceBin 'vc_redist.x64.exe'
if (Test-Path -LiteralPath $redist -PathType Leaf) { Copy-Item -LiteralPath $redist -Destination $stage }
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Native2-Start-V3-Testnet.cmd') -Destination $stage
foreach ($file in @('Native2-Start-V3-Remote-Testnet.cmd', 'Native2-Start-V3-Remote-Testnet.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $stage
}
foreach ($file in @('Native2-Start-V3-Open-Testnet.cmd', 'Native2-Start-V3-Open-Testnet.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $stage
}
Copy-Item -LiteralPath (Join-Path $repo 'contrib\dna\v3-open-peers.ps1') -Destination $stage
$peerSource = if ($V3BootstrapPeersFile) { $V3BootstrapPeersFile } else {
    Join-Path $repo 'contrib\dna\v3-open-peers.example.txt'
}
Copy-Item -LiteralPath $peerSource -Destination (Join-Path $stage 'v3-open-peers.txt')
Copy-Item -LiteralPath (Join-Path $repo 'contrib\dna\Test-V3-Open-P2P.ps1') -Destination $stage
Copy-Item -LiteralPath (Join-Path $repo 'contrib\dna\Configure-V3-Open-Firewall.ps1') -Destination $stage
foreach ($file in @('Configure-V3-P2P-VPN.ps1', 'Test-V3-P2P.ps1')) {
    Copy-Item -LiteralPath (Join-Path (Join-Path $repo 'contrib\dna') $file) -Destination $stage
}
Copy-Item -LiteralPath (Join-Path $repo 'docs\dna-chain\13-p2p-cross-network.md') `
    -Destination (Join-Path $stage 'P2P-CROSS-NETWORK.md')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README-QT-PREVIEW.md') -Destination (Join-Path $stage 'README.md')
Copy-Item -LiteralPath (Join-Path $repo 'COPYING') -Destination $stage

$exeHash = (Get-FileHash -LiteralPath (Join-Path $stage 'btcnative2-qt.exe') -Algorithm SHA256).Hash
$hashLines = @(Get-ChildItem $stage -Recurse -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } |
    Sort-Object FullName | ForEach-Object {
        $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        $relative = $_.FullName.Substring($stage.Length + 1).Replace('\','/')
        "$hash  $relative"
    })
[IO.File]::WriteAllLines((Join-Path $stage 'SHA256SUMS.txt'), $hashLines, [Text.Encoding]::ASCII)
Compress-Archive -LiteralPath $stage -DestinationPath $zip -CompressionLevel Optimal
$zipHash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
[pscustomobject]@{
    executable = (Join-Path $stage 'btcnative2-qt.exe')
    zip = $zip
    zip_mb = [math]::Round((Get-Item -LiteralPath $zip).Length / 1MB, 2)
    executable_sha256 = $exeHash
    zip_sha256 = $zipHash
} | Format-List
