# Copyright (c) 2026 BTC Native2 contributors
# Resume a previously mined isolated three-node V4 test after a sync timeout.
param(
    [Parameter(Mandatory)][string]$TestDir,
    [string]$PackageDir = '',
    [ValidateRange(30, 900)][int]$TimeoutSeconds = 420
)

$ErrorActionPreference = 'Stop'
$TestDir = [IO.Path]::GetFullPath($TestDir)
$previousPath = Join-Path $TestDir 'test-result.json'
if (!(Test-Path -LiteralPath $previousPath -PathType Leaf)) {
    throw "Expected previous integration test report: $previousPath"
}
$previous = Get-Content -LiteralPath $previousPath -Raw | ConvertFrom-Json
if (!$previous.initial_competing_chains -or !$previous.initial_sync -or !$previous.peer_restart_sync) {
    throw 'Previous run did not finish competing-chain and restart-sync stages.'
}
if (!$PackageDir) {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $PackageDir = Join-Path $repo 'dist\BTCN2-Capacity-V4-MiningStudio-Windows-x64-20261119-Release4-P2P'
}
$controller = Join-Path $PackageDir 'miner-ui-v4-controller.ps1'
$cli = Join-Path $PackageDir 'bin\bitcoin-cli.exe'
foreach ($required in @($controller, $cli)) {
    if (!(Test-Path -LiteralPath $required -PathType Leaf)) { throw "Missing $required" }
}

$nodes = @{}
foreach ($index in 0..2) {
    $id = @('A', 'B', 'C')[$index]
    $nodes[$id] = [pscustomobject]@{
        Name = $id
        DataDir = (Join-Path $TestDir "node-$id")
        RpcPort = ([int]$previous.ports + 10 * $index)
        P2PPort = ([int]$previous.ports + 10 * $index + 2)
    }
    if (!(Test-Path -LiteralPath $nodes[$id].DataDir -PathType Container)) {
        throw "Missing test node $id data directory"
    }
}

function Invoke-Controller([object]$Node, [string]$Action, [string]$Peer = '') {
    $argsMap = @{
        Action = $Action
        DataDir = $Node.DataDir
        RpcPort = $Node.RpcPort
        P2PPort = $Node.P2PPort
        Listen = 1
        Peer = $Peer
    }
    $output = & $controller @argsMap
    $response = ($output -join "`n") | ConvertFrom-Json
    if ($response.status -ne 'OK') { throw "Node $($Node.Name) $Action failed: $output" }
    return $response
}

function Invoke-Rpc([object]$Node, [string]$Method, [string[]]$Arguments = @()) {
    $rpcArgs = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$($Node.DataDir)",
        "-rpcport=$($Node.RpcPort)", '-rpcclienttimeout=45', $Method) + $Arguments
    $output = & $cli @rpcArgs 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Node $($Node.Name) $Method failed: $output" }
    return (($output -join "`n") | ConvertFrom-Json)
}

$report = [ordered]@{
    passed = $false
    source_test = $previousPath
    previous_initial_competing_chains = $true
    previous_initial_sync = $true
    previous_peer_restart_sync = $true
    stronger_fork_reorg = $false
    shared_utxo = $false
    restart_persistence = $false
    coinbase_reward_btc = $null
    height = 0
    bestblockhash = ''
    utxo_commitment = ''
}
$started = New-Object System.Collections.Generic.List[object]

function Wait-ForConvergence([object[]]$Targets, [int]$Height, [string]$ExpectedHash) {
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    do {
        $observed = @()
        $matched = $true
        foreach ($node in $Targets) {
            try {
                $info = Invoke-Rpc $node 'getblockchaininfo'
                $observed += "$($node.Name):$($info.blocks)"
                if ($info.blocks -ne $Height -or $info.bestblockhash -ne $ExpectedHash) {
                    $matched = $false
                    break
                }
            } catch { $matched = $false; break }
        }
        if ($matched -and $observed.Count -eq $Targets.Count) { return }
        Start-Sleep -Seconds 2
    } while ((Get-Date) -lt $deadline)
    throw "Nodes did not converge to $Height/$ExpectedHash within $TimeoutSeconds seconds. Last observed: $($observed -join ', ')"
}

function Get-UtxoCommitment([object[]]$Targets) {
    $hashes = @($Targets | ForEach-Object {
        (Invoke-Rpc $_ 'gettxoutsetinfo').hash_serialized_3
    } | Select-Object -Unique)
    if ($hashes.Count -ne 1 -or !$hashes[0]) { throw 'UTXO commitments differ between nodes.' }
    return [string]$hashes[0]
}

try {
    foreach ($node in @($nodes.A, $nodes.B, $nodes.C)) {
        $null = Invoke-Controller $node 'StartNode'
        $started.Add($node)
    }
    $tipC = Invoke-Rpc $nodes.C 'getblockchaininfo'
    if ($tipC.blocks -le 5) { throw 'Independent C fork has insufficient SHA chainwork.' }
    $null = Invoke-Controller $nodes.C 'AddPeer' "127.0.0.1:$($nodes.A.P2PPort)"
    $null = Invoke-Controller $nodes.B 'AddPeer' "127.0.0.1:$($nodes.A.P2PPort)"
    Wait-ForConvergence @($nodes.A, $nodes.B, $nodes.C) $tipC.blocks $tipC.bestblockhash
    $report.stronger_fork_reorg = $true
    $report.height = [int]$tipC.blocks
    $report.bestblockhash = [string]$tipC.bestblockhash
    Write-Host "All three nodes converge on the independent stronger fork at height $($tipC.blocks)."

    $block = Invoke-Rpc $nodes.C 'getblock' @($tipC.bestblockhash, '2')
    $reward = ($block.tx[0].vout | Measure-Object -Property value -Sum).Sum
    if ([math]::Abs([double]$reward - 50) -gt 0.00000001) {
        throw "Unexpected SHA coinbase total: $reward BTCN2"
    }
    $report.coinbase_reward_btc = [double]$reward

    $report.utxo_commitment = Get-UtxoCommitment @($nodes.A, $nodes.B, $nodes.C)
    $report.shared_utxo = $true
    Write-Host "Canonical UTXO commitment: $($report.utxo_commitment)"

    $null = Invoke-Controller $nodes.B 'StopNode'
    Start-Sleep -Seconds 2
    $null = Invoke-Controller $nodes.B 'StartNode'
    Wait-ForConvergence @($nodes.A, $nodes.B, $nodes.C) $tipC.blocks $tipC.bestblockhash
    $restartHash = Get-UtxoCommitment @($nodes.A, $nodes.B, $nodes.C)
    if ($restartHash -ne $report.utxo_commitment) { throw 'UTXO changed after node B restart.' }
    $report.restart_persistence = $true
    $report.passed = $true
    Write-Host 'PASS: recovery after timeout, three-node convergence, 50 BTCN2 coinbase, UTXO and restart.' -ForegroundColor Green
} finally {
    foreach ($node in $started) {
        try { $null = Invoke-Controller $node 'StopNode' }
        catch { Write-Warning "Node $($node.Name) could not stop: $($_.Exception.Message)" }
    }
    $path = Join-Path $TestDir 'test-resume-result.json'
    [IO.File]::WriteAllText($path, ($report | ConvertTo-Json -Depth 6), [Text.UTF8Encoding]::new($false))
    Write-Host "Resumed test report: $path"
}
