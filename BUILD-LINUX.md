# Build BTCN2 Core on Linux

This guide builds the BTCN2 daemon and command line client on Ubuntu or Debian. It does not build Qt or Web. The Stratum V3 bridge is a separate Python process; see [STRATUM-LINUX.md](STRATUM-LINUX.md).

## Prerequisites

- A 64-bit Ubuntu or Debian installation, a C++ compiler, CMake, Make, pkg-config, and Python 3.
- Development libraries for Boost, libevent, SQLite, and OpenSSL.
- Enough free disk and memory for a C++ Release build. Reduce `--jobs` if compilation runs out of memory.

Install the packages from your distribution:

```bash
sudo apt update
sudo apt install git build-essential cmake pkg-config python3 \
  libevent-dev libboost-dev libsqlite3-dev libssl-dev
```

Clone BTCN2 Core, check out a release or branch that contains this guide, and run:

```bash
git clone https://github.com/btcnative2/BTCN2-Core.git
cd BTCN2-Core
./build-linux.sh --jobs 2
./build-linux/bin/btcnative2d --version
./build-linux/bin/bitcoin-cli --version
```

Use `--build-dir /path/to/build` to place build objects elsewhere. The script enables the wallet and RandomX, and disables GUI, IPC, and external signer. It does not download or run Qt or Web. Review the build output for missing dependencies; install any package named by CMake and rerun the script.

## Start a node

Create a dedicated directory and keep its permissions private:

```bash
install -d -m 700 "$HOME/.btcn2"
./build-linux/bin/btcnative2d -datadir="$HOME/.btcn2" -daemon
./build-linux/bin/bitcoin-cli -datadir="$HOME/.btcn2" getblockchaininfo
```

The CLI uses the local RPC cookie created in the data directory. The bridge uses the same cookie through localhost; no RPC username or password needs to be placed on a command line. Set a different `-rpcport` on both node and bridge if the default port is occupied. Keep RPC bound to loopback. On mainnet, wait for the node to complete block and RandomX verification before starting mining. A node that reports `randomx_background_required=true` must complete the background audit; if it is `false`, foreground verification is sufficient.

For an isolated private regtest, use an empty data directory and the same flags for daemon and CLI:

```bash
install -d -m 700 "$HOME/.btcn2-regtest"
./build-linux/bin/btcnative2d -regtest -dnaprivatetestnet=1 \
  -dnarequirecapacityticket=1 -dnaasiclab=1 \
  -datadir="$HOME/.btcn2-regtest" -daemon
./build-linux/bin/bitcoin-cli -regtest -dnaprivatetestnet=1 \
  -datadir="$HOME/.btcn2-regtest" getblockchaininfo
```

The ASIC lab flags are for isolated regtest only and do not change mainnet consensus. Never reuse a mainnet data directory for regtest.

## Build verification

The binaries report their version with `--version`. A local cookie-authenticated `bitcoin-cli getblockchaininfo` confirms the daemon and RPC work. Check that `getminingnetwork` reports `managed_publication_policy: 1` before using the official Linux Stratum bridge. Build results for this checkout should be recorded with the commit hash and distribution version; a successful local build is not evidence that every Debian or Ubuntu release has been tested.
