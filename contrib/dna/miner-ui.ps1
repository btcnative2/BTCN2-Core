# Windows WPF dashboard for the isolated BTC Native2 V3 regtest miner.
# Closing the window leaves the explicitly started node/miner running.
param(
    [string]$DataDir = '',
    [ValidateRange(0, 65535)][int]$RpcPort = 0,
    [ValidateRange(0, 65535)][int]$P2PPort = 0
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase

$controller = Join-Path $PSScriptRoot 'miner-ui-controller.ps1'
$xaml = @'
<Window xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
        Title="BTC Native2  |  Mining Studio" Width="1080" Height="820"
        MinWidth="850" MinHeight="640" WindowStartupLocation="CenterScreen"
        Background="#0A1020" FontFamily="Segoe UI" FontSize="13" Foreground="#E2E8F0">
  <Window.Resources>
    <Style x:Key="ActionButton" TargetType="Button">
      <Setter Property="Padding" Value="18,12"/>
      <Setter Property="FontSize" Value="14"/>
      <Setter Property="FontWeight" Value="SemiBold"/>
      <Setter Property="Foreground" Value="White"/>
      <Setter Property="Background" Value="#1F3656"/>
      <Setter Property="BorderBrush" Value="#355174"/>
      <Setter Property="BorderThickness" Value="1"/>
      <Setter Property="Cursor" Value="Hand"/>
      <Setter Property="Margin" Value="0,0,10,0"/>
      <Style.Triggers>
        <Trigger Property="IsEnabled" Value="False">
          <Setter Property="Opacity" Value="0.35"/>
          <Setter Property="Cursor" Value="Arrow"/>
        </Trigger>
        <Trigger Property="IsMouseOver" Value="True">
          <Setter Property="BorderBrush" Value="#61DCC1"/>
        </Trigger>
      </Style.Triggers>
    </Style>
    <Style x:Key="Card" TargetType="Border">
      <Setter Property="Background" Value="#131E31"/>
      <Setter Property="BorderBrush" Value="#2A3C57"/>
      <Setter Property="BorderThickness" Value="1"/>
      <Setter Property="CornerRadius" Value="13"/>
      <Setter Property="Margin" Value="0,0,12,12"/>
      <Setter Property="Padding" Value="18,13"/>
    </Style>
    <Style x:Key="MetricTitle" TargetType="TextBlock">
      <Setter Property="Foreground" Value="#94A3B8"/>
      <Setter Property="FontSize" Value="12"/>
    </Style>
    <Style x:Key="MetricNumber" TargetType="TextBlock">
      <Setter Property="Foreground" Value="#F1F5F9"/>
      <Setter Property="FontWeight" Value="SemiBold"/>
      <Setter Property="FontSize" Value="24"/>
      <Setter Property="Margin" Value="0,5,0,0"/>
      <Setter Property="TextTrimming" Value="CharacterEllipsis"/>
    </Style>
  </Window.Resources>

  <ScrollViewer VerticalScrollBarVisibility="Auto" HorizontalScrollBarVisibility="Disabled">
    <StackPanel Margin="26,20,14,20">
      <Grid Margin="0,0,0,16">
        <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
        <StackPanel>
          <TextBlock Text="BTC NATIVE2" Foreground="#53E3C5" FontSize="13" FontWeight="Bold"/>
          <TextBlock Text="BTC Native2 Mining Studio" FontSize="30" FontWeight="Bold" Margin="0,3,0,2"/>
          <TextBlock Text="SHA-256d and RandomX must both pass on the same header and nonce  •  One UTXO set" Foreground="#A0B4CE"/>
        </StackPanel>
        <Border Grid.Column="1" Background="#17342F" BorderBrush="#256659" BorderThickness="1" CornerRadius="10" Padding="15,10" VerticalAlignment="Top">
          <StackPanel>
            <TextBlock Text="PRIVATE REGTEST  •  BTC NATIVE2 V3" Foreground="#53E3C5" FontWeight="Bold" FontSize="12"/>
            <TextBlock Name="NodeBadge" Text="● Node offline" Foreground="#FBBF24" Margin="0,5,0,0"/>
          </StackPanel>
        </Border>
      </Grid>

      <Border Background="#17243A" CornerRadius="11" BorderBrush="#294565" BorderThickness="1" Padding="14,10" Margin="0,0,0,18">
        <Grid>
          <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
          <TextBlock Name="Overview" Text="Not connected to the regtest node" FontSize="12" Foreground="#BCD0E7" VerticalAlignment="Center" TextWrapping="Wrap"/>
          <TextBlock Grid.Column="1" Name="Updated" Text="" Foreground="#8197B2" Margin="16,0,0,0" VerticalAlignment="Center"/>
        </Grid>
      </Border>

      <TextBlock Text="MINING PERFORMANCE" Foreground="#94A3B8" FontWeight="Bold" FontSize="12" Margin="0,0,0,10"/>
      <UniformGrid Columns="4" Margin="0,0,-12,6">
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="SHA HEIGHT"/><TextBlock Name="HeightText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Valid SHA blocks" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="SHA-256d"/><TextBlock Name="SHAHashText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Live mining hashrate" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="RANDOMX CHECKS"/><TextBlock Name="RXHashText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="SHA candidates per second" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="CPU NODE"/><TextBlock Name="CPUText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Across all CPU cores" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="SHA DIFFICULTY"/><TextBlock Name="DifficultyText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="On the current chain" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="DUAL PROOF"/><TextBlock Name="ProofText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Most recent mined block" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="MINER V3"/><TextBlock Name="SHAWorkerText" Style="{StaticResource MetricNumber}" Text="OFF"/><TextBlock Foreground="#7F97B2" Text="Same header and nonce" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="RANDOMX V3"/><TextBlock Name="RXWorkerText" Style="{StaticResource MetricNumber}" Text="OFF"/><TextBlock Foreground="#7F97B2" Text="Inside one mining worker" FontSize="11"/></StackPanel></Border>
      </UniformGrid>

      <Border Style="{StaticResource Card}" Padding="20,16" Margin="0,0,0,18">
        <StackPanel>
          <Grid Margin="0,0,0,14"><Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <StackPanel><TextBlock Text="Mining controls" FontSize="18" FontWeight="SemiBold"/><TextBlock Text="Run both algorithms on one computer" Foreground="#A0B4CE" FontSize="12"/></StackPanel>
            <StackPanel Grid.Column="1" Orientation="Horizontal" VerticalAlignment="Center">
              <TextBlock Text="Limit" Foreground="#A0B4CE" VerticalAlignment="Center" Margin="0,0,9,0"/>
              <ComboBox Name="BlockLimit" Width="125" SelectedIndex="0" Background="#20324A" Foreground="#0A1020" Padding="4">
                <ComboBoxItem Content="Continuous" Tag="0"/><ComboBoxItem Content="1 block" Tag="1"/><ComboBoxItem Content="10 block" Tag="10"/>
              </ComboBox>
            </StackPanel>
          </Grid>
          <WrapPanel>
            <Button Name="StartNode" Content="01   Start Node" Style="{StaticResource ActionButton}" Background="#25436E"/>
            <Button Name="StartMining" Content="▶   Start Mining" Style="{StaticResource ActionButton}" Background="#13775F" BorderBrush="#2FA789"/>
            <Button Name="StopMining" Content="■   Stop Mining" Style="{StaticResource ActionButton}" Background="#703F38" BorderBrush="#92554D"/>
            <Button Name="StopNode" Content="Stop Node" Style="{StaticResource ActionButton}"/>
          </WrapPanel>
        </StackPanel>
      </Border>

      <TextBlock Text="COINBASE REWARDS" Foreground="#94A3B8" FontWeight="Bold" FontSize="12" Margin="0,0,0,10"/>
      <UniformGrid Columns="2" Margin="0,0,-12,12">
        <Border Style="{StaticResource Card}"><StackPanel>
          <Grid><Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <TextBlock Text="SHA-Miner wallet  •  Local wallet balance" FontWeight="SemiBold" FontSize="16" Foreground="#5DEBCF"/>
            <Button Grid.Column="1" Name="CopySHA" Content="Copy address" Padding="8,3" Background="#20354A" BorderBrush="#294565" Foreground="#DDEAFB"/>
          </Grid>
          <TextBlock Name="SHABalance" Text="0 BTCN2" FontSize="23" FontWeight="Bold" Margin="0,7,0,3"/>
          <TextBlock Name="SHAImmature" Text="Immature 0 BTCN2" Foreground="#9FB5CD" FontSize="12"/>
          <TextBlock Name="SHAAddress" Text="Address not created yet" Foreground="#B6C8DF" TextTrimming="CharacterEllipsis" FontSize="12" Margin="0,7,0,0" ToolTip="SHA address"/>
        </StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel>
          <Grid><Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <TextBlock Text="RandomX  •  V3 proof" FontWeight="SemiBold" FontSize="16" Foreground="#8CB7FA"/>
            <Button Grid.Column="1" Name="CopyRX" Content="Copy digest" Padding="8,3" Background="#20354A" BorderBrush="#294565" Foreground="#DDEAFB"/>
          </Grid>
          <TextBlock Name="RXBalance" Text="0 checks" FontSize="23" FontWeight="Bold" Margin="0,7,0,3"/>
          <TextBlock Name="RXImmature" Text="No separate block subsidy" Foreground="#9FB5CD" FontSize="12"/>
          <TextBlock Name="RXAddress" Text="No digest yet" Foreground="#B6C8DF" TextTrimming="CharacterEllipsis" FontSize="12" Margin="0,7,0,0" ToolTip="RandomX digest of the latest block"/>
        </StackPanel></Border>
      </UniformGrid>

      <Border Style="{StaticResource Card}" Margin="0,0,0,12">
        <StackPanel>
          <TextBlock Text="COINBASE REWARD ADDRESS" Foreground="#53E3C5" FontWeight="Bold" FontSize="12" Margin="0,0,0,7"/>
          <TextBlock Name="ActiveRewardAddress" Text="Reward address not set" Foreground="#DDEAFB" FontFamily="Consolas" TextTrimming="CharacterEllipsis" ToolTip="Current coinbase payout address"/>
          <Grid Margin="0,10,0,0">
            <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <TextBox Name="RewardAddressInput" Grid.Column="0" Height="34" VerticalContentAlignment="Center" Padding="10,4"
                     Background="#0B1321" BorderBrush="#355174" Foreground="#E2E8F0" FontFamily="Consolas" FontSize="12"/>
            <Button Name="SaveRewardAddress" Grid.Column="1" Content="Save address" Padding="12,6" Margin="10,0,0,0"
                    Background="#13775F" BorderBrush="#2FA789" Foreground="White"/>
            <Button Name="UseSHAWallet" Grid.Column="2" Content="Use default wallet" Padding="12,6" Margin="10,0,0,0"
                    Background="#20354A" BorderBrush="#355174" Foreground="White"/>
          </Grid>
          <TextBlock Name="RewardAddressHint" Text="Start the node to set the reward address" Foreground="#9FB5CD"
                     TextWrapping="Wrap" FontSize="12" Margin="0,8,0,0"/>
        </StackPanel>
      </Border>

      <Border Style="{StaticResource Card}" Margin="0,0,0,10">
        <StackPanel>
          <Grid Margin="0,0,0,8"><Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <TextBlock Text="Mining log" FontSize="16" FontWeight="SemiBold"/>
            <Button Name="OpenFolder" Grid.Column="1" Content="Open data folder ↗" Background="#20354A" BorderBrush="#294565" Foreground="#C3D5E9" Padding="10,5"/>
          </Grid>
          <TextBlock Name="LastBlock" Text="No blocks mined yet" Foreground="#53E3C5" FontSize="12" TextTrimming="CharacterEllipsis"/>
          <TextBox Name="LogText" Margin="0,10,0,0" Background="#0B1321" BorderBrush="#263C57" BorderThickness="1"
                   FontFamily="Consolas" FontSize="12" Foreground="#D2E1F0" TextWrapping="Wrap" Text=""
                   IsReadOnly="True" MinHeight="106" MaxHeight="210" VerticalScrollBarVisibility="Auto"/>
        </StackPanel>
      </Border>

      <TextBlock Text="Private regtest V3 · SHA + RandomX use one nonce · 50 BTCN2 per block before halving · Coinbase matures after 100 blocks · Closing this window keeps the miner running"
                 Foreground="#7189A8" FontSize="11" TextWrapping="Wrap" Margin="3,0,12,5"/>
    </StackPanel>
  </ScrollViewer>
</Window>
'@

$xmlReader = New-Object Xml.XmlNodeReader ([xml]$xaml)
$window = [Windows.Markup.XamlReader]::Load($xmlReader)
$names = @('NodeBadge','Overview','Updated','HeightText','SHAHashText','RXHashText','CPUText',
    'DifficultyText','ProofText','SHAWorkerText','RXWorkerText','StartNode','StartMining',
    'StopMining','StopNode','BlockLimit','CopySHA','CopyRX','SHABalance','SHAImmature',
    'SHAAddress','RXBalance','RXImmature','RXAddress','LastBlock','LogText','OpenFolder',
    'RewardAddressInput','ActiveRewardAddress','SaveRewardAddress','UseSHAWallet','RewardAddressHint')
$ui = @{}
foreach ($name in $names) { $ui[$name] = $window.FindName($name) }

$script:state = $null
$script:statusProc = $null
$script:statusOut = ''
$script:statusErr = ''
$script:actionProc = $null
$script:actionName = ''
$script:actionOut = ''
$script:actionErr = ''
$script:lastPoll = [datetime]::MinValue
$script:cpuPrevious = $null
$script:logLines = New-Object System.Collections.Generic.List[string]
$script:working = $false
$script:rewardDirty = $false
$script:updatingRewardInput = $false

function Write-Activity([string]$Message) {
    $script:logLines.Add(('[{0}] {1}' -f (Get-Date -Format 'HH:mm:ss'), $Message))
    while ($script:logLines.Count -gt 12) { $script:logLines.RemoveAt(0) }
    $ui.LogText.Text = $script:logLines -join "`r`n"
    $ui.LogText.ScrollToEnd()
}

function Format-Rate([double]$Value) {
    if ($Value -ge 1000000000) { return ('{0:N2} GH/s' -f ($Value / 1000000000)) }
    if ($Value -ge 1000000) { return ('{0:N2} MH/s' -f ($Value / 1000000)) }
    if ($Value -ge 1000) { return ('{0:N1} kH/s' -f ($Value / 1000)) }
    return ('{0:N1} H/s' -f $Value)
}

function Format-Checks([double]$Value) {
    return (Format-Rate $Value).Replace('H/s', 'checks/s')
}

function Set-Buttons {
    $online = $script:state -and $script:state.online
    $mining = $script:state -and ($script:state.sha_running -or $script:state.rx_running)
    $ui.StartNode.IsEnabled = !$script:working -and !$online
    $ui.StartMining.IsEnabled = !$script:working -and $online -and !$script:state.sha_running -and !$script:rewardDirty
    $ui.StopMining.IsEnabled = !$script:working -and $mining
    $ui.StopNode.IsEnabled = !$script:working -and $online -and !$mining
    $ui.CopySHA.IsEnabled = $script:state -and !!$script:state.sha_address
    $ui.RewardAddressInput.IsReadOnly = !$online -or $mining -or $script:working
    $ui.SaveRewardAddress.IsEnabled = !$script:working -and $online -and !$mining
    $ui.UseSHAWallet.IsEnabled = !$script:working -and $online -and !$mining
    $ui.CopyRX.IsEnabled = $script:state -and !!$script:state.rx_address
    $ui.OpenFolder.IsEnabled = $script:state -and (Test-Path $script:state.data_dir)
}

function Update-View([object]$Status) {
    $script:state = $Status
    $online = [bool]$Status.online
    $ui.NodeBadge.Text = $(if ($online) { '● Node online' } else { '● Node offline' })
    $ui.NodeBadge.Foreground = $(if ($online) { '#53E3C5' } else { '#FBBF24' })
    $ui.Overview.Text = $(if ($online) { "Node V3 PID $($Status.pid) · Both PoW proofs share one nonce · $($Status.total_mined) blocks mined by this app" } else { 'Node offline · Start the node to initialize the V3 mining wallet' })
    $ui.Updated.Text = Get-Date -Format 'HH:mm:ss'
    $ui.HeightText.Text = $(if ($online) { '{0:N0}' -f [int]$Status.height } else { '—' })
    $ui.SHAHashText.Text = $(if ($online) { Format-Rate ([double]$Status.sha_hps) } else { '—' })
    $ui.RXHashText.Text = $(if ($online) { Format-Checks ([double]$Status.rx_hps) } else { '—' })
    $ui.DifficultyText.Text = $(if ($online) { '{0:G5}' -f [double]$Status.difficulty } else { '—' })
    $ui.ProofText.Text = $(if ($online -and $Status.proof_ready -and $Status.proof_version -eq 3) { 'VALID V3' } else { 'PENDING' })
    $ui.ProofText.FontSize = 20
    $ui.SHAWorkerText.Text = $(if ($Status.sha_running) { 'DUAL MINING' } else { 'OFF' })
    $ui.RXWorkerText.Text = $(if ($Status.rx_running) { 'SAME NONCE' } else { 'OFF' })
    $ui.SHAWorkerText.FontSize = 19
    $ui.RXWorkerText.FontSize = 19
    $ui.SHABalance.Text = '{0:N8} BTCN2' -f [decimal]$Status.sha_trusted
    $ui.RXBalance.Text = '{0:N0} RX checks' -f [int64]$Status.total_rx_checks
    $ui.SHAImmature.Text = 'Immature  {0:N8} BTCN2' -f [decimal]$Status.sha_immature
    $ui.RXImmature.Text = '0 separate RandomX blocks · 0 separate subsidy'
    $ui.SHAAddress.Text = $(if ($Status.sha_address) { $Status.sha_address } else { 'No address yet' })
    $ui.ActiveRewardAddress.Text = $(if ($Status.reward_address) { $Status.reward_address } else { 'Reward address not set' })
    $ui.ActiveRewardAddress.ToolTip = $ui.ActiveRewardAddress.Text
    $ui.RewardAddressHint.Text = $(if ($script:rewardDirty) {
        'Unsaved address. Save it before starting mining.'
    } elseif ($Status.reward_external) {
        'External payout address. The balance above includes only coins owned by the SHA-Miner wallet.'
    } else { 'Rewards go to SHA-Miner by default. You may enter another BTCN2 regtest wallet address.' })
    if (!$script:rewardDirty -and !$ui.RewardAddressInput.IsKeyboardFocusWithin) {
        $script:updatingRewardInput = $true
        try { $ui.RewardAddressInput.Text = [string]$Status.reward_address }
        finally { $script:updatingRewardInput = $false }
    }
    $ui.RXAddress.Text = $(if ($Status.rx_address) { $Status.rx_address } else { 'No digest yet' })
    if ($Status.last_block -and $Status.last_block.blockhash) {
        $reward = [decimal]$Status.last_block.coinbase_sats / 100000000
        $ui.LastBlock.Text = "Block #$($Status.last_block.height) · $($Status.last_block.blockhash) · nonce=$($Status.last_block.nonce) · coinbase=$reward BTCN2"
    }
    if ($Status.last_error -and !$script:working) {
        $ui.Overview.Text = "Worker error · $($Status.last_error)"
    }
    if ($online -and $null -ne $Status.cpu_seconds) {
        $now = Get-Date
        $cpu = [double]$Status.cpu_seconds
        if ($script:cpuPrevious) {
            $elapsed = ($now - $script:cpuPrevious.timestamp).TotalSeconds
            $used = $cpu - $script:cpuPrevious.seconds
            if ($elapsed -gt 0 -and $used -ge 0) {
                $percent = [math]::Min(100, 100 * $used / $elapsed / [Math]::Max(1,[int]$Status.cpu_cores))
                $ui.CPUText.Text = '{0:N1}%' -f $percent
            }
        }
        $script:cpuPrevious = @{ timestamp = $now; seconds = $cpu }
    } else {
        $ui.CPUText.Text = '—'
        $script:cpuPrevious = $null
    }
    Set-Buttons
}

function Start-Controller([string]$Action, [int]$MaxBlocks = 0, [string]$RewardAddress = '') {
    if ($script:actionProc -and !$script:actionProc.HasExited) { return }
    $script:actionName = $Action
    $script:working = $true
    Set-Buttons
    $suffix = [guid]::NewGuid().ToString('N')
    $script:actionOut = Join-Path $env:TEMP "btcn2-ui-$suffix.out"
    $script:actionErr = Join-Path $env:TEMP "btcn2-ui-$suffix.err"
    $arguments = @('-NoProfile','-ExecutionPolicy','Bypass','-File',('"'+$controller+'"'),'-Action',$Action)
    if ($DataDir) { $arguments += @('-DataDir', ('"' + $DataDir + '"')) }
    if ($RpcPort) { $arguments += @('-RpcPort', "$RpcPort") }
    if ($P2PPort) { $arguments += @('-P2PPort', "$P2PPort") }
    if ($Action -eq 'StartMining') { $arguments += @('-MaxBlocks',"$MaxBlocks") }
    if ($Action -eq 'SetRewardAddress' -and $RewardAddress) {
        if ($RewardAddress -cnotmatch '^[a-zA-Z0-9]{15,100}$') {
            $script:working = $false
            Write-Activity 'Invalid reward address format.'
            Set-Buttons
            return
        }
        $arguments += @('-RewardAddress', $RewardAddress)
    }
    try {
        $script:actionProc = Start-Process -FilePath 'powershell.exe' -ArgumentList $arguments -WindowStyle Hidden -PassThru `
            -RedirectStandardOutput $script:actionOut -RedirectStandardError $script:actionErr
        Write-Activity "$Action ..."
    } catch {
        $script:working = $false
        Write-Activity "Unable to execute $Action - $($_.Exception.Message)"
        Set-Buttons
    }
}

function Update-Processes {
    if ($script:actionProc -and $script:actionProc.HasExited) {
        $script:actionProc.WaitForExit()
        $exit = $script:actionProc.ExitCode
        $stdout = $(if (Test-Path $script:actionOut) { Get-Content $script:actionOut -Raw })
        $stderr = $(if (Test-Path $script:actionErr) { Get-Content $script:actionErr -Raw })
        if (($null -ne $exit -and $exit -ne 0) -or $stderr) {
            Write-Activity "$($script:actionName) failed ($exit): $stderr $stdout"
        } else {
            Write-Activity "$($script:actionName) completed: $stdout"
            if ($script:actionName -eq 'SetRewardAddress') { $script:rewardDirty = $false }
        }
        $script:actionProc.Dispose()
        $script:actionProc = $null
        $script:working = $false
        $script:lastPoll = [datetime]::MinValue
        Set-Buttons
    }
    if ($script:statusProc -and $script:statusProc.HasExited) {
        $script:statusProc.WaitForExit()
        try {
            $json = $(if (Test-Path $script:statusOut) { Get-Content $script:statusOut -Raw })
            if (![string]::IsNullOrWhiteSpace($json)) {
                Update-View (ConvertFrom-Json -InputObject $json -ErrorAction Stop)
            } else {
                $message = $(if (Test-Path $script:statusErr) { Get-Content $script:statusErr -Raw })
                if ($message) { Write-Activity "Status: $message" }
            }
        } catch { Write-Activity "Update error: $($_.Exception.Message)" }
        $script:statusProc.Dispose()
        $script:statusProc = $null
    }
    if (!$script:statusProc -and !$script:working -and ((Get-Date) - $script:lastPoll).TotalSeconds -ge 4) {
        $suffix = [guid]::NewGuid().ToString('N')
        $script:statusOut = Join-Path $env:TEMP "btcn2-status-$suffix.out"
        $script:statusErr = Join-Path $env:TEMP "btcn2-status-$suffix.err"
        try {
            $script:statusProc = Start-Process -FilePath 'powershell.exe' -WindowStyle Hidden -PassThru `
                -ArgumentList (@('-NoProfile','-ExecutionPolicy','Bypass','-File',('"'+$controller+'"'),'-Action','Status') + `
                    $(if ($DataDir) { @('-DataDir', ('"' + $DataDir + '"')) } else { @() }) + `
                    $(if ($RpcPort) { @('-RpcPort', "$RpcPort") } else { @() }) + `
                    $(if ($P2PPort) { @('-P2PPort', "$P2PPort") } else { @() })) `
                -RedirectStandardOutput $script:statusOut -RedirectStandardError $script:statusErr
            $script:lastPoll = Get-Date
        } catch { Write-Activity "Unable to read status: $($_.Exception.Message)" }
    }
}

$ui.StartNode.Add_Click({ Start-Controller 'StartNode' })
$ui.StartMining.Add_Click({
    $limit = [int]$ui.BlockLimit.SelectedItem.Tag
    Start-Controller 'StartMining' $limit
})
$ui.StopMining.Add_Click({ Start-Controller 'StopMining' })
$ui.StopNode.Add_Click({ Start-Controller 'StopNode' })
$ui.RewardAddressInput.Add_TextChanged({
    if (!$script:updatingRewardInput) {
        $script:rewardDirty = $true
        $ui.RewardAddressHint.Text = 'Unsaved address. Save it before starting mining.'
        Set-Buttons
    }
})
$ui.SaveRewardAddress.Add_Click({ Start-Controller 'SetRewardAddress' 0 $ui.RewardAddressInput.Text.Trim() })
$ui.UseSHAWallet.Add_Click({ Start-Controller 'SetRewardAddress' })
$ui.CopySHA.Add_Click({ if ($script:state.sha_address) { [Windows.Clipboard]::SetText($script:state.sha_address); Write-Activity 'SHA address copied' } })
$ui.CopyRX.Add_Click({ if ($script:state.rx_address) { [Windows.Clipboard]::SetText($script:state.rx_address); Write-Activity 'RandomX digest copied' } })
$ui.OpenFolder.Add_Click({ if ($script:state -and (Test-Path $script:state.data_dir)) { Start-Process explorer.exe -ArgumentList @('"'+$script:state.data_dir+'"') } })

$timer = New-Object Windows.Threading.DispatcherTimer
$timer.Interval = [timespan]::FromMilliseconds(800)
$timer.Add_Tick({ Update-Processes })
$window.Add_Closed({ $timer.Stop() })
Write-Activity 'Ready. Start the node, then select Start Mining.'
Set-Buttons
$timer.Start()
[void]$window.ShowDialog()
