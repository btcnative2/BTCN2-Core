param([switch]$ShowArguments, [switch]$TestMode, [string]$DataDir='')
$ErrorActionPreference='Stop'
$qt=Join-Path $PSScriptRoot 'app\btcnative2-qt.exe'
$cli=Join-Path $PSScriptRoot 'app\bin\bitcoin-cli.exe'
$peersPath=Join-Path $PSScriptRoot 'btcn2-peers.txt'
foreach($file in @($qt,$cli,$peersPath)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing package file: $file"}}

$rpcPort=if($TestMode){30781}else{30571}
$p2pPort=if($TestMode){30782}else{30572}
if(!$DataDir){$DataDir=Join-Path $env:LOCALAPPDATA 'BTCNative2\capacity-v4-public-onefile'}
$DataDir=[IO.Path]::GetFullPath($DataDir)
$peerFiles=@($peersPath,(Join-Path $env:LOCALAPPDATA 'BTCNative2\btcn2-peers.txt'))
$peers=@()
foreach($peerFile in $peerFiles){
    if(!(Test-Path -LiteralPath $peerFile -PathType Leaf)){continue}
    foreach($line in Get-Content -LiteralPath $peerFile){
        $peer=$line.Trim()
        if(!$peer -or $peer.StartsWith('#')){continue}
        if($peer -notmatch '^(\[[0-9a-fA-F:]+\]|[A-Za-z0-9.-]+):[0-9]{1,5}$'){throw "Invalid public peer in ${peerFile}: $peer"}
        $peers+=$peer
    }
}
$peers=@($peers|Select-Object -Unique -First 8)

$qtArgs=@('-regtest',('-datadir='+$DataDir),'-server=1','-rpcbind=127.0.0.1','-rpcallowip=127.0.0.1',("-rpcport=$rpcPort"),("-port=$p2pPort"),'-listen=1',("-bind=0.0.0.0:$p2pPort"),'-listenonion=0','-natpmp=0','-dnsseed=0','-discover=1','-checkblocks=1','-dbcache=64','-maxmempool=20','-par=1')
foreach($peer in $peers){$qtArgs+=("-addnode=$peer")}
if($TestMode){$qtArgs+='-disablewallet'}
if($ShowArguments){@{mode='decentralized-discovery';datadir=$DataDir;rpc_port=$rpcPort;p2p_port=$p2pPort;peer_files=$peerFiles;peers=$peers;state=$(if($peers.Count){'BOOTSTRAPPING'}else{'DISCOVERING'});arguments=$qtArgs}|ConvertTo-Json -Depth 3;return}

New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
if(Get-NetTCPConnection -LocalPort $rpcPort,$p2pPort -State Listen -ErrorAction SilentlyContinue){throw "BTCN2 ports $rpcPort/$p2pPort are occupied. No existing process was stopped."}
$process=Start-Process -FilePath $qt -ArgumentList $qtArgs -PassThru -WindowStyle $(if($TestMode){'Hidden'}else{'Normal'})
for($i=0;$i -lt 120;$i++){
    if($process.HasExited){throw "Qt exited with code $($process.ExitCode). See $DataDir\debug.log"}
    $old=$ErrorActionPreference
    try{$ErrorActionPreference='Continue';$reply=& $cli -regtest ("-datadir=$DataDir") ("-rpcport=$rpcPort") getblockcount 2>&1;$code=$LASTEXITCODE}finally{$ErrorActionPreference=$old}
    if($code -eq 0){Write-Output "Ready mode=decentralized-discovery profile=$DataDir height=$reply pid=$($process.Id)";return}
    Start-Sleep -Milliseconds 500
}
throw "Qt RPC did not become ready. See $DataDir\debug.log"
