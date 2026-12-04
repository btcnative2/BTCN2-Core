# Copyright (c) 2026 BTC Native2 contributors
# Prepare a distribution copy; never edit the upstream or an installed Tor binary.
param(
    [Parameter(Mandatory = $true)][string]$InputPath,
    [Parameter(Mandatory = $true)][string]$OutputPath,
    [string]$ManifestTool = ''
)
$ErrorActionPreference = 'Stop'
# Build shells can inherit PowerShell 7 module paths while invoking Windows PowerShell 5.1.
Import-Module (Join-Path $PSHOME 'Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1') -ErrorAction Stop
$InputPath = (Resolve-Path -LiteralPath $InputPath).Path
$OutputPath = [IO.Path]::GetFullPath($OutputPath)
if (Test-Path -LiteralPath $OutputPath) { throw 'Tor output must not already exist.' }
if ((Get-AuthenticodeSignature -LiteralPath $InputPath).Status -ne 'NotSigned') {
    throw 'Do not modify a signed Tor binary. Build an unsigned distribution copy first.'
}
if (!$ManifestTool) {
    $command = Get-Command mt.exe -ErrorAction SilentlyContinue
    if ($command) { $ManifestTool = $command.Source }
    else {
        $ManifestTool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\mt.exe" |
            Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
    }
}
if (!$ManifestTool -or !(Test-Path -LiteralPath $ManifestTool)) { throw 'Windows SDK mt.exe is required.' }
if (!('BTCN2.TorManifestResource' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace BTCN2 {
    public static class TorManifestResource {
        [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
        static extern IntPtr LoadLibraryExW(string path, IntPtr file, uint flags);
        [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
        static extern IntPtr FindResourceW(IntPtr module, IntPtr name, IntPtr type);
        [DllImport("kernel32.dll")] static extern bool FreeLibrary(IntPtr module);
        public static bool Exists(string path) {
            IntPtr module = LoadLibraryExW(path, IntPtr.Zero, 0x22);
            if (module == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
            try {
                if (FindResourceW(module, new IntPtr(1), new IntPtr(24)) != IntPtr.Zero) return true;
                int error = Marshal.GetLastWin32Error();
                if (error == 1812 || error == 1813 || error == 1814) return false;
                throw new System.ComponentModel.Win32Exception(error);
            } finally { FreeLibrary(module); }
        }
    }
}
'@
}
$temporary = Join-Path ([IO.Path]::GetTempPath()) ('btcn2-tor-manifest-' + [Guid]::NewGuid().ToString('N') + '.xml')
try {
    if ([BTCN2.TorManifestResource]::Exists($InputPath)) {
        & $ManifestTool -nologo "-inputresource:$InputPath;#1" "-out:$temporary"
        if ($LASTEXITCODE -ne 0) { throw 'Cannot read the existing Tor manifest.' }
        $manifest = [xml][IO.File]::ReadAllText($temporary)
        $assembly = $manifest.DocumentElement
        $application = $assembly.SelectSingleNode('*[local-name()="application"]')
        if (!$application) { $application = $manifest.CreateElement('application', 'urn:schemas-microsoft-com:asm.v3'); [void]$assembly.AppendChild($application) }
        $settings = $application.SelectSingleNode('*[local-name()="windowsSettings"]')
        if (!$settings) { $settings = $manifest.CreateElement('windowsSettings', 'urn:schemas-microsoft-com:asm.v3'); [void]$application.AppendChild($settings) }
        $codePage = $settings.SelectSingleNode('*[local-name()="activeCodePage"]')
        if (!$codePage) { $codePage = $manifest.CreateElement('activeCodePage', 'http://schemas.microsoft.com/SMI/2019/WindowsSettings'); [void]$settings.AppendChild($codePage) }
        $codePage.InnerText = 'UTF-8'
        $manifest.Save($temporary)
    } else {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'tor-utf8.manifest') -Destination $temporary
    }
    New-Item -ItemType Directory -Path (Split-Path $OutputPath -Parent) -Force | Out-Null
    Copy-Item -LiteralPath $InputPath -Destination $OutputPath
    & $ManifestTool -nologo -manifest $temporary "-outputresource:$OutputPath;#1"
    if ($LASTEXITCODE -ne 0) { throw 'Cannot enable UTF-8 in the bundled Tor manifest.' }
} finally {
    Remove-Item -LiteralPath $temporary -Force -ErrorAction SilentlyContinue
}
