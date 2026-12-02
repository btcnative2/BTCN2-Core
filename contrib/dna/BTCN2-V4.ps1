# Copyright (c) 2026 BTC Native2 contributors
# BTCN2 V4.1 mainnet capacity-ticket node and solo miner.
param(
    [ValidateSet('Start', 'Stop', 'Status', 'Address', 'Mine')][string]$Action = 'Status',
    [string]$DataDir = '',
    [ValidateRange(1, 65535)][int]$RPCPort = 19531,
    [ValidateRange(1, 65535)][int]$P2PPort = 19532,
    [switch]$Listen,
    [string]$BindIP = '',
    [string]$AddNode = '',
    [string]$Address = '',
    [ValidateRange(0, 2147483647)][int]$Blocks = 1,
    [ValidateRange(1, 100000)][int]$RXTries = 300,
    [ValidateRange(1, 10000000)][int]$SHATries = 1000000
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$node = Join-Path $root 'bin\btcnative2d.exe'
$cli = Join-Path $root 'bin\bitcoin-cli.exe'
if (!$DataDir) { $DataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-V4.1-MiningStudio' }
$DataDir = [IO.Path]::GetFullPath($DataDir)
$rpcArgs = @("-datadir=$DataDir", "-rpcport=$RPCPort", '-rpcclienttimeout=900')

function Call-Node {
    param([string[]]$Command)
    $output = & $cli @rpcArgs @Command 2>&1
    if ($LASTEXITCODE -ne 0) { throw (($output | Out-String).Trim()) }
    return ($output | Out-String).Trim()
}

function Load-MinerWallet {
    # Windows PowerShell 5.1 wraps JSON arrays inside another array when @()
    # is used here. Preserve the actual JSON array for the loaded-wallet test.
    $wallets = Call-Node @('listwallets') | ConvertFrom-Json
    if ('miner' -in $wallets) { return }
    try {
        $null = Call-Node @('loadwallet', 'miner')
    } catch {
        $walletInfo = Call-Node @('listwalletdir') | ConvertFrom-Json
        if ('miner' -in @($walletInfo.wallets | ForEach-Object { $_.name })) { throw }
        $null = Call-Node @('createwallet', 'miner')
    }
}

try {
    if (!(Test-Path -LiteralPath $cli -PathType Leaf)) { throw "Missing $cli" }
    if ($Action -eq 'Start') {
        if (!(Test-Path -LiteralPath $node -PathType Leaf)) { throw "Missing $node" }
        if ($RPCPort -eq $P2PPort) { throw 'RPCPort and P2PPort must differ.' }
        New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
        try {
            $chain = Call-Node @('getblockchaininfo') | ConvertFrom-Json
            Write-Host "V4 node already running. Height=$($chain.blocks). DataDir=$DataDir"
            exit 0
        } catch { }
        $nodeArgs = @(
            '-btcn2autobootstrap=1',
            "-datadir=`"$DataDir`"", "-blocksdir=`"$DataDir`"", '-server=1', '-dnsseed=0',
            '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1', "-rpcport=$RPCPort"
        )
        if ($Listen) {
            $nodeArgs += @('-listen=1', "-port=$P2PPort")
            if ($BindIP) {
                $bindAddress = $BindIP.Trim()
                if ($bindAddress.Contains(':') -and !$bindAddress.StartsWith('[')) {
                    $bindAddress = "[$bindAddress]"
                }
                $nodeArgs += "-bind=$($bindAddress):$P2PPort"
            }
        } else {
            $nodeArgs += '-listen=0'
        }
        if ($AddNode) { $nodeArgs += "-addnode=$AddNode" }
        $process = Start-Process -FilePath $node -ArgumentList ($nodeArgs -join ' ') -PassThru
        for ($i = 0; $i -lt 30; $i++) {
            Start-Sleep -Milliseconds 500
            if ($process.HasExited) { throw "V4.1 mainnet node exited with code $($process.ExitCode). Check $DataDir\debug.log" }
            try {
                $chain = Call-Node @('getblockchaininfo') | ConvertFrom-Json
                Write-Host "V4 node ready. PID=$($process.Id) Height=$($chain.blocks) RPC=127.0.0.1:$RPCPort"
                Write-Host "DataDir=$DataDir"
                exit 0
            } catch { }
        }
        throw "V4.1 mainnet node RPC did not become ready. Check $DataDir\debug.log"
    }

    if ($Action -eq 'Stop') {
        Write-Host (Call-Node @('stop'))
        exit 0
    }

    if ($Action -eq 'Status') {
        $chain = Call-Node @('getblockchaininfo') | ConvertFrom-Json
        Write-Host "V4.1 mainnet height=$($chain.blocks) tip=$($chain.bestblockhash) difficulty=$($chain.difficulty)"
        Write-Host "DataDir=$DataDir"
        exit 0
    }

    Load-MinerWallet
    if ($Action -eq 'Address') {
        Write-Host "Your V4.1 mainnet payout address: $(Call-Node @('-rpcwallet=miner', 'getnewaddress'))"
        exit 0
    }

    if ($Action -eq 'Mine') {
        if (!$Address) { $Address = Call-Node @('-rpcwallet=miner', 'getnewaddress') }
        Write-Host "Mining BTCN2 V4.1 mainnet. Payout address=$Address. Blocks=$Blocks (0=continuous)."
        Write-Host 'Press Ctrl+C to stop after the current RPC returns.'
        $mined = 0
        [int64]$nextRXNonce = 0
        while ($Blocks -eq 0 -or $mined -lt $Blocks) {
            if ($nextRXNonce -gt [int64]::MaxValue - $RXTries) { throw 'RandomX ticket nonce space exhausted.' }
            $block = Call-Node @('dnacapacitymine', $Address, "$RXTries", "$SHATries", "$nextRXNonce") | ConvertFrom-Json
            $nextRXNonce += [int64]$RXTries
            if ($block.status -eq 'budget_exhausted') {
                Write-Host "Continuing with fresh tickets: SHA=$($block.sha_attempts) RX=$($block.rx_attempts) next nonce=$nextRXNonce"
                continue
            }
            if (!$block.blockhash) { throw "Unexpected dnacapacitymine result: $($block | ConvertTo-Json -Compress)" }
            $mined++
            Write-Host "Height=$($block.height) SHA=$($block.sha_attempts) RX=$($block.rx_attempts) Subsidy=$($block.sha_subsidy_sats) sat Block=$($block.blockhash)"
        }
        exit 0
    }
} catch {
    Write-Error $_.Exception.Message
    exit 1
}
