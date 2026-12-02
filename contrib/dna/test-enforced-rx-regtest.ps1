# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
# Two wallet-free, isolated, opt-in nodes requiring RX before SHA acceptance.
param([int]$BasePort = 30400 + ($PID % 900))

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$daemon = Join-Path $repo 'build-dna-lite\bin\btcnative2d.exe'
$cli = Join-Path $repo 'build-dna-lite\bin\bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) {
    throw 'Build bitcoind and bitcoin-cli with contrib\dna\build-windows-regtest.cmd first.'
}

$root = Join-Path $repo ('build-dna-lite\regtest-rx-required-{0}' -f ([guid]::NewGuid().ToString('N')))
$a = @{ Name = 'A'; Dir = (Join-Path $root 'A'); RPC = $BasePort; P2P = ($BasePort + 2); Process = $null }
$b = @{ Name = 'B'; Dir = (Join-Path $root 'B'); RPC = ($BasePort + 1); P2P = ($BasePort + 3); Process = $null }
New-Item -ItemType Directory -Path $a.Dir, $b.Dir -Force | Out-Null

function Call-Node($node, [string]$method, [string[]]$params = @()) {
    if ($PSVersionTable.PSVersion.Major -lt 7) {
        $params = @($params | ForEach-Object { $_.Replace('"', '\"') })
    }
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $result = & $cli '-regtest' "-datadir=$($node.Dir)" "-rpcport=$($node.RPC)" $method @params 2>&1
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldPreference
    }
    if ($exitCode -ne 0) { throw "Node $($node.Name) RPC $method failed: $($result -join '; ')" }
    return ($result -join "`n").Trim()
}

function Call-Json($node, [string]$method, [string[]]$params = @()) {
    return Call-Node $node $method $params | ConvertFrom-Json
}

function Assert-Test([bool]$ok, [string]$label) {
    if (!$ok) { throw "FAIL: $label" }
    Write-Host "PASS: $label"
}

function Start-Node($node, [string]$connectTo = '', [bool]$reindexChainstate = $false) {
    $args = @('-regtest', "-datadir=$($node.Dir)", "-rpcport=$($node.RPC)", "-port=$($node.P2P)",
              '-server=1', '-listen=1', '-bind=127.0.0.1', '-listenonion=0',
              '-dnsseed=0', '-discover=0', '-natpmp=0', '-printtoconsole=0',
              '-dnarequirerxproof=1')
    if ($connectTo) { $args += "-connect=$connectTo" }
    if ($reindexChainstate) { $args += '-reindex-chainstate=1' }
    $node.Process = Start-Process -FilePath $daemon -ArgumentList $args -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 80; ++$i) {
        Start-Sleep -Milliseconds 250
        if ($node.Process.HasExited) { throw "Node $($node.Name) exited: $($node.Process.ExitCode)" }
        try {
            $height = & $cli '-regtest' "-datadir=$($node.Dir)" "-rpcport=$($node.RPC)" getblockcount 2>$null
            if ($LASTEXITCODE -eq 0 -and $height -match '^\d+$') { return }
        } catch { }
    }
    throw "Node $($node.Name) RPC startup timed out"
}

function Stop-Node($node) {
    if ($null -eq $node.Process -or $node.Process.HasExited) { return }
    Call-Node $node stop | Out-Null
    if (!$node.Process.WaitForExit(20000)) { throw "Node $($node.Name) did not stop cleanly" }
}

function Wait-Tip($node, [string]$wanted, [int]$seconds = 20) {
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
    Assert-Test ((Call-Node $a getblockcount) -eq '0' -and (Call-Node $b getblockcount) -eq '0') 'Two opted-in nodes start at shared SHA genesis'

    # Try a regular SHA miner which does not attach RandomX evidence.
    # Whether its RPC itself reports failure varies; the tip MUST NOT advance.
    try { Call-Node $a generatetodescriptor @('1', 'raw(51)') | Out-Null } catch { Write-Host "Expected SHA-only rejection: $_" }
    Assert-Test ((Call-Node $a getblockcount) -eq '0') 'Unattested SHA block rejected by connecting node'

    $preparedA = Call-Json $a dnarxprepare @('raw(51)', '1', '2000')
    Assert-Test ($preparedA.prepared -and !$preparedA.reused -and $preparedA.sha_parent -eq (Call-Node $a getbestblockhash)) 'Independent RandomX worker prepares evidence bound to SHA genesis'
    $preparedAgain = Call-Json $a dnarxprepare @('raw(51)', '1', '2000')
    Assert-Test ($preparedAgain.reused -and $preparedAgain.rx_nonce -eq $preparedA.rx_nonce) 'Unchanged SHA candidate reuses exact RandomX proof'
    $readyA = Call-Json $a dnarxproofstatus
    Assert-Test ($readyA.ready_for_tip -and $readyA.has_prepared_proof) 'Prepared RandomX proof available before SHA mining'

    $one = Call-Json $a dnashaattestmine @('raw(51)', '1', '2000', '1000000', 'true')
    Assert-Test ($one.height -eq 1 -and $one.consensus_requires_rx_proof -and $one.sha_subsidy_sats -eq 5000000000) 'Attested SHA block accepted, subsidy 50 BTCN2'
    Assert-Test ($one.rx_proof_source -eq 'prepared' -and $one.rx_hash_attempts -eq 0 -and $one.rx_prepared_hash_attempts -gt 0) 'SHA mining consumes previously prepared RandomX proof'
    Assert-Test ($one.randomx_blocks_created -eq 0 -and $one.randomx_subsidy_sats -eq 0) 'RandomX creates neither chain blocks nor subsidy'
    Assert-Test (Wait-Tip $b $one.blockhash) 'Peer B validates RandomX proof and syncs SHA block 1'

    Assert-Test (!(Call-Json $a dnarxproofstatus).ready_for_tip) 'Old RandomX proof invalidated by a new SHA tip'
    $strictRejected = $false
    try { Call-Node $a dnashaattestmine @('raw(51)', '1', '2000', '1000000', 'true') | Out-Null } catch { $strictRejected = $true }
    Assert-Test ($strictRejected -and (Call-Node $a getblockcount) -eq '1') 'SHA refuses a stale RandomX proof in strict prepared mode'

    $preparedB = Call-Json $b dnarxprepare @('raw(51)', '1', '2000')
    Assert-Test ($preparedB.prepared -and $preparedB.sha_parent -eq $one.blockhash) 'Peer B independently prepares RandomX evidence for next SHA block'
    $two = Call-Json $b dnashaattestmine @('raw(51)', '1', '2000', '1000000', 'true')
    Assert-Test ($two.height -eq 2 -and $two.consensus_requires_rx_proof) 'Peer B mines next attested SHA block'
    Assert-Test (Wait-Tip $a $two.blockhash) 'Peer A validates and syncs peer B SHA block 2'
    Assert-Test ((Call-Node $a verifychain @('3', '0')) -eq 'true' -and (Call-Node $b verifychain @('3', '0')) -eq 'true') 'Both chainstates verify'

    Stop-Node $b
    Call-Node $a invalidateblock @($two.blockhash) | Out-Null
    Assert-Test ((Call-Node $a getbestblockhash) -eq $one.blockhash) 'Reorg removes attested SHA block 2'
    Call-Node $a reconsiderblock @($two.blockhash) | Out-Null
    Assert-Test ((Call-Node $a getbestblockhash) -eq $two.blockhash) 'Reconsider restores attested SHA block and UTXO'

    Start-Node $b "127.0.0.1:$($a.P2P)"
    Assert-Test (Wait-Tip $b $two.blockhash) 'Restarted peer B retains valid attested chain'
    Assert-Test ((Call-Node $b verifychain @('3', '0')) -eq 'true') 'Restarted peer B verifies chain'
    Stop-Node $b
    Start-Node $b "127.0.0.1:$($a.P2P)" $true
    Assert-Test (Wait-Tip $b $two.blockhash) 'Reindexed peer B accepts both RandomX-attested SHA blocks'
    Assert-Test ((Call-Node $b verifychain @('3', '0')) -eq 'true') 'Rebuilt chainstate verifies after disk replay'
    $result = [ordered]@{status = 'PASS'; height = 2; sha_tip = $two.blockhash;
                           peer_a_port = $a.RPC; peer_b_port = $b.RPC;
                           randomx_blocks = 0; consensus_enforced_on_regtest = $true;
                           restart_and_reindex_chainstate = $true;
                           data_dir = $root}
    Write-Host ($result | ConvertTo-Json -Depth 4)
}
finally {
    try { Stop-Node $b } catch { Write-Warning "B stop failure: $_" }
    try { Stop-Node $a } catch { Write-Warning "A stop failure: $_" }
    if ($null -ne $result) {
        $result | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $root 'result.json') -Encoding UTF8
    }
    Write-Host "Isolated data and logs: $root"
}
