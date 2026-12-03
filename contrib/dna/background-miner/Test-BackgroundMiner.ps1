# Copyright (c) 2026 BTC Native2 contributors
param(
    [Parameter(Mandatory=$true)][string]$PackageDir,
    [Parameter(Mandatory=$true)][string]$ScratchDir,
    [int]$RpcPort = 39871,
    [int]$P2PPort = 39872
)
$ErrorActionPreference='Stop'
$PackageDir=(Resolve-Path -LiteralPath $PackageDir).Path
$ScratchDir=[IO.Path]::GetFullPath($ScratchDir)
if (Test-Path -LiteralPath $ScratchDir) { throw 'Use a new scratch directory.' }
if (Get-NetTCPConnection -LocalPort $RpcPort,$P2PPort -State Listen -ErrorAction SilentlyContinue) { throw 'Test ports are busy.' }
New-Item -ItemType Directory -Path $ScratchDir | Out-Null
'{"chain":"regtest"}' | Set-Content -LiteralPath "$ScratchDir\miner-ui-v4-network.json" -Encoding UTF8
$common=@('-DataDir',('"'+$ScratchDir+'"'),'-RpcPort',"$RpcPort",'-P2PPort',"$P2PPort")
$controller=Join-Path $PackageDir 'miner-ui-v4-controller.ps1'
$control=@{DataDir=$ScratchDir;RpcPort=$RpcPort;P2PPort=$P2PPort;BackgroundWorker=$true}
$results=[ordered]@{}
function Assert-True($value,$message) { if (!$value) { throw $message } }
function Host-Action([string]$action,[string[]]$extra=@()) {
    $p=Start-Process "$PackageDir\ComputeWorker.exe" -WindowStyle Hidden -PassThru -ArgumentList ($common+@('-Action',$action)+$extra)
    if (!$p.WaitForExit(45000)) { throw "Host timed out: $action" }
    return $p.ExitCode
}
function Until([scriptblock]$condition,[int]$seconds=100) {
    $deadline=(Get-Date).AddSeconds($seconds)
    do { if (& $condition) { return }; Start-Sleep -Milliseconds 500 } while ((Get-Date)-lt $deadline)
    throw 'Condition timed out.'
}
try {
    Assert-True ((Host-Action 'StartNode') -eq 0) 'StartNode failed'
    $status=& $controller @control -Action Status | ConvertFrom-Json
    Assert-True ($status.online -and $status.network -eq 'BTCN2 REGTEST') 'Wrong network or offline'
    Assert-True ((Get-Process -Id $status.pid).MainWindowHandle -eq 0) 'Node has a window'
    $results.node_without_window='PASS'
    Assert-True ((Host-Action 'StartMining' @('-MaxBlocks','1')) -eq 0) 'Mining startup failed'
    Until { Test-Path -LiteralPath "$ScratchDir\miner-ui-v4-state.json" }
    $state=Get-Content "$ScratchDir\miner-ui-v4-state.json" -Raw | ConvertFrom-Json
    Assert-True ((Get-Process -Id $state.pid).ProcessName -eq 'ComputeWorker') 'Wrong worker name'
    Assert-True ((Get-Process -Id $state.pid).MainWindowHandle -eq 0) 'Worker has a window'
    $results.worker_without_window='PASS'
    Assert-True ((Host-Action 'StartMining') -ne 0) 'Duplicate worker was accepted'
    $results.duplicate_start_rejected='PASS'
    Until { (Get-Content "$ScratchDir\miner-ui-v4-state.json" -Raw | ConvertFrom-Json).stopped }
    $state=Get-Content "$ScratchDir\miner-ui-v4-state.json" -Raw | ConvertFrom-Json
    Assert-True ($state.blocks_mined -eq 1 -and $state.last_block.blockhash) 'No mined regtest block'
    $results.regtest_mining='PASS'
    $nonce=$state.next_rx_nonce
    Assert-True ((Host-Action 'StartMining' @('-RXTries','1','-SHATries','1')) -eq 0) 'Restart failed'
    Until { $s=Get-Content "$ScratchDir\miner-ui-v4-state.json" -Raw | ConvertFrom-Json; !$s.stopped -and $s.next_rx_nonce -gt $nonce }
    $results.nonce_reservation_restored='PASS'
    Assert-True ((Host-Action 'StopNode') -ne 0) 'Node stopped while miner active'
    $results.active_miner_shutdown_guard='PASS'
    & "$PackageDir\Manage-Background.ps1" -DataDir $ScratchDir -RpcPort $RpcPort -P2PPort $P2PPort -Action Stop
    Assert-True ((Host-Action 'Status') -eq 0) 'Status failed'
    $status=Get-Content "$ScratchDir\background-status.json" -Raw | ConvertFrom-Json
    Assert-True (!$status.online -and !$status.sha_running) 'Node/miner still running'
    $results.cooperative_shutdown='PASS'
    $results | ConvertTo-Json | Set-Content "$ScratchDir\TEST_RESULTS.json"
    $results | ConvertTo-Json
} finally {
    # Request shutdown only for this test directory; never force-kill production processes.
    & $controller @control -Action StopMining | Out-Null
    $deadline=(Get-Date).AddSeconds(45)
    while ((Get-Date)-lt $deadline) {
        $s=& $controller @control -Action Status | ConvertFrom-Json
        if (!$s.sha_running) { & $controller @control -Action StopNode | Out-Null; break }
        Start-Sleep -Seconds 1
    }
    $torState=[regex]::Escape((Join-Path $ScratchDir 'tor'))
    Get-CimInstance Win32_Process -Filter "Name='tor.exe'" | Where-Object {
        $_.ExecutablePath -ieq (Join-Path $PackageDir 'tor\tor.exe') -and
        $_.CommandLine -match ('(?i)(?:^|\s)--DataDirectory\s+(?:"'+$torState+'"|'+$torState+')(?=\s|$)')
    } | ForEach-Object { Stop-Process -Id $_.ProcessId }
}
