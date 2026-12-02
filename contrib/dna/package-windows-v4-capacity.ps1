# Copyright (c) 2026 BTC Native2 contributors
param([string]$OutputDir = '', [string]$SourceBin = '')

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (!$SourceBin) { $SourceBin = Join-Path $repo 'build-dna-wallet-release\bin' }
if (!$OutputDir) { $OutputDir = Join-Path $repo 'dist' }
$SourceBin = [IO.Path]::GetFullPath($SourceBin)
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
$name = 'BTCN2-Capacity-V4-Regtest-Windows-x64-20261119'
$stage = Join-Path $OutputDir $name
$zip = Join-Path $OutputDir "$name.zip"

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio with redistributable MSVC Release CRT is required.' }
$vsRoot = (& $vswhere -latest -products '*' -property installationPath | Select-Object -First 1).Trim()
$crtFolders = @(Get-ChildItem (Join-Path $vsRoot 'VC\Redist\MSVC') -Directory |
    Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC145.CRT' } |
    Where-Object { Test-Path -LiteralPath $_ -PathType Container })
if (!$crtFolders) { throw 'Release CRT directory not found.' }
$crtDlls = @(Get-ChildItem -LiteralPath $crtFolders[0] -Filter '*.dll' -File)
if (!$crtDlls) { throw 'Release CRT DLLs missing.' }

$binaries = @('btcnative2d.exe', 'bitcoin-cli.exe', 'event_core.dll', 'event_extra.dll', 'sqlite3.dll')
foreach ($binary in $binaries) {
    $path = Join-Path $SourceBin $binary
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing $path" }
    if ($binary -like '*.exe') {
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
foreach ($crt in $crtDlls) { Copy-Item -LiteralPath $crt.FullName -Destination (Join-Path $stage 'bin') }

$scriptContent = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'BTCN2-V4.ps1'), [Text.Encoding]::UTF8)
[IO.File]::WriteAllText((Join-Path $stage 'BTCN2-V4.ps1'), $scriptContent, [Text.UTF8Encoding]::new($true))
foreach ($action in @('Start', 'Stop', 'Status', 'Address', 'Mine')) {
    $content = "@echo off`r`npowershell.exe -NoProfile -ExecutionPolicy Bypass -File `"%~dp0BTCN2-V4.ps1`" -Action $action %*`r`nexit /b %errorlevel%`r`n"
    [IO.File]::WriteAllText((Join-Path $stage "BTCN2-V4-$action.cmd"), $content, [Text.Encoding]::ASCII)
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README-CAPACITY-V4.md') -Destination (Join-Path $stage 'README.md')
Copy-Item -LiteralPath (Join-Path $repo 'COPYING') -Destination $stage

$hashLines = @(Get-ChildItem (Join-Path $stage 'bin') -File | Sort-Object Name | ForEach-Object {
    $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  bin/$($_.Name)"
})
[IO.File]::WriteAllLines((Join-Path $stage 'SHA256SUMS.txt'), $hashLines, [Text.Encoding]::ASCII)
Compress-Archive -LiteralPath $stage -DestinationPath $zip -CompressionLevel Optimal
[pscustomobject]@{ zip = $zip; size_mb = [math]::Round((Get-Item $zip).Length / 1MB, 2); sha256 = (Get-FileHash $zip -Algorithm SHA256).Hash; directory = $stage } | Format-List
