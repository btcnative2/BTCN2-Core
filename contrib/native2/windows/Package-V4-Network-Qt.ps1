param([Parameter(Mandatory=$true)][string]$BinaryDir,[string]$NetworkBinary,[Parameter(Mandatory=$true)][string]$OutputDir,[switch]$PublicPeersOnly,[string]$RuntimeDir='')
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $OutputDir){throw 'Package destination already exists.'}
$OutputDir=[IO.Path]::GetFullPath($OutputDir)
New-Item -ItemType Directory -Path (Join-Path $OutputDir 'app\bin') -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $BinaryDir 'btcnative2-qt.exe') -Destination (Join-Path $OutputDir 'app')
$copying=Join-Path $BinaryDir 'COPYING'
if(Test-Path -LiteralPath $copying -PathType Leaf){Copy-Item -LiteralPath $copying -Destination (Join-Path $OutputDir 'app')}
foreach($file in Get-ChildItem -LiteralPath $BinaryDir -Filter '*.dll' -File){Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $OutputDir 'app')}
foreach($name in @('platforms','styles','imageformats','networkinformation','tls','generic')){
    $folder=Join-Path $BinaryDir $name
    if(Test-Path -LiteralPath $folder){Copy-Item -LiteralPath $folder -Destination (Join-Path $OutputDir 'app') -Recurse}
}
Copy-Item -LiteralPath (Join-Path $BinaryDir 'bitcoin-cli.exe') -Destination (Join-Path $OutputDir 'app\bin')
if(!$RuntimeDir -and $env:VCToolsRedistDir){
    $candidate=Join-Path $env:VCToolsRedistDir 'x64\Microsoft.VC143.CRT'
    if(Test-Path -LiteralPath $candidate -PathType Container){$RuntimeDir=$candidate}
}
if(!$RuntimeDir){
    $roots=@(
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio'),
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio')
    ) | Where-Object {$_ -and (Test-Path -LiteralPath $_ -PathType Container)}
    $RuntimeDir=Get-ChildItem -LiteralPath $roots -Directory -Recurse -ErrorAction SilentlyContinue |
        Where-Object {$_.Name -eq 'Microsoft.VC143.CRT' -and $_.Parent.Name -eq 'x64'} |
        Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if(!(Test-Path -LiteralPath $RuntimeDir -PathType Container)){throw 'MSVC runtime directory was not found. Pass -RuntimeDir or set VCToolsRedistDir.'}
foreach($runtime in Get-ChildItem -LiteralPath $RuntimeDir -Filter '*.dll' -File) {
    Copy-Item -LiteralPath $runtime.FullName -Destination (Join-Path $OutputDir 'app')
    Copy-Item -LiteralPath $runtime.FullName -Destination (Join-Path $OutputDir 'app\bin')
}
foreach($dll in Get-ChildItem -LiteralPath $BinaryDir -Filter '*.dll' -File){Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $OutputDir 'app\bin')}
if($PublicPeersOnly){
    foreach($name in @('Start-V4-Public-Qt.ps1','btcn2-peers.txt')){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $OutputDir}
}else{
    if(!(Test-Path -LiteralPath $NetworkBinary -PathType Leaf)){throw 'Network binary is required for a mesh package.'}
    foreach($name in @('Start-V4-Network-Qt.ps1','btcn2-mesh-config.json','README-QT-NETWORK.md')){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $OutputDir}
    Copy-Item -LiteralPath $NetworkBinary -Destination (Join-Path $OutputDir 'btcn2-network.exe')
    $licenses=Join-Path $PSScriptRoot '..\tsnet\third-party-licenses'
    if(!(Test-Path -LiteralPath $licenses)){throw 'tsnet third-party licenses are missing.'}
    Copy-Item -LiteralPath $licenses -Destination $OutputDir -Recurse
}
$compiler=Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
& $compiler /nologo /target:winexe /optimize+ /reference:System.Windows.Forms.dll ('/out:'+(Join-Path $OutputDir 'BTCN2-Wallet-V4.exe')) (Join-Path $PSScriptRoot 'QtNetworkLauncher.cs')
if($LASTEXITCODE -ne 0){throw 'Wallet launcher compilation failed.'}
$manifest=Join-Path $OutputDir 'SHA256SUMS.txt'
Get-ChildItem -LiteralPath $OutputDir -Recurse -File |
    Where-Object { $_.FullName -ne $manifest } |
    ForEach-Object {
        $relative=$_.FullName.Substring($OutputDir.Length + 1).Replace('\','/')
        $hash=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$hash  $relative"
    } | Set-Content -LiteralPath $manifest -Encoding ascii
'PACKAGE_BUILT '+$OutputDir
