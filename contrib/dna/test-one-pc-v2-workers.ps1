# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
# One SHA chain, independent continuously polling RX process, V2 payout and restart.
param(
    [ValidateRange(1025, 65535)] [int]$RpcPort = 29851,
    [string]$TestRoot = ''
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$miner = Join-Path $PSScriptRoot 'one-pc-miner.ps1'
$worker = Join-Path $PSScriptRoot 'rx-proof-worker.ps1'
$cli = Join-Path $repo 'build-dna-lite\bin\bitcoin-cli.exe'
if (!(Test-Path $cli)) { throw 'Build regtest node with contrib\dna\build-windows-regtest.cmd first.' }
if (!$TestRoot) {
    $TestRoot = Join-Path $repo ('build-dna-lite\dna-one-pc-v2\run-{0}' -f [guid]::NewGuid().ToString('N'))
}
$TestRoot = [IO.Path]::GetFullPath($TestRoot)
if (Test-Path -LiteralPath $TestRoot) { throw "TestRoot must be fresh: $TestRoot" }
$dataDir = Join-Path $TestRoot 'node'
$nodeStarted = $false
$workerStarted = $false

function Invoke-Rpc([string[]]$ArgsList) {
    $old = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $response = & $cli '-regtest' "-datadir=$dataDir" "-rpcport=$RpcPort" @ArgsList 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $old }
    if ($code -ne 0) { throw "RPC $($ArgsList[0]) failed: $($response -join '; ')" }
    return ($response -join "`n").Trim()
}

function Assert-True([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw "ASSERTION FAILED: $Message" }
}

try {
    & $miner -Action Start -RequireJobBinding -RpcPort $RpcPort -DataDir $dataDir
    $nodeStarted = $true
    Assert-True ((Invoke-Rpc @('getblockcount')) -eq '0') 'Fresh V2 chain must start at genesis'

    & $worker -Action Start -RpcPort $RpcPort -DataDir $dataDir -IntervalSeconds 1 `
        -Output 'raw(51)' -RxOutput 'raw(52)' -RxShareBps 1000
    $workerStarted = $true
    $prepared = $null
    for ($i = 0; $i -lt 120; ++$i) {
        $status = Invoke-Rpc @('dnarxproofstatus') | ConvertFrom-Json
        if ($status.ready_for_tip -and $status.proof_version -eq 2 -and $status.mining_job_id) {
            $prepared = $status
            break
        }
        Start-Sleep -Seconds 1
    }
    if (!$prepared) {
        $log = Join-Path $dataDir 'rx-proof-worker-errors.log'
        $errorsText = if (Test-Path $log) { Get-Content $log -Tail 15 | Out-String } else { 'no worker error log' }
        throw "Independent V2 RX worker did not prepare proof: $errorsText"
    }

    & $miner -Action Mine -RequireJobBinding -RequirePrepared -Blocks 1 -RpcPort $RpcPort `
        -DataDir $dataDir -ShaOutput 'raw(51)' -RxOutput 'raw(52)' -RxShareBps 1000
    $height = [int](Invoke-Rpc @('getblockcount'))
    Assert-True ($height -eq 1) 'Exactly one SHA block expected'
    $hash = Invoke-Rpc @('getbestblockhash')
    $block = Invoke-Rpc @('getblock', $hash, '2') | ConvertFrom-Json
    $shaPayout = ($block.tx[0].vout | Where-Object { $_.scriptPubKey.hex -eq '51' } |
        Measure-Object -Property value -Sum).Sum
    $rxPayout = ($block.tx[0].vout | Where-Object { $_.scriptPubKey.hex -eq '52' } |
        Measure-Object -Property value -Sum).Sum
    Assert-True ($shaPayout -eq 45 -and $rxPayout -eq 5) 'Coinbase must pay SHA 45 and RX 5 BTCN2'
    Assert-True ($block.tx[0].vout.Count -eq 4) 'Witness and V2 proof outputs required'
    Assert-True ((Invoke-Rpc @('verifychain', '3', '0')) -eq 'true') 'Chain must verify'

    & $worker -Action Stop -RpcPort $RpcPort -DataDir $dataDir
    for ($i = 0; $i -lt 40; ++$i) {
        $workerStatus = & $worker -Action Status -RpcPort $RpcPort -DataDir $dataDir | ConvertFrom-Json
        if (!$workerStatus.running) { break }
        Start-Sleep -Milliseconds 250
    }
    Assert-True (!$workerStatus.running) 'Independent worker must stop cooperatively'
    $workerStarted = $false
    Assert-True ((Invoke-Rpc @('getblockcount')) -eq "$height") `
        'Cancelling RandomX search must leave SHA full node and confirmed block available'

    & $miner -Action Stop -RpcPort $RpcPort -DataDir $dataDir
    $nodeStarted = $false
    & $miner -Action Start -RequireJobBinding -RpcPort $RpcPort -DataDir $dataDir
    $nodeStarted = $true
    Assert-True ((Invoke-Rpc @('getbestblockhash')) -eq $hash) 'SHA tip must survive clean restart'
    Assert-True ((Invoke-Rpc @('verifychain', '3', '0')) -eq 'true') 'Restored chain must verify V2 RX marker'

    $report = [ordered]@{
        status = 'PASS'; height = $height; sha_hash = $hash
        randomx_blocks = 0; sha_payout_btcn2 = $shaPayout; rx_payout_btcn2 = $rxPayout
        rx_job_id = $prepared.mining_job_id
        node_restart_verified = $true; verifychain = $true; data_dir = $dataDir
    }
    New-Item -ItemType Directory -Path $TestRoot -Force | Out-Null
    $report | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $TestRoot 'one-pc-v2-result.json') -Encoding UTF8
    Write-Host "PASS: independent V2 RX worker + SHA miner, SHA height $height, 45/5 BTCN2 coinbase, clean restart"
    Write-Host "Report: $(Join-Path $TestRoot 'one-pc-v2-result.json')"
} finally {
    if ($workerStarted) {
        try { & $worker -Action Stop -RpcPort $RpcPort -DataDir $dataDir } catch { Write-Warning $_ }
    }
    if ($nodeStarted) {
        try { & $miner -Action Stop -RpcPort $RpcPort -DataDir $dataDir } catch { Write-Warning $_ }
    }
}
