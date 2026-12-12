#!/usr/bin/env bash
# Start the independent V3 Stratum bridge against a local BTCN2 daemon.
set -euo pipefail

usage() {
  cat <<'USAGE'
Usage: ./start-stratum-linux.sh --datadir DIR --reward-address ADDRESS [options]

Options:
  --network main|regtest       Default: main
  --rpc-port PORT              Default: 19431 (main), 39443 (private regtest)
  --listen ADDRESS             Default: 127.0.0.1
  --stratum-port PORT          Default: 3333
  --worker-password-file FILE  Read worker password from an owner-only file
  --name NAME                  Public P2P mining node label
  --rx-tries N                 RandomX tries per RPC (default 100)
  --share-difficulty N         Stratum share difficulty (default 1)
  --allow-stalled-chain        Allow fully verified known mainnet tip 18,923

Set BTCN2_STRATUM_PASSWORD in the environment, use a password file, or enter
it at the terminal when listening beyond localhost. RPC uses the local node's
cookie file. See STRATUM-LINUX.md before exposing a LAN port.
USAGE
}

repo_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
network=main; datadir=; address=; rpc_port=; listen=127.0.0.1; stratum_port=3333
password_file=; name='BTCN2 Linux Miner'; rx_tries=100; share_difficulty=1
allow_stalled=0
while (($#)); do
  case "$1" in
    --network|--datadir|--reward-address|--rpc-port|--listen|--stratum-port|--worker-password-file|--name|--rx-tries|--share-difficulty)
      (($# >= 2)) || { usage >&2; exit 2; }
      case "$1" in
        --network) network="$2" ;; --datadir) datadir="$2" ;; --reward-address) address="$2" ;;
        --rpc-port) rpc_port="$2" ;; --listen) listen="$2" ;; --stratum-port) stratum_port="$2" ;;
        --worker-password-file) password_file="$2" ;; --name) name="$2" ;;
        --rx-tries) rx_tries="$2" ;; --share-difficulty) share_difficulty="$2" ;;
      esac
      shift 2 ;;
    --allow-stalled-chain) allow_stalled=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) printf 'Unknown option: %s\n' "$1" >&2; usage >&2; exit 2 ;;
  esac
done
[[ "$network" == main || "$network" == regtest ]] || { echo 'network must be main or regtest' >&2; exit 2; }
[[ -n "$datadir" && -d "$datadir" ]] || { echo 'datadir must name an existing directory' >&2; exit 2; }
[[ -n "$address" ]] || { echo 'reward address is required' >&2; exit 2; }
if [[ -z "$rpc_port" ]]; then
  if [[ "$network" == main ]]; then rpc_port=19431; else rpc_port=39443; fi
fi
for port in "$rpc_port" "$stratum_port"; do
  [[ "$port" =~ ^[0-9]+$ ]] && ((port >= 1 && port <= 65535)) || { echo 'invalid port' >&2; exit 2; }
done
if [[ -n "$password_file" ]]; then
  [[ -f "$password_file" && -r "$password_file" ]] || { echo 'password file is not readable' >&2; exit 2; }
  BTCN2_STRATUM_PASSWORD="$(<"$password_file")"
  export BTCN2_STRATUM_PASSWORD
fi
if [[ "$listen" != 127.0.0.1 && "$listen" != ::1 && -z "${BTCN2_STRATUM_PASSWORD:-}" ]]; then
  [[ -t 0 ]] || { echo 'worker password required for LAN listen address' >&2; exit 2; }
  read -r -s -p 'Worker password: ' BTCN2_STRATUM_PASSWORD
  printf '\n'
  export BTCN2_STRATUM_PASSWORD
fi
command -v python3 >/dev/null || { echo 'python3 is required' >&2; exit 1; }
bridge=(python3 "$repo_dir/contrib/dna/btcn2-v3-stratum.py" --network "$network"
  --datadir "$datadir" --rpc-port "$rpc_port" --address "$address"
  --listen "$listen" --port "$stratum_port" --name "$name"
  --rx-tries "$rx_tries" --share-difficulty "$share_difficulty")
if ((allow_stalled)); then bridge+=(--allow-stalled-chain); fi
exec "${bridge[@]}"
