# Copyright (c) 2026 BTC Native2 contributors
param(
    [Parameter(Mandatory=$true)][string]$PackageDir,
    [Parameter(Mandatory=$true)][string]$OutputDir
)
$ErrorActionPreference = 'Stop'
$PackageDir = (Resolve-Path -LiteralPath $PackageDir).Path
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
if (Test-Path -LiteralPath $OutputDir) { throw 'Output directory must not exist.' }
$source = Split-Path $PSScriptRoot -Parent
$csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$automation = Join-Path $env:WINDIR 'Microsoft.NET\assembly\GAC_MSIL\System.Management.Automation\v4.0_3.0.0.0__31bf3856ad364e35\System.Management.Automation.dll'
foreach ($file in @($csc,$automation,(Join-Path $PackageDir 'bin\btcnative2d.exe'),(Join-Path $PackageDir 'bin\bitcoin-cli.exe'))) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing input: $file" }
}
New-Item -ItemType Directory -Path $OutputDir,(Join-Path $OutputDir 'bin') | Out-Null
& $csc /nologo /target:winexe /platform:x64 /optimize+ /debug- "/reference:$automation" "/out:$OutputDir\ComputeWorker.exe" "$PSScriptRoot\ComputeWorker.cs"
if ($LASTEXITCODE -ne 0) { throw 'ComputeWorker build failed.' }
Copy-Item -LiteralPath "$PackageDir\bin\btcnative2d.exe" -Destination "$OutputDir\bin\LedgerWorker.exe"
Copy-Item -LiteralPath "$PackageDir\bin\bitcoin-cli.exe" -Destination "$OutputDir\bin\bitcoin-cli.exe"
foreach ($name in @('tor','THIRD_PARTY_LICENSES','COPYING','bootstrap-peers.txt','btcn2-mesh-config.json')) {
    Copy-Item -LiteralPath (Join-Path $PackageDir $name) -Destination $OutputDir -Recurse
}
# Re-prepare from the input copy so legacy portable packages also receive the fix.
$torOutput = Join-Path $OutputDir 'tor\tor.exe'
$torTemporary = Join-Path $OutputDir 'tor\tor-utf8.exe'
& (Join-Path $source 'prepare-tor-utf8.ps1') -InputPath (Join-Path $PackageDir 'tor\tor.exe') -OutputPath $torTemporary
Move-Item -LiteralPath $torTemporary -Destination $torOutput -Force
foreach ($name in @('miner-ui-v4-controller.ps1','miner-ui-v4-worker.ps1','btcn2-mesh.ps1','miner-ui-v4-firewall.ps1')) {
    Copy-Item -LiteralPath (Join-Path $source $name) -Destination $OutputDir
}
Copy-Item -LiteralPath "$PSScriptRoot\Manage-Background.ps1","$PSScriptRoot\README-BACKGROUND.md" -Destination $OutputDir
if ((Get-FileHash "$PackageDir\bin\btcnative2d.exe").Hash -ne (Get-FileHash "$OutputDir\bin\LedgerWorker.exe").Hash) { throw 'Node hash mismatch.' }
$manifest = Get-ChildItem -LiteralPath $OutputDir -Recurse -File | Sort-Object FullName | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(),$_.FullName.Substring($OutputDir.Length+1).Replace('\','/')
}
$manifest | Set-Content -LiteralPath "$OutputDir\SHA256SUMS.txt" -Encoding Ascii
Write-Output $OutputDir
