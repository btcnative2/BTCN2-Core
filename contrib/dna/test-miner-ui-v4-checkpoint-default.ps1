# Copyright (c) 2026 BTC Native2 contributors
# Test the real settings reader without starting nodes or touching user settings.
$ErrorActionPreference = 'Stop'
$path = Join-Path $PSScriptRoot 'miner-ui-v4-controller.ps1'
$tokens = $null; $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors | Out-String) }
$function = $ast.FindAll({ param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-NetworkSettings' }, $true)
if ($function.Count -ne 1) { throw 'Settings reader not found.' }
. ([scriptblock]::Create($function[0].Extent.Text))
function Read-Json { param($Path) return $script:saved }
$networkPath = 'unused'
$passed = 0
foreach ($background in @($false,$true)) {
    $BackgroundWorker = $background
    foreach ($case in @(
        @{ saved = $null; expected = !$background },
        @{ saved = [pscustomobject]@{ peers = @('example.onion:19432') }; expected = !$background },
        @{ saved = [pscustomobject]@{ dynamic_capacity_checkpoint = $null }; expected = !$background },
        @{ saved = [pscustomobject]@{ dynamic_capacity_checkpoint = $false }; expected = $false },
        @{ saved = [pscustomobject]@{ dynamic_capacity_checkpoint = $true; chain = 'regtest' }; expected = $true }
    )) {
        $script:saved = $case.saved
        $actual = Get-NetworkSettings
        if ($actual.dynamic_capacity_checkpoint -ne $case.expected) { throw "Default/opt-out mismatch: background=$background" }
        if ($saved.peers -and $actual.peers[0] -ne $saved.peers[0]) { throw 'Saved peer changed.' }
        if ($saved.chain -eq 'regtest' -and $actual.chain -ne 'regtest') { throw 'Network changed.' }
        $passed++
    }
}
Write-Output "PASS: $passed default, opt-out, background, peer and network cases."
