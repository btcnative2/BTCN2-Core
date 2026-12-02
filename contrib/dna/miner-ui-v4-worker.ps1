# Copyright (c) 2026 BTC Native2 contributors
# Cooperative, restart-safe solo CPU worker for the V4.1 mainnet capacity-ticket chain.
param(
    [Parameter(Mandatory = $true)][string]$DataDir,
    [ValidateRange(1, 65535)][int]$RpcPort = 19531,
    [Parameter(Mandatory = $true)][string]$ShaAddress,
    [ValidateRange(0, 2147483647)][int]$MaxBlocks = 0,
    [ValidateRange(1, 100000)][int]$RXTries = 300,
    [ValidateRange(1, 10000000)][int]$SHATries = 1000000
)

$ErrorActionPreference = 'Stop'
$DataDir = [IO.Path]::GetFullPath($DataDir)
$networkPath = Join-Path $DataDir 'miner-ui-v4-network.json'
$studioRegtest = (Test-Path -LiteralPath $networkPath) -and
    ([string](Get-Content -LiteralPath $networkPath -Raw -Encoding UTF8 | ConvertFrom-Json).chain -eq 'regtest')
$cli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
if (!(Test-Path -LiteralPath $cli)) {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $cli = Join-Path $repo 'build-dna-wallet-release\bin\bitcoin-cli.exe'
}
if (!(Test-Path -LiteralPath $cli)) { throw "Missing V4 bitcoin-cli.exe: $cli" }
$statePath = Join-Path $DataDir 'miner-ui-v4-state.json'
$stopPath = Join-Path $DataDir 'miner-ui-v4-stop.request'
$logPath = Join-Path $DataDir 'miner-ui-v4-blocks.csv'

function Save-State {
    $state.last_update = (Get-Date).ToString('o')
    $temp = "$statePath.$PID.tmp"
    try {
        [IO.File]::WriteAllText($temp, ($state | ConvertTo-Json -Depth 12), [Text.UTF8Encoding]::new($true))
        Move-Item -LiteralPath $temp -Destination $statePath -Force
    } finally { Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue }
}

function Invoke-Mine([int64]$RXStart) {
    $old = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $chainArgs = $(if ($studioRegtest) { @('-regtest', '-dnaprivatetestnet=1') } else { @() })
        $output = & $cli @chainArgs "-datadir=$DataDir" `
            "-rpcport=$RpcPort" '-rpcclienttimeout=900' 'dnacapacitymine' `
            $ShaAddress "$RXTries" "$SHATries" "$RXStart" 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $old }
    if ($code -ne 0) { throw "dnacapacitymine ($code): $($output -join ' ')" }
    return ($output -join "`n" | ConvertFrom-Json)
}

function Wait-ForRetry([int]$Seconds) {
    for ($i = 0; $i -lt $Seconds -and !(Test-Path -LiteralPath $stopPath); ++$i) {
        Start-Sleep -Seconds 1
    }
}

$previous = $null
if (Test-Path -LiteralPath $statePath) {
    try { $previous = Get-Content -LiteralPath $statePath -Raw -Encoding UTF8 | ConvertFrom-Json } catch { }
}
$state = [ordered]@{
    pid = $PID
    started = (Get-Date).ToString('o')
    last_update = (Get-Date).ToString('o')
    stopped = $false
    sha_address = $ShaAddress
    rpc_port = $RpcPort
    blocks_mined = 0
    previous_sessions_blocks = $(if ($previous) { [int64]$previous.blocks_mined + [int64]$previous.previous_sessions_blocks } else { [int64]0 })
    sha_attempts_total = $(if ($previous) { [int64]$previous.sha_attempts_total } else { [int64]0 })
    rx_attempts_total = $(if ($previous) { [int64]$previous.rx_attempts_total } else { [int64]0 })
    tickets_found_total = $(if ($previous) { [int64]$previous.tickets_found_total } else { [int64]0 })
    next_rx_nonce = $(if ($previous -and $null -ne $previous.next_rx_nonce) { [int64]$previous.next_rx_nonce } else { [int64]0 })
    budget_exhaustions = $(if ($previous -and $null -ne $previous.budget_exhaustions) { [int64]$previous.budget_exhaustions } else { [int64]0 })
    sha_hps = 0.0
    rx_hps = 0.0
    last_block = $(if ($previous) { $previous.last_block } else { $null })
    last_error = ''
}

Save-State
$errors = 0
try {
    while (!(Test-Path -LiteralPath $stopPath) -and ($MaxBlocks -eq 0 -or $state.blocks_mined -lt $MaxBlocks)) {
        $watch = [Diagnostics.Stopwatch]::StartNew()
        try {
            if ($state.next_rx_nonce -gt [int64]::MaxValue - $RXTries) {
                throw 'RandomX ticket nonce space exhausted; restart with a fresh datadir.'
            }
            # Reserve before the RPC call. A crash may skip nonces, but cannot replay
            # previously hashed ticket/merkle-root search ranges after restart.
            $rxStart = [int64]$state.next_rx_nonce
            $state.next_rx_nonce += [int64]$RXTries
            Save-State
            $block = Invoke-Mine $rxStart
            $watch.Stop()
            $elapsed = [math]::Max(0.001, $watch.Elapsed.TotalSeconds)
            if ($block.status -notin @('block_mined', 'budget_exhausted') -and !$block.blockhash) {
                throw "Unexpected dnacapacitymine result: $($block | ConvertTo-Json -Compress)"
            }
            $state.sha_hps = [math]::Round([double]$block.sha_attempts / $elapsed, 2)
            $state.rx_hps = [math]::Round([double]$block.rx_attempts / $elapsed, 2)
            $state.sha_attempts_total += [int64]$block.sha_attempts
            $state.rx_attempts_total += [int64]$block.rx_attempts
            $state.tickets_found_total += [int64]$block.rx_tickets_found
            if ($block.status -eq 'budget_exhausted') {
                $state.budget_exhaustions++
                $state.last_error = ''
                Save-State
                $errors = 0
                Write-Output ('[{0}] V4 searching: SHA={1}, RX={2}, tickets={3}; next ticket nonce={4}' -f `
                    (Get-Date -Format 'HH:mm:ss'), $block.sha_attempts, $block.rx_attempts,
                    $block.rx_tickets_found, $state.next_rx_nonce)
                continue
            }
            $state.blocks_mined++
            $state.last_block = $block
            $state.last_error = ''
            Save-State
            $errors = 0
            Write-Output ('[{0}] V4 BLOCK {1} {2} SHA={3} RX={4} tickets={5} coinbase={6} sats' -f `
                (Get-Date -Format 'HH:mm:ss'), $block.height, $block.blockhash, $block.sha_attempts,
                $block.rx_attempts, $block.rx_tickets_found, $block.sha_subsidy_sats)
            if (!(Test-Path -LiteralPath $logPath)) {
                'timestamp,height,blockhash,sha_attempts,rx_attempts,rx_tickets_found,coinbase_sats' |
                    Set-Content -LiteralPath $logPath -Encoding UTF8
            }
            ('{0},{1},{2},{3},{4},{5},{6}' -f (Get-Date).ToString('o'), $block.height,
                $block.blockhash, $block.sha_attempts, $block.rx_attempts,
                $block.rx_tickets_found, $block.sha_subsidy_sats) |
                Add-Content -LiteralPath $logPath -Encoding UTF8
        } catch {
            $watch.Stop()
            if (Test-Path -LiteralPath $stopPath) { break }
            $message = $_.Exception.Message
            $state.sha_hps = 0.0
            $state.rx_hps = 0.0
            # A peer may have mined the next block while this RPC was hashing.
            # This invalidates the candidate, but is not a node or worker failure.
            if ($message -match 'SHA tip changed|V4 capacity block did not become active tip') {
                $state.last_error = ''
                $errors = 0
                Save-State
                Write-Output "V4 mining: chain tip advanced; starting a fresh candidate."
                Wait-ForRetry 1
                continue
            }
            $state.last_error = $message
            Save-State
            Write-Warning "V4 mining: $message"
            $errors++
            if ($errors -ge 6) { throw 'V4 worker stopped after six consecutive RPC errors.' }
            Wait-ForRetry ([math]::Min(20, 2 * $errors))
        }
    }
} catch {
    $state.last_error = $_.Exception.Message
    Write-Error $state.last_error
} finally {
    $state.stopped = $true
    $state.sha_hps = 0.0
    $state.rx_hps = 0.0
    Save-State
    Remove-Item -LiteralPath $stopPath -Force -ErrorAction SilentlyContinue
}
