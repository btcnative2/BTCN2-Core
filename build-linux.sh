#!/usr/bin/env bash
# Build the BTCN2 daemon and CLI without Qt, Web, or a network download at runtime.
set -euo pipefail

usage() {
  cat <<'USAGE'
Usage: ./build-linux.sh [--build-dir DIR] [--jobs N]

Ubuntu/Debian build dependencies:
  sudo apt update
  sudo apt install git build-essential cmake pkg-config python3 libevent-dev \
      libboost-dev libsqlite3-dev libssl-dev

No Qt, Web runtime, Cap'n Proto, or GitHub access is needed to run mining.
See BUILD-LINUX.md for build and node startup details.
USAGE
}

repo_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
build_dir="${repo_dir}/build-linux"
jobs=2
while (($#)); do
  case "$1" in
    --build-dir) (($# >= 2)) || { usage >&2; exit 2; }; build_dir="$2"; shift 2 ;;
    --jobs) (($# >= 2)) || { usage >&2; exit 2; }; jobs="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) printf 'Unknown option: %s\n' "$1" >&2; usage >&2; exit 2 ;;
  esac
done
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'jobs must be a positive integer' >&2; exit 2; }
for tool in cmake make c++ python3 pkg-config; do
  command -v "$tool" >/dev/null || { echo "Missing build tool: $tool" >&2; exit 1; }
done

cmake -S "$repo_dir" -B "$build_dir" -G 'Unix Makefiles' \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_GUI=OFF -DBUILD_TESTS=OFF -DBUILD_DAEMON=ON -DBUILD_CLI=ON \
  -DENABLE_DNA_RANDOMX=ON -DENABLE_WALLET=ON \
  -DENABLE_IPC=OFF -DENABLE_EXTERNAL_SIGNER=OFF
cmake --build "$build_dir" --target bitcoind bitcoin-cli --parallel "$jobs"
printf 'Built daemon and CLI in %s/bin\n' "$build_dir"
