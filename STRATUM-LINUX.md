# Independent Stratum V3 bridge on Linux

`start-stratum-linux.sh` starts `contrib/dna/btcn2-v3-stratum.py` with Python 3. It connects to a local BTCN2 Core daemon by RPC over `127.0.0.1`, using the node's cookie. Qt, Web, GitHub, and any central server are not required for mining.

## Mainnet

Start and fully sync the daemon as described in [BUILD-LINUX.md](BUILD-LINUX.md). Confirm the active chain, network peers, and the local mining publication RPC:

```bash
./build-linux/bin/bitcoin-cli -datadir="$HOME/.btcn2" getblockchaininfo
./build-linux/bin/bitcoin-cli -datadir="$HOME/.btcn2" getminingnetwork
```

Choose a BTCN2 mainnet payout address that you control. The bridge checks it with `validateaddress`. Start the bridge:

```bash
./start-stratum-linux.sh --datadir "$HOME/.btcn2" \
  --reward-address 'YOUR_BTCN2_MAINNET_ADDRESS' \
  --listen 127.0.0.1 --stratum-port 3333
```

For an ASIC or Bitaxe on the LAN, bind Stratum to the host's LAN IP, choose a worker password, and restrict the port to trusted devices with your firewall. The password is the Stratum worker password; it is not your wallet password or RPC cookie. Example:

```bash
install -m 600 /dev/null "$HOME/.btcn2-worker-password"
read -r -s -p 'Worker password: ' password; printf '\n'
printf '%s' "$password" > "$HOME/.btcn2-worker-password"; unset password
./start-stratum-linux.sh --datadir "$HOME/.btcn2" \
  --reward-address 'YOUR_BTCN2_MAINNET_ADDRESS' \
  --listen 'YOUR_HOST_LAN_IP' --stratum-port 3333 \
  --worker-password-file "$HOME/.btcn2-worker-password"
```

Configure the miner's pool URL as `stratum+tcp://YOUR_HOST_LAN_IP:3333`, username as a worker label, and password as the value in the file. The bridge admits one authorized device at a time. Keep the daemon's RPC port private and local. Never put a wallet seed, private key, or RPC cookie in a worker field.

If the current mainnet tip is still the known 18,923 tip, the explicit `--allow-stalled-chain` option permits the bridge's stall exception only for that exact height and block hash. It still requires validated history: when `randomx_background_required=true`, `randomx_background_height` must reach the tip; when `false`, the daemon's completed foreground verification is accepted. It does not bypass genesis, peer, payout, or warning checks. Do not use this option for an unknown fork.

## Private regtest

Use the isolated capacity-ticket regtest node from [BUILD-LINUX.md](BUILD-LINUX.md). Supply a payout address valid for that private regtest:

```bash
./start-stratum-linux.sh --network regtest \
  --datadir "$HOME/.btcn2-regtest" \
  --reward-address 'YOUR_PRIVATE_REGTEST_ADDRESS' \
  --rpc-port 39443 --listen 127.0.0.1 --stratum-port 3333
```

The script defaults to RPC port 19431 on mainnet and 39443 on private regtest. Pass `--rpc-port` if you changed the daemon's port. `--rx-tries` controls RandomX ticket work per RPC and `--share-difficulty` controls Stratum share reporting. They do not change network difficulty or consensus.

## Mining publication and recovery

The bridge uses Core's `getminingnetwork` and `setminingheartbeat` RPCs to publish a signed P2P mining report. It uses the same Core Node ID and report format as Windows; it does not invent another identity or count each ASIC/LAN worker as a separate node. It publishes `asic` while a worker is connected and `idle` when disconnected. Core disseminates reports over its existing P2P peers. If local publication fails or the heartbeat expires, the bridge stops issuing work and disconnects the worker; the worker can reconnect after recovery. Tip changes invalidate old jobs and require a new report for the new parent hash. The publication is telemetry, not proof of hashrate.

Inspect `getminingnetwork` and `getminingnetworksummary` on the node to verify local publication. Stop the bridge with Ctrl+C; it attempts to publish `idle` before exiting. If the daemon is already stopped, the last report expires on peers. Restart the daemon before restarting the bridge; the cookie can change after a daemon restart.

This bridge provides Stratum V1 transport for V3 capacity-ticket mining. ASIC and Bitaxe firmware differ in version rolling and extranonce support; test the exact model and firmware on private regtest before mainnet. A connected worker or accepted share is not a confirmed block. On mainnet, only a block accepted by `submitblock` and subsequently present on the active chain counts.
