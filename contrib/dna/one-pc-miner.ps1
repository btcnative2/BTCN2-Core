# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
# One PC, one Bitcoin Core regtest chain: CPU RandomX attests first,
# then SHA256d creates the only block, coinbase and UTXO transition.
param(
    [ValidateSet('Run', 'Start', 'Mine', 'Status', 'Monitor', 'Stop')]
    [string]$Action = 'Run',
    [ValidateRange(0, 100000)] [int]$Blocks = 3,
    [ValidateRange(1025, 65535)] [int]$RpcPort = 29719,
    [ValidateRange(1, 100000)] [int]$RxMaxHashes = 2000,
    [ValidateRange(1, 100000000)] [int]$ShaMaxTries = 1000000,
    [switch]$RequirePrepared,
    [switch]$RequireJobBinding,
    [string]$ShaOutput = 'raw(51)',
    [string]$RxOutput = '',
    [ValidateRange(0, 9999)] [int]$RxShareBps = 0,
    [ValidateRange(0, 3600)] [int]$IntervalSeconds = 0,
    [ValidateRange(0, 100000)] [int]$Samples = 0,
    [string]$DataDir = ''
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$daemon = Join-Path $repo 'build-dna-lite\bin\btcnative2d.exe'
$cli = Join-Path $repo 'build-dna-lite\bin\bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) {
    throw 'Build the wallet-free regtest node with contrib\dna\build-windows-regtest.cmd first.'
}
if (!$DataDir) {
    $subdir = if ($RequireJobBinding) { 'one-pc-sha-rx-v2' } else { 'one-pc-sha-rx' }
    $DataDir = Join-Path $repo "build-dna-lite\$subdir"
}
$DataDir = [IO.Path]::GetFullPath($DataDir)
$statePath = Join-Path $DataDir 'one-pc-state.json'
$metricsName = if ($RequireJobBinding) { 'one-pc-v2-mining-metrics.csv' } else { 'one-pc-mining-metrics.csv' }
$metricsPath = Join-Path $DataDir $metricsName

if ($Action -in @('Run', 'Mine')) {
    if (($RxShareBps -eq 0) -ne [string]::IsNullOrWhiteSpace($RxOutput)) {
        throw 'Specify both -RxOutput and -RxShareBps (1..9999), or neither.'
    }
    if ($RxShareBps -gt 0 -and !$RequireJobBinding) {
        throw 'RX payout requires -RequireJobBinding and a fresh V2 regtest datadir.'
    }
}

function Invoke-Node([string]$Method, [string[]]$Params = @()) {
    if ($PSVersionTable.PSVersion.Major -lt 7) {
        $Params = @($Params | ForEach-Object { $_.Replace('"', '\"') })
    }
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $response = & $cli '-regtest' "-datadir=$DataDir" "-rpcport=$RpcPort" $Method @Params 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldPreference
    }
    if ($code -ne 0) {
        throw "BTCN2 regtest RPC $Method failed: $($response -join '; ')"
    }
    return ($response -join "`n").Trim()
}

function Invoke-NodeJson([string]$Method, [string[]]$Params = @()) {
    return Invoke-Node $Method $Params | ConvertFrom-Json
}

function Read-State {
    if (Test-Path $statePath) {
        $state = Get-Content $statePath -Raw | ConvertFrom-Json
        if ($state.rpc_port -ne $RpcPort) {
            throw "Existing session uses RPC port $($state.rpc_port). Pass -RpcPort $($state.rpc_port) or select another -DataDir."
        }
        if ($Action -in @('Run', 'Start', 'Mine') -and
            [bool]$state.require_job_binding -ne [bool]$RequireJobBinding) {
            throw 'Existing data uses a different RX proof version; pass matching -RequireJobBinding or use a fresh -DataDir.'
        }
        return $state
    }
    return $null
}

function Test-NodeReady {
    try { return (Invoke-Node getblockcount) -match '^\d+$' }
    catch { return $false }
}

function Start-Node {
    $state = Read-State
    if (Test-NodeReady) {
        if (!$state) { throw "A regtest RPC is already running on port $RpcPort but was not started by this script." }
        Write-Host "BTCN2 node already running: PID=$($state.pid) RPC=$RpcPort"
        return
    }
    if ($RequireJobBinding -and !$state -and (Test-Path (Join-Path $DataDir 'regtest\blocks'))) {
        throw 'Refusing to activate V2 on an existing untracked blockchain. Use a fresh -DataDir.'
    }
    New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
    $args = @('-regtest', ('"-datadir=' + $DataDir + '"'), "-rpcport=$RpcPort",
        '-server=1', '-listen=0', '-dnsseed=0', '-discover=0',
        '-printtoconsole=0', '-dnarequirerxproof=1')
    if ($RequireJobBinding) { $args += '-dnarequirerxjobbinding=1' }
    $proc = Start-Process -FilePath $daemon -ArgumentList $args -WindowStyle Hidden -PassThru
    for ($i = 0; $i -lt 100; ++$i) {
        Start-Sleep -Milliseconds 250
        if ($proc.HasExited) {
            throw "BTCN2 node exited with code $($proc.ExitCode). Inspect $DataDir\regtest\debug.log"
        }
        if (Test-NodeReady) {
            [ordered]@{ pid = $proc.Id; rpc_port = $RpcPort; data_dir = $DataDir;
                started = (Get-Date).ToString('o'); require_randomx = $true;
                require_job_binding = [bool]$RequireJobBinding } |
                ConvertTo-Json | Set-Content -Path $statePath -Encoding UTF8
            Write-Host "STARTED: BTC Native2 regtest PID=$($proc.Id), RPC=$RpcPort, RX V$(if ($RequireJobBinding) { '2' } else { '1' }) required."
            Write-Host "Data: $DataDir"
            return
        }
    }
    throw 'BTCN2 regtest node did not become ready within 25 seconds.'
}

function Get-NodeCPUSeconds {
    $state = Read-State
    if (!$state) { return $null }
    $proc = Get-Process -Id ([int]$state.pid) -ErrorAction SilentlyContinue
    if ($null -eq $proc) { return $null }
    return [double]$proc.CPU
}

function Upgrade-MetricsCsv {
    if (!(Test-Path $metricsPath)) { return }
    $header = Get-Content -LiteralPath $metricsPath -TotalCount 1
    if ($header -match 'rx_proof_source' -and $header -match 'sha_active_hashrate_hps') { return }
    $previousRows = @(Import-Csv -LiteralPath $metricsPath)
    Copy-Item -LiteralPath $metricsPath -Destination "$metricsPath.v1.bak" -ErrorAction Stop
    $previousRows | ForEach-Object {
        [pscustomobject][ordered]@{
            timestamp = $_.timestamp
            height = $_.height
            sha_block_hash = $_.sha_block_hash
            transactions_prevalidated = $_.transactions_prevalidated
            subsidy_sats = $_.subsidy_sats
            coinbase_sats = $_.coinbase_sats
            rx_hash_attempts = $_.rx_hash_attempts
            rx_active_hashrate_hps = $_.rx_active_hashrate_hps
            rx_proof_source = $_.rx_proof_source
            rx_proof_version = $_.rx_proof_version
            rx_job_id = $_.rx_job_id
            sha_miner_payout_sats = $_.sha_miner_payout_sats
            rx_miner_payout_sats = $_.rx_miner_payout_sats
            sha_hash_attempts = $_.sha_hash_attempts
            cycle_seconds = $_.cycle_seconds
            sha_active_hashrate_hps = $_.sha_active_hashrate_hps
            sha_attempts_per_total_cycle_second = $(if ($_.sha_attempts_per_total_cycle_second) {
                $_.sha_attempts_per_total_cycle_second
            } else { $_.sha_cycle_hps })
            node_cpu_pct_all_logical_cores = $_.node_cpu_pct_all_logical_cores
        }
    } | Export-Csv -LiteralPath $metricsPath -NoTypeInformation -Encoding UTF8
    Write-Host "Metrics CSV upgraded; old file backed up as $metricsPath.v1.bak"
}

function Show-Status {
    $state = Read-State
    if (!(Test-NodeReady)) {
        Write-Host "STOPPED: no BTC Native2 regtest RPC on $RpcPort. Data preserved: $DataDir"
        return
    }
    if (!$state) { throw 'Node is responding but is not recorded as owned by this script.' }
    $chain = Invoke-NodeJson getblockchaininfo
    $header = Invoke-NodeJson getblockheader @($chain.bestblockhash)
    $shaStats = Invoke-NodeJson getcpuminingstats
    $latest = $null
    if (Test-Path $metricsPath) {
        $latest = Import-Csv $metricsPath | Select-Object -Last 1
    }
    [ordered]@{
        status = 'RUNNING'; chain = $chain.chain; height = $chain.blocks;
        sha_tip = $chain.bestblockhash; sha_difficulty = $chain.difficulty;
        block_bits = $header.bits; randomx_proof_required = $true;
        randomx_job_binding_required = [bool]$state.require_job_binding;
        sha_cpu_active_hashrate_hps = $shaStats.active_hashrate_hps;
        node_pid = $state.pid; node_cpu_seconds = (Get-NodeCPUSeconds);
        last_mined = $latest; data_dir = $DataDir; metrics_csv = $metricsPath
    } | ConvertTo-Json -Depth 4
}

function Mine-Blocks {
    if (!(Test-NodeReady)) { throw 'BTCN2 node is stopped. Run -Action Start first.' }
    $state = Read-State
    if (!$state -or !$state.require_randomx) { throw 'Node is not recorded with the mandatory RandomX regtest rule.' }
    if ($RequireJobBinding -and !$RequirePrepared) {
        throw 'V2 one-PC dual-worker test requires -RequirePrepared and a running independent RX worker.'
    }
    Upgrade-MetricsCsv
    $mined = 0
    $totalRx = [uint64]0
    $totalSHA = [uint64]0
    $startHeight = [int](Invoke-Node getblockcount)
    Write-Host "MINING: one PC, RandomX CPU proof -> SHA-256d block -> shared UTXO (V$(if ($RequireJobBinding) { '2' } else { '1' }))"
    Write-Host "Start height=$startHeight | Blocks=$Blocks (0=until Ctrl+C) | RPC=$RpcPort"
    while ($Blocks -eq 0 -or $mined -lt $Blocks) {
        $cpuBefore = Get-NodeCPUSeconds
        $shaStatsBefore = Invoke-NodeJson getcpuminingstats
        $watch = [Diagnostics.Stopwatch]::StartNew()
        if ($RequirePrepared) {
            Write-Host 'SHA waiting for matching independent RX proof on current tip...'
            $ready = $false
            for ($poll = 0; $poll -lt 120; ++$poll) {
                $proof = Invoke-NodeJson dnarxproofstatus
                if ($proof.ready_for_tip -and [int]$proof.proof_version -eq $(if ($RequireJobBinding) { 2 } else { 1 })) {
                    $ready = $true
                    break
                }
                Start-Sleep -Seconds 1
            }
            if (!$ready) { throw 'Independent RandomX proof was not ready within 120 polls.' }
        }
        $mineArgs = @($ShaOutput, '1', "$RxMaxHashes", "$ShaMaxTries",
            "$($RequirePrepared.IsPresent.ToString().ToLowerInvariant())")
        if ($RxShareBps -gt 0) { $mineArgs += @($RxOutput, "$RxShareBps") }
        $block = Invoke-NodeJson dnashaattestmine $mineArgs
        $watch.Stop()
        $shaStatsAfter = Invoke-NodeJson getcpuminingstats
        $actualHeight = [int](Invoke-Node getblockcount)
        if (!$block.consensus_requires_rx_proof -or !$block.rx_proof_committed_in_sha -or
            $block.randomx_blocks_created -ne 0 -or $block.randomx_subsidy_sats -ne 0 -or
            $actualHeight -ne [int]$block.height) {
            throw "Block verification mismatch at height $actualHeight"
        }
        if ($RequireJobBinding -and ([int]$block.rx_proof_version -ne 2 -or
            $block.rx_proof_source -ne 'prepared' -or
            [string]::IsNullOrWhiteSpace($block.rx_mining_job_id) -or
            [long]$block.sha_miner_payout_sats + [long]$block.rx_miner_payout_sats -ne [long]$block.sha_coinbase_sats)) {
            throw "V2 job binding or coinbase split mismatch at height $actualHeight"
        }
        $mined++
        $totalRx += [uint64]$block.rx_hash_attempts + [uint64]$block.rx_prepared_hash_attempts
        $totalSHA += [uint64]$block.sha_hash_attempts
        $seconds = [Math]::Max($watch.Elapsed.TotalSeconds, 0.001)
        $shaActiveSeconds = [Math]::Max(0.0, [double]$shaStatsAfter.hashing_seconds -
            [double]$shaStatsBefore.hashing_seconds)
        $shaActiveHps = if ($shaActiveSeconds -gt 0) {
            [Math]::Round([double]$block.sha_hash_attempts / $shaActiveSeconds, 1)
        } else { $null }
        $cpuAfter = Get-NodeCPUSeconds
        $cpuPct = $null
        if ($null -ne $cpuBefore -and $null -ne $cpuAfter) {
            $cpuPct = [Math]::Round(100 * ($cpuAfter - $cpuBefore) /
                ($seconds * [Environment]::ProcessorCount), 1)
        }
        $row = [pscustomobject][ordered]@{
            timestamp = (Get-Date).ToString('o')
            height = $actualHeight
            sha_block_hash = $block.blockhash
            transactions_prevalidated = $block.transactions_prevalidated
            subsidy_sats = $block.sha_subsidy_sats
            coinbase_sats = $block.sha_coinbase_sats
            rx_hash_attempts = ([uint64]$block.rx_hash_attempts + [uint64]$block.rx_prepared_hash_attempts)
            rx_active_hashrate_hps = [Math]::Round([double]$block.rx_active_hashrate_hps, 1)
            rx_proof_source = $block.rx_proof_source
            rx_proof_version = $block.rx_proof_version
            rx_job_id = $block.rx_mining_job_id
            sha_miner_payout_sats = $block.sha_miner_payout_sats
            rx_miner_payout_sats = $block.rx_miner_payout_sats
            sha_hash_attempts = $block.sha_hash_attempts
            cycle_seconds = [Math]::Round($seconds, 3)
            sha_active_hashrate_hps = $shaActiveHps
            sha_attempts_per_total_cycle_second = [Math]::Round([double]$block.sha_hash_attempts / $seconds, 3)
            node_cpu_pct_all_logical_cores = $cpuPct
        }
        $row | Export-Csv -Path $metricsPath -Append -NoTypeInformation -Encoding UTF8
        Write-Host ("BLOCK #{0} | SHA={1} | RX={2} hashes @{3} H/s | SHA={4} hashes @{7} H/s active | {5:n2}s | node CPU={6}%" -f
            $row.height, $row.sha_block_hash, $row.rx_hash_attempts,
            $row.rx_active_hashrate_hps, $row.sha_hash_attempts,
            $row.cycle_seconds, $row.node_cpu_pct_all_logical_cores, $row.sha_active_hashrate_hps)
        if ($RequireJobBinding) {
            Write-Host "  V2 job=$($block.rx_mining_job_id) | prepared=$($block.rx_proof_source) | SHA payout=$($block.sha_miner_payout_sats) sats | RX payout=$($block.rx_miner_payout_sats) sats"
        }
        if ($IntervalSeconds -gt 0 -and ($Blocks -eq 0 -or $mined -lt $Blocks)) {
            Start-Sleep -Seconds $IntervalSeconds
        }
    }
    if ((Invoke-Node verifychain @('3', '0')) -ne 'true') { throw 'SHA chain failed verifychain after mining' }
    $height = [int](Invoke-Node getblockcount)
    Write-Host "PASS: mined=$mined SHA blocks, height=$height, RandomX blocks=0, verifychain=true"
    Write-Host "Attempts in this run: RandomX=$totalRx, SHA=$totalSHA"
    Write-Host "Metrics: $metricsPath"
}

function Monitor-Node {
    if (!(Test-NodeReady)) { throw 'BTCN2 node is stopped. Run -Action Start first.' }
    $interval = if ($IntervalSeconds -gt 0) { $IntervalSeconds } else { 5 }
    $previousHeight = [int](Invoke-Node getblockcount)
    $previousCPU = Get-NodeCPUSeconds
    $sample = 0
    Write-Host "MONITOR: each $interval seconds; Samples=$Samples (0=until Ctrl+C)"
    while ($Samples -eq 0 -or $sample -lt $Samples) {
        Start-Sleep -Seconds $interval
        $chain = Invoke-NodeJson getblockchaininfo
        $stats = Invoke-NodeJson getcpuminingstats
        $cpuNow = Get-NodeCPUSeconds
        $height = [int]$chain.blocks
        $blocksPerMinute = [Math]::Round(60.0 * ($height - $previousHeight) / $interval, 2)
        $cpuPct = if ($null -ne $previousCPU -and $null -ne $cpuNow) {
            [Math]::Round(100 * ($cpuNow - $previousCPU) / ($interval * [Environment]::ProcessorCount), 1)
        } else { $null }
        $latest = if (Test-Path $metricsPath) { Import-Csv $metricsPath | Select-Object -Last 1 } else { $null }
        $lastRX = if ($latest) { $latest.rx_active_hashrate_hps } else { 'n/a' }
        Write-Host ("[{0}] height={1} | SHA active={2:n1} H/s | last RX={3} H/s | CPU={4}% | new SHA blocks/min={5}" -f
            (Get-Date -Format 'HH:mm:ss'), $height, [double]$stats.active_hashrate_hps,
            $lastRX, $cpuPct, $blocksPerMinute)
        $previousHeight = $height
        $previousCPU = $cpuNow
        $sample++
    }
}

function Stop-Node {
    $state = Read-State
    if (!$state) { throw "No script-owned node recorded at $statePath" }
    if (Test-NodeReady) {
        Invoke-Node stop | Out-Null
        $node = Get-Process -Id ([int]$state.pid) -ErrorAction SilentlyContinue
        if ($null -ne $node -and !$node.WaitForExit(20000)) {
            throw 'Node shutdown timeout; inspect debug.log before retrying.'
        }
    }
    Write-Host "STOPPED: BTC Native2 regtest; blockchain and metrics remain in $DataDir"
}

switch ($Action) {
    'Start' { Start-Node }
    'Mine' { Mine-Blocks }
    'Status' { Show-Status }
    'Monitor' { Monitor-Node }
    'Stop' { Stop-Node }
    'Run' { Start-Node; Mine-Blocks; Show-Status }
}
