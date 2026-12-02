param(
    [ValidateSet('Host','Probe')][string]$Mode = 'Host',
    [Parameter(Mandatory=$true)][string]$CliPath,
    [Parameter(Mandatory=$true)][string]$DataDir,
    [int]$RpcPort = 30581,
    [string]$RpcConnect = '127.0.0.1',
    [ValidateSet('main','regtest')][string]$Network = 'regtest',
    [string]$Endpoint = '',
    [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = 'Stop'
if(!(Test-Path -LiteralPath $CliPath -PathType Leaf)){throw "CLI not found: $CliPath"}
if(!(Test-Path -LiteralPath $DataDir -PathType Container)){throw "Data directory not found: $DataDir"}
if($Mode -eq 'Probe' -and $Endpoint -notmatch '^(\[[0-9a-fA-F:]+\]|[A-Za-z0-9.-]+):([0-9]{1,5})$'){throw 'Probe mode requires a valid -Endpoint host:port.'}

$networkArgs = if($Network -eq 'regtest'){@('-regtest','-dnaprivatetestnet=1')}else{@()}
function Invoke-Core([string[]]$RpcArgs){
    $method = if($RpcArgs.Count){$RpcArgs[0]}else{'<empty>'}
    $raw = & $CliPath @networkArgs ("-datadir=$DataDir") ("-rpcconnect=$RpcConnect") ("-rpcport=$RpcPort") @RpcArgs 2>&1
    if($LASTEXITCODE -ne 0){throw "RPC '$method' failed: $($raw -join [Environment]::NewLine)"}
    return ($raw -join [Environment]::NewLine)
}
function Read-CoreJson([string[]]$RpcArgs){(Invoke-Core -RpcArgs $RpcArgs) | ConvertFrom-Json}

$before = Read-CoreJson @('getnetworkdiscoveryinfo')
if($Mode -eq 'Probe'){
    $hostName,$portText = if($Endpoint[0] -eq '['){
        $close=$Endpoint.IndexOf(']'); @($Endpoint.Substring(1,$close-1),$Endpoint.Substring($close+2))
    }else{
        $split=$Endpoint.LastIndexOf(':'); @($Endpoint.Substring(0,$split),$Endpoint.Substring($split+1))
    }
    $tcp = [Net.Sockets.TcpClient]::new()
    try{
        $task=$tcp.ConnectAsync($hostName,[int]$portText)
        $tcpReachable=$task.Wait([TimeSpan]::FromSeconds($TimeoutSeconds)) -and $tcp.Connected
    }finally{$tcp.Dispose()}
    if(!$tcpReachable){throw "TCP P2P endpoint is not reachable: $Endpoint"}

    Invoke-Core -RpcArgs @('addnode',$Endpoint,'onetry') | Out-Null
    $deadline=[DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    do{
        $peers=@(Read-CoreJson @('getpeerinfo'))
        $match=$peers | Where-Object {$_.addr -eq $Endpoint} | Select-Object -First 1
        if($match){break}
        Start-Sleep -Milliseconds 500
    }while([DateTime]::UtcNow -lt $deadline)
    if(!$match){throw "P2P handshake was not observed before timeout: $Endpoint"}
}

$after = Read-CoreJson @('getnetworkdiscoveryinfo')
$peers = @(Read-CoreJson @('getpeerinfo'))
[ordered]@{
    audit_version = 1
    generated_at_utc = [DateTime]::UtcNow.ToString('o')
    mode = $Mode
    network = $after.network
    genesis = $after.genesis
    endpoint = $Endpoint
    tcp_reachable = if($Mode -eq 'Probe'){$tcpReachable}else{$null}
    state_before = $before.state
    state_after = $after.state
    listening = $after.listening
    p2p_port = $after.p2p_port
    inbound = $after.inbound
    outbound = $after.outbound
    peers = @($peers | ForEach-Object {[ordered]@{
        address=$_.addr
        inbound=$_.inbound
        network=$_.network
        connection_type=$_.connection_type
        version=$_.version
        subver=$_.subver
    }})
} | ConvertTo-Json -Depth 5
