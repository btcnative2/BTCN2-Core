# BTCN2 V4.1 Inbound Reachability Audit

This audit requires two BTCN2 V4.1 nodes on different Internet connections. Use isolated test data directories and never expose RPC to the Internet.

## Probe node

Run on the external node, replacing the endpoint and local paths:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Audit-V41-Inbound.ps1 `
  -Mode Probe -CliPath .\bitcoin-cli.exe -DataDir "$env:LOCALAPPDATA\BTCNative2-V4.1-audit-probe" `
  -RpcPort 30591 -RpcConnect 127.0.0.1 -Network regtest -Endpoint "PUBLIC_IP:P2P_PORT"
```

Success requires both a TCP connection and a completed BTCN2 P2P handshake.

## Host node

Run on the node whose public endpoint is being tested:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Audit-V41-Inbound.ps1 `
  -Mode Host -CliPath .\bitcoin-cli.exe -DataDir "$env:LOCALAPPDATA\BTCNative2-V4.1-audit-host" `
  -RpcPort 30581 -RpcConnect 127.0.0.1 -Network regtest
```

The host result must show the external node as `inbound=true`. `BOOTSTRAP_READY` is accepted only when Core also knows a candidate local endpoint. Otherwise the direct inbound evidence is reported as `REACHABLE`.

## Privacy

The report contains network/genesis identifiers, peer IP addresses, connection direction and software version. It contains no wallet keys, seed phrase or RPC credentials. Review peer addresses before publishing the report.

CGNAT nodes are expected to remain `OUTBOUND_ONLY` or `INBOUND_UNVERIFIED` unless the ISP provides an inbound mapping. This is not a consensus or synchronization failure.

`-RpcConnect` is explicit because a node may bind RPC on IPv4 or IPv6 only. It must always point to a local RPC address; never expose RPC to the Internet.
