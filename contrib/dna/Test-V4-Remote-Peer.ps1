# Copyright (c) 2026 BTC Native2 contributors
# Read-only health and TCP reachability probe for two independent V4 nodes.
param(
    [string]$PackageDir = '',
    [string]$DataDir = '',
    [ValidateRange(1, 65535)][int]$RpcPort = 30591,
    [ValidateRange(1, 65535)][int]$P2PPort = 30592,
    [string]$RemoteEndpoint = '',
    [ValidateRange(500, 30000)][int]$ConnectTimeoutMs = 6000
)

$ErrorActionPreference = 'Stop'
if (!$PackageDir) {
    if (Test-Path (Join-Path $PSScriptRoot 'bin\bitcoin-cli.exe')) {
        $PackageDir = $PSScriptRoot
    } else {
        $repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
        $PackageDir = Join-Path $repo 'build-dna-wallet-release'
    }
}
if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio' }
$cli = Join-Path $PackageDir 'bin\bitcoin-cli.exe'
if (!(Test-Path $cli -PathType Leaf)) { throw "BTC Native2 bitcoin-cli.exe not found: $cli" }

function Invoke-RpcJson([string]$Method) {
    $commandArgs = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$DataDir", "-rpcport=$RpcPort", '-rpcclienttimeout=20', $Method)
    $output = & $cli @commandArgs 2>&1
    if ($LASTEXITCODE -ne 0) { throw "V4 RPC $Method failed: $($output -join ' ')" }
    return (($output -join "`n") | ConvertFrom-Json)
}

function Test-TcpEndpoint([string]$Address, [int]$TimeoutMs) {
    $parsed = [regex]::Match($Address.Trim(), '^(?<host>\[[0-9a-fA-F:.%]+\]|[a-zA-Z0-9][a-zA-Z0-9.-]*):(?<port>[0-9]{1,5})$')
    if (!$parsed.Success) { throw 'RemoteEndpoint must be IPv4:port, hostname:port or [IPv6]:port.' }
    $hostName = $parsed.Groups['host'].Value.Trim('[', ']')
    $remotePort = [int]$parsed.Groups['port'].Value
    if ($remotePort -lt 1 -or $remotePort -gt 65535) { throw 'Remote P2P port is out of range.' }
    $socket = New-Object Net.Sockets.TcpClient
    try {
        $task = $socket.ConnectAsync($hostName, $remotePort)
        if (!$task.Wait($TimeoutMs)) { return $false }
        return [bool]$socket.Connected
    } catch { return $false }
    finally { $socket.Dispose() }
}

$rpcErrors = New-Object 'System.Collections.Generic.List[string]'
$chain = $null
$peerInfo = @()
$utxo = $null
try { $chain = Invoke-RpcJson 'getblockchaininfo' }
catch { $rpcErrors.Add($_.Exception.Message) }
if ($chain) {
    try { $peerInfo = @(Invoke-RpcJson 'getpeerinfo') | Where-Object { $_ -and $_.addr } }
    catch { $rpcErrors.Add($_.Exception.Message) }
    try { $utxo = Invoke-RpcJson 'gettxoutsetinfo' }
    catch { $rpcErrors.Add($_.Exception.Message) }
}
$listener = @(Get-NetTCPConnection -State Listen -LocalPort $P2PPort -ErrorAction SilentlyContinue).Count -gt 0
$remoteReachable = if ($RemoteEndpoint) { Test-TcpEndpoint $RemoteEndpoint $ConnectTimeoutMs } else { $null }
$result = [ordered]@{
    network = 'BTC Native2 V4 private regtest'
    local_data_dir = [IO.Path]::GetFullPath($DataDir)
    local_rpc = "127.0.0.1:$RpcPort"
    rpc_responding = [bool]$chain
    rpc_errors = @($rpcErrors.ToArray())
    p2p_port = $P2PPort
    p2p_listening = [bool]$listener
    remote_endpoint = $RemoteEndpoint
    remote_tcp_reachable = $remoteReachable
    height = if ($chain) { [int]$chain.blocks } else { $null }
    bestblockhash = if ($chain) { [string]$chain.bestblockhash } else { '' }
    utxo_commitment = if ($utxo) { [string]$utxo.hash_serialized_3 } else { '' }
    peer_count = @($peerInfo).Count
    peers = @($peerInfo | ForEach-Object {
        [ordered]@{ address = [string]$_.addr; inbound = [bool]$_.inbound; synced_blocks = [int]$_.synced_blocks }
    })
}
$result | ConvertTo-Json -Depth 6
