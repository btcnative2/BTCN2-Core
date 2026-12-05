"""Isolated RPC regression test: header-only, foreground and checkpoint audit progress."""
import argparse
import base64
import json
import pathlib
import subprocess
import tempfile
import time
import urllib.request

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--bin', type=pathlib.Path, required=True)
parser.add_argument('--output', type=pathlib.Path)
options = parser.parse_args()
root = pathlib.Path(tempfile.mkdtemp(prefix='btcn2-sync-progress-'))
processes = []
results = {}


def rpc(data, port, method, *params):
    cookie = (data / 'dna-private-testnet/.cookie').read_text().strip()
    request = urllib.request.Request(
        f'http://127.0.0.1:{port}/',
        json.dumps({'jsonrpc': '2.0', 'id': 1, 'method': method, 'params': params}).encode(),
        {'Authorization': 'Basic ' + base64.b64encode(cookie.encode()).decode(), 'Content-Type': 'application/json'})
    with urllib.request.urlopen(request, timeout=120) as response:
        value = json.load(response)
    if value.get('error'):
        raise RuntimeError(value['error'])
    return value['result']


def wait(fn, seconds=90):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            value = fn()
            if value:
                return value
        except (OSError, RuntimeError):
            pass
        time.sleep(0.1)
    raise RuntimeError('Condition timed out')


def start(name, port, *extra):
    data = root / name
    data.mkdir(exist_ok=True)
    args = [str(options.bin / 'btcnative2d.exe'), '-regtest=1', '-dnaprivatetestnet=1',
            '-dnarequirecapacityticket=1', '-dnadynamiccapacitycheckpoint=0', f'-datadir={data}',
            f'-rpcport={port}', '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1', '-server=1',
            '-listen=0', '-listenonion=0', '-connect=0', '-dnsseed=0', '-fixedseeds=0',
            '-discover=0', '-landiscovery=0', '-btcn2autobootstrap=0', '-natpmp=0', *extra]
    process = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                               creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    processes.append((process, data, port))
    wait(lambda: rpc(data, port, 'getblockchaininfo'))
    return data, process


def stop(process, data, port):
    if process.poll() is None:
        rpc(data, port, 'stop')
        process.wait(timeout=30)


try:
    source, _ = start('source', 39621)
    first = rpc(source, 39621, 'dnacapacitymine', 'raw(51)', 300, 100, 0)
    second = rpc(source, 39621, 'dnacapacitymine', 'raw(51)', 300, 100, 300)
    assert first['height'] == 1 and second['height'] == 2, (first, second)
    hashes = [first['blockhash'], second['blockhash']]
    headers = [rpc(source, 39621, 'getblockheader', block_hash, False) for block_hash in hashes]
    blocks = [rpc(source, 39621, 'getblock', block_hash, 0) for block_hash in hashes]

    foreground, _ = start('foreground', 39622)
    empty = rpc(foreground, 39622, 'getblockchaininfo')
    assert empty['block_sync_progress'] == 0 and not empty['randomx_background_required'], empty
    for header in headers:
        rpc(foreground, 39622, 'submitheader', header)
    info = rpc(foreground, 39622, 'getblockchaininfo')
    assert info['blocks'] == 0 and info['headers'] == 2 and info['block_sync_progress'] == 0, info
    rpc(foreground, 39622, 'submitblock', blocks[0])
    info = rpc(foreground, 39622, 'getblockchaininfo')
    assert info['blocks'] == 1 and info['headers'] == 2 and info['block_sync_progress'] == 0.5, info
    assert not info['randomx_background_required'] and info['randomx_background_remaining'] == 1, info
    rpc(foreground, 39622, 'submitblock', blocks[1])
    info = rpc(foreground, 39622, 'getblockchaininfo')
    assert info['block_sync_progress'] == 1 and not info['randomx_background_required'], info
    results['foreground'] = info

    checkpoint, cp = start('checkpoint', 39623, f'-dnatrustedcapacitycheckpoint={hashes[-1]}')
    for header in headers:
        rpc(checkpoint, 39623, 'submitheader', header)
    observations = []
    for block in blocks:
        rpc(checkpoint, 39623, 'submitblock', block)
        observations.append(rpc(checkpoint, 39623, 'getblockchaininfo'))
    for info in observations:
        assert info['randomx_background_required'], info
        assert info['randomx_background_remaining'] == info['blocks'] - info['randomx_background_height'], info
    complete = wait(lambda: (i if i['randomx_background_height'] == 2 else None)
                    if (i := rpc(checkpoint, 39623, 'getblockchaininfo')) else None)
    assert complete['block_sync_progress'] == 1 and complete['randomx_background_remaining'] == 0, complete
    results['checkpoint_observations'] = observations
    results['audit_complete'] = complete
    stop(cp, checkpoint, 39623)
    checkpoint, _ = start('checkpoint', 39623, f'-dnatrustedcapacitycheckpoint={hashes[-1]}')
    restored = rpc(checkpoint, 39623, 'getblockchaininfo')
    assert restored['randomx_background_height'] == 2 and restored['randomx_background_remaining'] == 0, restored
    results['audit_restart'] = restored
    results['status'] = 'PASS'
    if options.output:
        options.output.write_text(json.dumps(results, indent=2), encoding='utf-8')
    print('PASS: header-only, 50% block download, foreground validation, checkpoint audit and restart')
    print(f'Isolated test data: {root}')
finally:
    for process, data, port in reversed(processes):
        stop(process, data, port)
