# Experimental solo Stratum

Each authenticated TCP connection logs in as `BTCN2_ADDRESS.worker` and receives
its own RandomX ticket and immutable coinbase job. The complete block reward and
transaction fees pay the address in that login. There is no shared reward balance,
pool payout, developer fee or automatic wallet transfer. A share is not a payment.
No seed phrase, private key or wallet password is needed from the miner.

## Windows package

Python 3.10+ with the Python launcher is required on the host and on CPU miners.
Extract the complete folder before starting either launcher.

1. Host: start a current BTCN2 node and finish synchronization and the required
   RandomX audit. Open `Start-Solo-Host.cmd`. Select main or regtest, matching CLI,
   node data directory, RPC port, Stratum listen address and Stratum port. The
   default listen address is localhost and the default port is 3334. Use a LAN
   address or 0.0.0.0 only when remote miners should connect. Set a worker password.
2. Miner: open `Start-Solo-Miner.cmd`. Enter the reachable host, Stratum port,
   your public BTCN2 payout address, worker name, SHA process count and duration.
   Enter the password supplied by the host. The node checks the payout address
   for its selected network before sending jobs. Ctrl+C stops mining.
3. Forward only the Stratum TCP port when connecting from outside the LAN.
   Keep node RPC local. This experimental server uses plaintext Stratum V1;
   restrict access to trusted testers and use a VPN on untrusted networks.

Host command alternative:

```text
python btcn2-solo-stratum.py --network main --cli MATCHING_CLI --datadir NODE_DATA --rpc-port RPC_PORT --listen 127.0.0.1 --port 3334
```

Miner command alternative:

```text
python laptop-sha.py --host HOST_ADDRESS --port 3334 --user YOUR_BTCN2_ADDRESS.worker --workers 3 --seconds 86400
```

Set `BTCN2_STRATUM_PASSWORD` in the process environment for command-line use.
The interactive launcher asks for it with hidden input and does not save it.
The old fixed-payout bridge remains a separate executable and keeps its behavior.

## Boundaries and validation

The full node remains authoritative: it checks SHA PoW, RandomX tickets and all
consensus rules on submitblock. Mainnet startup requires the expected genesis,
peers, synchronized blocks, no reported warnings and no pending required audit.
No genesis, difficulty, ticket rule, money supply or consensus setting is changed.

Work is generated through one shared CPU queue, round robin over active
connections (16 maximum by default, configurable up to 64). More connections
share the available RandomX capacity; this is not Sybil-resistant resource
allocation. Separate jobs use separate ticket nonce ranges. Connections cannot
submit another connection's job. Reauthorizing to a different payout address is
rejected: reconnect to change wallets. Tip changes cancel old jobs; normal stale
races can still occur. This is a small experimental bridge, not a hardened public
pool. The included CPU miner trusts the bridge to construct the advertised payout;
use a trusted host and independently inspect accepted block coinbases.

The current ticket fixes the coinbase and permits bounded nTime/nonce changes.
The bridge advertises a zero-length extranonce. Bitaxe/S19j or other stock ASIC
firmware may require unsupported job/extranonce behavior; compatibility remains
unverified. The CPU client searches the notified nTime rather than all 16 time
slots. Ticket capacity is a theoretical search budget, not measured hashrate.

Hashrate is printed on the miner. The canonical bridge does not implement the
private benchmark.report extension; the client still saves its final local JSON
report when the host reports that telemetry is unsupported.

Checks:

```text
python test_btcn2_solo_stratum.py -v
python test_btcn2_v4_stratum_bridge.py -v
python test_btcn2_v4_stratum_sha_client.py
```

Live regtest verification uses two distinct payout addresses and checks every new
accepted block's coinbase output. Mainnet block acceptance and ASIC hardware are
not established by regtest checks.

The 2026-12-06 local regtest trial accepted four new blocks across two distinct
wallet addresses; all four coinbases paid the corresponding logged-in wallet.
