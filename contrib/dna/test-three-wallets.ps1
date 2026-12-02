# Copyright (c) 2026 BTC Native2 contributors
# Wallet A -> B -> C on one isolated DNA private regtest node.
param(
    [ValidateRange(1025, 65535)] [int]$RpcPort = 39543,
    [ValidateRange(1025, 65535)] [int]$P2PPort = 39544,
    [string]$TestRoot = '',
    [string]$BinDir = '',
    [switch]$FullProofFunding
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$bin = if ($BinDir) { [IO.Path]::GetFullPath($BinDir) } else { Join-Path $repo 'build-dna-wallet\bin' }
$daemon = Join-Path $bin 'btcnative2d.exe'
$cli = Join-Path $bin 'bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) { throw 'Build wallet-enabled DNA node with build-windows-wallet.cmd first.' }
if (!$TestRoot) {
    $TestRoot = Join-Path $repo ('build-dna-wallet\three-wallet-tests\run-{0}' -f [guid]::NewGuid().ToString('N'))
}
$TestRoot = [IO.Path]::GetFullPath($TestRoot)
$dataDir = Join-Path $TestRoot 'node'
New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
$nodeProcess = $null
$networkArgs = @('-regtest')
if ($FullProofFunding) { $networkArgs += '-dnaprivatetestnet=1' }
$privateArgs = @($networkArgs) + @("-datadir=$dataDir", "-rpcport=$RpcPort", '-rpcclienttimeout=600')
$genesis = '5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e'
$report = [ordered]@{ status = 'RUNNING'; datadir = $dataDir; wallets = @(); transactions = @(); height = 0; full_proof_funding = [bool]$FullProofFunding }

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (!$Condition) { throw "ASSERTION FAILED: $Message" }
}

function Invoke-Rpc {
    param([string[]]$Arguments, [string]$Wallet = '')
    if ($Wallet) {
        $networkDir = if ($FullProofFunding) { 'dna-private-testnet' } else { 'regtest' }
        $cookiePath = Join-Path $dataDir "$networkDir\.cookie"
        $cookie = Get-Content -LiteralPath $cookiePath -Raw
        $authorization = [Convert]::ToBase64String([Text.Encoding]::ASCII.GetBytes($cookie.Trim()))
        $rpcArgs = @()
        if ($Arguments.Count -gt 1) { $rpcArgs = @($Arguments[1..($Arguments.Count - 1)]) }
        if ($Arguments[0] -eq 'sendtoaddress') { $rpcArgs[1] = [decimal]::Parse($rpcArgs[1], [Globalization.CultureInfo]::InvariantCulture) }
        $body = ConvertTo-Json -InputObject @{ jsonrpc = '1.0'; id = 'three-wallets'; method = $Arguments[0]; params = $rpcArgs } -Depth 16 -Compress
        $url = "http://127.0.0.1:$RpcPort/wallet/$([Uri]::EscapeDataString($Wallet))"
        try {
            $reply = Invoke-RestMethod -Uri $url -Method Post -Headers @{ Authorization = "Basic $authorization" } -ContentType 'application/json' -Body $body -TimeoutSec 20
        } catch {
            throw "Wallet RPC $($Arguments[0]) for $Wallet failed: $($_.Exception.Message)"
        }
        if ($null -ne $reply.error) { throw "Wallet RPC $($Arguments[0]) for $Wallet failed: $($reply.error | ConvertTo-Json -Compress)" }
        if ($reply.result -is [string]) { return $reply.result }
        if ($reply.result -is [ValueType]) { return [Convert]::ToString($reply.result, [Globalization.CultureInfo]::InvariantCulture) }
        return ConvertTo-Json -InputObject $reply.result -Depth 24 -Compress
    }
    $params = @($privateArgs)
    if ($Wallet) { $params += "-rpcwallet=$Wallet" }
    $oldPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $result = & $cli @params @Arguments 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $oldPreference
    }
    $output = ($result | Out-String).Trim()
    if ($code -ne 0) { throw "RPC $($Arguments[0]) failed ($code): $output" }
    return $output
}

function Start-Node {
    param([switch]$LoadWallets)
    $requireProof = [int][bool]$FullProofFunding
    $argsList = @($networkArgs) + @(('"-datadir=' + $dataDir + '"'),
        "-rpcport=$RpcPort", "-port=$P2PPort", '-server=1', '-listen=0',
        '-dnsseed=0', '-discover=0', '-fallbackfee=0.0001', '-keypool=16', '-printtoconsole=0',
        "-dnarequirerxproof=$requireProof", "-dnarequirerxjobbinding=$requireProof")
    if ($LoadWallets) { $argsList += @('-wallet=WalletA', '-wallet=WalletB', '-wallet=WalletC') }
    $script:nodeProcess = Start-Process -FilePath $daemon -ArgumentList $argsList -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep -Milliseconds 500
        if ($script:nodeProcess.HasExited) { throw "Node exited ($($script:nodeProcess.ExitCode)), inspect $dataDir\dna-private-testnet\debug.log" }
        try {
            $height = Invoke-Rpc @('getblockcount')
            if ($height -match '^\d+$') { return }
        } catch { }
    }
    throw "Node RPC start timed out, inspect $dataDir"
}

function Stop-Node {
    if ($null -eq $script:nodeProcess) { return }
    if (!$script:nodeProcess.HasExited) {
        try { Invoke-Rpc @('stop') | Out-Null } catch { }
        $script:nodeProcess.WaitForExit(20000) | Out-Null
    }
    if (!$script:nodeProcess.HasExited) { throw 'Node did not shut down cleanly' }
    $script:nodeProcess = $null
}

function Mine-ShaRxBlock {
    param([int]$ExpectedHeight, [string]$ShaAddress, [string]$RxAddress)
    if ($FullProofFunding) {
        $prepared = Invoke-Rpc @('dnarxprepare', $ShaAddress, '1', '2000', $RxAddress, '1000') | ConvertFrom-Json
        $minedArgs = @('dnashaattestmine', $ShaAddress, '1', '2000', '1000000', 'true', $RxAddress, '1000')
    } else {
        $prepared = Invoke-Rpc @('dnarxprepare', $ShaAddress, '1', '2000') | ConvertFrom-Json
        $minedArgs = @('dnashaattestmine', $ShaAddress, '1', '2000', '1000000', 'true')
    }
    $expectedVersion = if ($FullProofFunding) { 2 } else { 1 }
    Assert-True ($prepared.prepared -and $prepared.proof_version -eq $expectedVersion) "RandomX evidence at height $ExpectedHeight"
    $mined = Invoke-Rpc $minedArgs | ConvertFrom-Json
    Assert-True ($mined.height -eq $ExpectedHeight) "SHA block height $ExpectedHeight"
    Assert-True ($mined.rx_proof_source -eq 'prepared' -and $mined.rx_sha_parent -eq $prepared.sha_parent -and $mined.rx_transaction_root -eq $prepared.transaction_root) "SHA/RandomX prepared proof height $ExpectedHeight"
    Assert-True ($mined.sha_subsidy_sats -eq 5000000000 -and $mined.sha_coinbase_sats -ge 5000000000) "50 BTCN2 subsidy plus transaction fees at height $ExpectedHeight"
    Assert-True (($mined.sha_miner_payout_sats + $mined.rx_miner_payout_sats) -eq $mined.sha_coinbase_sats) "Coinbase payout accounting at height $ExpectedHeight"
    if ($FullProofFunding) {
        Assert-True ($mined.rx_mining_job_id -eq $prepared.mining_job_id) "V2 SHA/RandomX job binding height $ExpectedHeight"
        Assert-True ($mined.rx_miner_payout_sats -ge 500000000 -and $mined.rx_miner_payout_sats -le 501000000) "10% RX payout with transaction fees at height $ExpectedHeight"
    } else {
        Assert-True ($mined.rx_miner_payout_sats -eq 0) "No payout split in fast regtest mode at height $ExpectedHeight"
    }
    Assert-True ($mined.randomx_blocks_created -eq 0 -and $mined.randomx_subsidy_sats -eq 0) 'RandomX must not issue separate blocks'
    return $mined
}

try {
    Start-Node
    if ($FullProofFunding) {
        Assert-True ((Invoke-Rpc @('getblockhash', '0')) -eq $genesis) 'Correct isolated private genesis'
    } else {
        Assert-True ((Invoke-Rpc @('getblockhash', '0')) -match '^[0-9a-f]{64}$') 'Regtest genesis'
    }
    Assert-True ((Invoke-Rpc @('getblockcount')) -eq '0') 'Test must start from fresh chainstate'
    foreach ($wallet in @('WalletA', 'WalletB', 'WalletC')) {
        $created = Invoke-Rpc @('createwallet', $wallet) | ConvertFrom-Json
        Assert-True ($created.name -eq $wallet) "Create $wallet"
        Write-Host "PASS: created $wallet"
    }
    Write-Host 'Requesting distinct wallet addresses...'
    $shaAddress = Invoke-Rpc @('getnewaddress') 'WalletA'
    $rxAddress = Invoke-Rpc @('getnewaddress') 'WalletA'
    $bAddress = Invoke-Rpc @('getnewaddress') 'WalletB'
    $cAddress = Invoke-Rpc @('getnewaddress') 'WalletC'
    Assert-True ((@($shaAddress, $rxAddress, $bAddress, $cAddress) | Select-Object -Unique).Count -eq 4) 'Distinct wallet receiving addresses'
    $report.wallets = @(
        @{ name = 'WalletA'; sha_address = $shaAddress; rx_address = $rxAddress },
        @{ name = 'WalletB'; address = $bAddress },
        @{ name = 'WalletC'; address = $cAddress }
    )
    Write-Host "PASS: 3 distinct wallets. A=$shaAddress B=$bAddress C=$cAddress"
    if ($FullProofFunding) {
        for ($h = 1; $h -le 101; $h++) {
            $block = Mine-ShaRxBlock $h $shaAddress $rxAddress
            if ($h -eq 1) { $report.first_coinbase = $block.blockhash }
            if (($h % 10) -eq 0 -or $h -eq 101) { Write-Host "SHA/RandomX mined $h/101, hash=$($block.blockhash)" }
        }
    } else {
        Invoke-Rpc @('generatetoaddress', '101', $shaAddress) | Out-Null
        Assert-True ((Invoke-Rpc @('getblockcount')) -eq '101') 'Funding chain height 101'
        $report.first_coinbase = Invoke-Rpc @('getblockhash', '1')
        Write-Host 'PASS: SHA regtest funding produced 101 blocks and matured WalletA coinbase'
    }
    $aBalance = [decimal](Invoke-Rpc @('getbalance') 'WalletA')
    Assert-True ($aBalance -ge 50) 'A must own matured, spendable coinbase'
    Write-Host "PASS: Wallet A matured balance $aBalance BTCN2"

    $txAB = Invoke-Rpc @('sendtoaddress', $bAddress, '10.00000000') 'WalletA'
    Assert-True ($txAB -match '^[0-9a-f]{64}$') 'A -> B transaction created'
    $pendingAB = Invoke-Rpc @('getmempoolentry', $txAB) | ConvertFrom-Json
    Assert-True ($pendingAB.vsize -gt 0) 'A -> B must appear in mempool'
    $bReceived = Invoke-Rpc @('gettransaction', $txAB) 'WalletB' | ConvertFrom-Json
    Assert-True ($bReceived.confirmations -eq 0 -and [decimal]$bReceived.amount -eq 10) 'B sees 10 unconfirmed BTCN2'
    Write-Host "PASS: A -> B 10 BTCN2; B sees unconfirmed transaction $txAB"
    $settleAB = Mine-ShaRxBlock 102 $shaAddress $rxAddress
    $blockAB = Invoke-Rpc @('getblock', $settleAB.blockhash, '2') | ConvertFrom-Json
    Assert-True (@($blockAB.tx | ForEach-Object { $_.txid }) -contains $txAB) 'A -> B settled by SHA'
    Assert-True (([decimal](Invoke-Rpc @('getbalance') 'WalletB')) -eq 10) 'B has 10 confirmed BTCN2'
    $report.transactions += @{ from = 'WalletA'; to = 'WalletB'; amount = 10; txid = $txAB; height = 102 }

    $txBC = Invoke-Rpc @('sendtoaddress', $cAddress, '9.00000000') 'WalletB'
    Assert-True ($txBC -match '^[0-9a-f]{64}$') 'B -> C transaction created'
    $pendingBC = Invoke-Rpc @('getmempoolentry', $txBC) | ConvertFrom-Json
    Assert-True ($pendingBC.vsize -gt 0) 'B -> C must appear in mempool'
    $cReceived = Invoke-Rpc @('gettransaction', $txBC) 'WalletC' | ConvertFrom-Json
    Assert-True ($cReceived.confirmations -eq 0 -and [decimal]$cReceived.amount -eq 9) 'C sees unconfirmed 9 BTCN2'
    Write-Host "PASS: B -> C 9 BTCN2; C sees unconfirmed transaction $txBC"
    $settleBC = Mine-ShaRxBlock 103 $shaAddress $rxAddress
    $blockBC = Invoke-Rpc @('getblock', $settleBC.blockhash, '2') | ConvertFrom-Json
    Assert-True (@($blockBC.tx | ForEach-Object { $_.txid }) -contains $txBC) 'B -> C settled by SHA'
    Assert-True (([decimal](Invoke-Rpc @('getbalance') 'WalletC')) -eq 9) 'C has 9 confirmed BTCN2'
    $report.transactions += @{ from = 'WalletB'; to = 'WalletC'; amount = 9; txid = $txBC; height = 103 }
    Assert-True ((Invoke-Rpc @('verifychain', '3', '0')) -eq 'true') 'UTXO chain verification'

    Stop-Node
    Start-Node -LoadWallets
    # Windows PowerShell 5.1 pipes JSON arrays as one nested object when wrapped in @(...).
    $loaded = ConvertFrom-Json -InputObject (Invoke-Rpc @('listwallets'))
    Assert-True (($loaded -contains 'WalletA') -and ($loaded -contains 'WalletB') -and ($loaded -contains 'WalletC')) 'All three wallets reload'
    Assert-True ((Invoke-Rpc @('getblockcount')) -eq '103') '103 SHA blocks survive restart'
    Assert-True (([decimal](Invoke-Rpc @('getbalance') 'WalletC')) -eq 9) 'Wallet C balance survives restart'
    Assert-True (([decimal](Invoke-Rpc @('getbalance') 'WalletB')) -gt 0) 'Wallet B retains change after restart'
    Assert-True ((Invoke-Rpc @('verifychain', '3', '0')) -eq 'true') 'Restarted chain verification'
    $report.height = 103
    $report.balance_A = [decimal](Invoke-Rpc @('getbalance') 'WalletA')
    $report.balance_B = [decimal](Invoke-Rpc @('getbalance') 'WalletB')
    $report.balance_C = [decimal](Invoke-Rpc @('getbalance') 'WalletC')
    $report.status = 'PASS'
    Write-Host "PASS: A -> B -> C, confirmed, 103 SHA blocks, 0 RX blocks, three wallets restored after restart"
    Write-Host "Balances: A=$($report.balance_A), B=$($report.balance_B), C=$($report.balance_C) BTCN2"
} catch {
    $report.status = 'FAIL'
    $report.error = $_.Exception.Message
    Write-Host "FAIL: $($report.error)" -ForegroundColor Red
    throw
} finally {
    try { Stop-Node } finally {
        $reportPath = Join-Path $TestRoot 'result.json'
        $report | ConvertTo-Json -Depth 8 | Set-Content -Path $reportPath -Encoding UTF8
        Write-Host "Evidence and wallet databases preserved in $TestRoot"
    }
}
