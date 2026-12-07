"""Interactive launcher for the experimental BTCN2 solo Stratum host and CPU miner."""
import getpass
import os
from pathlib import Path
import subprocess
import sys


def ask(label, default=''):
    value = input(f'{label}' + (f' [{default}]' if default else '') + ': ').strip()
    return value or default


def main():
    root = Path(__file__).resolve().parent
    mode = sys.argv[1] if len(sys.argv) == 2 else ask('Mode: host / miner', 'miner')
    if mode == 'host':
        print('Run a synchronized BTCN2 node first. Each connection receives its own payout job.')
        network = ask('Network: main / regtest', 'main')
        if network not in ('main', 'regtest'):
            raise ValueError('Network must be main or regtest')
        cli = Path(ask('Full path to matching bitcoin-cli.exe').strip('"'))
        data = Path(ask('Node data directory').strip('"'))
        if not cli.is_file() or not data.is_dir():
            raise ValueError('CLI or data directory does not exist')
        command = [sys.executable, '-u', str(root/'btcn2-solo-stratum.py'), '--network', network,
            '--cli', str(cli), '--datadir', str(data), '--rpc-port', ask('Node RPC port', '19531'),
            '--listen', ask('Listen address', '127.0.0.1'), '--port', ask('Stratum port', '3334')]
    elif mode == 'miner':
        host = ask('Stratum host')
        port = ask('Stratum port', '3334')
        address = ask('Your BTCN2 reward address (public address only)')
        worker = ask('Worker name', 'cpu')
        if not host or not address or '.' in address or not worker or any(c.isspace() for c in address+worker):
            raise ValueError('Enter a host, an address without suffix, and a worker name without spaces')
        command = [sys.executable, '-u', str(root/'laptop-sha.py'), '--host', host, '--port', port,
            '--user', address+'.'+worker, '--workers', ask('SHA processes', '3'),
            '--seconds', ask('Run seconds', '86400')]
        print('Solo: a valid block pays your configured address; shares are not pooled payouts.')
    else:
        raise ValueError('Mode must be host or miner')
    secret = getpass.getpass('Stratum password (hidden): ')
    if not secret:
        raise ValueError('Password is required')
    result = subprocess.run(command, env=dict(os.environ, BTCN2_STRATUM_PASSWORD=secret))
    raise SystemExit(result.returncode)


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        print('Stopped')
    except (ValueError, OSError) as exc:
        print(f'Error: {exc}', file=sys.stderr)
        raise SystemExit(1)
