# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
# Independent continuous RandomX CPU worker for the ONE-SHA-chain regtest.
# Each call prevalidates one immutable SHA parent / ordered transaction list.
param(
    [ValidateSet('Run', 'Start', 'Status', 'Stop')] [string]$Action = 'Status',
    [ValidateRange(1025, 65535)] [int]$RpcPort = 29719,
    [ValidateRange(1, 100000)] [int]$RxMaxHashes = 2000,
    [ValidateRange(1, 3600)] [int]$IntervalSeconds = 2,
    [string]$Output = 'raw(51)',
    [string]$RxOutput = '',
    [ValidateRange(0, 9999)] [int]$RxShareBps = 0,
    [string]$DataDir = ''
)

$ErrorActionPreference = 'Stop'
$portableCli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
if (Test-Path $portableCli) {
    $cli = $portableCli
} else {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $cli = Join-Path $repo 'build-dna-lite\bin\bitcoin-cli.exe'
}
if (!(Test-Path $cli)) { throw 'BTC Native2 bitcoin-cli.exe is missing.' }
if (!$DataDir) {
    if (Test-Path $portableCli) {
        $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2\solo-miner-v2'
    } else {
        $subdir = if ($RxShareBps -gt 0) { 'one-pc-sha-rx-v2' } else { 'one-pc-sha-rx' }
        $DataDir = Join-Path $repo "build-dna-lite\$subdir"
    }
}
$DataDir = [IO.Path]::GetFullPath($DataDir)
$statePath = Join-Path $DataDir 'rx-proof-worker-state.json'
$stopPath = Join-Path $DataDir 'rx-proof-worker-stop.request'
$csvName = if ($RxShareBps -gt 0) { 'rx-proof-worker-v2-metrics.csv' } else { 'rx-proof-worker-metrics.csv' }
$csvPath = Join-Path $DataDir $csvName

if ($Action -in @('Start', 'Run') -and
    (($RxShareBps -eq 0) -ne [string]::IsNullOrWhiteSpace($RxOutput))) {
    throw 'Specify both -RxOutput and -RxShareBps (1..9999), or neither.'
}

function Get-WorkerState {
    if (Test-Path -LiteralPath $statePath) {
        return Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json
    }
    return $null
}

function Test-WorkerAlive($state) {
    if (!$state -or !$state.pid) { return $false }
    # PID reuse must not cause Stop/Start to target unrelated applications.
    $process = Get-CimInstance Win32_Process -Filter "ProcessId=$($state.pid)" -ErrorAction SilentlyContinue
    return $null -ne $process -and
        $process.CommandLine -like '*rx-proof-worker.ps1*' -and
        $process.CommandLine -like '*-Action Run*'
}

function Save-WorkerState($data) {
    $temp = "$statePath.$PID.tmp"
    $data | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $temp -Encoding UTF8
    Move-Item -LiteralPath $temp -Destination $statePath -Force
}

function Invoke-NodeJson([string]$method, [string[]]$params = @()) {
    if ($PSVersionTable.PSVersion.Major -lt 7) {
        $params = @($params | ForEach-Object { $_.Replace('"', '\"') })
    }
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $result = & $cli '-regtest' "-datadir=$DataDir" "-rpcport=$RpcPort" $method @params 2>&1
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldPreference
    }
    if ($exitCode -ne 0) { throw "$method RPC failed: $($result -join '; ')" }
    return ($result -join "`n" | ConvertFrom-Json)
}

switch ($Action) {
    'Status' {
        $state = Get-WorkerState
        [ordered]@{
            running = (Test-WorkerAlive $state)
            worker = $state
            node_proof = $(try { Invoke-NodeJson 'dnarxproofstatus' } catch { @{ error = $_.Exception.Message } })
            metrics_csv = $(if ($state -and $state.metrics_csv) { $state.metrics_csv } else { $csvPath })
        } | ConvertTo-Json -Depth 6
        return
    }
    'Stop' {
        $state = Get-WorkerState
        if (!(Test-WorkerAlive $state)) {
            Write-Host 'RandomX proof worker already stopped.'
            return
        }
        Set-Content -LiteralPath $stopPath -Value 'stop requested' -Encoding Ascii
        # A proof search can be CPU-bound for thousands of hashes; interrupt its
        # node-side RPC search so this process can observe the stop request.
        try {
            $cancelled = Invoke-NodeJson 'dnarxcancelprepare'
            Write-Host "Regtest preparation cancellation requested=$($cancelled.cancel_requested)."
        } catch {
            Write-Warning "Could not interrupt in-flight RX RPC; cooperative stop may be delayed: $($_.Exception.Message)"
        }
        Write-Host "Stop requested for independent RandomX worker PID=$($state.pid); SHA node remains running."
        return
    }
    'Start' {
        New-Item -ItemType Directory -Force -Path $DataDir | Out-Null
        $state = Get-WorkerState
        if (Test-WorkerAlive $state) {
            if ($state.sha_output -ne $Output -or $state.rx_output -ne $RxOutput -or
                [int]$state.rx_share_bps -ne $RxShareBps -or [int]$state.rpc_port -ne $RpcPort) {
                throw 'Running RandomX worker has different SHA/RX payout or RPC settings; stop it before changing the job.'
            }
            Write-Host "Independent RandomX proof worker already running PID=$($state.pid)."
            return
        }
        Remove-Item -LiteralPath $stopPath -ErrorAction SilentlyContinue
        $args = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                  ('"' + $PSCommandPath + '"'), '-Action', 'Run',
                  '-RpcPort', "$RpcPort", '-RxMaxHashes', "$RxMaxHashes",
                  '-IntervalSeconds', "$IntervalSeconds", '-Output', ('"' + $Output + '"'),
                  '-DataDir', ('"' + $DataDir + '"'))
        if ($RxShareBps -gt 0) {
            $args += @('-RxOutput', ('"' + $RxOutput + '"'), '-RxShareBps', "$RxShareBps")
        }
        $proc = Start-Process -FilePath 'powershell.exe' -ArgumentList $args -WindowStyle Hidden -PassThru `
            -RedirectStandardOutput (Join-Path $DataDir 'rx-proof-worker.log') `
            -RedirectStandardError (Join-Path $DataDir 'rx-proof-worker-errors.log')
        # Publish the PID before the first CPU-bound dnarxprepare call completes.
        # Status and Stop must work while the RandomX proof is still calculating.
        Save-WorkerState ([ordered]@{
            pid = $proc.Id; started = (Get-Date).ToString('o'); last_update = (Get-Date).ToString('o')
            rpc_port = $RpcPort; sha_output = $Output; rx_output = $RxOutput
            rx_share_bps = $RxShareBps; metrics_csv = $csvPath
            completed_polls = 0; errors = 0; last_error = ''; last_proof = $null
        })
        Write-Host "RandomX proof worker started PID=$($proc.Id), RPC=$RpcPort."
        Write-Host "Status: powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Action Status"
        return
    }
    'Run' {
        New-Item -ItemType Directory -Force -Path $DataDir | Out-Null
        $state = Get-WorkerState
        if ((Test-WorkerAlive $state) -and [int]$state.pid -ne $PID) {
            throw "Another RandomX worker is running PID=$($state.pid)"
        }
        $started = (Get-Date).ToString('o')
        $completed = 0
        $failures = 0
        $last = $null
        $lastError = ''
        try {
            while (!(Test-Path -LiteralPath $stopPath)) {
                try {
                    $prepareArgs = @($Output, '1', "$RxMaxHashes")
                    if ($RxShareBps -gt 0) { $prepareArgs += @($RxOutput, "$RxShareBps") }
                    $last = Invoke-NodeJson 'dnarxprepare' $prepareArgs
                    $completed++
                    $lastError = ''
                    if (!$last.reused) {
                        [pscustomobject][ordered]@{
                            timestamp = (Get-Date).ToString('o')
                            sha_parent = $last.sha_parent
                            transaction_root = $last.transaction_root
                            proof_version = $last.proof_version
                            mining_job_id = $last.mining_job_id
                            rx_payout_sats = $last.rx_payout_sats
                            transactions = $last.transactions_prevalidated
                            rx_hash_attempts = $last.rx_hash_attempts
                            rx_hashrate_hps = $last.rx_hashrate_hps
                            rx_hashing_seconds = $last.rx_hashing_seconds
                        } | Export-Csv -LiteralPath $csvPath -Append -NoTypeInformation -Encoding UTF8
                        Write-Host "RX proof ready for SHA parent $($last.sha_parent), hashes=$($last.rx_hash_attempts)"
                    }
                } catch {
                    $lastError = $_.Exception.Message
                    if ((Test-Path -LiteralPath $stopPath) -and
                        $lastError -match 'RandomX preparation cancelled by worker') {
                        $lastError = ''
                        break
                    }
                    $failures++
                    Write-Warning $lastError
                }
                Save-WorkerState ([ordered]@{
                    pid = $PID; started = $started; last_update = (Get-Date).ToString('o')
                    rpc_port = $RpcPort; sha_output = $Output; rx_output = $RxOutput;
                    rx_share_bps = $RxShareBps; metrics_csv = $csvPath
                    completed_polls = $completed; errors = $failures
                    last_error = $lastError; last_proof = $last
                })
                Start-Sleep -Seconds $IntervalSeconds
            }
        } finally {
            # Stop is cooperative: no other process is killed and node stays up.
            Remove-Item -LiteralPath $stopPath -ErrorAction SilentlyContinue
            Save-WorkerState ([ordered]@{
                pid = $PID; started = $started; last_update = (Get-Date).ToString('o')
                stopped = $true; rpc_port = $RpcPort; sha_output = $Output;
                rx_output = $RxOutput; rx_share_bps = $RxShareBps;
                metrics_csv = $csvPath; completed_polls = $completed
                errors = $failures; last_error = $lastError; last_proof = $last
            })
        }
    }
}
