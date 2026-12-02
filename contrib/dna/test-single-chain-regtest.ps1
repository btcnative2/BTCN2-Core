# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
# Wallet-free isolated functional smoke test for one SHA chain and an RX proof.
param([int]$RpcPort = 29400 + ($PID % 1000))

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$daemon = Join-Path $repo 'build-dna-lite\bin\btcnative2d.exe'
$cli = Join-Path $repo 'build-dna-lite\bin\bitcoin-cli.exe'
if (!(Test-Path $daemon) -or !(Test-Path $cli)) {
    throw 'Build bitcoind and bitcoin-cli with contrib\dna\build-windows-regtest.cmd first.'
}

$datadir = Join-Path $repo ('build-dna-lite\regtest-single-sha-rx-{0}' -f ([guid]::NewGuid().ToString('N')))
New-Item -ItemType Directory -Path $datadir | Out-Null
$node = $null
$nodeArgs = @('-regtest', "-datadir=$datadir", "-rpcport=$RpcPort", '-server=1',
              '-listen=0', '-discover=0', '-dnsseed=0', '-acceptnonstdtxn=1',
              '-printtoconsole=0')

function Invoke-CLI([string]$Method, [string[]]$Params = @()) {
    # Windows PowerShell 5.1 passes JSON quotes through the legacy native
    # command-line parser; C++ programs need them escaped on that path.
    if ($PSVersionTable.PSVersion.Major -lt 7) {
        $Params = @($Params | ForEach-Object { $_.Replace('"', '\"') })
    }
    $response = & $cli '-regtest' "-datadir=$datadir" "-rpcport=$RpcPort" $Method @Params 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "RPC $Method failed: $($response -join [Environment]::NewLine)"
    }
    return ($response -join "`n").Trim()
}

function Invoke-Json([string]$Method, [string[]]$Params = @()) {
    return Invoke-CLI $Method $Params | ConvertFrom-Json
}

function Assert-Test([bool]$Predicate, [string]$Description) {
    if (!$Predicate) { throw "FAILED: $Description" }
    Write-Host "PASS: $Description"
}

function Start-TestNode {
    $script:node = Start-Process -FilePath $daemon -ArgumentList $nodeArgs -PassThru -WindowStyle Hidden
    for ($attempt = 0; $attempt -lt 50; ++$attempt) {
        Start-Sleep -Milliseconds 250
        if ($script:node.HasExited) { throw "bitcoind exited ($($script:node.ExitCode))" }
        try {
            $result = & $cli '-regtest' "-datadir=$datadir" "-rpcport=$RpcPort" 'getblockcount' 2>$null
            if ($LASTEXITCODE -eq 0 -and $result -match '^\d+$') { return }
        } catch { }
    }
    throw 'Isolated regtest node did not expose RPC.'
}

function Stop-TestNode {
    if ($null -eq $script:node -or $script:node.HasExited) { return }
    Invoke-CLI stop | Out-Null
    if (!$script:node.WaitForExit(15000)) { throw 'Isolated node did not shut down cleanly.' }
}

$result = $null
try {
    Start-TestNode

    # RX work is done first, then the proof is committed to the SHA coinbase.
    $first = Invoke-Json dnashaattestmine @('raw(51)', '1', '2000', '1000000')
    Assert-Test ($first.height -eq 1 -and $first.sha_subsidy_sats -eq 5000000000) 'First attested SHA block pays 50 BTCN2'
    Assert-Test ($first.randomx_blocks_created -eq 0 -and $first.randomx_subsidy_sats -eq 0) 'RandomX creates no blocks or subsidy'
    Assert-Test ($first.rx_proof_committed_in_sha -and !$first.consensus_requires_rx_proof) 'Coinbase proof is experimental (not consensus-required)'

    # Maturity is 100 SHA blocks. This RPC mines regular regtest SHA blocks.
    $baseline = Invoke-Json generatetodescriptor @('101', 'raw(51)')
    Assert-Test ($baseline.Count -eq 101 -and (Invoke-CLI getblockcount) -eq '102') 'Coinbase matured after SHA-only blocks'

    $firstBlock = Invoke-Json getblock @($first.blockhash, '2')
    $firstCoinbase = $firstBlock.tx[0].txid
    $destination = (Invoke-Json decodescript @('51')).p2sh
    $inputs = '[{"txid":"' + $firstCoinbase + '","vout":0}]'
    $outputs = '{"' + $destination + '":49.999}'
    $rawTx = Invoke-CLI createrawtransaction @($inputs, $outputs)
    $testArg = '["' + $rawTx + '"]'
    $accept = Invoke-Json testmempoolaccept @($testArg)
    Assert-Test ($accept.Count -eq 1 -and $accept[0].allowed) 'Mature regtest transaction passes mempool validation'
    $txid = Invoke-CLI sendrawtransaction @($rawTx)
    Assert-Test ((Invoke-CLI getrawmempool) -match $txid) 'Transaction visible as provisional unconfirmed payment'

    $second = Invoke-Json dnashaattestmine @('raw(51)', '1', '2000', '1000000')
    Assert-Test ($second.height -eq 103 -and $second.transactions_prevalidated -eq 1) 'RandomX prevalidates one real transaction before SHA mining'
    Assert-Test ($second.sha_coinbase_sats -eq 5000100000 -and $second.sha_subsidy_sats -eq 5000000000) 'SHA coinbase includes 50 BTCN2 subsidy and 0.001 transaction fee'
    Assert-Test (((Invoke-CLI getrawmempool) -replace '\s', '') -eq '[]') 'SHA block clears settled transaction from mempool'

    $shaBlock = Invoke-Json getblock @($second.blockhash, '2')
    $markers = @($shaBlock.tx[0].vout | Where-Object { $_.scriptPubKey.hex -like '6a314254434e32525850*' })
    Assert-Test ($shaBlock.tx.Count -eq 2 -and $shaBlock.tx[1].txid -eq $txid -and $markers.Count -eq 1) 'SHA block contains the ordered transaction and exactly one RX proof marker'
    $utxo = Invoke-Json gettxout @($txid, '0')
    Assert-Test ($null -ne $utxo -and $utxo.value -eq 49.999) 'Confirmed transaction entered the shared SHA UTXO state'
    Assert-Test ((Invoke-CLI verifychain @('3', '0')) -eq 'true') 'SHA chain verifies before restart'

    Stop-TestNode
    Start-TestNode
    Assert-Test ((Invoke-CLI getblockcount) -eq '103' -and (Invoke-CLI getbestblockhash) -eq $second.blockhash) 'SHA tip, block and RX coinbase evidence survive clean restart'
    Assert-Test ((Invoke-Json gettxout @($txid, '0')).value -eq 49.999) 'UTXO survives clean restart'
    Assert-Test ((Invoke-CLI verifychain @('3', '0')) -eq 'true') 'SHA chain verifies after restart'

    Invoke-CLI invalidateblock @($second.blockhash) | Out-Null
    Assert-Test ((Invoke-CLI getblockcount) -eq '102') 'SHA reorg invalidates attested tip'
    Invoke-CLI reconsiderblock @($second.blockhash) | Out-Null
    Assert-Test ((Invoke-CLI getbestblockhash) -eq $second.blockhash) 'SHA reorg reconsider restores same block and proof'
    Assert-Test ((Invoke-Json gettxout @($txid, '0')).value -eq 49.999) 'UTXO correctly restored after SHA reconsider'

    $result = [ordered]@{
        status = 'PASS'; data_dir = $datadir; sha_height = 103;
        first_attested_sha = $first.blockhash; transaction = $txid;
        transaction_sha_block = $second.blockhash;
        randomx_blocks = 0; randomx_subsidy = 0;
        consensus_enforced = $false;
    }
    Write-Host ($result | ConvertTo-Json -Depth 4)
}
finally {
    try { Stop-TestNode } catch { Write-Warning "Failed to stop isolated node: $_" }
    if ($null -ne $result) {
        $result | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $datadir 'result.json') -Encoding UTF8
    }
    Write-Host "Isolated data and logs: $datadir"
}
