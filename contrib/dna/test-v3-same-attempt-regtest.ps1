# Copyright (c) 2026 BTC Native2 contributors
# V3 strict same-header, same-nonce SHA256d + RandomX full-node integration.
# Uses two fresh isolated private-regtest datadirs and wallet-free binaries.
param([int]$BasePort = (Get-Random -Minimum 32000 -Maximum 55000))

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$daemon = Join-Path $repo 'build-dna-private\bin\btcnative2d.exe'
$cli = Join-Path $repo 'build-dna-private\bin\bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) {
    throw 'Build build-dna-private bitcoind and bitcoin-cli first.'
}

$root = Join-Path $repo ('build-dna-private\v3-regtest-{0}' -f ([guid]::NewGuid().ToString('N')))
$a = @{ Name = 'A'; Dir = (Join-Path $root 'A'); RPC = $BasePort; P2P = ($BasePort + 2); Process = $null }
$b = @{ Name = 'B'; Dir = (Join-Path $root 'B'); RPC = ($BasePort + 1); P2P = ($BasePort + 3); Process = $null }
New-Item -ItemType Directory -Path $a.Dir, $b.Dir -Force | Out-Null

function Call-Node($node, [string]$method, [string[]]$arguments = @()) {
    if ($PSVersionTable.PSVersion.Major -lt 7) {
        $arguments = @($arguments | ForEach-Object { $_.Replace('"', '\"') })
    }
    $previousPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $output = & $cli '-regtest' '-dnaprivatetestnet=1' "-datadir=$($node.Dir)" "-rpcport=$($node.RPC)" $method @arguments 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previousPreference
    }
    if ($code -ne 0) { throw "Node $($node.Name) RPC $method failed: $($output -join ' ')" }
    return ($output -join "`n").Trim()
}

function Call-Json($node, [string]$method, [string[]]$arguments = @()) {
    return (Call-Node $node $method $arguments | ConvertFrom-Json)
}

function Assert-Test([bool]$ok, [string]$label) {
    if (!$ok) { throw "FAIL: $label" }
    Write-Host "PASS: $label"
}

function Start-Node($node, [string]$connectTo = '', [bool]$reindex = $false) {
    $nodeArgs = @('-regtest', '-dnaprivatetestnet=1', '-dnarequiresameattempt=1',
                  "-datadir=$($node.Dir)", "-rpcport=$($node.RPC)", "-port=$($node.P2P)",
                  '-server=1', '-listen=1', '-bind=127.0.0.1', '-listenonion=0',
                  '-dnsseed=0', '-discover=0', '-natpmp=0', '-printtoconsole=0')
    if ($connectTo) { $nodeArgs += "-connect=$connectTo" }
    if ($reindex) { $nodeArgs += '-reindex-chainstate=1' }
    $node.Process = Start-Process -FilePath $daemon -ArgumentList $nodeArgs -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 160; ++$i) {
        Start-Sleep -Milliseconds 250
        if ($node.Process.HasExited) { throw "Node $($node.Name) exited with code $($node.Process.ExitCode)" }
        try {
            $height = & $cli '-regtest' '-dnaprivatetestnet=1' "-datadir=$($node.Dir)" "-rpcport=$($node.RPC)" getblockcount 2>$null
            if ($LASTEXITCODE -eq 0 -and $height -match '^\d+$') { return }
        } catch { }
    }
    throw "Node $($node.Name) RPC startup timed out"
}

function Stop-Node($node) {
    if ($null -eq $node.Process -or $node.Process.HasExited) { return }
    Call-Node $node stop | Out-Null
    if (!$node.Process.WaitForExit(30000)) { throw "Node $($node.Name) failed to stop cleanly" }
}

function Wait-Tip($node, [string]$wanted, [int]$seconds = 60) {
    for ($i = 0; $i -lt 4 * $seconds; ++$i) {
        if ((Call-Node $node getbestblockhash) -eq $wanted) { return $true }
        Start-Sleep -Milliseconds 250
    }
    return $false
}

$result = $null
try {
    Start-Node $a
    Start-Node $b "127.0.0.1:$($a.P2P)"
    Assert-Test ((Call-Node $a getblockcount) -eq '0' -and (Call-Node $b getblockcount) -eq '0') 'Two new V3 private nodes begin at genesis'

    # A SHA-only miner can occasionally find a nonce that also passes RandomX.
    # In that case it is a valid dual-PoW block, so undo it and retry the probe.
    $shaOnlyRejected = $false
    for ($probe = 0; $probe -lt 6 -and !$shaOnlyRejected; ++$probe) {
        try {
            $lucky = @(Call-Json $a generatetodescriptor @('1', 'raw(51)'))[0]
            if (!$lucky) { throw 'SHA-only RPC unexpectedly returned no block hash' }
            Assert-Test ((Call-Node $a verifychain @('3', '0')) -eq 'true') 'Lucky SHA miner still produces a valid dual-PoW block'
            Call-Node $a invalidateblock @($lucky) | Out-Null
        } catch {
            if ($_ -notmatch 'bad-dna-same-attempt') { throw }
            Write-Host "Expected SHA-only mining rejection: $_"
            $shaOnlyRejected = $true
        }
    }
    Assert-Test ($shaOnlyRejected -and (Call-Node $a getblockcount) -eq '0') 'SHA-only proof cannot extend the V3 chain'

    $one = Call-Json $a dnasameattemptmine @('raw(51)', '10000')
    Assert-Test ($one.height -eq 1 -and $one.sha_subsidy_sats -eq 5000000000 -and $one.coinbase_sats -eq 5000000000) 'V3 block 1 issues exactly 50 BTCN2'
    Assert-Test ($one.sha_candidates -ge 1 -and $one.sha_attempts -ge $one.sha_candidates -and $one.randomx_blocks_created -eq 0) 'Same-attempt SHA and RX proof yields one SHA block'
    Assert-Test (Wait-Tip $b $one.blockhash) 'Peer B validates and syncs dual-PoW block 1'

    $two = Call-Json $b dnasameattemptmine @('raw(51)', '10000')
    Assert-Test ($two.height -eq 2 -and $two.sha_subsidy_sats -eq 5000000000) 'Peer B mines V3 block 2'
    Assert-Test (Wait-Tip $a $two.blockhash) 'Peer A syncs V3 block 2'
    Assert-Test ((Call-Node $a verifychain @('3', '0')) -eq 'true' -and (Call-Node $b verifychain @('3', '0')) -eq 'true') 'Both SHA and RX full-node validation succeed'

    $before = Call-Json $a gettxoutsetinfo
    $peerBefore = Call-Json $b gettxoutsetinfo
    Assert-Test ($before.hash_serialized_2 -eq $peerBefore.hash_serialized_2 -and $before.txouts -eq $peerBefore.txouts) 'Both nodes share the same UTXO state'

    Stop-Node $b
    Call-Node $a invalidateblock @($two.blockhash) | Out-Null
    Assert-Test ((Call-Node $a getbestblockhash) -eq $one.blockhash) 'Invalidate removes SHA+RX-valid tip'
    Call-Node $a reconsiderblock @($two.blockhash) | Out-Null
    Assert-Test ((Call-Node $a getbestblockhash) -eq $two.blockhash) 'Reconsider restores SHA+RX-valid tip'
    $after = Call-Json $a gettxoutsetinfo
    Assert-Test ($before.hash_serialized_2 -eq $after.hash_serialized_2 -and $before.txouts -eq $after.txouts) 'UTXO state restores after reorg'

    Start-Node $b "127.0.0.1:$($a.P2P)"
    Assert-Test (Wait-Tip $b $two.blockhash) 'Peer B restart preserves dual-PoW chain'
    Stop-Node $b
    Start-Node $b "127.0.0.1:$($a.P2P)" $true
    Assert-Test (Wait-Tip $b $two.blockhash) 'Peer B reindex-chainstate revalidates V3 blocks'
    Assert-Test ((Call-Node $b verifychain @('3', '0')) -eq 'true') 'Reindexed peer B verifies SHA and RX blocks'
    $peerAfter = Call-Json $b gettxoutsetinfo
    Assert-Test ($before.hash_serialized_2 -eq $peerAfter.hash_serialized_2 -and $before.txouts -eq $peerAfter.txouts) 'UTXO matches after restart and disk replay'

    $result = [ordered]@{
        status = 'PASS'; height = 2; last_blockhash = $two.blockhash;
        block_1_sha_attempts = $one.sha_attempts; block_1_rx_checks = $one.sha_candidates;
        block_2_sha_attempts = $two.sha_attempts; block_2_rx_checks = $two.sha_candidates;
        subsidy_sats_per_sha_block = 5000000000; rx_blocks = 0;
        dual_pow_consensus = $true; restart_reorg_reindex = $true;
        datadir = $root
    }
    Write-Host ($result | ConvertTo-Json -Depth 4)
} finally {
    try { Stop-Node $b } catch { Write-Warning "B stop failure: $_" }
    try { Stop-Node $a } catch { Write-Warning "A stop failure: $_" }
    if ($null -ne $result) {
        $result | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $root 'result.json') -Encoding UTF8
    }
    Write-Host "V3 isolated data and logs: $root"
}
