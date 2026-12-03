# Copyright (c) 2026 BTC Native2 contributors
param(
    [ValidateSet('StartNode','StartMining','Status','Stop','StopNode','SetRewardAddress','AddPeer')][string]$Action = 'Status',
    [string]$DataDir = (Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-BackgroundMiner'),
    [int]$RpcPort = 19631,
    [int]$P2PPort = 19632,
    [string]$RewardAddress = '',
    [string]$Peer = '',
    [int]$MaxBlocks = 0
)
$ErrorActionPreference = 'Stop'
$DataDir = [IO.Path]::GetFullPath($DataDir)
$controller = Join-Path $PSScriptRoot 'miner-ui-v4-controller.ps1'
$params = @{DataDir=$DataDir;RpcPort=$RpcPort;P2PPort=$P2PPort;BackgroundWorker=$true}
if ($Action -eq 'Stop') {
    & $controller @params -Action StopMining
    $deadline = (Get-Date).AddSeconds(920)
    do {
        $state = & $controller @params -Action Status | ConvertFrom-Json
        if (!$state.sha_running) { break }
        if ((Get-Date) -gt $deadline) { throw 'Worker still finishing its RPC. Retry Stop; no process was forced to exit.' }
        Start-Sleep -Seconds 2
    } while ($true)
    & $controller @params -Action StopNode
    # Tor is retained for reuse, matching Studio's Stop Node behavior.
} else {
    & $controller @params -Action $Action -RewardAddress $RewardAddress -Peer $Peer -MaxBlocks $MaxBlocks
}
