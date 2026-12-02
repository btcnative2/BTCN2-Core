# Package matching V4 Release Qt and node binaries for the two-PC Tailscale test.
param([string]$OutputDir = '')
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$sourceBin = Join-Path $env:LOCALAPPDATA 'BTCNative2\qt-release\bin'
if (!$OutputDir) { $OutputDir = Join-Path $repo 'dist' }
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
$name = 'BTCNative2-Qt-V4-Tailscale-2PC-Windows-x64-' + (Get-Date -Format 'yyyyMMdd-HHmmss')
$stage = Join-Path $OutputDir $name
$zip = Join-Path $OutputDir ($name + '.zip')
if (Test-Path -LiteralPath $stage) { throw "Stage already exists: $stage" }
if (Test-Path -LiteralPath $zip) { throw "ZIP already exists: $zip" }
foreach ($file in @('btcnative2-qt.exe','btcnative2d.exe','bitcoin-cli.exe')) {
    if (!(Test-Path -LiteralPath (Join-Path $sourceBin $file) -PathType Leaf)) {
        throw "Missing V4 Release binary: $file"
    }
}
New-Item -ItemType Directory -Path (Join-Path $stage 'bin') -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $sourceBin 'btcnative2-qt.exe') -Destination $stage
foreach ($file in @('btcnative2d.exe','bitcoin-cli.exe','bitcoin-wallet.exe')) {
    $source = Join-Path $sourceBin $file
    if (Test-Path -LiteralPath $source -PathType Leaf) {
        Copy-Item -LiteralPath $source -Destination (Join-Path $stage 'bin')
    }
}
foreach ($dll in @(Get-ChildItem -LiteralPath $sourceBin -Filter '*.dll' -File)) {
    Copy-Item -LiteralPath $dll.FullName -Destination $stage
    Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $stage 'bin')
}
foreach ($folder in @('platforms','styles','imageformats','networkinformation','tls','generic')) {
    $source = Join-Path $sourceBin $folder
    if (Test-Path -LiteralPath $source -PathType Container) {
        Copy-Item -LiteralPath $source -Destination $stage -Recurse
    }
}
if (!(Test-Path -LiteralPath (Join-Path $stage 'platforms\qwindows.dll') -PathType Leaf)) {
    throw 'Qt platform plugin qwindows.dll missing.'
}
$qtConf = Join-Path $sourceBin 'qt.conf'
if (Test-Path -LiteralPath $qtConf -PathType Leaf) { Copy-Item -LiteralPath $qtConf -Destination $stage }
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path -LiteralPath $vswhere) {
    $vsRoot = (& $vswhere -latest -products '*' -property installationPath | Select-Object -First 1).Trim()
    $crt = @(Get-ChildItem (Join-Path $vsRoot 'VC\Redist\MSVC') -Directory |
        Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC145.CRT' } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Container } | Select-Object -First 1)
    if ($crt.Count -gt 0) {
        foreach ($dll in @(Get-ChildItem -LiteralPath $crt[0] -Filter '*.dll' -File)) {
            Copy-Item -LiteralPath $dll.FullName -Destination $stage -Force
            Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $stage 'bin') -Force
        }
    }
}
foreach ($name in @('Start-V4-Tailscale-A.ps1','Start-V4-Tailscale-A-Qt.ps1','Start-V4-Tailscale-B-Qt.ps1',
    'Configure-V4-Tailscale-Firewall.ps1','Test-V4-Tailscale-P2P.ps1')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $stage
}
Copy-Item -LiteralPath (Join-Path $repo 'contrib\dna\BTCN2-V4.ps1') -Destination $stage
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README-QT-V4-TAILSCALE.md') -Destination (Join-Path $stage 'README.md')
Copy-Item -LiteralPath (Join-Path $repo 'COPYING') -Destination $stage
$cmds = @{
    'Start-V4-Tailscale-A.cmd' = 'Start-V4-Tailscale-A.ps1'
    'Start-V4-Tailscale-A-Qt.cmd' = 'Start-V4-Tailscale-A-Qt.ps1'
    'Start-V4-Tailscale-B-Qt.cmd' = 'Start-V4-Tailscale-B-Qt.ps1'
}
foreach ($entry in $cmds.GetEnumerator()) {
    $content = '@echo off' + [Environment]::NewLine +
        'powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0' + $entry.Value + '"' + [Environment]::NewLine +
        'if errorlevel 1 pause' + [Environment]::NewLine +
        'exit /b %errorlevel%' + [Environment]::NewLine
    [IO.File]::WriteAllText((Join-Path $stage $entry.Key), $content, [Text.Encoding]::ASCII)
}
foreach ($binary in @((Join-Path $stage 'btcnative2-qt.exe'),(Join-Path $stage 'bin\btcnative2d.exe'))) {
    $bytes = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($binary))
    if ($bytes -match '(?i)(?:MSVCP140\w*D|VCRUNTIME140\w*D|ucrtbased|concrt140D)\.dll') {
        throw "Debug CRT dependency in $binary"
    }
}
$hashLines = @(Get-ChildItem -LiteralPath $stage -Recurse -File |
    Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | Sort-Object FullName |
    ForEach-Object {
        $relative = $_.FullName.Substring($stage.Length + 1).Replace('\','/')
        "$(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256 | Select-Object -ExpandProperty Hash)  $relative"
    })
[IO.File]::WriteAllLines((Join-Path $stage 'SHA256SUMS.txt'), $hashLines, [Text.Encoding]::ASCII)
Compress-Archive -LiteralPath $stage -DestinationPath $zip -CompressionLevel Optimal
[pscustomobject]@{ ZIP = $zip; SHA256 = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash;
    Size = (Get-Item -LiteralPath $zip).Length; Stage = $stage } | Format-List
