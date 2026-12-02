# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
# Repeatable, isolated single-SHA-chain V2 RandomX job-binding integration test.
param(
    [ValidateRange(1025, 65535)] [int]$PrimaryRpcPort = 29739,
    [ValidateRange(1025, 65535)] [int]$PeerRpcPort = 29742,
    [ValidateRange(1025, 65535)] [int]$PrimaryP2PPort = 29741,
    [switch]$DnaPrivateTestnet,
    [switch]$TestMatureUTXO,
    [string]$TestRoot = ''
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$buildBin = if ($DnaPrivateTestnet) { 'build-dna-private\bin' } else { 'build-dna-lite\bin' }
$daemon = Join-Path (Join-Path $repo $buildBin) 'btcnative2d.exe'
$cli = Join-Path (Join-Path $repo $buildBin) 'bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) { throw 'Build the DNA regtest node first.' }
if ($DnaPrivateTestnet) {
    # Windows/MSVC import libraries do not automatically deploy runtime DLLs.
    # Missing DLLs can leave a hidden Windows loader error while the RPC port
    # never appears; fail explicitly or install them from local vcpkg binaries.
    foreach ($library in @('event_core.dll', 'event_extra.dll')) {
        $destination = Join-Path (Join-Path $repo $buildBin) $library
        if (!(Test-Path $destination)) {
            $source = Join-Path $repo ("build-dna-lite\vcpkg_installed\x64-windows\bin\$library")
            if (!(Test-Path $source)) { throw "Missing $library; install the vcpkg runtime DLL alongside $daemon" }
            Copy-Item -LiteralPath $source -Destination $destination -ErrorAction Stop
        }
    }
}
if (!$TestRoot) {
    # Each run gets independent chainstate without deleting earlier test evidence.
    $TestRoot = Join-Path $repo ('build-dna-lite\dna-v2-integration\run-{0}' -f [guid]::NewGuid().ToString('N'))
}
$TestRoot = [IO.Path]::GetFullPath($TestRoot)
$firstDir = Join-Path $TestRoot 'sha-node'
$secondDir = Join-Path $TestRoot 'sync-peer'
$running = @{}
$privateFlag = @()
if ($DnaPrivateTestnet) { $privateFlag = @('-dnaprivatetestnet=1') }
$expectedGenesis = '5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e'

function Invoke-Rpc {
    param([string]$DataDir, [int]$Port, [string[]]$ArgsList, [switch]$ExpectFailure)
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $result = & $cli -regtest @privateFlag "-datadir=$DataDir" "-rpcport=$Port" @ArgsList 2>&1
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $previousPreference }
    $text = ($result | Out-String).Trim()
    if ($ExpectFailure) {
        if ($code -eq 0) { throw "RPC unexpectedly succeeded: $($ArgsList[0])" }
    } elseif ($code -ne 0) {
        throw "RPC failed ($code): $($ArgsList[0]): $text"
    }
    return $text
}

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (!$Condition) { throw "ASSERTION FAILED: $Message" }
}

function UIntLEHex {
    param([long]$Value, [ValidateSet(4, 8)] [int]$ByteCount)
    $bytes = [BitConverter]::GetBytes($Value)
    if (![BitConverter]::IsLittleEndian) { [array]::Reverse($bytes) }
    return [BitConverter]::ToString($bytes, 0, $ByteCount).Replace('-', '').ToLowerInvariant()
}

function ReverseHashHex {
    param([string]$Hash)
    if ($Hash -notmatch '^[0-9a-fA-F]{64}$') { throw 'Expected 32-byte transaction hash' }
    $pairs = [string[]]@([regex]::Matches($Hash, '..') | ForEach-Object { $_.Value })
    [array]::Reverse($pairs)
    return ($pairs -join '').ToLowerInvariant()
}

# Disposable regtest-only transaction using OP_TRUE/OP_2/OP_3 scripts.
# This exercises real mempool/UTXO consensus without wallet or private keys;
# these scripts must NEVER be used to receive real funds.
function Make-RegtestSpend {
    param([string]$PrevTxid, [int]$PrevVout,
          [long]$Amount1, [string]$Script1, [long]$Amount2 = 0, [string]$Script2 = '')
    $outputs = if ($Script2) { '02' } else { '01' }
    $raw = '02000000' + '01' + (ReverseHashHex $PrevTxid) + (UIntLEHex $PrevVout 4) + '00ffffffff' + $outputs
    $raw += (UIntLEHex $Amount1 8) + '01' + $Script1
    if ($Script2) { $raw += (UIntLEHex $Amount2 8) + '01' + $Script2 }
    return $raw + '00000000'
}

function Start-RegtestNode {
    param([string]$Name, [string]$DataDir, [int]$RpcPort, [int]$P2PPort,
          [bool]$Listen, [string]$Connect = '', [bool]$ReindexChainstate = $false)
    New-Item -ItemType Directory -Path $DataDir -Force | Out-Null
    $nodeArgs = @('-regtest', ('"-datadir=' + $DataDir + '"'),
        "-rpcport=$RpcPort", "-port=$P2PPort", '-server=1',
        '-dnsseed=0', '-discover=0', '-printtoconsole=0',
        '-dnarequirerxproof=1', '-dnarequirerxjobbinding=1')
    $nodeArgs += $privateFlag
    if ($Listen) { $nodeArgs += @('-listen=1', '-bind=127.0.0.1') }
    else { $nodeArgs += '-listen=0' }
    if ($Connect) { $nodeArgs += "-connect=$Connect" }
    if ($ReindexChainstate) { $nodeArgs += '-reindex-chainstate=1' }
    $p = Start-Process -FilePath $daemon -ArgumentList $nodeArgs -PassThru -WindowStyle Hidden
    $running[$Name] = @{Process = $p; DataDir = $DataDir; RpcPort = $RpcPort}
    for ($attempt = 0; $attempt -lt 100; ++$attempt) {
        Start-Sleep -Milliseconds 250
        if ($p.HasExited) { throw "$Name exited unexpectedly ($($p.ExitCode)): $DataDir\regtest\debug.log" }
        try {
            $height = Invoke-Rpc $DataDir $RpcPort @('getblockcount')
            if ($height -match '^\d+$') { return }
        } catch { }
    }
    throw "Timed out waiting for $Name"
}

function Stop-RegtestNode {
    param([string]$Name)
    if (!$running.ContainsKey($Name)) { return }
    $state = $running[$Name]
    try { Invoke-Rpc $state.DataDir $state.RpcPort @('stop') | Out-Null } catch { }
    try { $state.Process.WaitForExit(15000) | Out-Null } catch { }
    if (!$state.Process.HasExited) { throw "Node $Name failed graceful shutdown" }
    $running.Remove($Name)
}

try {
    Start-RegtestNode 'sha' $firstDir $PrimaryRpcPort $PrimaryP2PPort $true
    Start-RegtestNode 'peer' $secondDir $PeerRpcPort ($PrimaryP2PPort + 2) $false "127.0.0.1:$PrimaryP2PPort"
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getblockcount')) -eq '0') 'Use a new TestRoot for every independent run'
    Assert-True ((Invoke-Rpc $secondDir $PeerRpcPort @('getblockcount')) -eq '0') 'Peer must start at genesis'
    if ($DnaPrivateTestnet) {
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getblockhash', '0')) -eq $expectedGenesis) 'Private genesis must be unique'
        Assert-True ((Invoke-Rpc $secondDir $PeerRpcPort @('getblockhash', '0')) -eq $expectedGenesis) 'Peer must share private genesis'
    }

    $prepare = Invoke-Rpc $firstDir $PrimaryRpcPort @('dnarxprepare', 'raw(51)', '1', '2000', 'raw(52)', '1000') | ConvertFrom-Json
    Assert-True ($prepare.prepared -and $prepare.proof_version -eq 2) 'RandomX V2 evidence must be prepared'
    Assert-True ($prepare.rx_payout_sats -eq 500000000) 'Prototype RX share must be exactly 5 BTCN2'
    Assert-True (![string]::IsNullOrWhiteSpace($prepare.mining_job_id)) 'V2 mining job id must be present'

    $rejected = Invoke-Rpc $firstDir $PrimaryRpcPort @(
        'dnashaattestmine', 'raw(51)', '1', '2000', '1000000', 'true', 'raw(52)', '2000') -ExpectFailure
    Assert-True ($rejected -match 'No prepared RandomX proof matches') 'Prepared proof reuse for a different payout must be refused'
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getblockcount')) -eq '0') 'Rejected job must not mine SHA block'

    $mine = Invoke-Rpc $firstDir $PrimaryRpcPort @(
        'dnashaattestmine', 'raw(51)', '1', '2000', '1000000', 'true', 'raw(52)', '1000') | ConvertFrom-Json
    Assert-True ($mine.height -eq 1 -and $mine.rx_proof_version -eq 2) 'One SHA block must be mined with V2 evidence'
    Assert-True ($mine.rx_proof_source -eq 'prepared') 'SHA must consume prepared CPU RandomX evidence'
    Assert-True ($mine.rx_mining_job_id -eq $prepare.mining_job_id) 'Mining job binding must be unchanged'
    Assert-True ($mine.sha_coinbase_sats -eq 5000000000) 'Total coinbase must equal 50 BTCN2'
    Assert-True ($mine.sha_miner_payout_sats -eq 4500000000 -and $mine.rx_miner_payout_sats -eq 500000000) 'Payouts must total 50 BTCN2'
    Assert-True ($mine.randomx_blocks_created -eq 0 -and $mine.randomx_subsidy_sats -eq 0) 'RandomX has no blocks or subsidy'

    $block = Invoke-Rpc $firstDir $PrimaryRpcPort @('getblock', $mine.blockhash, '2') | ConvertFrom-Json
    $coinbase = $block.tx[0]
    Assert-True (($coinbase.vout | Where-Object {$_.scriptPubKey.hex -eq '51'} | Measure-Object -Property value -Sum).Sum -eq 45) 'SHA payout output mismatch'
    Assert-True (($coinbase.vout | Where-Object {$_.scriptPubKey.hex -eq '52'} | Measure-Object -Property value -Sum).Sum -eq 5) 'RX payout output mismatch'
    Assert-True ($coinbase.vout.Count -eq 4) 'Coinbase must include witness and V2 RX commitments'

    $synced = $false
    for ($attempt = 0; $attempt -lt 100; ++$attempt) {
        $info = Invoke-Rpc $secondDir $PeerRpcPort @('getblockchaininfo') | ConvertFrom-Json
        if ($info.bestblockhash -eq $mine.blockhash -and $info.blocks -eq 1) { $synced = $true; break }
        Start-Sleep -Milliseconds 250
    }
    Assert-True $synced 'Second node must P2P-sync and validate V2 proof'
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('verifychain', '3', '0')) -eq 'true') 'Primary verifychain'
    Assert-True ((Invoke-Rpc $secondDir $PeerRpcPort @('verifychain', '3', '0')) -eq 'true') 'Peer verifychain'

    Stop-RegtestNode 'peer'
    Invoke-Rpc $firstDir $PrimaryRpcPort @('invalidateblock', $mine.blockhash) | Out-Null
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getblockcount')) -eq '0') 'SHA block invalidation must undo chain tip'
    Invoke-Rpc $firstDir $PrimaryRpcPort @('reconsiderblock', $mine.blockhash) | Out-Null
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getbestblockhash')) -eq $mine.blockhash) 'SHA block reconsideration must restore tip'

    Stop-RegtestNode 'sha'
    Start-RegtestNode 'sha' $firstDir $PrimaryRpcPort $PrimaryP2PPort $true
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getbestblockhash')) -eq $mine.blockhash) 'Restart must restore SHA/RX V2 tip'
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('verifychain', '3', '0')) -eq 'true') 'Restarted node verifychain'
    Start-RegtestNode 'peer' $secondDir $PeerRpcPort ($PrimaryP2PPort + 2) $false "127.0.0.1:$PrimaryP2PPort"
    Assert-True ((Invoke-Rpc $secondDir $PeerRpcPort @('getbestblockhash')) -eq $mine.blockhash) 'P2P peer must retain block after restart'
    Assert-True ((Invoke-Rpc $secondDir $PeerRpcPort @('verifychain', '3', '0')) -eq 'true') 'Restarted peer verifychain'
    Stop-RegtestNode 'peer'
    Stop-RegtestNode 'sha'
    Start-RegtestNode 'sha' $firstDir $PrimaryRpcPort $PrimaryP2PPort $true '' $true
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getbestblockhash')) -eq $mine.blockhash) 'Reindex-chainstate must preserve V2 SHA/RX block'
    Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('verifychain', '3', '0')) -eq 'true') 'Reindexed SHA node verifychain'

    if ($TestMatureUTXO) {
        Assert-True $DnaPrivateTestnet 'Mature UTXO tests require the isolated DNA private profile'
        # Keep all coinbase issuance on SHA. The first coinbase becomes spendable
        # at height 101, and the following raw transactions share the same UTXO set.
        for ($height = 2; $height -le 101; ++$height) {
            Invoke-Rpc $firstDir $PrimaryRpcPort @('dnarxprepare', 'raw(51)', '1', '2000', 'raw(52)', '1000') | Out-Null
            $next = Invoke-Rpc $firstDir $PrimaryRpcPort @('dnashaattestmine', 'raw(51)', '1', '2000', '1000000', 'true', 'raw(52)', '1000') | ConvertFrom-Json
            Assert-True ($next.height -eq $height -and $next.randomx_blocks_created -eq 0) "SHA/RX block at height $height"
            if (($height % 20) -eq 0) { Write-Host "Maturity progress: SHA height $height / 101" }
        }
        $coinbaseTxid = [string]$coinbase.txid
        $shaOutput = @($coinbase.vout | Where-Object { $_.scriptPubKey.hex -eq '51' })[0]
        Assert-True ($null -ne $shaOutput) 'Find spendable 45 BTCN2 SHA coinbase output'
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('gettxout', $coinbaseTxid, [string]$shaOutput.n)) -match '"value": 45') 'Mature SHA coinbase is unspent'

        # A -> B (10 BTCN2), B -> C (9.9999 BTCN2) in the mempool,
        # both before the next SHA block; 10,000 sats are paid as fee per tx.
        $aToB = Make-RegtestSpend $coinbaseTxid ([int]$shaOutput.n) 1000000000 '52' 3499990000 '51'
        $txAB = Invoke-Rpc $firstDir $PrimaryRpcPort @('sendrawtransaction', $aToB)
        $bToC = Make-RegtestSpend $txAB 0 999990000 '53'
        $txBC = Invoke-Rpc $firstDir $PrimaryRpcPort @('sendrawtransaction', $bToC)
        $pending = @(Invoke-Rpc $firstDir $PrimaryRpcPort @('getrawmempool') | ConvertFrom-Json)
        Assert-True (($pending -contains $txAB) -and ($pending -contains $txBC)) 'B can transfer to C before SHA confirmation'

        Invoke-Rpc $firstDir $PrimaryRpcPort @('dnarxprepare', 'raw(51)', '1', '2000', 'raw(52)', '1000') | Out-Null
        $settled = Invoke-Rpc $firstDir $PrimaryRpcPort @('dnashaattestmine', 'raw(51)', '1', '2000', '1000000', 'true', 'raw(52)', '1000') | ConvertFrom-Json
        Assert-True ($settled.height -eq 102) 'SHA must settle mempool transactions at height 102'
        $settledBlock = Invoke-Rpc $firstDir $PrimaryRpcPort @('getblock', $settled.blockhash, '2') | ConvertFrom-Json
        $included = @($settledBlock.tx | ForEach-Object { $_.txid })
        Assert-True (($included -contains $txAB) -and ($included -contains $txBC)) 'Both transfer transactions must be included in SHA block'
        $cOut = Invoke-Rpc $firstDir $PrimaryRpcPort @('gettxout', $txBC, '0') | ConvertFrom-Json
        Assert-True ($cOut.value -eq 9.9999) 'C must own confirmed UTXO (disposable OP_3 script)'
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('verifychain', '3', '0')) -eq 'true') 'SHA UTXO verification after A -> B -> C'

        Stop-RegtestNode 'sha'
        Start-RegtestNode 'sha' $firstDir $PrimaryRpcPort $PrimaryP2PPort $true
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getbestblockhash')) -eq $settled.blockhash) 'Restart preserves transfer block'
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('gettxout', $txBC, '0') | ConvertFrom-Json).value -eq 9.9999) 'Restart preserves C UTXO'
        Invoke-Rpc $firstDir $PrimaryRpcPort @('invalidateblock', $settled.blockhash) | Out-Null
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('getblockcount')) -eq '101') 'Invalidation undoes last SHA block'
        Invoke-Rpc $firstDir $PrimaryRpcPort @('reconsiderblock', $settled.blockhash) | Out-Null
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('gettxout', $txBC, '0') | ConvertFrom-Json).value -eq 9.9999) 'Reorg restores C UTXO'
        Assert-True ((Invoke-Rpc $firstDir $PrimaryRpcPort @('verifychain', '3', '0')) -eq 'true') 'SHA UTXO verification after reorg'
        Write-Host "PASS: 102 SHA blocks; matured coinbase; A -> B -> C in mempool before SHA; SHA settlement; restart and UTXO reorg ($txBC)"
    }
    Write-Host "PASS: SHA height 1 hash=$($mine.blockhash), 50 BTCN2 total, 45 SHA + 5 RX, 0 RX blocks"
    Write-Host 'PASS: wrong reward split rejected; P2P sync; invalidate/reconsider; two-node restart; reindex-chainstate; verifychain'
    Write-Host "Datadirs preserved under $TestRoot"
} finally {
    Stop-RegtestNode 'peer'
    Stop-RegtestNode 'sha'
}
