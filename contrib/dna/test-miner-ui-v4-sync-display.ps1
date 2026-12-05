# Copyright (c) 2026 BTC Native2 contributors
# Exercise the real display formatter without starting the node or mining.
$ErrorActionPreference = 'Stop'
$path = Join-Path $PSScriptRoot 'miner-ui-v4.ps1'
$tokens = $null; $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors | Out-String) }
$function = $ast.FindAll({ param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-SyncDisplay' }, $true)
if ($function.Count -ne 1) { throw 'Sync formatter not found.' }
. ([scriptblock]::Create($function[0].Extent.Text))
$state = [pscustomobject]@{ online=$true; height=4287; headers=18923; initialblockdownload=$true; randomx_background_height=0; randomx_background_remaining=4287; randomx_background_required=$true }
$display = Get-SyncDisplay $state
if ([math]::Abs($display.percent - 22.654969) -gt 0.00001 -or $display.blocks -notlike '*Synchronizing blocks*' -or $display.randomx -notlike '*4287 blocks pending*') { throw 'Partial block download was misreported.' }
$state.height = 18923; $state.initialblockdownload = $false; $state.randomx_background_remaining = 18823; $state.randomx_background_height = 100
$display = Get-SyncDisplay $state
if ($display.percent -ne 100 -or $display.blocks -notlike '*RandomX audit pending*' -or $display.randomx -notlike '*18823 blocks pending*') { throw 'Block sync must not hide the unfinished audit.' }
$state.randomx_background_height = 18923; $state.randomx_background_remaining = 0
if ((Get-SyncDisplay $state).randomx -notlike '*fully verified through the local tip*') { throw 'Completed audit was not shown.' }
$state.randomx_background_required = $false; $state.randomx_background_height = 0
if ((Get-SyncDisplay $state).randomx -notlike '*foreground validation*' -or (Get-SyncDisplay $state).blocks -like '*pending*') { throw 'Foreground validation was confused with missing checks.' }
$state.initialblockdownload = $true
if ((Get-SyncDisplay $state).blocks -notlike '*initial download still active*') { throw 'IBD was hidden.' }
$state.height=0; $state.headers=0
if ((Get-SyncDisplay $state).percent -ne 0 -or (Get-SyncDisplay $state).blocks -notlike '*Waiting for headers*') { throw 'Empty network should not show 100%.' }
$state.height=20000; $state.headers=18923
if ((Get-SyncDisplay $state).percent -ne 100) { throw 'Progress exceeded 100%.' }
$state.online=$false
if ((Get-SyncDisplay $state).percent -ne 0 -or (Get-SyncDisplay $state).blocks -notlike '*offline*') { throw 'Offline status was not cleared.' }
# Verify that the real dashboard registers and can construct all new WPF controls.
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase
$xamlAssignment = $ast.FindAll({ param($node) $node -is [Management.Automation.Language.AssignmentStatementAst] -and $node.Left.Extent.Text -eq '$xaml' }, $true)
. ([scriptblock]::Create($xamlAssignment[0].Extent.Text))
$window = [Windows.Markup.XamlReader]::Load((New-Object Xml.XmlNodeReader ([xml]$xaml)))
foreach ($name in @('SyncStatus','BlockSyncProgress','RandomXStatus')) {
    if (!$window.FindName($name) -or [IO.File]::ReadAllText($path) -notmatch "'$name'") { throw "Unregistered sync control: $name" }
}
$window.Close()
Write-Output 'PASS: 8 sync/audit/offline/IBD cases and WPF controls.'
