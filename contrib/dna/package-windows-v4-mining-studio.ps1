# Copyright (c) 2026 BTC Native2 contributors
param(
    [string]$OutputDir = '',
    [string]$SourceBin = '',
    [string]$TorDir = '',
    [string]$VCRedistDir = '',
    [switch]$StaticBinaries,
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9-]{0,63}$')][string]$ReleaseTag = 'Mainnet'
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (!$SourceBin) { $SourceBin = Join-Path $repo 'build-dna-wallet-release\bin' }
if (!$OutputDir) { $OutputDir = Join-Path $repo 'dist' }
$SourceBin = [IO.Path]::GetFullPath($SourceBin)
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
if (!$TorDir) { $TorDir = Join-Path $repo '..\BTCN2-V4.1-data\tor-runtime-16.0.3' }
$TorDir = [IO.Path]::GetFullPath($TorDir)
$name = "BTCN2-V4.1-MiningStudio-Windows-x64-20261130-$ReleaseTag"
$stage = Join-Path $OutputDir $name
$zip = Join-Path $OutputDir "$name.zip"

$binaries = @('btcnative2d.exe', 'bitcoin-cli.exe')
$runtimeDlls = $(if ($StaticBinaries) { @() } else { @('event_core.dll', 'event_extra.dll', 'sqlite3.dll') })
foreach ($binary in @($binaries + $runtimeDlls)) {
    $path = Join-Path $SourceBin $binary
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing $path" }
    if ($binary -like '*.exe' -or $binary -like '*.dll') {
        $bytes = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($path))
        if ($bytes -match '(?i)(?:MSVCP140\w*D|VCRUNTIME140\w*D|ucrtbased|concrt140D)\.dll') {
            throw "Debug CRT is forbidden for distribution: $path"
        }
    }
}

New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
if (Test-Path -LiteralPath $stage) { throw "Existing stage is protected: $stage" }
if (Test-Path -LiteralPath $zip) { throw "Existing ZIP is protected: $zip" }
New-Item -ItemType Directory -Path (Join-Path $stage 'bin') -Force | Out-Null
foreach ($binary in $binaries) { Copy-Item -LiteralPath (Join-Path $SourceBin $binary) -Destination (Join-Path $stage 'bin') }
foreach ($runtime in $runtimeDlls) { Copy-Item -LiteralPath (Join-Path $SourceBin $runtime) -Destination (Join-Path $stage 'bin') }
if (!$StaticBinaries) {
    if (!$VCRedistDir) { throw 'VCRedistDir is required for a portable Windows package.' }
    $VCRedistDir = [IO.Path]::GetFullPath($VCRedistDir)
    foreach ($runtime in @('msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')) {
        $runtimePath = Join-Path $VCRedistDir $runtime
        if (!(Test-Path -LiteralPath $runtimePath -PathType Leaf)) { throw "Missing VC runtime file: $runtimePath" }
        Copy-Item -LiteralPath $runtimePath -Destination (Join-Path $stage 'bin')
    }
}
$torExe = Join-Path $TorDir 'tor\tor.exe'
foreach ($required in @($torExe, (Join-Path $TorDir 'data\geoip'), (Join-Path $TorDir 'data\geoip6'))) {
    if (!(Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing Tor runtime file: $required" }
}
New-Item -ItemType Directory -Path (Join-Path $stage 'tor') -Force | Out-Null
& (Join-Path $PSScriptRoot 'prepare-tor-utf8.ps1') -InputPath $torExe -OutputPath (Join-Path $stage 'tor\tor.exe')
Copy-Item -LiteralPath (Join-Path $TorDir 'data') -Destination (Join-Path $stage 'tor') -Recurse
Copy-Item -LiteralPath (Join-Path $TorDir 'docs') -Destination (Join-Path $stage 'tor') -Recurse

$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$launcherSrc = Join-Path $PSScriptRoot 'BTCN2-Capacity-V4-Launcher.cs'
$icon = Join-Path $repo 'src\qt\res\icons\btcnative2.ico'
foreach ($required in @($compiler, $launcherSrc, $icon)) {
    if (!(Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing GUI EXE dependency: $required" }
}
$launcherOut = Join-Path $stage 'BTCN2-Mining-Studio-V4.exe'
& $compiler /nologo /target:winexe /platform:x64 "/out:$launcherOut" "/win32icon:$icon" '/reference:System.Windows.Forms.dll' $launcherSrc
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $launcherOut -PathType Leaf)) {
    throw "V4 mining GUI EXE compilation failed ($LASTEXITCODE)."
}

foreach ($file in @('miner-ui-v4.ps1','miner-ui-v4-launch.ps1',
    'miner-ui-v4-controller.ps1','miner-ui-v4-worker.ps1','miner-ui-v4-auto-node.ps1',
    'miner-ui-v4-firewall.ps1','bootstrap-peers.txt',
    'btcn2-mesh.ps1','btcn2-mesh-config.json',
    'Test-V4-Remote-Peer.ps1')) {
    $source = Join-Path $PSScriptRoot $file
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing GUI script: $source" }
    $destination = Join-Path $stage $file
    if ([IO.Path]::GetExtension($source) -ieq '.ps1') {
        $content = [IO.File]::ReadAllText($source, [Text.Encoding]::UTF8)
        [IO.File]::WriteAllText($destination, $content, [Text.UTF8Encoding]::new($true))
    } else {
        Copy-Item -LiteralPath $source -Destination $destination
    }
}
$fallback = "@echo off`r`npowershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File `"%~dp0miner-ui-v4-launch.ps1`" %*`r`nexit /b %errorlevel%`r`n"
[IO.File]::WriteAllText((Join-Path $stage 'BTCN2-Mining-Studio-V4.cmd'), $fallback, [Text.Encoding]::ASCII)
$peerCheck = "@echo off`r`npowershell.exe -NoProfile -ExecutionPolicy Bypass -File `"%~dp0Test-V4-Remote-Peer.ps1`" %*`r`nexit /b %errorlevel%`r`n"
[IO.File]::WriteAllText((Join-Path $stage 'BTCN2-V4-Peer-Check.cmd'), $peerCheck, [Text.Encoding]::ASCII)

$scriptContent = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'BTCN2-V4.ps1'), [Text.Encoding]::UTF8)
[IO.File]::WriteAllText((Join-Path $stage 'BTCN2-V4.ps1'), $scriptContent, [Text.UTF8Encoding]::new($true))
foreach ($action in @('Start', 'Stop', 'Status', 'Address', 'Mine')) {
    $content = "@echo off`r`npowershell.exe -NoProfile -ExecutionPolicy Bypass -File `"%~dp0BTCN2-V4.ps1`" -Action $action %*`r`nexit /b %errorlevel%`r`n"
    [IO.File]::WriteAllText((Join-Path $stage "BTCN2-V4-$action.cmd"), $content, [Text.Encoding]::ASCII)
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README-CAPACITY-V4.md') -Destination (Join-Path $stage 'README.md')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README-V4-AUTO-MESH.md') -Destination (Join-Path $stage 'README-AUTO-MESH.md')
Copy-Item -LiteralPath (Join-Path $repo 'COPYING') -Destination $stage

$hashLines = @(Get-ChildItem $stage -Recurse -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } |
    Sort-Object FullName | ForEach-Object {
    $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $relative = $_.FullName.Substring($stage.Length + 1).Replace('\','/')
    "$hash  $relative"
})
[IO.File]::WriteAllLines((Join-Path $stage 'SHA256SUMS.txt'), $hashLines, [Text.Encoding]::ASCII)
Compress-Archive -LiteralPath $stage -DestinationPath $zip -CompressionLevel Optimal
$oneFileProject = Join-Path $PSScriptRoot 'onefile-mining-studio\BTCN2-Mining-Studio-OneFile.csproj'
$oneFileOutput = Join-Path $OutputDir 'onefile-publish'
if (!(Test-Path -LiteralPath $oneFileProject -PathType Leaf)) { throw "Missing one-file project: $oneFileProject" }
& dotnet publish $oneFileProject -c Release -r win-x64 --self-contained true `
    -p:BTCN2MiningPayloadZip=$zip -o $oneFileOutput
if ($LASTEXITCODE -ne 0) { throw "Mining Studio one-file publish failed ($LASTEXITCODE)." }
$oneFileExe = Join-Path $OutputDir 'BTCN2-Mining-Studio-V4.exe'
Copy-Item -LiteralPath (Join-Path $oneFileOutput 'BTCN2-Mining-Studio-V4.exe') -Destination $oneFileExe -Force
[pscustomobject]@{
    exe = $oneFileExe
    exe_size_mb = [math]::Round((Get-Item $oneFileExe).Length / 1MB, 2)
    exe_sha256 = (Get-FileHash $oneFileExe -Algorithm SHA256).Hash
    zip = $zip
    directory = $stage
} | Format-List
