# Windows WPF dashboard for the BTC Native2 V4.1 mainnet capacity-ticket miner.
# Closing the window leaves the explicitly started node/miner running.
param(
    [string]$DataDir = '',
    [ValidateRange(0, 65535)][int]$RpcPort = 0,
    [ValidateRange(0, 65535)][int]$P2PPort = 0
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase

$controller = Join-Path $PSScriptRoot 'miner-ui-v4-controller.ps1'
$xaml = @'
<Window xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
        Title="BTC Native2  |  Mining Studio V4.1" Width="1120" Height="850"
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
          <TextBlock Text="BTC Native2 Mining Studio V4.1" FontSize="30" FontWeight="Bold" Margin="0,3,0,2"/>
          <TextBlock Text="RandomX issues capacity tickets · SHA-256d mines blocks · One UTXO set" Foreground="#A0B4CE"/>
        </StackPanel>
        <Border Grid.Column="1" Background="#17342F" BorderBrush="#256659" BorderThickness="1" CornerRadius="10" Padding="15,10" VerticalAlignment="Top">
          <StackPanel>
            <TextBlock Name="NetworkBadge" Text="BTC NATIVE2 V4.1" Foreground="#53E3C5" FontWeight="Bold" FontSize="12"/>
            <TextBlock Name="NodeBadge" Text="● Node offline" Foreground="#FBBF24" Margin="0,5,0,0"/>
          </StackPanel>
        </Border>
      </Grid>

      <Border Background="#17243A" CornerRadius="11" BorderBrush="#294565" BorderThickness="1" Padding="14,10" Margin="0,0,0,18">
        <Grid>
          <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
          <StackPanel>
            <TextBlock Name="Overview" Text="Not connected to the node" FontSize="12" Foreground="#BCD0E7" TextWrapping="Wrap"/>
            <TextBlock Name="SyncStatus" Text="Block sync unavailable" FontSize="12" Foreground="#FBBF24" TextWrapping="Wrap" Margin="0,5,0,0"/>
            <ProgressBar Name="BlockSyncProgress" Minimum="0" Maximum="100" Value="0" Height="6" Margin="0,6,0,0" Foreground="#53E3C5" Background="#0A1020"/>
            <TextBlock Name="RandomXStatus" Text="RandomX audit unavailable" FontSize="12" Foreground="#BCD0E7" TextWrapping="Wrap" Margin="0,5,0,0"/>
          </StackPanel>
          <TextBlock Grid.Column="1" Name="Updated" Text="" Foreground="#8197B2" Margin="16,0,0,0" VerticalAlignment="Center"/>
        </Grid>
      </Border>

      <TextBlock Text="MINING PERFORMANCE" Foreground="#94A3B8" FontWeight="Bold" FontSize="12" Margin="0,0,0,10"/>
      <UniformGrid Columns="4" Margin="0,0,-12,6">
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="SHA HEIGHT"/><TextBlock Name="HeightText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Valid SHA blocks" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="SHA-256d"/><TextBlock Name="SHAHashText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Live mining hashrate" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="RANDOMX HASHRATE"/><TextBlock Name="RXHashText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="RandomX tickets · H/s" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="CPU NODE"/><TextBlock Name="CPUText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="Across all CPU cores" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="SHA DIFFICULTY"/><TextBlock Name="DifficultyText" Style="{StaticResource MetricNumber}" Text="—"/><TextBlock Foreground="#7F97B2" Text="On the current chain" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="VALID RANDOMX TICKETS"/><TextBlock Name="ProofText" Style="{StaticResource MetricNumber}" Text="0"/><TextBlock Foreground="#7F97B2" Text="Total valid tickets" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="MINER V4"/><TextBlock Name="SHAWorkerText" Style="{StaticResource MetricNumber}" Text="OFF"/><TextBlock Foreground="#7F97B2" Text="SHA mining with RandomX tickets" FontSize="11"/></StackPanel></Border>
        <Border Style="{StaticResource Card}"><StackPanel><TextBlock Style="{StaticResource MetricTitle}" Text="P2P PEERS"/><TextBlock Name="RXWorkerText" Style="{StaticResource MetricNumber}" Text="0"/><TextBlock Foreground="#7F97B2" Text="Currently connected nodes" FontSize="11"/></StackPanel></Border>
      </UniformGrid>

      <Border Style="{StaticResource Card}" Padding="20,16" Margin="0,0,0,18">
        <StackPanel>
          <Grid Margin="0,0,0,14"><Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <StackPanel><TextBlock Text="Mining controls" FontSize="18" FontWeight="SemiBold"/><TextBlock Text="One CPU worker creates a RandomX ticket, then attempts SHA-256d" Foreground="#A0B4CE" FontSize="12"/></StackPanel>
            <StackPanel Grid.Column="1" Orientation="Horizontal" VerticalAlignment="Center">
              <TextBlock Text="Limit" Foreground="#A0B4CE" VerticalAlignment="Center" Margin="0,0,9,0"/>
              <ComboBox Name="BlockLimit" Width="125" SelectedIndex="0" Background="#20324A" Foreground="#0A1020" Padding="4">
                <ComboBoxItem Content="Continuous" Tag="0"/><ComboBoxItem Content="1 block" Tag="1"/><ComboBoxItem Content="10 block" Tag="10"/>
              </ComboBox>
            </StackPanel>
          </Grid>
          <WrapPanel Margin="0,0,0,13">
            <TextBlock Text="Maximum RandomX per round" Foreground="#A0B4CE" VerticalAlignment="Center" Margin="0,0,8,0"/>
            <TextBox Name="RXTriesInput" Text="300" Width="100" Height="30" Padding="7,4" VerticalContentAlignment="Center" Margin="0,0,20,0" Background="#0B1321" BorderBrush="#355174" Foreground="#E2E8F0"/>
            <TextBlock Text="Maximum SHA per round" Foreground="#A0B4CE" VerticalAlignment="Center" Margin="0,0,8,0"/>
            <TextBox Name="SHATriesInput" Text="1000000" Width="120" Height="30" Padding="7,4" VerticalContentAlignment="Center" Margin="0,0,15,0" Background="#0B1321" BorderBrush="#355174" Foreground="#E2E8F0"/>
            <TextBlock Text="Each round finds at most one block" Foreground="#8197B2" FontSize="11" VerticalAlignment="Center"/>
          </WrapPanel>
          <WrapPanel>
            <Button Name="StartNode" Content="Start Node" Style="{StaticResource ActionButton}" Background="#25436E"/>
            <Button Name="StartMining" Content="▶   Start Mining · starts node automatically" Style="{StaticResource ActionButton}" Background="#13775F" BorderBrush="#2FA789"/>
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
            <TextBlock Text="RandomX  •  V4 mining ticket" FontWeight="SemiBold" FontSize="16" Foreground="#8CB7FA"/>
            <Button Grid.Column="1" Name="CopyRX" Content="Copy digest" Padding="8,3" Background="#20354A" BorderBrush="#294565" Foreground="#DDEAFB"/>
          </Grid>
          <TextBlock Name="RXBalance" Text="0 RX hashes" FontSize="23" FontWeight="Bold" Margin="0,7,0,3"/>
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

      <Border Style="{StaticResource Card}" Margin="0,0,0,12">
        <StackPanel>
          <TextBlock Text="P2P NODE CONNECTIVITY" Foreground="#8CB7FA" FontWeight="Bold" FontSize="12" Margin="0,0,0,8"/>
          <CheckBox Name="ListenP2P" Content="Accept inbound P2P · use bundled Tor onion service when available" IsChecked="True"
                    Foreground="#CFE5F8" Margin="0,0,0,8" ToolTip="Allow other nodes to connect to the P2P TCP port. Router or firewall configuration may be required."/>
          <CheckBox Name="AutoStartNode" Content="Start the full node with Mining Studio · attempt recovery if the node stops" IsChecked="True"
                    Foreground="#CFE5F8" Margin="0,0,0,8" ToolTip="Starts the node without mining. Stop Node suspends automatic startup until it is enabled again."/>
          <CheckBox Name="WindowsStartup" Content="Run the full node at Windows sign-in without opening the UI" IsChecked="False"
                    Foreground="#CFE5F8" Margin="0,0,0,8" ToolTip="Registers startup for the current Windows account. Keep the program directory unchanged; clear this option to unregister."/>
          <WrapPanel Margin="0,0,0,8">
            <Button Name="P2PFirewall" Content="Allow P2P through Windows Firewall (UAC)" Padding="12,7" Margin="0,0,10,0"
                    Background="#25436E" BorderBrush="#355174" Foreground="White"/>
            <TextBlock Name="FirewallStatus" Text="Windows Firewall not checked" Foreground="#A0B4CE"
                       VerticalAlignment="Center" FontSize="12" TextWrapping="Wrap"/>
          </WrapPanel>
          <Grid>
            <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <TextBox Name="PeerInput" Text="" Height="34" Padding="10,4" VerticalContentAlignment="Center"
                     ToolTip="Example: seed.example.org:19432 or abcdef.onion:19432" Background="#0B1321" BorderBrush="#355174" Foreground="#E2E8F0"/>
            <Button Grid.Column="1" Name="AddPeer" Content="Save and connect" Padding="12,6" Margin="10,0,0,0"
                    Background="#25436E" BorderBrush="#355174" Foreground="White"/>
          </Grid>
          <TextBlock Name="P2PStatus" Text="Waiting for network status..." Foreground="#53E3C5" Margin="0,8,0,0" TextWrapping="Wrap" FontSize="12"/>
          <Grid Margin="0,10,0,0">
            <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
            <TextBox Name="BootstrapInviteInput" Grid.Column="0" Height="34" Padding="10,4" VerticalContentAlignment="Center"
                     ToolTip="Paste a BTCN2 Bootstrap Invite for explicit peer discovery" Background="#0B1321" BorderBrush="#355174" Foreground="#E2E8F0"/>
            <Button Grid.Column="1" Name="CreateInvite" Content="Create invite" Padding="12,6" Margin="10,0,0,0"
                    Background="#20354A" BorderBrush="#355174" Foreground="White"/>
            <Button Grid.Column="2" Name="ImportInvite" Content="Import invite" Padding="12,6" Margin="10,0,0,0"
                    Background="#25436E" BorderBrush="#355174" Foreground="White"/>
          </Grid>
          <TextBlock Text="Invites are validated by network and genesis. Private endpoints are allowed only for explicit local/LAN use."
                     Foreground="#9FB5CD" TextWrapping="Wrap" FontSize="11" Margin="0,7,0,0"/>
          <TextBlock Text="Saved peers and configured mesh peers reconnect when the node starts. The mesh assigns private addresses through Headscale. Configure the server and per-device key service before release."
                     Foreground="#9FB5CD" TextWrapping="Wrap" FontSize="12" Margin="0,8,0,0"/>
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

      <TextBlock Name="FooterNetwork" Text="BTCN2 V4.1 · RandomX authorizes SHA mining · One shared chain · Coinbase matures after 100 blocks · Closing the window does not stop mining"
                 Foreground="#7189A8" FontSize="11" TextWrapping="Wrap" Margin="3,0,12,5"/>
    </StackPanel>
  </ScrollViewer>
</Window>
'@

$xmlReader = New-Object Xml.XmlNodeReader ([xml]$xaml)
$window = [Windows.Markup.XamlReader]::Load($xmlReader)
$names = @('NetworkBadge','FooterNetwork','NodeBadge','Overview','SyncStatus','BlockSyncProgress','RandomXStatus','Updated','HeightText','SHAHashText','RXHashText','CPUText',
    'DifficultyText','ProofText','SHAWorkerText','RXWorkerText','StartNode','StartMining',
    'StopMining','StopNode','BlockLimit','CopySHA','CopyRX','SHABalance','SHAImmature',
    'SHAAddress','RXBalance','RXImmature','RXAddress','LastBlock','LogText','OpenFolder',
    'RewardAddressInput','ActiveRewardAddress','SaveRewardAddress','UseSHAWallet','RewardAddressHint',
    'RXTriesInput','SHATriesInput','PeerInput','AddPeer','ListenP2P','AutoStartNode','WindowsStartup',
    'P2PFirewall','FirewallStatus','P2PStatus','BootstrapInviteInput','CreateInvite','ImportInvite')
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
$script:networkInitialized = $false
$script:autoStartStopped = $false
$script:autoStartFailures = 0
$script:autoStartNext = [datetime]::MinValue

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
    $ui.StartMining.IsEnabled = !$script:working -and !$mining -and !$script:rewardDirty
    $ui.StopMining.IsEnabled = !$script:working -and $mining
    $ui.StopNode.IsEnabled = !$script:working -and $online -and !$mining
    $ui.CopySHA.IsEnabled = $script:state -and !!$script:state.sha_address
    $ui.RewardAddressInput.IsReadOnly = !$online -or $mining -or $script:working
    $ui.SaveRewardAddress.IsEnabled = !$script:working -and $online -and !$mining
    $ui.UseSHAWallet.IsEnabled = !$script:working -and $online -and !$mining
    $ui.CopyRX.IsEnabled = $script:state -and !!$script:state.rx_address
    $ui.OpenFolder.IsEnabled = $script:state -and (Test-Path $script:state.data_dir)
    $ui.AddPeer.IsEnabled = !$script:working -and $online
    $ui.CreateInvite.IsEnabled = !$script:working -and $online
    $ui.ImportInvite.IsEnabled = !$script:working -and $online -and !$mining
    $ui.ListenP2P.IsEnabled = !$script:working -and !$online
    $ui.AutoStartNode.IsEnabled = !$script:working
    $ui.WindowsStartup.IsEnabled = !$script:working
    $ui.P2PFirewall.IsEnabled = !$script:working
    $ui.RXTriesInput.IsReadOnly = $script:working -or $mining
    $ui.SHATriesInput.IsReadOnly = $script:working -or $mining
}

function Get-SyncDisplay([object]$Status) {
    if (!$Status.online) {
        return @{ blocks = 'Block sync unavailable - node offline'; percent = 0; randomx = 'RandomX audit unavailable' }
    }
    $height = [math]::Max(0, [int]$Status.height)
    $headers = [int]$Status.headers
    $percent = $(if ($headers -gt 0) { [math]::Min(100.0, 100.0 * $height / $headers) } else { 0.0 })
    $state = $(if ($headers -le 0) { 'Waiting for headers' }
        elseif ($height -lt $headers) { 'Synchronizing blocks' }
        elseif ($Status.initialblockdownload) { 'Known headers reached; initial download still active' }
        elseif ($Status.randomx_background_required -and $Status.randomx_background_remaining -gt 0) { 'Known headers synced; RandomX audit pending' }
        else { 'Synced to known headers' })
    $audit = [math]::Min($height, [math]::Max(0, [int]$Status.randomx_background_height))
    $remaining = [math]::Max(0, $height - $audit)
    $randomx = $(if ($Status.randomx_background_required) {
        if ($remaining -gt 0) { "RandomX background audit: $audit / $height - $remaining blocks pending; history remains provisional" }
        else { "RandomX background audit: $audit / $height - fully verified through the local tip" }
    } else { "RandomX foreground validation - independent background audit: $audit / $height (not required by current mode)" })
    return @{ blocks = ('{0}: {1:N0} / {2:N0} ({3:N2}% by block count)' -f $state, $height, [math]::Max(0, $headers), $percent); percent = $percent; randomx = $randomx }
}

function Update-View([object]$Status) {
    $script:state = $Status
    $window.Title = "BTC Native2 | Mining Studio V4.1 $($Status.network)"
    $ui.NetworkBadge.Text = "$($Status.network) · BTC NATIVE2 V4.1"
    $ui.FooterNetwork.Text = "$($Status.network) · RandomX authorizes SHA mining · Coinbase matures after 100 blocks · Closing the window does not stop mining"
    if (!$script:networkInitialized) {
        $ui.ListenP2P.IsChecked = [bool]$Status.listen_preference
        $ui.AutoStartNode.IsChecked = [bool]$Status.auto_start_preference
        $ui.WindowsStartup.IsChecked = [bool]$Status.windows_startup
        $script:networkInitialized = $true
    }
    $online = [bool]$Status.online
    $ui.NodeBadge.Text = $(if ($online) { '● Node online' } else { '● Node offline' })
    $ui.NodeBadge.Foreground = $(if ($online) { '#53E3C5' } else { '#FBBF24' })
    $ui.Overview.Text = $(if ($online) { "Node V4 PID $($Status.pid) · $($Status.total_mined) blocks mined by this app · SHA and RandomX on one CPU" } else { 'Node offline · Start it to create the V4 mining wallet' })
    $sync = Get-SyncDisplay $Status
    $ui.SyncStatus.Text = $sync.blocks
    $ui.BlockSyncProgress.Value = $sync.percent
    $ui.RandomXStatus.Text = $sync.randomx
    if ($online -and $Status.dynamic_capacity_checkpoint) {
        $ui.Overview.Text += " · Headers $($Status.headers), blocks $($Status.height) · provisional checkpoint $($Status.randomx_header_checkpoint_height) · RandomX verified $($Status.randomx_background_height)"
    } elseif ($online -and $Status.trusted_capacity_checkpoint) {
        $ui.Overview.Text += " · Headers $($Status.headers), blocks $($Status.height) · trusted checkpoint configured"
    }
    $ui.Updated.Text = Get-Date -Format 'HH:mm:ss'
    $ui.HeightText.Text = $(if ($online) { '{0:N0}' -f [int]$Status.height } else { '—' })
    $ui.SHAHashText.Text = $(if ($online) { Format-Rate ([double]$Status.sha_hps) } else { '—' })
    $ui.RXHashText.Text = $(if ($online) { Format-Rate ([double]$Status.rx_hps) } else { '—' })
    $ui.DifficultyText.Text = $(if ($online) { '{0:G5}' -f [double]$Status.difficulty } else { '—' })
    $ui.ProofText.Text = $(if ($online) { '{0:N0}' -f [int64]$Status.total_tickets } else { '—' })
    $ui.ProofText.FontSize = 20
    $ui.SHAWorkerText.Text = $(if ($Status.sha_running) { 'MINING' } else { 'OFF' })
    $ui.RXWorkerText.Text = $(if ($online) { '{0:N0}' -f [int]$Status.peers } else { '—' })
    $p2pMode = $(if ($Status.p2p_listening) { "Listening on TCP $($Status.p2p_port)" } else { 'P2P listening disabled' })
    $ui.P2PStatus.Text = "$p2pMode · $($Status.inbound_peers) inbound peers · $($Status.outbound_peers) outbound peers · $($Status.bootstrap_peers) saved peers"
    if ($Status.network_discovery_state) {
        $ui.P2PStatus.Text += " · Discovery $($Status.network_discovery_state) · $($Status.network_discovery_known_peers) known peers"
    }
    if ($Status.network_discovery_endpoints -and @($Status.network_discovery_endpoints).Count) {
        $ui.P2PStatus.Text += " · endpoint $(@($Status.network_discovery_endpoints)[0])"
    }
    if ($Status.network_discovery_error) {
        $ui.P2PStatus.Text += ' · Discovery RPC unavailable'
    }
    if ($Status.tor_bundled) {
        $ui.P2PStatus.Text += $(if ($Status.tor_ready) { ' · Tor ready (public IP hidden from peers)' } else { ' · Tor bundled but not ready' })
    }
    $ui.FirewallStatus.Text = $(if ($Status.tor_bundled) {
        'Tor onion inbound is enabled; no router port forwarding or public P2P firewall rule is required'
    } elseif ($Status.firewall_rule_ready) {
        'TCP P2P is allowed for btcnative2d.exe (Internet reachability not verified)'
    } else { 'No TCP P2P allow rule exists for this release' })
    $ui.P2PFirewall.IsEnabled = !$Status.tor_bundled
    $ui.P2PFirewall.Content = $(if ($Status.tor_bundled) {
        'Public P2P firewall not needed in Tor mode'
    } elseif ($Status.firewall_rule_ready) {
        'Revoke Windows Firewall access (UAC)'
    } else { 'Allow P2P through Windows Firewall (UAC)' })
    if ($online -and !$Status.peers -and !$Status.bootstrap_peers) {
        $ui.P2PStatus.Text += ' · NO BOOTSTRAP PEER configured for the new network'
    }
    if ($Status.bootstrap_error) {
        $ui.P2PStatus.Text += " · Peer configuration error: $($Status.bootstrap_error)"
    }
    if (!$Status.tor_bundled -and $Status.mesh_enabled) {
        if ($Status.mesh_state -eq 'Connected') {
            $ui.P2PStatus.Text += " · BTCN2 Mesh IP $($Status.mesh_ip) · $($Status.mesh_peers) discovered peers"
        } else {
            $ui.P2PStatus.Text += " · Mesh $($Status.mesh_state): $($Status.mesh_error)"
        }
    }
    if (!$Status.tor_bundled -and $Status.public_ipv6_candidate) {
        $ui.P2PStatus.Text += " · Available IPv6 $($Status.public_ipv6_candidate) (Internet reachability not verified)"
    }
    $ui.SHAWorkerText.FontSize = 19
    $ui.RXWorkerText.FontSize = 19
    $ui.SHABalance.Text = '{0:N8} BTCN2' -f [decimal]$Status.sha_trusted
    $ui.RXBalance.Text = '{0:N0} RX hashes' -f [int64]$Status.total_rx_checks
    $ui.SHAImmature.Text = 'Immature  {0:N8} BTCN2' -f [decimal]$Status.sha_immature
    $ui.RXImmature.Text = '0 separate RandomX blocks · 0 separate subsidy'
    $ui.SHAAddress.Text = $(if ($Status.sha_address) { $Status.sha_address } else { 'No address yet' })
    $ui.ActiveRewardAddress.Text = $(if ($Status.reward_address) { $Status.reward_address } else { 'Reward address not set' })
    $ui.ActiveRewardAddress.ToolTip = $ui.ActiveRewardAddress.Text
    $ui.RewardAddressHint.Text = $(if ($script:rewardDirty) {
        'Unsaved address. Save it before starting mining.'
    } elseif ($Status.reward_external) {
        'External payout address. The balance above includes only coins owned by the SHA-Miner wallet.'
    } else { "Rewards go to SHA-Miner by default. You may enter another $($Status.network) wallet address." })
    if (!$script:rewardDirty -and !$ui.RewardAddressInput.IsKeyboardFocusWithin) {
        $script:updatingRewardInput = $true
        try { $ui.RewardAddressInput.Text = [string]$Status.reward_address }
        finally { $script:updatingRewardInput = $false }
    }
    $ui.RXAddress.Text = $(if ($Status.rx_address) { $Status.rx_address } else { 'No digest yet' })
    if ($Status.last_block -and $Status.last_block.blockhash) {
        $reward = [decimal]$Status.last_block.coinbase_sats / 100000000
        $ui.LastBlock.Text = "Block #$($Status.last_block.height) · $($Status.last_block.blockhash) · SHA=$($Status.last_block.sha_attempts) RX=$($Status.last_block.rx_attempts) · coinbase=$reward BTCN2"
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
    if ($online) {
        $script:autoStartFailures = 0
        $script:autoStartNext = [datetime]::MinValue
        if ($Status.mesh_enabled -and $Status.mesh_state -eq 'Connected' -and
            !$script:working -and (Get-Date) -ge $script:nextMeshSync) {
            $script:nextMeshSync = (Get-Date).AddMinutes(1)
            Start-Controller 'SyncMeshPeers'
        }
    } elseif (!$script:working -and !$script:autoStartStopped -and $ui.AutoStartNode.IsChecked -and
        $script:autoStartFailures -lt 3 -and (Get-Date) -ge $script:autoStartNext) {
        $script:autoStartFailures++
        $script:autoStartNext = (Get-Date).AddSeconds(60)
        Start-Controller -Action 'StartNode'
    }
}

function Start-Controller([string]$Action, [int]$MaxBlocks = 0, [string]$RewardAddress = '', [string]$Peer = '', [int]$RXTries = 300, [int]$SHATries = 1000000, [int]$AutoStart = 1, [string]$FirewallMode = 'Enable', [string]$Invite = '') {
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
    if ($Action -eq 'StartNode' -or $Action -eq 'StartMining') {
        $arguments += @('-Listen', $(if ($ui.ListenP2P.IsChecked) { '1' } else { '0' }))
    }
    if ($Action -eq 'StartMining') {
        $arguments += @('-MaxBlocks',"$MaxBlocks",'-RXTries',"$RXTries",'-SHATries',"$SHATries")
    }
    if ($Action -eq 'AddPeer') {
        if ($Peer -notmatch '^(\[[0-9a-fA-F:.%]+\]|[a-zA-Z0-9][a-zA-Z0-9.-]*):[0-9]{1,5}$') {
            $script:working = $false
            Write-Activity 'Enter a peer as IPv4:port, hostname:port, or [IPv6]:port.'
            Set-Buttons
            return
        }
        $arguments += @('-Peer', $Peer)
    }
    if ($Action -eq 'ImportBootstrapInvite') {
        if ([string]::IsNullOrWhiteSpace($Invite)) {
            $script:working = $false
            Write-Activity 'Paste a Bootstrap Invite before importing.'
            Set-Buttons
            return
        }
        $arguments += @('-Invite', $Invite)
    }
    if ($Action -eq 'SetAutoStart') {
        $arguments += @('-AutoStart', "$AutoStart")
    }
    if ($Action -eq 'SetWindowsStartup') {
        $arguments += @('-AutoStart', "$AutoStart")
    }
    if ($Action -eq 'SetP2PFirewall') {
        $arguments += @('-FirewallMode', $FirewallMode)
    }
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
            if ($script:actionName -eq 'SetAutoStart' -or $script:actionName -eq 'SetWindowsStartup') {
                $script:networkInitialized = $false
            }
        } else {
            Write-Activity "$($script:actionName) completed: $stdout"
            if ($script:actionName -eq 'CreateBootstrapInvite' -and $stdout) {
                try {
                    $inviteResult = ConvertFrom-Json -InputObject $stdout -ErrorAction Stop
                    if ($inviteResult.invite) {
                        $ui.BootstrapInviteInput.Text = [string]$inviteResult.invite
                        [Windows.Clipboard]::SetText([string]$inviteResult.invite)
                        Write-Activity 'Bootstrap Invite copied to clipboard'
                    }
                } catch { Write-Activity "Invite response could not be read: $($_.Exception.Message)" }
            }
            if ($script:actionName -eq 'SetRewardAddress') { $script:rewardDirty = $false }
        }
        $script:actionProc.Dispose()
        $script:actionProc = $null
        Remove-Item -LiteralPath $script:actionOut, $script:actionErr -ErrorAction SilentlyContinue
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
        Remove-Item -LiteralPath $script:statusOut, $script:statusErr -ErrorAction SilentlyContinue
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

$ui.StartNode.Add_Click({
    $script:autoStartStopped = $false
    $script:autoStartFailures = 0
    Start-Controller 'StartNode'
})
$ui.StartMining.Add_Click({
    $limit = [int]$ui.BlockLimit.SelectedItem.Tag
    $rx = 0
    $sha = 0
    if (![int]::TryParse($ui.RXTriesInput.Text.Trim(), [ref]$rx) -or $rx -lt 1 -or $rx -gt 100000) {
        Write-Activity 'Maximum RandomX per round must be between 1 and 100000.'
        return
    }
    if (![int]::TryParse($ui.SHATriesInput.Text.Trim(), [ref]$sha) -or $sha -lt 1 -or $sha -gt 10000000) {
        Write-Activity 'Maximum SHA per round must be between 1 and 10000000.'
        return
    }
    Start-Controller -Action 'StartMining' -MaxBlocks $limit -RXTries $rx -SHATries $sha
})
$ui.StopMining.Add_Click({ Start-Controller 'StopMining' })
$ui.StopNode.Add_Click({
    $script:autoStartStopped = $true
    Start-Controller 'StopNode'
})
$ui.AutoStartNode.Add_Click({
    if (!$script:networkInitialized) { return }
    $enabled = [bool]$ui.AutoStartNode.IsChecked
    if ($enabled) {
        $script:autoStartStopped = $false
        $script:autoStartFailures = 0
        $script:autoStartNext = [datetime]::MinValue
    }
    Start-Controller -Action 'SetAutoStart' -AutoStart $(if ($enabled) { 1 } else { 0 })
})
$ui.WindowsStartup.Add_Click({
    if (!$script:networkInitialized) { return }
    Start-Controller -Action 'SetWindowsStartup' -AutoStart $(if ($ui.WindowsStartup.IsChecked) { 1 } else { 0 })
})
$ui.P2PFirewall.Add_Click({
    if (!$script:state) { return }
    $mode = $(if ($script:state.firewall_rule_ready) { 'Remove' } else { 'Enable' })
    Start-Controller -Action 'SetP2PFirewall' -FirewallMode $mode
})
$ui.RewardAddressInput.Add_TextChanged({
    if (!$script:updatingRewardInput) {
        $script:rewardDirty = $true
        $ui.RewardAddressHint.Text = 'Unsaved address. Save it before starting mining.'
        Set-Buttons
    }
})
$ui.SaveRewardAddress.Add_Click({ Start-Controller 'SetRewardAddress' 0 $ui.RewardAddressInput.Text.Trim() })
$ui.UseSHAWallet.Add_Click({ Start-Controller 'SetRewardAddress' })
$ui.AddPeer.Add_Click({ Start-Controller -Action 'AddPeer' -Peer $ui.PeerInput.Text.Trim() })
$ui.CreateInvite.Add_Click({ Start-Controller 'CreateBootstrapInvite' })
$ui.ImportInvite.Add_Click({ Start-Controller -Action 'ImportBootstrapInvite' -Invite $ui.BootstrapInviteInput.Text.Trim() })
$ui.CopySHA.Add_Click({ if ($script:state.sha_address) { [Windows.Clipboard]::SetText($script:state.sha_address); Write-Activity 'SHA address copied' } })
$ui.CopyRX.Add_Click({ if ($script:state.rx_address) { [Windows.Clipboard]::SetText($script:state.rx_address); Write-Activity 'RandomX digest copied' } })
$ui.OpenFolder.Add_Click({ if ($script:state -and (Test-Path $script:state.data_dir)) { Start-Process explorer.exe -ArgumentList @('"'+$script:state.data_dir+'"') } })

$timer = New-Object Windows.Threading.DispatcherTimer
$script:nextMeshSync = [datetime]::MinValue
$timer.Interval = [timespan]::FromMilliseconds(800)
$timer.Add_Tick({ Update-Processes })
$window.Add_Closed({ $timer.Stop() })
Write-Activity 'Ready. The full node starts with the application; Start Mining launches SHA and RandomX.'
Set-Buttons
$timer.Start()
[void]$window.ShowDialog()
