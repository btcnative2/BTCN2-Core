# Copyright (c) 2026 BTC Native2 contributors
# Experimental, disconnected regtest integration only. Does not touch mainnet data.
[CmdletBinding()]
param(
    [int]$RpcPort = 19542
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$bin = Join-Path $repo 'build-dna-lite\bin'
$daemon = Join-Path $bin 'btcnative2d.exe'
$cli = Join-Path $bin 'bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) {
    throw 'Compile btcnative2d.exe and bitcoin-cli.exe using contrib\dna\build-windows-regtest.cmd first.'
}

$runRoot = Join-Path $repo 'build-dna-lite\dna-regtest-runs'
$runName = 'run-{0}-{1}' -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $PID
$runDir = Join-Path $runRoot $runName
New-Item -ItemType Directory -Path $runDir -Force | Out-Null
$nodeProcess = $null
$heldProofPath = $null
$originalProofPath = $null
$oversizedProofPath = $null
$temporaryProofPath = $null
$nodeArgs = @('-regtest', "-datadir=$runDir", '-server=1', '-listen=0', '-connect=0', '-dnsseed=0', '-discover=0', "-rpcport=$RpcPort", '-rpcbind=127.0.0.1')
$cliArgs = @('-regtest', "-datadir=$runDir", "-rpcport=$RpcPort")

function Invoke-Btc {
    param([string[]]$Arguments)
    # Native argument passing strips embedded JSON quotes in Windows PowerShell
    # 5.1. Its pipeline may also prefix the first argument with a UTF-8 BOM.
    # Send JSON lines directly via redirected stdin with a BOM-free encoding.
    if ($Arguments.Count -lt 1) { throw 'Missing bitcoin-cli RPC method' }
    $start = New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName = $script:cli
    $start.Arguments = (@($script:cliArgs | ForEach-Object { '"' + $_.Replace('"', '\"') + '"' }) + @('-stdin', $Arguments[0])) -join ' '
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardInput = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    # .NET Framework (PowerShell 5.1) has no StandardInputEncoding property.
    # The redirected Process.StandardInput stream uses UTF-8 without BOM.
    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $start
    try {
        if (!$process.Start()) { throw 'Failed to start bitcoin-cli' }
        for ($i = 1; $i -lt $Arguments.Count; $i++) {
            $process.StandardInput.WriteLine($Arguments[$i])
        }
        $process.StandardInput.Close()
        $standardOutput = $process.StandardOutput.ReadToEnd()
        $standardError = $process.StandardError.ReadToEnd()
        $process.WaitForExit()
        $exitCode = $process.ExitCode
    } finally {
        $process.Dispose()
    }
    if ($exitCode -ne 0) { throw "bitcoin-cli $($Arguments[0]) failed (exit $exitCode): $standardError $standardOutput" }
    $s = $standardOutput.Trim()
    if (!$s) { return $null }
    try { return ConvertFrom-Json -InputObject $s } catch { return $s }
}

function Start-IsolatedNode {
    $script:nodeProcess = Start-Process -FilePath $script:daemon -ArgumentList $script:nodeArgs -WorkingDirectory $script:bin -PassThru -WindowStyle Hidden
    $ready = $false
    $lastRpcError = ''
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep -Milliseconds 500
        if ($script:nodeProcess.HasExited) { break }
        try {
            $info = Invoke-Btc -Arguments @('getblockchaininfo')
            if ($info.chain -eq 'regtest') { $ready = $true; break }
        } catch { $lastRpcError = $_.Exception.Message }
    }
    if (!$ready) { throw "Regtest bitcoind failed to start. Last RPC error: $lastRpcError. Check $runDir\regtest\debug.log" }
}

function Stop-IsolatedNode {
    if ($null -eq $script:nodeProcess) { return }
    try { Invoke-Btc -Arguments @('stop') | Out-Null } catch { }
    try { $script:nodeProcess.WaitForExit(30000) | Out-Null } catch { }
    if (!$script:nodeProcess.HasExited) { throw 'Isolated bitcoind did not shut down cleanly' }
    $script:nodeProcess = $null
}

function Require-Condition([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw "REGTEST ASSERTION FAILED: $Message" }
}

try {
    Start-IsolatedNode
    $start = Invoke-Btc -Arguments @('getblockchaininfo')
    Require-Condition ($start.blocks -eq 0) 'Expected fresh, isolated regtest'

    # The full node starts its native SHA worker and real RandomX VM worker
    # concurrently in a single RPC call. RX blocks are provisional proof files.
    $parallel = Invoke-Btc -Arguments @('dnamineregtest', '3', '2', 'raw(51)', '[]', '1', '1000')
    Require-Condition (@($parallel.sha_hashes).Count -eq 3) 'SHA mining did not produce 3 blocks'
    Require-Condition (@($parallel.rx_proofs).Count -eq 2) "RX mining failed: $($parallel.rx_error)"
    Require-Condition (!$parallel.rx_error) 'RX worker returned an error'
    Require-Condition ($parallel.rx_subsidy_sats -eq 0) 'RX subsidy must be zero'
    Require-Condition (!$parallel.rx_credited_to_chainstate) 'Prototype RX must not claim canonical settlement'

    $firstBlock = Invoke-Btc -Arguments @('getblock', [string]$parallel.sha_hashes[0], '2')
    $shaCoinbase = $firstBlock.tx[0]
    Require-Condition ([decimal]$shaCoinbase.vout[0].value -eq [decimal]50) 'First SHA coinbase must pay 50 BTCN2'

    # Mine on the native SHA chain until the original coinbase is spendable.
    $extra = Invoke-Btc -Arguments @('generatetodescriptor', '101', 'raw(51)')
    Require-Condition (@($extra).Count -eq 101) 'Expected 101 additional SHA blocks'
    $coinbaseId = [string]$shaCoinbase.txid
    $utxo = Invoke-Btc -Arguments @('gettxout', $coinbaseId, '0')
    Require-Condition ($null -ne $utxo -and $utxo.confirmations -ge 100) 'SHA coinbase must mature'
    Require-Condition ([decimal]$utxo.value -eq [decimal]50) 'SHA UTXO value incorrect'

    # The spent input originates in the same active SHA CoinsTip used by the
    # full node. OP_TRUE regtest script needs no signature; the contextual
    # precheck exercises script and locktime checks in a disposable UTXO cache.
    $destination = Invoke-Btc -Arguments @('decodescript', '51')
    Require-Condition (!!$destination.p2sh) 'Cannot derive test destination'
    $inputs = '[{"txid":"' + $coinbaseId + '","vout":0}]'
    $outputs = '{"' + $destination.p2sh + '":49.999}'
    # A high nLockTime plus non-final sequence must be rejected by the
    # contextual SHA-parent precheck, without mining or saving any RX proof.
    $nonfinalInputs = '[{"txid":"' + $coinbaseId + '","vout":0,"sequence":4294967294}]'
    $nonfinalRaw = Invoke-Btc -Arguments @('createrawtransaction', $nonfinalInputs, $outputs, '1000000')
    $nonfinalRejected = $false
    try {
        Invoke-Btc -Arguments @('dnamineregtest', '0', '1', 'raw(51)', ('["' + $nonfinalRaw + '"]'), '1', '1000') | Out-Null
    } catch {
        $nonfinalRejected = $_.Exception.Message.Contains('SHA-parent UTXO/script/locktime precheck')
    }
    Require-Condition ($nonfinalRejected) 'Non-final RX spend was not rejected by contextual validation'
    $rawTx = Invoke-Btc -Arguments @('createrawtransaction', $inputs, $outputs)
    $spending = Invoke-Btc -Arguments @('dnamineregtest', '0', '1', 'raw(51)', ('["' + $rawTx + '"]'), '1', '1000')
    Require-Condition (@($spending.rx_proofs).Count -eq 1) "RX transaction proof failed: $($spending.rx_error)"
    Require-Condition ($spending.rx_utxo_amounts_prechecked) 'RX did not check SHA parent UTXO'
    Require-Condition ($spending.rx_utxo_contextually_prechecked) 'RX script/locktime contextual precheck did not run'
    Require-Condition ([long]$spending.rx_transaction_fees_sats -eq 100000) 'RX fee should be 0.001 BTCN2'

    # Full-node read-only SHA/RX settlement preview, using the actual saved
    # RandomX proof and current SHA UTXO snapshot. Forward/undo is RAM-only.
    $spendingId = [string]$spending.rx_proofs[0].id
    $preview = Invoke-Btc -Arguments @('dnasettlementpreview', $spendingId, 'raw(51)')
    Require-Condition ($preview.rx_id -eq $spendingId -and $preview.rx_transactions -eq 1) 'RX proof was not selected for preview'
    Require-Condition ([long]$preview.rx_fees_sats -eq 100000 -and [long]$preview.rx_subsidy_sats -eq 0) 'Settlement preview fee/subsidy mismatch'
    Require-Condition ([long]$preview.sha_coinbase_claim_sats -eq 5000000000) 'Settlement preview SHA subsidy mismatch'
    Require-Condition ($preview.utxo_delta_entries -ge 3 -and $preview.scratch_forward_undo_ok) 'Read-only UTXO transition and undo failed'
    Require-Condition ($preview.sha_checkpoint_merkle_valid -and $preview.sha_checkpoint_witness_valid) 'SHA/RX checkpoint Merkle or witness validation failed'
    Require-Condition ($preview.sha_checkpoint_script_hex -match '^6a' -and $preview.sha_checkpoint_script_hex.Length -gt 16 -and $preview.sha_checkpoint_rx_prefix_digest.Length -eq 64) 'Missing SHA coinbase RX checkpoint commitment'
    Require-Condition (!$preview.rx_credited_to_chainstate -and !$preview.canonical_settlement) 'Preview wrongly claimed canonical settlement'
    $utxoAfterPreview = Invoke-Btc -Arguments @('gettxout', $coinbaseId, '0')
    Require-Condition ($null -ne $utxoAfterPreview -and $utxoAfterPreview.value -eq $utxo.value) 'Read-only settlement preview changed SHA UTXO'

    $beforeRestart = Invoke-Btc -Arguments @('getblockchaininfo')
    $proofsBefore = Invoke-Btc -Arguments @('dnaregtestproofs')
    Require-Condition (@($proofsBefore.records).Count -eq 3) 'Expected 3 persisted RX proof files'
    Require-Condition (@($proofsBefore.records | Where-Object { !$_.valid_proof_and_body -or !$_.sha_anchor_active }).Count -eq 0) 'RX records invalid before restart'
    $firstId = [string]$parallel.rx_proofs[0].id
    $secondId = [string]$parallel.rx_proofs[1].id
    $firstRecord = @($proofsBefore.records | Where-Object { $_.id -eq $firstId })
    $secondRecord = @($proofsBefore.records | Where-Object { $_.id -eq $secondId })
    Require-Condition ($firstRecord.Count -eq 1 -and $firstRecord[0].sequence -eq 0) 'Missing first RX parent proof'
    Require-Condition ($secondRecord.Count -eq 1 -and $secondRecord[0].sequence -eq 1) 'Missing second RX child proof'
    Require-Condition ($secondRecord[0].prev_rx -eq $firstId -and $secondRecord[0].sha_anchor -eq $firstRecord[0].sha_anchor) 'RX linkage/anchor mismatch'
    Stop-IsolatedNode

    Start-IsolatedNode
    $afterRestart = Invoke-Btc -Arguments @('getblockchaininfo')
    $utxoAfter = Invoke-Btc -Arguments @('gettxout', $coinbaseId, '0')
    $proofsAfter = Invoke-Btc -Arguments @('dnaregtestproofs')
    Require-Condition ($afterRestart.blocks -eq $beforeRestart.blocks -and $afterRestart.bestblockhash -eq $beforeRestart.bestblockhash) 'SHA chain not restored correctly'
    Require-Condition ($null -ne $utxoAfter -and $utxoAfter.value -eq $utxo.value) 'Canonical SHA UTXO changed after restart'
    Require-Condition (@($proofsAfter.records).Count -eq 3) 'RX records not restored'
    Require-Condition (@($proofsAfter.records | Where-Object { !$_.valid_proof_and_body -or !$_.sha_anchor_active }).Count -eq 0) 'RX proofs invalid after restart'
    $previewRestarted = Invoke-Btc -Arguments @('dnasettlementpreview', $spendingId, 'raw(51)')
    Require-Condition ($previewRestarted.sha_parent -eq $preview.sha_parent -and $previewRestarted.rx_fees_sats -eq $preview.rx_fees_sats -and $previewRestarted.utxo_delta_entries -eq $preview.utxo_delta_entries -and $previewRestarted.scratch_forward_undo_ok) 'Settlement preview changed across restart'
    Require-Condition ($previewRestarted.sha_checkpoint_script_hex -eq $preview.sha_checkpoint_script_hex -and $previewRestarted.sha_checkpoint_rx_prefix_digest -eq $preview.sha_checkpoint_rx_prefix_digest -and $previewRestarted.sha_checkpoint_merkle_valid) 'SHA/RX checkpoint commitment changed across restart'

    # Negative recovery test: temporarily withhold a generated parent proof
    # from THIS disposable regtest datadir, restart, and ensure the child is
    # rejected even though its own RandomX digest remains valid. Restore it.
    Stop-IsolatedNode
    $proofDir = Join-Path $runDir 'regtest\dna-rx-regtest-proofs'
    $originalProofPath = Join-Path $proofDir ($firstId + '.rx')
    $heldProofPath = $originalProofPath + '.withheld'
    Require-Condition (Test-Path -LiteralPath $originalProofPath) 'Missing generated RX parent on disk'
    Move-Item -LiteralPath $originalProofPath -Destination $heldProofPath -ErrorAction Stop
    Start-IsolatedNode
    $missingParent = Invoke-Btc -Arguments @('dnaregtestproofs')
    $orphan = @($missingParent.records | Where-Object { $_.id -eq $secondId })
    Require-Condition ($orphan.Count -eq 1 -and !$orphan[0].valid_proof_and_body -and $orphan[0].sha_anchor_active) 'RX orphan child accepted without its parent'
    Require-Condition (@($missingParent.records | Where-Object { $_.valid_proof_and_body }).Count -eq 1) 'Expected only independent RX proof to remain valid'
    Stop-IsolatedNode
    Move-Item -LiteralPath $heldProofPath -Destination $originalProofPath -ErrorAction Stop
    $heldProofPath = $null
    Start-IsolatedNode
    $restoredProofs = Invoke-Btc -Arguments @('dnaregtestproofs')
    Require-Condition (@($restoredProofs.records).Count -eq 3) 'RX proof count changed after parent restoration'
    Require-Condition (@($restoredProofs.records | Where-Object { !$_.valid_proof_and_body -or !$_.sha_anchor_active }).Count -eq 0) 'RX proof chain not restored'
    $finalTip = Invoke-Btc -Arguments @('getblockchaininfo')
    Require-Condition ($finalTip.bestblockhash -eq $beforeRestart.bestblockhash) 'SHA tip changed during RX orphan recovery test'

    # Oversized/corrupt proof records must be rejected before allocation;
    # incomplete .tmp writes must not appear in recovered records.
    Stop-IsolatedNode
    $oversizedProofPath = Join-Path $proofDir 'oversized-incomplete.rx'
    $temporaryProofPath = Join-Path $proofDir 'interrupted-write.tmp'
    $largeFile = [IO.File]::Open($oversizedProofPath, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
    try { $largeFile.SetLength(9000000) } finally { $largeFile.Dispose() }
    [IO.File]::WriteAllText($temporaryProofPath, 'partial proof, must be ignored')
    Start-IsolatedNode
    $boundedRecovery = Invoke-Btc -Arguments @('dnaregtestproofs')
    $oversize = @($boundedRecovery.records | Where-Object { $_.id -eq 'oversized-incomplete' })
    Require-Condition ($oversize.Count -eq 1 -and !$oversize[0].valid_proof_and_body) 'Oversized RX file was accepted'
    Require-Condition (@($boundedRecovery.records).Count -eq 4) 'Partial .tmp file was incorrectly recovered'
    Stop-IsolatedNode
    Remove-Item -LiteralPath $oversizedProofPath -ErrorAction Stop
    Remove-Item -LiteralPath $temporaryProofPath -ErrorAction Stop
    $oversizedProofPath = $null
    $temporaryProofPath = $null
    Start-IsolatedNode
    $boundedClean = Invoke-Btc -Arguments @('dnaregtestproofs')
    Require-Condition (@($boundedClean.records).Count -eq 3) 'RX records were not restored after removing malformed files'

    # A one-block SHA reorg temporarily deactivates the RX proof anchored to
    # that SHA tip. Reconsidering the SHA block must recover the UTXO and
    # proof-anchor flags, including across one more clean node restart.
    $spendingId = [string]$spending.rx_proofs[0].id
    Invoke-Btc -Arguments @('invalidateblock', $beforeRestart.bestblockhash) | Out-Null
    $detached = Invoke-Btc -Arguments @('getblockchaininfo')
    Require-Condition ($detached.blocks -eq $beforeRestart.blocks - 1) 'SHA tip did not move back on invalidation'
    $proofsDetached = Invoke-Btc -Arguments @('dnaregtestproofs')
    $detachedRecord = @($proofsDetached.records | Where-Object { $_.id -eq $spendingId })
    Require-Condition ($detachedRecord.Count -eq 1 -and !$detachedRecord[0].sha_anchor_active) 'RX proof retained an inactive SHA anchor'
    $stalePreviewRejected = $false
    try {
        Invoke-Btc -Arguments @('dnasettlementpreview', $spendingId, 'raw(51)') | Out-Null
    } catch {
        $stalePreviewRejected = $_.Exception.Message.Contains('RX anchor is not the current SHA tip')
    }
    Require-Condition ($stalePreviewRejected) 'Settlement preview accepted a SHA-detached RX anchor'
    Invoke-Btc -Arguments @('reconsiderblock', $beforeRestart.bestblockhash) | Out-Null
    Stop-IsolatedNode
    Start-IsolatedNode
    $recoveredTip = Invoke-Btc -Arguments @('getblockchaininfo')
    $recoveredUTXO = Invoke-Btc -Arguments @('gettxout', $coinbaseId, '0')
    $recoveredRecords = Invoke-Btc -Arguments @('dnaregtestproofs')
    Require-Condition ($recoveredTip.bestblockhash -eq $beforeRestart.bestblockhash) 'SHA tip did not recover after reconsider and restart'
    Require-Condition ($null -ne $recoveredUTXO -and $recoveredUTXO.value -eq $utxo.value) 'SHA UTXO not restored after reorg/restart'
    Require-Condition (@($recoveredRecords.records | Where-Object { !$_.valid_proof_and_body -or !$_.sha_anchor_active }).Count -eq 0) 'RX proof anchors not restored after reorg/restart'
    $previewRestored = Invoke-Btc -Arguments @('dnasettlementpreview', $spendingId, 'raw(51)')
    Require-Condition ($previewRestored.scratch_forward_undo_ok -and $previewRestored.sha_parent -eq $preview.sha_parent) 'Settlement preview failed after SHA reorg restore'
    Require-Condition ($previewRestored.sha_checkpoint_script_hex -eq $preview.sha_checkpoint_script_hex -and $previewRestored.sha_checkpoint_merkle_valid) 'SHA/RX checkpoint did not recover after SHA reorg'

    # Two independently valid provisional RX proofs can claim the same SHA
    # input. Recovery must expose this conflict without mutating SHA CoinsDB.
    $alternateOutputs = '{"' + $destination.p2sh + '":49.998}'
    $competingRaw = Invoke-Btc -Arguments @('createrawtransaction', $inputs, $alternateOutputs)
    $competing = Invoke-Btc -Arguments @('dnamineregtest', '0', '1', 'raw(51)', ('["' + $competingRaw + '"]'), '1', '1000')
    Require-Condition (@($competing.rx_proofs).Count -eq 1) "Competing RX proof failed: $($competing.rx_error)"
    $competingId = [string]$competing.rx_proofs[0].id
    Require-Condition ($competingId -ne $spendingId) 'Competing RX proof ID should differ'
    Stop-IsolatedNode
    Start-IsolatedNode
    $conflictingRecords = Invoke-Btc -Arguments @('dnaregtestproofs')
    $originalSpend = @($conflictingRecords.records | Where-Object { $_.id -eq $spendingId })
    $otherSpend = @($conflictingRecords.records | Where-Object { $_.id -eq $competingId })
    Require-Condition (@($conflictingRecords.records).Count -eq 4) 'Expected 4 recovered RX proof files'
    Require-Condition ($originalSpend.Count -eq 1 -and $otherSpend.Count -eq 1) 'Missing competing RX proof pair'
    Require-Condition ($originalSpend[0].valid_proof_and_body -and $otherSpend[0].valid_proof_and_body) 'Competing PoW proofs should remain independently valid'
    Require-Condition ($originalSpend[0].competing_rx_spend_detected -and $otherSpend[0].competing_rx_spend_detected) 'Shared SHA UTXO spend conflict was not detected'
    Require-Condition ($conflictingRecords.competing_rx_records -eq 2) 'Incorrect number of conflicting RX records'
    $previewCompeting = Invoke-Btc -Arguments @('dnasettlementpreview', $competingId, 'raw(51)')
    Require-Condition ($previewCompeting.rx_id -eq $competingId -and $previewCompeting.scratch_forward_undo_ok -and !$previewCompeting.canonical_settlement) 'Explicit competing-branch preview failed'
    Require-Condition ($previewCompeting.sha_parent -eq $preview.sha_parent -and $previewCompeting.sha_checkpoint_merkle_valid -and $previewCompeting.sha_checkpoint_witness_valid -and $previewCompeting.sha_checkpoint_rx_prefix_digest -ne $preview.sha_checkpoint_rx_prefix_digest -and $previewCompeting.sha_checkpoint_merkle_root -ne $preview.sha_checkpoint_merkle_root) 'Competing RX prefixes must commit to distinct SHA Merkle roots'
    $shaCoinbaseStillUnspent = Invoke-Btc -Arguments @('gettxout', $coinbaseId, '0')
    Require-Condition ($null -ne $shaCoinbaseStillUnspent -and $shaCoinbaseStillUnspent.value -eq $utxo.value) 'Provisional RX spend incorrectly altered canonical SHA UTXO'

    $report = [ordered]@{
        run_directory = $runDir
        chain = 'regtest'
        sha_blocks_parallel = @($parallel.sha_hashes).Count
        rx_proofs_parallel = @($parallel.rx_proofs).Count
        sha_first_coinbase_btcn2 = [decimal]$shaCoinbase.vout[0].value
        sha_tip_before_restart = $beforeRestart.bestblockhash
        sha_tip_after_restart = $afterRestart.bestblockhash
        sha_height_after_restart = $afterRestart.blocks
        sha_utxo_after_restart_btcn2 = [decimal]$utxoAfter.value
        sha_utxo_confirmations = $utxoAfter.confirmations
        rx_proof_count_after_restart = @($proofsAfter.records).Count
        rx_subsidy_sats = $parallel.rx_subsidy_sats
        rx_shared_sha_utxo_precheck = $spending.rx_utxo_amounts_prechecked
        rx_script_locktime_precheck = $spending.rx_utxo_contextually_prechecked
        rx_nonfinal_transaction_rejected = $nonfinalRejected
        rx_transaction_fees_sats = $spending.rx_transaction_fees_sats
        rx_orphan_rejected_after_restart = $true
        rx_parent_restored_after_restart = $true
        rx_sha_anchor_deactivated_on_reorg = $true
        rx_sha_anchor_reactivated_after_restart = $true
        rx_oversized_proof_rejected_after_restart = $true
        rx_incomplete_temp_ignored = $true
        rx_competing_spends_detected_after_restart = ($conflictingRecords.competing_rx_records -eq 2)
        rx_single_proof_settlement_preview = $preview.scratch_forward_undo_ok
        rx_sha_checkpoint_coinbase_committed = $preview.sha_checkpoint_merkle_valid
        rx_sha_checkpoint_witness_valid = $preview.sha_checkpoint_witness_valid
        rx_sha_checkpoint_deterministic_after_restart = ($previewRestarted.sha_checkpoint_script_hex -eq $preview.sha_checkpoint_script_hex)
        rx_sha_competing_checkpoint_roots_distinct = ($previewCompeting.sha_checkpoint_merkle_root -ne $preview.sha_checkpoint_merkle_root)
        rx_preview_utxo_delta_entries = $preview.utxo_delta_entries
        rx_preview_reproducible_after_restart = ($previewRestarted.utxo_delta_entries -eq $preview.utxo_delta_entries)
        rx_preview_rejects_inactive_sha_anchor = $stalePreviewRejected
        rx_preview_recovers_after_reorg = $previewRestored.scratch_forward_undo_ok
        rx_competing_proof_preview_is_noncanonical = !$previewCompeting.canonical_settlement
        rx_sha_utxo_unspent_after_conflicting_proofs = $true
        rx_canonical_utxo_settlement = $false
        rx_sha_atomic_reorg = $false
    }
    $report | ConvertTo-Json -Depth 8 | Set-Content -Path (Join-Path $runDir 'dna-regtest-result.json') -Encoding UTF8
    $report | ConvertTo-Json -Depth 8
} finally {
    Stop-IsolatedNode
    if ($null -ne $heldProofPath -and (Test-Path -LiteralPath $heldProofPath)) {
        Move-Item -LiteralPath $heldProofPath -Destination $originalProofPath -ErrorAction Stop
    }
    foreach ($path in @($oversizedProofPath, $temporaryProofPath)) {
        if ($null -ne $path -and (Test-Path -LiteralPath $path)) {
            Remove-Item -LiteralPath $path -ErrorAction Stop
        }
    }
}
