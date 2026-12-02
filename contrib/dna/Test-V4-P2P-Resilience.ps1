# Copyright (c) 2026 BTC Native2 contributors
# Isolated three-node V4 private-regtest integration test.
# Tests competing miner chains, P2P convergence, restart and deep reorg.
param(
    [string]$PackageDir = '',
    [string]$TestDir = '',
    [ValidateRange(20000, 60000)][int]$BasePort = 0,
    [ValidateRange(30, 600)][int]$TimeoutSeconds = 300
)

$ErrorActionPreference = 'Stop'
if (!$PackageDir) {
    $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
    $PackageDir = Join-Path $repo 'dist\BTCN2-Capacity-V4-MiningStudio-Windows-x64-20261119-Release4-P2P'
}
$PackageDir = [IO.Path]::GetFullPath($PackageDir)
$controller = Join-Path $PackageDir 'miner-ui-v4-controller.ps1'
$cli = Join-Path $PackageDir 'bin\bitcoin-cli.exe'
foreach ($binary in @($controller, $cli, (Join-Path $PackageDir 'bin\btcnative2d.exe'))) {
    if (!(Test-Path -LiteralPath $binary -PathType Leaf)) { throw "Missing $binary" }
}

if (!$TestDir) { $TestDir = Join-Path $env:TEMP ('btcn2-v4-p2p-resilience-' + [guid]::NewGuid().ToString('N')) }
$TestDir = [IO.Path]::GetFullPath($TestDir)
if (Test-Path -LiteralPath $TestDir) { throw "Test directory must be new: $TestDir" }

if (!$BasePort) {
    foreach ($candidate in 1..25) {
        $port = (Get-Random -Minimum 4100 -Maximum 5400) * 10
        $used = @(Get-NetTCPConnection -ErrorAction SilentlyContinue |
            Where-Object { $_.LocalPort -ge $port -and $_.LocalPort -le ($port + 21) })
        if (!$used.Count) { $BasePort = $port; break }
    }
}
if (!$BasePort -or $BasePort + 21 -gt 65535) { throw 'Could not reserve a free test port range.' }

$nodes = @{}
foreach ($id in @('A', 'B', 'C')) {
    $index = @('A', 'B', 'C').IndexOf($id)
    $nodes[$id] = [pscustomobject]@{
        Name = $id
        DataDir = (Join-Path $TestDir "node-$id")
        RpcPort = ($BasePort + ($index * 10))
        P2PPort = ($BasePort + ($index * 10) + 2)
        RewardAddress = ''
    }
}

function Invoke-Controller([object]$Node, [string]$Action, [string]$Peer = '') {
    $parameters = @{
        Action = $Action
        DataDir = $Node.DataDir
        RpcPort = $Node.RpcPort
        P2PPort = $Node.P2PPort
        Listen = 1
        Peer = $Peer
    }
    $output = & $controller @parameters
    if (!$output) { throw "Controller $Action on node $($Node.Name) returned no data." }
    $result = ($output -join "`n") | ConvertFrom-Json
    if ($Action -ne 'Status' -and $result.status -ne 'OK') { throw "Controller $Action failed: $output" }
    return $result
}

function Invoke-Rpc([object]$Node, [string]$Method, [string[]]$Arguments = @()) {
    $rpcTimeout = if ($Method -eq 'dnacapacitymine') { 900 } else { 45 }
    $commandArgs = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$($Node.DataDir)",
        "-rpcport=$($Node.RpcPort)", "-rpcclienttimeout=$rpcTimeout", $Method) + $Arguments
    $output = & $cli @commandArgs 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Node $($Node.Name) RPC $Method failed: $($output -join ' ')" }
    return (($output -join "`n").Trim() | ConvertFrom-Json)
}

function Get-Chain([object]$Node) { return (Invoke-Rpc $Node 'getblockchaininfo') }

function Wait-Chain([object[]]$Targets, [int]$Height, [string]$Hash) {
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    do {
        $ok = $true
        foreach ($node in $Targets) {
            try {
                $chain = Get-Chain $node
                if ($chain.blocks -ne $Height -or $chain.bestblockhash -ne $Hash) { $ok = $false }
            } catch { $ok = $false }
        }
        if ($ok) { return }
        Start-Sleep -Milliseconds 800
    } while ((Get-Date) -lt $deadline)
    $current = @($Targets | ForEach-Object {
        try { $chain = Get-Chain $_; "$($_.Name):$($chain.blocks)/$($chain.bestblockhash)" }
        catch { "$($_.Name):RPC unavailable" }
    })
    throw "P2P sync timed out, expected $Height/$Hash. Observed: $($current -join '; ')"
}

function Mine([object]$Node, [int]$Count) {
    $last = $null
    for ($i = 0; $i -lt $Count; ++$i) {
        $last = Invoke-Rpc $Node 'dnacapacitymine' @($Node.RewardAddress, '500', '1000000')
        if ($last.sha_subsidy_sats -ne 5000000000) { throw "Invalid SHA subsidy at $($last.height)" }
        if ($last.randomx_blocks_created -ne 0) { throw 'RandomX unexpectedly created a block.' }
        if ($last.rx_tickets_found -lt 1) { throw 'SHA block accepted without a RandomX ticket.' }
    }
    Write-Host "Node $($Node.Name) mined $Count SHA blocks, height=$($last.height), RX tickets present."
    return $last
}

function Verify-UTXO([object[]]$Targets) {
    $utxos = @($Targets | ForEach-Object { Invoke-Rpc $_ 'gettxoutsetinfo' })
    $hashes = @($utxos | ForEach-Object { $_.hash_serialized_3 } | Select-Object -Unique)
    if ($hashes.Count -ne 1 -or !$hashes[0]) { throw 'Nodes disagree on the canonical UTXO commitment.' }
    Write-Host "Identical UTXO commitment across $($Targets.Count) nodes: $($hashes[0])"
    return $hashes[0]
}

$started = New-Object System.Collections.Generic.List[object]
$result = [ordered]@{
    passed = $false
    test_dir = $TestDir
    ports = $BasePort
    initial_competing_chains = $false
    initial_sync = $false
    peer_restart_sync = $false
    stronger_fork_reorg = $false
    shared_utxo = $false
    restart_persistence = $false
    height = 0
    bestblockhash = ''
    utxo_hash = ''
}

New-Item -ItemType Directory -Path $TestDir -Force | Out-Null
try {
    # Mine initial competing forks sequentially to minimize RandomX RAM usage.
    $nodes.A.RewardAddress = [string](Invoke-Controller $nodes.A 'StartNode').sha_address
    $started.Add($nodes.A)
    $genesis = (Get-Chain $nodes.A).bestblockhash
    $null = Mine $nodes.A 2
    $null = Invoke-Controller $nodes.A 'StopNode'
    Start-Sleep -Seconds 2

    $nodes.B.RewardAddress = [string](Invoke-Controller $nodes.B 'StartNode').sha_address
    $started.Add($nodes.B)
    if ((Get-Chain $nodes.B).bestblockhash -ne $genesis) { throw 'Nodes have different genesis blocks.' }
    $null = Mine $nodes.B 1
    $heightB = (Get-Chain $nodes.B).blocks
    if ($heightB -ne 1) { throw 'Independent mining branch B failed.' }
    $result.initial_competing_chains = $true

    $null = Invoke-Controller $nodes.A 'StartNode'
    $null = Invoke-Controller $nodes.B 'AddPeer' "127.0.0.1:$($nodes.A.P2PPort)"
    $tipA = Get-Chain $nodes.A
    Wait-Chain @($nodes.A, $nodes.B) $tipA.blocks $tipA.bestblockhash
    $result.initial_sync = $true
    Write-Host 'A/B converged after competing initial blocks.'

    $null = Invoke-Controller $nodes.B 'StopNode'
    Start-Sleep -Seconds 2
    $null = Mine $nodes.A 3
    $tipA = Get-Chain $nodes.A
    $null = Invoke-Controller $nodes.B 'StartNode'
    Wait-Chain @($nodes.A, $nodes.B) $tipA.blocks $tipA.bestblockhash
    $result.peer_restart_sync = $true
    Write-Host 'Node B reconnected and caught up automatically after restart.'

    # C mines an isolated stronger fork while A/B are stopped.
    $null = Invoke-Controller $nodes.B 'StopNode'
    $null = Invoke-Controller $nodes.A 'StopNode'
    Start-Sleep -Seconds 2
    $nodes.C.RewardAddress = [string](Invoke-Controller $nodes.C 'StartNode').sha_address
    $started.Add($nodes.C)
    if ((Get-Chain $nodes.C).bestblockhash -ne $genesis) { throw 'Node C has a different genesis.' }
    $null = Mine $nodes.C 6
    $tipC = Get-Chain $nodes.C
    if ($tipC.blocks -le $tipA.blocks) { throw 'Isolated fork C is not stronger than A/B.' }
    $null = Invoke-Controller $nodes.A 'StartNode'
    $null = Invoke-Controller $nodes.B 'StartNode'
    $null = Invoke-Controller $nodes.C 'AddPeer' "127.0.0.1:$($nodes.A.P2PPort)"
    Wait-Chain @($nodes.A, $nodes.B, $nodes.C) $tipC.blocks $tipC.bestblockhash
    $result.stronger_fork_reorg = $true
    Write-Host 'All three nodes reorganized to independent stronger C chain.'

    $result.utxo_hash = Verify-UTXO @($nodes.A, $nodes.B, $nodes.C)
    $result.shared_utxo = $true

    $null = Invoke-Controller $nodes.B 'StopNode'
    Start-Sleep -Seconds 2
    $null = Invoke-Controller $nodes.B 'StartNode'
    Wait-Chain @($nodes.A, $nodes.B, $nodes.C) $tipC.blocks $tipC.bestblockhash
    $restartUtxo = Verify-UTXO @($nodes.A, $nodes.B, $nodes.C)
    if ($restartUtxo -ne $result.utxo_hash) { throw 'UTXO changed after B restart.' }
    $result.restart_persistence = $true
    $result.passed = $true
    $result.height = [int]$tipC.blocks
    $result.bestblockhash = [string]$tipC.bestblockhash
    Write-Host 'PASS: independent mining, reconnect, stronger-chain reorg and UTXO persistence.' -ForegroundColor Green
} finally {
    foreach ($node in $started) {
        try { $null = Invoke-Controller $node 'StopNode' }
        catch { Write-Warning "Node $($node.Name) shutdown failed: $($_.Exception.Message)" }
    }
    $report = Join-Path $TestDir 'test-result.json'
    [IO.File]::WriteAllText($report, ($result | ConvertTo-Json -Depth 6), [Text.UTF8Encoding]::new($false))
    Write-Host "Test report: $report"
}
if (!$result.passed) { throw 'V4 P2P resilience test failed. See the test report and node debug.log files.' }
