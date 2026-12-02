# Copyright (c) 2026 BTC Native2 contributors
# V3 solo CPU worker. One candidate header and nonce must satisfy both PoW algorithms.
param(
    [Parameter(Mandatory=$true)][string]$DataDir,
    [ValidateRange(1025,65535)][int]$RpcPort = 29871,
    [ValidateRange(0,100000)][int]$MaxBlocks = 0,
    [Parameter(Mandatory=$true)][string]$ShaAddress,
    [ValidateRange(1,10000000)][int]$MaxTries = 10000,
    [ValidateRange(30,7200)][int]$RpcTimeoutSeconds = 900,
    [ValidateRange(1,30)][int]$RetryBaseSeconds = 5
)

$ErrorActionPreference = 'Stop'
$portableCli = Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe'
if (Test-Path -LiteralPath $portableCli) {
    $cli = $portableCli
} else {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $cli = Join-Path $repo 'build-dna-wallet\bin\bitcoin-cli.exe'
}
if (!(Test-Path -LiteralPath $cli)) { throw "Missing BTC Native2 CLI: $cli" }
$DataDir = [IO.Path]::GetFullPath($DataDir)
$statePath = Join-Path $DataDir 'miner-ui-v3-state.json'
$stopPath = Join-Path $DataDir 'miner-ui-v3-stop.request'
$csvPath = Join-Path $DataDir 'miner-ui-v3-blocks.csv'

function Save-State([object]$State) {
    $temp = "$statePath.$PID.tmp"
    $State | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $temp -Encoding UTF8
    Move-Item -LiteralPath $temp -Destination $statePath -Force
}

function Invoke-Mine {
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $lines = & $cli '-regtest' '-dnaprivatetestnet=1' "-datadir=$DataDir" "-rpcport=$RpcPort" `
            "-rpcclienttimeout=$RpcTimeoutSeconds" 'dnasameattemptmine' $ShaAddress "$MaxTries" 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldPreference
    }
    if ($code -ne 0) { throw "dnasameattemptmine: $($lines -join ' ')" }
    return ($lines -join "`n" | ConvertFrom-Json)
}

function Test-TransientRpcError([string]$Message) {
    return $Message -match '(?i)(coordinator is busy|timeout reached|timed out|timeout on transient error|Could not connect to the server|EOF reached|connection refused|Work queue depth exceeded|Loading block index)'
}

function Invoke-ReadRpc([string]$Method, [string[]]$Arguments = @()) {
    $oldPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $output = & $cli '-regtest' '-dnaprivatetestnet=1' "-datadir=$DataDir" "-rpcport=$RpcPort" `
            '-rpcclienttimeout=15' $Method @Arguments 2>&1
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldPreference
    }
    if ($exitCode -ne 0) { throw "$Method RPC failed: $($output -join ' ')" }
    if ($Method -eq 'getblockhash') { return ($output -join "`n").Trim() }
    return ($output -join "`n" | ConvertFrom-Json)
}

function Wait-Retry([int]$Seconds) {
    for ($remaining = $Seconds; $remaining -gt 0 -and !(Test-Path -LiteralPath $stopPath); --$remaining) {
        Start-Sleep -Seconds 1
    }
}

$previous = $null
if (Test-Path -LiteralPath $statePath) {
    try { $previous = Get-Content -LiteralPath $statePath -Raw | ConvertFrom-Json } catch { }
}
$state = [ordered]@{
    pid = $PID
    started = (Get-Date).ToString('o')
    last_update = (Get-Date).ToString('o')
    stopped = $false
    rpc_port = $RpcPort
    sha_address = $ShaAddress
    blocks_mined = 0
    previous_sessions_blocks = $(if ($previous) { [int]$previous.blocks_mined + [int]$previous.previous_sessions_blocks } else { 0 })
    recovered_blocks = 0
    previous_sessions_recovered_blocks = $(if ($previous) { [int]$previous.recovered_blocks + [int]$previous.previous_sessions_recovered_blocks } else { 0 })
    last_recovered_block = $(if ($previous) { $previous.last_recovered_block } else { $null })
    sha_attempts_total = $(if ($previous) { [int64]$previous.sha_attempts_total } else { [int64]0 })
    rx_checks_total = $(if ($previous) { [int64]$previous.rx_checks_total } else { [int64]0 })
    sha_hps = 0.0
    rx_hps = 0.0
    last_block = $(if ($previous) { $previous.last_block } else { $null })
    last_error = ''
    metrics_csv = $csvPath
}
Save-State $state

$failures = 0
$transientFailures = 0
$needsReconcile = $false
$lastObservedHeight = -1
try { $lastObservedHeight = [int](Invoke-ReadRpc 'getblockcount') } catch { }
# The previous RPC may have timed out while the node continued mining its block.
if ($previous -and $previous.last_block -and (Test-TransientRpcError ([string]$previous.last_error))) {
    $lastObservedHeight = [int]$previous.last_block.height
    $needsReconcile = $true
}

function Reconcile-ChainTip {
    $currentHeight = [int](Invoke-ReadRpc 'getblockcount')
    if ($lastObservedHeight -lt 0) {
        $script:lastObservedHeight = $currentHeight
        return
    }
    if ($currentHeight -lt $lastObservedHeight) {
        # An external reorganization requires a new baseline.
        $script:lastObservedHeight = $currentHeight
        return
    }
    for ($height = $lastObservedHeight + 1; $height -le $currentHeight; ++$height) {
        $hash = [string](Invoke-ReadRpc 'getblockhash' @("$height"))
        $block = Invoke-ReadRpc 'getblock' @($hash, '2')
        $payout = @($block.tx[0].vout | Where-Object {
            $_.scriptPubKey.address -eq $ShaAddress -and [decimal]$_.value -gt 0
        })
        if ($payout.Count -gt 0) {
            $state.blocks_mined++
            $state.recovered_blocks++
            $state.last_recovered_block = [ordered]@{
                height = $height
                blockhash = $hash
                nonce = [uint32]$block.nonce
            }
            Write-Output "[$(Get-Date -Format HH:mm:ss)] V3 block recovered height=$height hash=$hash (node accepted after RPC response was lost)"
        }
        $script:lastObservedHeight = $height
        Save-State $state
    }
}

try {
    while (!(Test-Path -LiteralPath $stopPath) -and ($MaxBlocks -eq 0 -or $state.blocks_mined -lt $MaxBlocks)) {
        if ($needsReconcile) {
            try {
                Reconcile-ChainTip
                $needsReconcile = $false
                $state.last_error = ''
                Save-State $state
            } catch {
                Write-Warning "V3 block reconciliation deferred: $($_.Exception.Message)"
            }
            if ($MaxBlocks -gt 0 -and $state.blocks_mined -ge $MaxBlocks) { break }
        }
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $shaTries = [int64]0
        $rxChecks = [int64]0
        $exhausted = $false
        try {
            $block = Invoke-Mine
            $shaTries = [int64]$block.sha_attempts
            $rxChecks = [int64]$block.sha_candidates
            if ($block.randomx_blocks_created -ne 0 -or $shaTries -lt $rxChecks -or
                $rxChecks -lt 1 -or [int64]$block.coinbase_sats -lt [int64]$block.sha_subsidy_sats) {
                throw 'V3 RPC returned inconsistent dual-PoW or coinbase information.'
            }
            $state.blocks_mined++
            $state.last_block = $block
            $lastObservedHeight = [int]$block.height
            $state.last_error = ''
            $failures = 0
            $transientFailures = 0
            Write-Output "[$(Get-Date -Format HH:mm:ss)] V3 block $($block.height) $($block.blockhash) nonce=$($block.nonce) SHA=$shaTries RX=$rxChecks coinbase=$($block.coinbase_sats) sats"
        } catch {
            $message = $_.Exception.Message
            if ($message -match 'Dual-PoW nonce budget exhausted:\s*(\d+) SHA tries,\s*(\d+) RandomX checks') {
                $shaTries = [int64]$Matches[1]
                $rxChecks = [int64]$Matches[2]
                $state.last_error = ''
                $exhausted = $true
                $failures = 0
                $transientFailures = 0
            } else {
                $state.last_error = $message
                if (Test-TransientRpcError $message) {
                    $needsReconcile = $true
                    $transientFailures++
                    $failures = 0
                    if ($transientFailures -le 2 -or ($transientFailures % 5) -eq 0) {
                        Write-Warning "Transient V3 RPC failure (retry $transientFailures): $message"
                    }
                } else {
                    $failures++
                    $transientFailures = 0
                    Write-Warning $message
                }
            }
        } finally {
            $clock.Stop()
            $seconds = [Math]::Max(0.001, $clock.Elapsed.TotalSeconds)
            $state.sha_attempts_total += $shaTries
            $state.rx_checks_total += $rxChecks
            $state.sha_hps = [Math]::Round($shaTries / $seconds, 2)
            $state.rx_hps = [Math]::Round($rxChecks / $seconds, 2)
            $state.last_update = (Get-Date).ToString('o')
            Save-State $state
        }

        if ($shaTries -gt 0) {
            [pscustomobject][ordered]@{
                timestamp = $state.last_update
                height = $(if ($exhausted) { '' } else { $state.last_block.height })
                hash = $(if ($exhausted) { '' } else { $state.last_block.blockhash })
                sha_attempts = $shaTries
                rx_checks = $rxChecks
                sha_hps = $state.sha_hps
                rx_checks_per_second = $state.rx_hps
                seconds = [Math]::Round($seconds, 3)
                exhausted = $exhausted
            } | Export-Csv -LiteralPath $csvPath -Append -Encoding UTF8 -NoTypeInformation
        }
        if ($failures -ge 6) {
            Write-Warning 'Stopping V3 miner after six consecutive non-transient RPC errors.'
            break
        }
        if ($transientFailures -gt 0) {
            Wait-Retry ([Math]::Min(30, $RetryBaseSeconds * [Math]::Pow(2, [Math]::Min(3, $transientFailures - 1))))
        } elseif ($failures -gt 0) {
            Wait-Retry 2
        }
    }
} finally {
    $state.stopped = $true
    $state.sha_hps = 0.0
    $state.rx_hps = 0.0
    $state.last_update = (Get-Date).ToString('o')
    Save-State $state
    Remove-Item -LiteralPath $stopPath -Force -ErrorAction SilentlyContinue
}
