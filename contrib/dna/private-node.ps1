# BTC Native2 DNA private experimental network: opt-in, isolated chainstate.
param(
    [ValidateSet('Start', 'Status', 'Stop')] [string]$Action = 'Status',
    [string]$DataDir = (Join-Path $env:LOCALAPPDATA 'BTCNative2\dna-private-node'),
    [ValidateRange(1025,65535)] [int]$RpcPort = 39443,
    [ValidateRange(1025,65535)] [int]$P2PPort = 39444,
    [string]$Connect = '',
    [switch]$AllowInbound
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$daemon = Join-Path $repo 'build-dna-private\bin\btcnative2d.exe'
$cli = Join-Path $repo 'build-dna-private\bin\bitcoin-cli.exe'
$genesis = '5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e'
$DataDir = [IO.Path]::GetFullPath($DataDir)
$rpcArgs = @('-regtest', '-dnaprivatetestnet=1', "-datadir=$DataDir", "-rpcport=$RpcPort")

function Rpc([string[]]$methodArgs) {
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { $result = & $cli @rpcArgs @methodArgs 2>&1; $status = $LASTEXITCODE }
    finally { $ErrorActionPreference = $old }
    if ($status -ne 0) { throw "RPC $($methodArgs[0]) failed: $($result -join '; ')" }
    return ($result -join "`n").Trim()
}

if (!(Test-Path $daemon) -or !(Test-Path $cli)) { throw 'Build bitcoind and bitcoin-cli with DNA RandomX first.' }

if ($Action -eq 'Start') {
    New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
    $nodeArgs = @('-regtest', '-dnaprivatetestnet=1', ('"-datadir=' + $DataDir + '"'),
        "-rpcport=$RpcPort", "-port=$P2PPort", '-server=1', '-dnsseed=0',
        '-discover=0', '-printtoconsole=0', '-dnarequirerxproof=1',
        '-dnarequirerxjobbinding=1', '-rpcbind=127.0.0.1')
    if ($AllowInbound) { $nodeArgs += @('-listen=1', "-bind=0.0.0.0:$P2PPort") }
    else { $nodeArgs += '-listen=0' }
    if ($Connect) { $nodeArgs += "-connect=$Connect" }
    $proc = Start-Process -FilePath $daemon -ArgumentList $nodeArgs -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 80; $i++) {
        Start-Sleep -Milliseconds 250
        if ($proc.HasExited) { throw "Node exited ($($proc.ExitCode)). See $DataDir\dna-private-testnet\debug.log" }
        try {
            $actual = Rpc @('getblockhash','0')
            if ($actual -eq $genesis) { break }
        } catch { }
    }
    if ($i -eq 80) { throw "Node did not start. Check $DataDir\dna-private-testnet\debug.log" }
}

$actualGenesis = Rpc @('getblockhash','0')
if ($actualGenesis -ne $genesis) { throw "Wrong chain! Expected DNA private genesis $genesis; got $actualGenesis" }
if ($Action -eq 'Stop') {
    Rpc @('stop')
    Write-Host 'Private BTC Native2 node shutdown requested; data remains on disk.'
} else {
    $info = Rpc @('getblockchaininfo') | ConvertFrom-Json
    $peers = Rpc @('getconnectioncount')
    Write-Host "DNA PRIVATE TESTNET | height=$($info.blocks) peers=$peers"
    Write-Host "genesis=$actualGenesis"
    Write-Host "bestblock=$($info.bestblockhash)"
    Write-Host "datadir=$DataDir\dna-private-testnet  RPC=127.0.0.1:$RpcPort  P2P=$P2PPort"
}
