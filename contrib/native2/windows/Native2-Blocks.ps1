# Read-only BTC Native2 mined-block and coinbase-confirmation viewer.
# Windows PowerShell 5.1 compatible. Does not alter the node or miner.
[CmdletBinding()]
param(
    [ValidateRange(1, 100)]
    [int]$Count = 12,
    [ValidateRange(0, 1000000)]
    [int]$Samples = 1,
    [ValidateRange(1, 3600)]
    [int]$IntervalSeconds = 10,
    [string]$DataDir = '',
    [ValidateRange(0, 65535)]
    [int]$RpcPort = 0
)

$ErrorActionPreference = 'Stop'
$cli = Join-Path $PSScriptRoot 'bitcoin-cli.exe'
$dataDir = if ($DataDir) { $DataDir } else { Join-Path $env:LOCALAPPDATA 'BTCNative2-2016' }
if (-not (Test-Path -LiteralPath $cli -PathType Leaf)) {
    throw "bitcoin-cli.exe not found: $cli"
}

function Invoke-Native2Rpc {
    param(
        [Parameter(Mandatory=$true)][string]$Method,
        [string[]]$Parameters = @(),
        [switch]$Wallet
    )
    $rpcArgs = @("-datadir=$dataDir", '-chain=main', '-rpcclienttimeout=5')
    if ($RpcPort -gt 0) { $rpcArgs += "-rpcport=$RpcPort" }
    if ($Wallet) { $rpcArgs += '-rpcwallet=miner' }
    $failure = ''
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        $oldPreference = $ErrorActionPreference
        try {
            $ErrorActionPreference = 'Continue'
            $response = @(& $cli @rpcArgs $Method @Parameters 2>&1)
            $exit = $LASTEXITCODE
        } catch {
            $response = @($_.Exception.Message)
            $exit = 1
        } finally {
            $ErrorActionPreference = $oldPreference
        }
        if ($exit -eq 0) {
            # bitcoin-cli prints block hashes as bare text, not a JSON string.
            if ($Method -eq 'getblockhash') { return ($response | Out-String).Trim() }
            return ($response | Out-String | ConvertFrom-Json -ErrorAction Stop)
        }
        $failure = ($response | Out-String).Trim()
        if ($attempt -lt 3) { Start-Sleep -Seconds 1 }
    }
    throw "RPC $Method failed: $failure"
}

function Show-BlockSnapshot {
    $walletNames = @(Invoke-Native2Rpc -Method 'listwallets')
    if ('miner' -notin $walletNames) {
        throw 'Wallet miner is not loaded. Run: .\bitcoin-cli.exe -chain=main loadwallet miner'
    }

    $txs = @(Invoke-Native2Rpc -Method 'listtransactions' -Parameters @('*', "$Count", '0', 'true') -Wallet)
    $mined = @($txs | Where-Object { $_.generated -eq $true -and $null -ne $_.blockheight } |
        Sort-Object -Property blockheight -Descending)
    $balances = Invoke-Native2Rpc -Method 'getbalances' -Wallet
    $lastWalletHeight = [long]$balances.lastprocessedblock.height
    # Read chain height last: the chain may advance several blocks during RPC calls.
    $tip = [long](Invoke-Native2Rpc -Method 'getblockcount')

    $currentTime = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
    Write-Output "[$currentTime] BTC Native2 | chain tip $tip | wallet height $lastWalletHeight"
    Write-Output ('Mature / spendable: {0:N2} | Immature: {1:N2} | Coinbase maturity: 100 confirmations' -f [double]$balances.mine.trusted, [double]$balances.mine.immature)
    if ($lastWalletHeight -lt $tip) {
        Write-Warning "Wallet syncing: $($tip - $lastWalletHeight) blocks behind node."
    }

    if ($mined.Count -eq 0) {
        Write-Output 'No mined blocks found in the last wallet transactions.'
        return
    }

    # Confirm one wallet block against the active chain by its height and hash.
    $newest = $mined[0]
    $activeHash = [string](Invoke-Native2Rpc -Method 'getblockhash' -Parameters @([string]$newest.blockheight))
    if ($activeHash -ne [string]$newest.blockhash) {
        Write-Warning 'Wallet block hash differs from active chain; a reorganization or wallet lag may be in progress.'
    } else {
        Write-Output "Active-chain verification OK: block $($newest.blockheight), hash $activeHash"
    }

    $rows = foreach ($tx in $mined) {
        $state = switch ([string]$tx.category) {
            'generate' { 'MATURE'; break }
            'immature' { 'IMMATURE'; break }
            'orphan' { 'ORPHAN'; break }
            default { [string]$tx.category }
        }
        [pscustomobject]@{
            Height = [long]$tx.blockheight
            Conf = [long]$tx.confirmations
            State = $state
            Reward = ('{0:N2}' -f [double]$tx.amount)
            Hash = ([string]$tx.blockhash).Substring(0, 20)
        }
    }
    $rows | Format-Table -AutoSize | Out-String -Width 120 | Write-Output

    # Sample an older mined block to demonstrate the 100-confirmation transition.
    $older = @(Invoke-Native2Rpc -Method 'listtransactions' -Parameters @('*', '1', "$($Count + 110)", 'true') -Wallet)
    if ($older.Count -gt 0 -and $older[0].generated -eq $true) {
        $ref = $older[0]
        Write-Output ("Older example: height={0}, confirmations={1}, category={2}, reward={3:N2}" -f $ref.blockheight, $ref.confirmations, $ref.category, [double]$ref.amount)
    }
    Write-Output 'Confirmations count blocks on this LOCAL offline chain (no independent network peers).'
}

$n = 0
do {
    $n++
    if ($Samples -eq 0) { Clear-Host }
    try {
        Show-BlockSnapshot
    } catch {
        Write-Warning $_.Exception.Message
        if ($Samples -eq 1) { exit 1 }
    }
    if ($Samples -ne 0 -and $n -ge $Samples) { break }
    Start-Sleep -Seconds $IntervalSeconds
} while ($true)
