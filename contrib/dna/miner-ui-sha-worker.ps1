# Copyright (c) 2026 BTC Native2 contributors
# Continuous SHA-256d worker. Every block consumes a separate prepared V2 RandomX proof.
param(
    [Parameter(Mandatory=$true)][string]$DataDir,
    [ValidateRange(1025,65535)][int]$RpcPort = 29971,
    [ValidateRange(0,100000)][int]$MaxBlocks = 0,
    [Parameter(Mandatory=$true)][string]$ShaAddress,
    [Parameter(Mandatory=$true)][string]$RxAddress
)

$ErrorActionPreference = 'Stop'
$portableCli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
if (Test-Path $portableCli) {
    $cli = $portableCli
} else {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $cli = Join-Path $repo 'build-dna-wallet\bin\bitcoin-cli.exe'
}
$DataDir = [IO.Path]::GetFullPath($DataDir)
$statePath = Join-Path $DataDir 'miner-ui-sha-state.json'
$stopPath = Join-Path $DataDir 'miner-ui-sha-stop.request'
$rxStopPath = Join-Path $DataDir 'rx-proof-worker-stop.request'
$csvPath = Join-Path $DataDir 'miner-ui-blocks.csv'

function Invoke-NodeJson([string]$Method, [string[]]$Arguments = @()) {
    $prior = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $lines = & $cli '-regtest' "-datadir=$DataDir" "-rpcport=$RpcPort" '-rpcclienttimeout=90' $Method @Arguments 2>&1
        $exitCode = $LASTEXITCODE
    } finally { $ErrorActionPreference = $prior }
    if ($exitCode -ne 0) { throw "$Method RPC failed: $($lines -join ' ')" }
    return ($lines -join "`n" | ConvertFrom-Json)
}

function Save-State([object]$State) {
    $tmp = "$statePath.$PID.tmp"
    $State | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $tmp -Encoding UTF8
    Move-Item -LiteralPath $tmp -Destination $statePath -Force
}

$previous = $null
if (Test-Path $statePath) {
    try { $previous = Get-Content $statePath -Raw | ConvertFrom-Json } catch { }
}
$state = [ordered]@{
    pid = $PID
    started = (Get-Date).ToString('o')
    last_update = (Get-Date).ToString('o')
    stopped = $false
    rpc_port = $RpcPort
    sha_address = $ShaAddress
    rx_address = $RxAddress
    blocks_mined = 0
    previous_sessions_blocks = $(if ($previous) { [int]$previous.blocks_mined + [int]$previous.previous_sessions_blocks } else { 0 })
    last_block = $(if ($previous) { $previous.last_block } else { $null })
    last_error = ''
    metrics_csv = $csvPath
}
Save-State $state
$failedAttempts = 0

try {
    while (!(Test-Path -LiteralPath $stopPath) -and ($MaxBlocks -eq 0 -or $state.blocks_mined -lt $MaxBlocks)) {
        try {
            $proof = Invoke-NodeJson 'dnarxproofstatus'
            if (!$proof.ready_for_tip -or [int]$proof.proof_version -ne 2 -or !$proof.mining_job_id) {
                Start-Sleep -Milliseconds 600
                continue
            }

            $clock = [Diagnostics.Stopwatch]::StartNew()
            $block = Invoke-NodeJson 'dnashaattestmine' @($ShaAddress,'1','2000','1000000','true',$RxAddress,'1000')
            $clock.Stop()
            if ([int64]$block.sha_subsidy_sats -ne 5000000000 -or
                [int64]$block.sha_miner_payout_sats -ne 4500000000 -or
                [int64]$block.rx_miner_payout_sats -ne 500000000 -or
                [int]$block.rx_proof_version -ne 2 -or
                !$block.rx_proof_committed_in_sha -or $block.rx_proof_source -ne 'prepared') {
                throw "Block $($block.height) unexpectedly differs from 50 BTCN2 / V2 prepared / 45+5 payout."
            }

            $state.blocks_mined++
            $state.last_block = $block
            $state.last_error = ''
            $state.last_update = (Get-Date).ToString('o')
            Save-State $state
            [pscustomobject][ordered]@{
                timestamp = $state.last_update
                height = $block.height
                hash = $block.blockhash
                seconds = [Math]::Round($clock.Elapsed.TotalSeconds, 3)
                sha_hash_attempts = $block.sha_hash_attempts
                rx_prepared_hash_attempts = $block.rx_prepared_hash_attempts
                sha_payout_btcn2 = 45
                rx_payout_btcn2 = 5
                transactions_prevalidated = $block.transactions_prevalidated
            } | Export-Csv -LiteralPath $csvPath -Append -Encoding UTF8 -NoTypeInformation
            Write-Output "[$(Get-Date -Format HH:mm:ss)] BLOCK $($block.height) $($block.blockhash) SHA=45 RX=5"
            $failedAttempts = 0
        } catch {
            $message = $_.Exception.Message
            $state.last_error = $message
            $state.last_update = (Get-Date).ToString('o')
            Save-State $state
            Write-Warning $message
            # A proof can become stale while a new SHA candidate is assembled.
            if ($message -match 'No prepared RandomX proof matches|coordinator is busy') {
                Start-Sleep -Seconds 1
                continue
            }
            $failedAttempts++
            if ($failedAttempts -ge 6) {
                Write-Warning 'Stopping SHA mining after six consecutive unexpected errors.'
                break
            }
            Start-Sleep -Seconds 2
        }
    }
} finally {
    if ($MaxBlocks -gt 0 -and $state.blocks_mined -ge $MaxBlocks) {
        Set-Content -LiteralPath $rxStopPath -Value 'SHA block limit reached' -Encoding ASCII
        try { Invoke-NodeJson 'dnarxcancelprepare' | Out-Null } catch { }
    }
    $state.stopped = $true
    $state.last_update = (Get-Date).ToString('o')
    Save-State $state
    Remove-Item -LiteralPath $stopPath -Force -ErrorAction SilentlyContinue
}
