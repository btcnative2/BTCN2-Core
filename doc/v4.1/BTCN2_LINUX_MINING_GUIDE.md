# BTCN2 V4.1 Linux Mining Guide

This guide builds the BTCN2 full node and mines BTCN2 mainnet from the command line. The Windows Mining Studio uses WPF and does not run natively on Linux; Linux miners use `btcnative2d`, `bitcoin-cli`, and the `dnacapacitymine` RPC instead.

## Important safety rules

- Mine only after the node has connected to peers and you have checked that its active tip matches the network.
- An isolated miner can create blocks on a partitioned chain that other nodes will not accept as their best chain.
- Keep the wallet backup and data directory private. Never expose the JSON-RPC port to the Internet.
- Mainnet enforces the V4 capacity-ticket rule directly. Do not use `-regtest`, `-dnaprivatetestnet`, or `-dnarequirecapacityticket` for mainnet mining.
- Coinbase rewards require 100 confirmations before they can be spent.

## 1. Install build dependencies

The following package names are for a current Ubuntu or Debian installation:

```bash
sudo apt update
sudo apt install -y \
  build-essential cmake ninja-build pkg-config git python3 jq tor \
  libboost-dev libevent-dev libsqlite3-dev
```

Qt is not required for command-line mining. To build the optional Qt wallet, also install:

```bash
sudo apt install -y qt6-base-dev qt6-tools-dev qt6-l10n-tools libqrencode-dev
```

Package names differ on Fedora, Arch Linux, and other distributions. See [dependency requirements](../dependencies.md) if CMake reports a missing or outdated library.

## 2. Build BTCN2 Core

```bash
git clone https://github.com/bitcoin-native2/BTCN2-Core.git
cd BTCN2-Core

cmake -S . -B build -GNinja \
  -DBUILD_GUI=OFF \
  -DBUILD_TESTS=OFF

cmake --build build -j"$(nproc)"
```

The mining binaries should be available as:

```text
build/bin/btcnative2d
build/bin/bitcoin-cli
```

For a Qt build, configure a separate build directory with `-DBUILD_GUI=ON`.

## 3. Start Tor and the mainnet node

Start the distribution Tor service:

```bash
sudo systemctl enable --now tor
```

The example below uses Tor's common local SOCKS port `9050`. Check your Tor configuration if the service uses another port.

```bash
export BTCN2_DATA="$HOME/.btcnative2-v4.1"
export BTCN2_CLI="$PWD/build/bin/bitcoin-cli"

mkdir -p "$BTCN2_DATA"

./build/bin/btcnative2d \
  -daemon \
  -datadir="$BTCN2_DATA" \
  -server=1 \
  -btcn2autobootstrap=1 \
  -proxy=127.0.0.1:9050 \
  -onlynet=onion \
  -listen=0
```

This mode makes outbound Onion connections and does not require router port forwarding. Operating a publicly reachable Onion node requires a separate Tor hidden-service/control-port configuration and is outside this mining-only setup.

Check discovery and synchronization before mining:

```bash
"$BTCN2_CLI" -datadir="$BTCN2_DATA" getnetworkdiscoveryinfo
"$BTCN2_CLI" -datadir="$BTCN2_DATA" getpeerinfo
"$BTCN2_CLI" -datadir="$BTCN2_DATA" getblockchaininfo
```

Do not proceed with zero peers. Compare the block height and best block hash with more than one trusted peer when possible.

## 4. Create a mining wallet and payout address

Create the wallet once:

```bash
"$BTCN2_CLI" -datadir="$BTCN2_DATA" createwallet "miner"
```

After a restart, load it if it is not already loaded:

```bash
"$BTCN2_CLI" -datadir="$BTCN2_DATA" loadwallet "miner"
```

Create and display the coinbase payout address:

```bash
export BTCN2_ADDRESS=$( \
  "$BTCN2_CLI" -datadir="$BTCN2_DATA" -rpcwallet="miner" getnewaddress
)

printf 'Mining address: %s\n' "$BTCN2_ADDRESS"
```

Back up the wallet before depending on the address for rewards.

## 5. Start CPU mining

The loop below reserves a new RandomX nonce range before every RPC call, so restarting a completed iteration does not intentionally repeat its previous search range.

```bash
RX_TRIES=300
SHA_TRIES=1000000
NEXT_RX_NONCE=0

while true; do
  START_RX_NONCE=$NEXT_RX_NONCE
  NEXT_RX_NONCE=$((NEXT_RX_NONCE + RX_TRIES))

  RESULT=$( \
    "$BTCN2_CLI" \
      -datadir="$BTCN2_DATA" \
      -rpcwallet="miner" \
      -rpcclienttimeout=900 \
      dnacapacitymine \
      "$BTCN2_ADDRESS" \
      "$RX_TRIES" \
      "$SHA_TRIES" \
      "$START_RX_NONCE"
  ) || {
    printf '%s\n' "Mining RPC failed; stopping." >&2
    break
  }

  printf '%s\n' "$RESULT" | jq .

  STATUS=$(printf '%s\n' "$RESULT" | jq -r '.status // "unknown"')
  if [ "$STATUS" = "block_mined" ]; then
    printf 'Accepted block: %s\n' "$(printf '%s\n' "$RESULT" | jq -r '.blockhash')"
  elif [ "$STATUS" != "budget_exhausted" ]; then
    printf 'Unexpected mining status: %s\n' "$STATUS" >&2
    break
  fi
done
```

`budget_exhausted` is normal: it means the current bounded RandomX/SHA search finished without a block. Press `Ctrl+C` to stop the foreground loop.

Do not start multiple mining loops against one node until you have independently tested stale-job handling and nonce-range coordination.

## 6. Check balances and stop

```bash
"$BTCN2_CLI" -datadir="$BTCN2_DATA" getblockchaininfo
"$BTCN2_CLI" -datadir="$BTCN2_DATA" getmininginfo
"$BTCN2_CLI" -datadir="$BTCN2_DATA" -rpcwallet="miner" getbalances
```

Stop the node cleanly:

```bash
"$BTCN2_CLI" -datadir="$BTCN2_DATA" stop
```

## Current validation status

The V4.1 Windows builds and mainnet mining RPC have been smoke-tested. This exact procedure has not yet completed a clean-distribution Linux build-and-mine test. Contributors should report the distribution/version, compiler, CMake output, peer state, and command output when submitting Linux fixes.
