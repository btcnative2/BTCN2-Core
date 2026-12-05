# BTC Native2 Desktop: Windows Forms wallet and full-node manager.
# Uses the existing BTC Native2 daemon and wallet RPC. No private keys are read.
[CmdletBinding()]
param(
    [switch]$SelfTest,
    [ValidateRange(0,120)][int]$SmokeSeconds = 0,
    [switch]$NoAutoStart
)

$ErrorActionPreference = 'Stop'
$script:homePath = $PSScriptRoot
$script:dataDir = Join-Path $env:LOCALAPPDATA 'BTCNative2-2016'
$script:daemon = Join-Path $homePath 'btcnative2d.exe'
$script:cli = Join-Path $homePath 'bitcoin-cli.exe'
$script:miner = Join-Path $homePath 'Native2-CPU-Miner.ps1'
$script:settingsPath = Join-Path $dataDir 'native2-desktop.json'
$script:confPath = Join-Path $dataDir 'native2-desktop.conf'
$script:miningAddress = 'btn21qzq38jq92etn8vyys8r0vpj37720j2jnnchwt2l'
$script:settings = @{ Mode='Offline'; BindIP=''; Peer='' }
$script:busy = $false
$script:autoWalletLoaded = $false

function Invoke-N2([string[]]$RpcArgs) {
    # Capture stderr and inspect the native exit code. CLI may intermittently
    # report EOF when the node is busy; callers show the failure, not fake data.
    $ErrorActionPreference = 'Continue'
    $raw = & $script:cli "-datadir=$script:dataDir" '-chain=main' @RpcArgs 2>&1
    $exitCode = $LASTEXITCODE
    $value = ($raw | Out-String).Trim()
    if ($exitCode -ne 0) { throw "RPC ($exitCode): $value" }
    if ($value -eq '') { return '' }
    if ($value -match '^\s*[\[\{]') {
        $parsed = ConvertFrom-Json -InputObject $value
        return ,$parsed
    }
    return $value
}

function Test-Node {
    try { $null = Invoke-N2 @('getblockcount'); return $true }
    catch { return $false }
}

function Load-Settings {
    if (-not (Test-Path -LiteralPath $script:settingsPath)) { return }
    try {
        $saved = Get-Content -LiteralPath $script:settingsPath -Raw | ConvertFrom-Json
        if ($saved.Mode -in @('Offline','Tailscale')) { $script:settings.Mode = $saved.Mode }
        if ($null -ne $saved.BindIP) { $script:settings.BindIP = [string]$saved.BindIP }
        if ($null -ne $saved.Peer) { $script:settings.Peer = [string]$saved.Peer }
    } catch { Write-Warning "Settings ignored: $_" }
}

function Test-IPv4([string]$address) {
    $parsed = $null
    return ([System.Net.IPAddress]::TryParse($address, [ref]$parsed) -and
        $parsed.AddressFamily -eq [System.Net.Sockets.AddressFamily]::InterNetwork)
}

function Test-Peer([string]$peer) {
    if ([string]::IsNullOrWhiteSpace($peer)) { return $true }
    if ($peer -notmatch '^(\d{1,3}(?:\.\d{1,3}){3}):(\d{1,5})$') { return $false }
    return ((Test-IPv4 $matches[1]) -and [int]$matches[2] -ge 1 -and [int]$matches[2] -le 65535)
}

function Save-Settings([string]$mode, [string]$bindIP, [string]$peer) {
    if ($mode -eq 'Tailscale') {
        if (-not (Test-IPv4 $bindIP) -or -not $bindIP.StartsWith('100.')) {
            throw 'Provide the local Tailscale IPv4 (100.x.x.x) for P2P binding.'
        }
        if (-not (Test-Peer $peer)) { throw 'Peer must be an IPv4:port such as 100.101.102.103:19432.' }
    }
    $script:settings = @{ Mode=$mode; BindIP=$bindIP.Trim(); Peer=$peer.Trim() }
    New-Item -ItemType Directory -Path $script:dataDir -Force | Out-Null
    $script:settings | ConvertTo-Json | Set-Content -LiteralPath $script:settingsPath -Encoding UTF8
}

function Write-NodeConfig {
    # Independent config prevents overwriting the user's existing bitcoin.conf.
    $cfg = @('server=1', 'rpcbind=127.0.0.1', 'rpcallowip=127.0.0.1',
        'dnsseed=0', 'discover=0', 'natpmp=0')
    if ($script:settings.Mode -eq 'Tailscale') {
        if (-not (Test-IPv4 $script:settings.BindIP) -or -not $script:settings.BindIP.StartsWith('100.')) {
            throw 'Tailscale mode requires a local 100.x.x.x IPv4 address.'
        }
        $cfg += 'listen=1'
        $cfg += "bind=$($script:settings.BindIP):19432"
        if (-not (Test-Peer $script:settings.Peer)) { throw 'Invalid P2P peer address.' }
        if ($script:settings.Peer) { $cfg += "addnode=$($script:settings.Peer)" }
    } else {
        $cfg += 'listen=0'
        $cfg += 'connect=0'
    }
    $cfg | Set-Content -LiteralPath $script:confPath -Encoding ASCII
}

function Start-N2Node {
    if (Test-Node) { return 'Node is already running.' }
    $running = @(Get-Process -Name 'btcnative2d' -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $script:daemon })
    if ($running.Count -gt 0) { return 'bitcoind process exists; RPC may be starting or temporarily busy.' }
    if (-not (Test-Path -LiteralPath $script:daemon)) { throw "Missing daemon: $script:daemon" }
    Write-NodeConfig
    # Bitcoin Core 30 rejects an alternate -conf when bitcoin.conf also exists
    # unless explicitly allowed. Preserve the original file unmodified.
    $args = @("-datadir=`"$script:dataDir`"", "-conf=`"$script:confPath`"", '-allowignoredconf=1', '-chain=main')
    $proc = Start-Process -FilePath $script:daemon -ArgumentList $args -WorkingDirectory $script:homePath -WindowStyle Hidden -PassThru
    return "Starting BTC Native2 node (PID $($proc.Id)) in $($script:settings.Mode) mode."
}

function Load-MinerWallet {
    $wallets = Invoke-N2 @('listwallets')
    if (@($wallets) -contains 'miner') { return 'Wallet miner already loaded.' }
    $found = Invoke-N2 @('listwalletdir')
    if (@($found.wallets | Where-Object { $_.name -eq 'miner' }).Count -ne 1) {
        throw 'Existing wallet miner was not found. No new wallet has been created.'
    }
    $null = Invoke-N2 @('loadwallet','miner')
    return 'Existing wallet miner loaded.'
}

function Get-RunningMiner {
    $pidFile = Join-Path $script:dataDir 'cpu-miner\miner.pid'
    if (-not (Test-Path $pidFile)) { return $null }
    $minerPid = 0
    if (-not [int]::TryParse((Get-Content $pidFile -Raw).Trim(), [ref]$minerPid)) { return $null }
    $proc = Get-Process -Id $minerPid -ErrorAction SilentlyContinue
    if ($proc -and $proc.ProcessName -match '^(powershell|pwsh)$') { return $proc }
    return $null
}

function Show-Error([string]$message) {
    [System.Windows.Forms.MessageBox]::Show($message, 'BTC Native2',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Error) | Out-Null
}

function Show-Info([string]$message) {
    [System.Windows.Forms.MessageBox]::Show($message, 'BTC Native2',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Information) | Out-Null
}

function Add-Label($parent, [string]$text, [int]$x, [int]$y, [int]$width = 240, [int]$height = 26) {
    $label = New-Object System.Windows.Forms.Label
    $label.Text = $text
    $label.SetBounds($x, $y, $width, $height)
    $label.AutoEllipsis = $true
    $parent.Controls.Add($label)
    return $label
}

function Add-Box($parent, [int]$x, [int]$y, [int]$width, [string]$value = '') {
    $box = New-Object System.Windows.Forms.TextBox
    $box.SetBounds($x, $y, $width, 28)
    $box.Text = $value
    $parent.Controls.Add($box)
    return $box
}

function Add-Button($parent, [string]$text, [int]$x, [int]$y, [int]$width, [scriptblock]$handler) {
    $button = New-Object System.Windows.Forms.Button
    $button.Text = $text
    $button.SetBounds($x, $y, $width, 34)
    $button.Add_Click($handler)
    $parent.Controls.Add($button)
    return $button
}

function Add-List($parent, [int]$x, [int]$y, [int]$w, [int]$h, [object[]]$columns) {
    $view = New-Object System.Windows.Forms.ListView
    $view.SetBounds($x, $y, $w, $h)
    $view.View = [System.Windows.Forms.View]::Details
    $view.FullRowSelect = $true
    $view.GridLines = $true
    foreach ($col in $columns) { $null = $view.Columns.Add([string]$col[0], [int]$col[1]) }
    $parent.Controls.Add($view)
    return $view
}

function Add-Row($list, [string[]]$items) {
    if ($items.Count -lt 1) { return }
    $row = New-Object System.Windows.Forms.ListViewItem($items[0])
    for ($i = 1; $i -lt $items.Count; $i++) { $null = $row.SubItems.Add($items[$i]) }
    $null = $list.Items.Add($row)
}

function Refresh-Overview {
    if ($script:busy) { return }
    $script:busy = $true
    try {
        $chain = Invoke-N2 @('getblockchaininfo')
        $net = Invoke-N2 @('getnetworkinfo')
        if (-not $script:autoWalletLoaded) {
            try { $null = Load-MinerWallet; $script:autoWalletLoaded = $true }
            catch { } # Node may still be starting; allow next refresh to retry.
        }
        $height = [long]$chain.blocks
        $next = (([math]::Floor($height / 2016)) + 1) * 2016
        $walletText = 'Wallet miner: not loaded'
        try {
            $wallets = Invoke-N2 @('listwallets')
            if (@($wallets) -contains 'miner') {
                $balances = Invoke-N2 @('-rpcwallet=miner', 'getbalances')
                $walletText = 'Wallet miner | Spendable: {0:N8} | Pending: {1:N8} | Immature: {2:N8}' -f [double]$balances.mine.trusted, [double]$balances.mine.untrusted_pending, [double]$balances.mine.immature
            }
        } catch { $walletText = "Wallet RPC error: $($_.Exception.Message)" }
        $minerProcess = Get-RunningMiner
        $miningText = if ($minerProcess) { "CPU miner running (PID $($minerProcess.Id))" } else { 'CPU miner stopped' }
        $hashText = ''
        try {
            $cpu = Invoke-N2 @('getcpuminingstats')
            if ($null -ne $cpu.active_hashrate_hps) { $hashText = ' | active {0:N0} H/s' -f [double]$cpu.active_hashrate_hps }
        } catch {}
        $script:overview.Text = @"
FULL NODE: ONLINE       P2P connections: $($net.connections)
Chain: $($chain.chain)      Block height: $height
Difficulty: $($chain.difficulty)      nBits: $($chain.bits)
Tip hash: $($chain.bestblockhash)
Initial sync: $($chain.initialblockdownload)      Blocks / known headers: $height / $($chain.headers)
Block-count progress: $([math]::Round($(if ($chain.headers -gt 0) { [math]::Min(100, 100.0*$height/$chain.headers) } else { 0 }),2))%
RandomX background audited: $($chain.randomx_background_height) / $height      Checkpoint audit required: $($chain.randomx_background_required)
Next difficulty adjustment: height $next  (remaining $($next-$height) blocks)

$walletText
$miningText$hashText

Data: $script:dataDir
RPC: localhost only | P2P mode for next node start: $($script:settings.Mode)
"@
        $script:statusLabel.Text = 'Node online | height ' + $height + ' | peers ' + $net.connections
    } catch {
        $script:overview.Text = "Node offline / RPC unavailable.`r`n`r`n$($_.Exception.Message)`r`n`r`nUse Start Node to run the existing local blockchain."
        $script:statusLabel.Text = 'Node offline / RPC unavailable'
    } finally { $script:busy = $false }
}

function Refresh-Transactions {
    try {
        $txs = Invoke-N2 @('-rpcwallet=miner','listtransactions','*','100','0','true')
        $script:txList.BeginUpdate()
        $script:txList.Items.Clear()
        foreach ($tx in @($txs) | Select-Object -Last 100) {
            if ($null -eq $tx) { continue }
            $when = if ($tx.time) { ([DateTimeOffset]::FromUnixTimeSeconds([long]$tx.time)).ToLocalTime().ToString('yyyy-MM-dd HH:mm') } else { '' }
            Add-Row $script:txList @($when,[string]$tx.category,([string]$tx.amount),([string]$tx.confirmations),([string]$tx.txid))
        }
        $script:txList.EndUpdate()
    } catch { $script:txList.EndUpdate(); Show-Error $_.Exception.Message }
}

function Refresh-Peers {
    try {
        $peers = Invoke-N2 @('getpeerinfo')
        $script:peerList.BeginUpdate()
        $script:peerList.Items.Clear()
        foreach ($peer in @($peers)) {
            if ($null -eq $peer) { continue }
            Add-Row $script:peerList @([string]$peer.addr,[string]$peer.inbound,[string]$peer.connection_type,[string]$peer.synced_headers,[string]$peer.subver)
        }
        $script:peerList.EndUpdate()
    } catch { $script:peerList.EndUpdate(); Show-Error $_.Exception.Message }
}

function Refresh-Blocks {
    try {
        $height = [int](Invoke-N2 @('getblockcount'))
        $script:blockList.BeginUpdate()
        $script:blockList.Items.Clear()
        for ($h = $height; $h -ge [math]::Max(0,$height - 14); $h--) {
            $blockHash = [string](Invoke-N2 @('getblockhash',[string]$h))
            $block = Invoke-N2 @('getblock',$blockHash,'1')
            $date = [DateTimeOffset]::FromUnixTimeSeconds([long]$block.time).ToLocalTime().ToString('yyyy-MM-dd HH:mm:ss')
            Add-Row $script:blockList @([string]$h,[string]($height-$h+1),$date,[string]$block.nTx,[string]$blockHash)
        }
        $script:blockList.EndUpdate()
    } catch { $script:blockList.EndUpdate(); Show-Error $_.Exception.Message }
}

if ($SelfTest) {
    Load-Settings
    foreach ($path in @($script:daemon,$script:cli,$script:miner)) {
        if (-not (Test-Path $path -PathType Leaf)) { throw "Missing component: $path" }
    }
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing
    Write-Output 'PASS: backend, CPU miner, WinForms, configuration paths.'
    Write-Output ('Data directory exists: ' + (Test-Path $script:dataDir))
    Write-Output ('Node RPC online: ' + (Test-Node))
    exit 0
}

if ([System.Threading.Thread]::CurrentThread.GetApartmentState() -ne 'STA') {
    throw 'Start via Native2-Core-Wallet.cmd (PowerShell -STA).'
}
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()
Load-Settings

$script:form = New-Object System.Windows.Forms.Form
$form.Text = 'BTC Native2 | Core Wallet & Full Node'
$form.StartPosition = 'CenterScreen'
$form.ClientSize = New-Object System.Drawing.Size(970,650)
$form.MinimumSize = New-Object System.Drawing.Size(890,620)
$form.Font = New-Object System.Drawing.Font('Segoe UI',10)
$form.BackColor = [System.Drawing.Color]::FromArgb(247,249,251)

$heading = Add-Label $form 'BTC Native2   |   Core Wallet & Node' 20 15 850 36
$heading.Font = New-Object System.Drawing.Font('Segoe UI',17,[System.Drawing.FontStyle]::Bold)
$heading.ForeColor = [System.Drawing.Color]::FromArgb(37,53,75)

$tabs = New-Object System.Windows.Forms.TabControl
$tabs.SetBounds(18,60,934,535)
$tabs.Anchor = 'Top,Bottom,Left,Right'
$form.Controls.Add($tabs)
foreach ($name in @('Overview','Send','Receive','Transactions','Peers','CPU Mining','Node Settings','Blocks')) {
    $tab = New-Object System.Windows.Forms.TabPage
    $tab.Text = $name
    $tab.BackColor = [System.Drawing.Color]::White
    $null = $tabs.TabPages.Add($tab)
}

# Overview
$tab = $tabs.TabPages[0]
$null = Add-Button $tab 'Start Node' 20 18 135 {
    try { Show-Info (Start-N2Node) } catch { Show-Error $_.Exception.Message }
    Refresh-Overview
}
$null = Add-Button $tab 'Stop Node' 168 18 135 {
    if (-not (Test-Node)) { Show-Info 'Node is already offline.'; return }
    $prompt = 'Stop the full node? Mining will also be stopped first if active.'
    if ([System.Windows.Forms.MessageBox]::Show($prompt,'BTC Native2','YesNo','Question') -ne 'Yes') { return }
    try {
        if (Get-RunningMiner) { $null = & $script:miner -Action Stop }
        $null = Invoke-N2 @('stop')
        Show-Info 'Node shutdown requested. Blockchain files are kept.'
    } catch { Show-Error $_.Exception.Message }
    Refresh-Overview
}
$null = Add-Button $tab 'Load miner Wallet' 316 18 175 {
    try { Show-Info (Load-MinerWallet) } catch { Show-Error $_.Exception.Message }
    Refresh-Overview
}
$null = Add-Button $tab 'Refresh' 502 18 120 { Refresh-Overview }
$script:overview = New-Object System.Windows.Forms.TextBox
$overview.Multiline = $true
$overview.ReadOnly = $true
$overview.ScrollBars = 'Vertical'
$overview.Font = New-Object System.Drawing.Font('Consolas',10)
$overview.SetBounds(22,70,870,365)
$overview.Anchor = 'Top,Bottom,Left,Right'
$tab.Controls.Add($overview)

# Send
$tab = $tabs.TabPages[1]
$null = Add-Label $tab 'Destination address (BTC Native2)' 24 27 380
$script:sendAddress = Add-Box $tab 24 60 770
$null = Add-Label $tab 'Amount (Native2 coins)' 24 116 300
$script:sendAmount = Add-Box $tab 24 149 250
$null = Add-Label $tab 'The wallet RPC estimates fees. Review the address and amount before sending.' 24 204 820 56
$null = Add-Button $tab 'Review and Send' 24 270 185 {
    try {
        $addr = $script:sendAddress.Text.Trim()
        $amount = [decimal]0
        if (-not [decimal]::TryParse($script:sendAmount.Text.Trim(),[Globalization.NumberStyles]::AllowDecimalPoint,[Globalization.CultureInfo]::InvariantCulture,[ref]$amount) -or $amount -le 0) {
            throw 'Amount must be a positive number with a dot as decimal separator.'
        }
        $validated = Invoke-N2 @('validateaddress', $addr)
        if (-not $validated.isvalid) { throw 'Invalid Native2 destination address.' }
        $amountString = $amount.ToString('0.########',[Globalization.CultureInfo]::InvariantCulture)
        $prompt = "Send $amountString Native2 to:`r`n$addr`r`n`r`nThis broadcasts a REAL transaction on the currently connected chain. Continue?"
        if ([System.Windows.Forms.MessageBox]::Show($prompt,'Confirm transaction','YesNo','Warning') -ne 'Yes') { return }
        $txid = Invoke-N2 @('-rpcwallet=miner','sendtoaddress',$addr,$amountString)
        Show-Info "Transaction submitted:`r`n$txid"
        Refresh-Overview
    } catch { Show-Error $_.Exception.Message }
}

# Receive
$tab = $tabs.TabPages[2]
$null = Add-Label $tab 'Your receiving address (wallet: miner)' 24 28 600
$script:receiveAddress = Add-Box $tab 24 70 770
$script:receiveAddress.ReadOnly = $true
$null = Add-Button $tab 'Generate New Address' 24 125 250 {
    try {
        $script:receiveAddress.Text = [string](Invoke-N2 @('-rpcwallet=miner','getnewaddress','','bech32'))
    } catch { Show-Error $_.Exception.Message }
}
$null = Add-Button $tab 'Copy Address' 292 125 155 {
    if ($script:receiveAddress.Text) { [System.Windows.Forms.Clipboard]::SetText($script:receiveAddress.Text) }
}
$null = Add-Label $tab 'New addresses are generated by your existing miner wallet. Private keys remain with Bitcoin Core.' 24 197 840 65

# Transactions
$tab = $tabs.TabPages[3]
$null = Add-Button $tab 'Refresh transactions' 18 16 205 { Refresh-Transactions }
$script:txList = Add-List $tab 18 64 873 392 @(@('Date',160),@('Type',80),@('Amount',140),@('Conf.',90),@('Transaction ID',380))
$script:txList.Anchor = 'Top,Bottom,Left,Right'

# Peers
$tab = $tabs.TabPages[4]
$null = Add-Button $tab 'Refresh peers' 18 16 180 { Refresh-Peers }
$script:peerList = Add-List $tab 18 64 873 392 @(@('Address',240),@('Inbound',100),@('Type',140),@('Headers',100),@('Agent',260))
$script:peerList.Anchor = 'Top,Bottom,Left,Right'

# CPU mining
$tab = $tabs.TabPages[5]
$null = Add-Label $tab 'Mine to your existing Native2 wallet address' 24 22 630
$script:mineAddress = Add-Box $tab 24 58 775 $script:miningAddress
$null = Add-Label $tab 'CPU threads' 24 111 150
$script:threads = New-Object System.Windows.Forms.ComboBox
$script:threads.DropDownStyle = 'DropDownList'
$script:threads.SetBounds(24,142,120,32)
$null = $script:threads.Items.AddRange([object[]]@('1','2','4','8'))
$script:threads.SelectedIndex = 2
$tab.Controls.Add($script:threads)
$null = Add-Button $tab 'Start CPU miner' 24 196 180 {
    try {
        $result = & $script:miner -Action Start -Address $script:mineAddress.Text.Trim() -IntervalSeconds 0 -Threads ([int]$script:threads.Text) -BlocksPerCall 8
        Show-Info ($result | Out-String)
        Refresh-Overview
    } catch { Show-Error $_.Exception.Message }
}
$null = Add-Button $tab 'Stop CPU miner' 218 196 180 {
    try { $result = & $script:miner -Action Stop; Show-Info ($result | Out-String); Refresh-Overview }
    catch { Show-Error $_.Exception.Message }
}
$null = Add-Button $tab 'Miner status' 414 196 164 {
    try { Show-Info ((& $script:miner -Action Status | Out-String)) }
    catch { Show-Error $_.Exception.Message }
}
$null = Add-Label $tab 'Mining is SHA256d Proof of Work using the existing bitcoind RPC. The miner continues after this window closes.' 24 270 840 70

# Settings
$tab = $tabs.TabPages[6]
$script:offlineMode = New-Object System.Windows.Forms.RadioButton
$offlineMode.Text = 'Offline / isolated (default)'
$offlineMode.SetBounds(24,25,300,32)
$offlineMode.Checked = ($script:settings.Mode -eq 'Offline')
$tab.Controls.Add($offlineMode)
$script:tailscaleMode = New-Object System.Windows.Forms.RadioButton
$tailscaleMode.Text = 'P2P between two sites over Tailscale'
$tailscaleMode.SetBounds(24,72,420,32)
$tailscaleMode.Checked = ($script:settings.Mode -eq 'Tailscale')
$tab.Controls.Add($tailscaleMode)
$null = Add-Label $tab 'Local Tailscale IPv4 (100.x.x.x)' 24 124 425
$script:bindIp = Add-Box $tab 24 157 360 $script:settings.BindIP
$null = Add-Label $tab 'Remote Tailscale peer (100.x.x.x:19432)' 24 205 480
$script:remotePeer = Add-Box $tab 24 238 360 $script:settings.Peer
$null = Add-Button $tab 'Save P2P settings' 24 290 195 {
    try {
        $mode = if ($script:tailscaleMode.Checked) { 'Tailscale' } else { 'Offline' }
        Save-Settings $mode $script:bindIp.Text $script:remotePeer.Text
        Show-Info 'Saved. Stop and start the node to apply listening mode.'
        Refresh-Overview
    } catch { Show-Error $_.Exception.Message }
}
$null = Add-Button $tab 'Add peer now' 231 290 150 {
    try {
        $remote = $script:remotePeer.Text.Trim()
        if (-not $remote -or -not (Test-Peer $remote)) { throw 'Enter a valid remote peer IPv4:port.' }
        $null = Invoke-N2 @('addnode',$remote,'add')
        Show-Info 'Peer added to the running node.'
    } catch { Show-Error $_.Exception.Message }
}
$null = Add-Label $tab 'Tailscale must be installed on both PCs. Keep RPC on localhost; only TCP 19432 carries P2P. Both PCs must use the same BTC Native2 genesis and consensus.' 24 351 850 72

# Recent blocks and confirmation counts
$tab = $tabs.TabPages[7]
$null = Add-Button $tab 'Refresh blocks' 18 16 180 { Refresh-Blocks }
$script:blockList = Add-List $tab 18 64 873 392 @(@('Height',95),@('Confirmations',130),@('Time',175),@('Tx',55),@('Block hash',440))
$script:blockList.Anchor = 'Top,Bottom,Left,Right'

$statusStrip = New-Object System.Windows.Forms.StatusStrip
$script:statusLabel = New-Object System.Windows.Forms.ToolStripStatusLabel
$script:statusLabel.Text = 'Checking local node...'
$null = $statusStrip.Items.Add($script:statusLabel)
$form.Controls.Add($statusStrip)

$script:refreshTimer = New-Object System.Windows.Forms.Timer
$refreshTimer.Interval = 7000
$refreshTimer.Add_Tick({ Refresh-Overview })
$form.Add_Shown({
    if (-not $NoAutoStart -and -not (Test-Node)) {
        try { $script:statusLabel.Text = Start-N2Node } catch { Show-Error $_.Exception.Message }
    }
    Refresh-Overview
    $script:refreshTimer.Start()
})
$form.Add_FormClosing({ $script:refreshTimer.Stop() })
if ($SmokeSeconds -gt 0) {
    $smokeTimer = New-Object System.Windows.Forms.Timer
    $smokeTimer.Interval = $SmokeSeconds * 1000
    $smokeTimer.Add_Tick({ $smokeTimer.Stop(); $script:form.Close() })
    $form.Add_Shown({ $smokeTimer.Start() })
}
[void]$form.ShowDialog()
