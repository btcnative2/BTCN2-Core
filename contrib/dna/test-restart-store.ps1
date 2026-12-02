# Isolated multi-process SHA/RX journal persistence and branch-switch test.
# Each stage starts a fresh test_bitcoin.exe process; no node data or wallet.
param([switch]$KeepStore)

$ErrorActionPreference = 'Stop'
$repository = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$testBinary = Join-Path $repository 'build-dna-lite\bin\test_bitcoin.exe'
if (-not (Test-Path -LiteralPath $testBinary -PathType Leaf)) {
    throw "Build test_bitcoin.exe first: contrib\dna\build-windows-lite.cmd"
}

$store = Join-Path ([IO.Path]::GetTempPath()) ('BTCN2-RX-restart-' + [guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($store) | Out-Null
$stages = @(
    'publish_a',
    'read_a_1',
    'fail_after_journals_b',
    'read_a_1',
    'fail_after_sync_b',
    'read_a_1',
    'publish_b',
    'read_b_2',
    'reject_stale',
    'fail_after_publish_a',
    'read_a_3',
    'idempotent_a',
    'undo_to_base',
    'read_base_4'
)

$passed = $false
try {
    $env:BTCN2_RX_RESTART_DIR = $store
    for ($i = 0; $i -lt $stages.Count; $i++) {
        $stage = $stages[$i]
        $env:BTCN2_RX_RESTART_PHASE = $stage
        Write-Host "[$($i + 1)/$($stages.Count)] New test process: $stage"
        & $testBinary '--run_test=dna_utxo_tests/rx_store_external_restart_phase' '--log_level=error' '--report_level=short'
        $expectedExit = if ($stage -in @('fail_after_journals_b', 'fail_after_sync_b', 'fail_after_publish_a')) { 77 } else { 0 }
        if ($LASTEXITCODE -ne $expectedExit) {
            throw "Restart phase $stage failed with exit code $LASTEXITCODE (expected $expectedExit)"
        }
    }
    $passed = $true
    Write-Host "PASS: $($stages.Count) fresh processes (3 abrupt exits); SHA anchors, RX/SHA UTXO, fees, crash-boundaries, reorg and full undo."
} finally {
    Remove-Item Env:BTCN2_RX_RESTART_PHASE -ErrorAction SilentlyContinue
    Remove-Item Env:BTCN2_RX_RESTART_DIR -ErrorAction SilentlyContinue
    if ($passed -and -not $KeepStore) {
        Remove-Item -LiteralPath $store -Recurse -Force
    } else {
        Write-Host "Isolated test store kept: $store"
    }
}
