import json
import pathlib
import subprocess
import tempfile
import time

REPO = pathlib.Path(__file__).resolve().parents[2]
import argparse
parser = argparse.ArgumentParser(description='Isolated V4 regtest checkpoint smoke test')
parser.add_argument('--bin', type=pathlib.Path, required=True, help='Directory containing btcnative2d.exe and bitcoin-cli.exe')
options = parser.parse_args()
BIN = options.bin.resolve()
ROOT = pathlib.Path(tempfile.mkdtemp(prefix='dynamic-checkpoint-'))

def rpc(data, port, method, *args):
    result = subprocess.run([str(BIN / 'bitcoin-cli.exe'), '-regtest', '-dnaprivatetestnet=1', f'-datadir={data}', f'-rpcport={port}', method, *map(str, args)], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr)
    try:
        return json.loads(result.stdout)
    except json.JSONDecodeError:
        return result.stdout.strip()

def wait_for(fn, seconds=60):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            value = fn()
            if value:
                return value
        except RuntimeError:
            pass
        time.sleep(0.25)
    raise RuntimeError('condition timed out')

def start(data, rpcport, p2pport, *extra):
    data.mkdir(exist_ok=True)
    proc = subprocess.Popen([str(BIN / 'btcnative2d.exe'), '-regtest=1', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1', f'-datadir={data}', f'-rpcport={rpcport}', f'-port={p2pport}', f'-bind=127.0.0.1:{p2pport}', '-server=1', '-dnsseed=0', '-fixedseeds=0', '-discover=0', '-listenonion=0', '-natpmp=0', *extra], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    wait_for(lambda: rpc(data, rpcport, 'getblockchaininfo'))
    return proc

source = ROOT / 'source'
target = ROOT / 'target'
sp = tp = None
try:
    sp = start(source, 39982, 39983, '-connect=0')
    mined = rpc(source, 39982, 'dnacapacitymine', 'raw(51)', 300, 100, 0)
    assert mined['height'] == 1
    target_args = ['-dnadynamiccapacitycheckpoint=1', '-addnode=127.0.0.1:39983']
    tp = start(target, 39985, 39984, *target_args)
    wait_for(lambda: rpc(target, 39985, 'getblockchaininfo')['randomx_background_height'] == 1)
    info = rpc(target, 39985, 'getblockchaininfo')
    assert info['blocks'] == info['headers'] == info['randomx_header_checkpoint_height'] == 1, info
    # A later block must not silently move the session's provisional boundary.
    mined2 = rpc(source, 39982, 'dnacapacitymine', 'raw(51)', 300, 100, 300)
    assert mined2['height'] == 2
    wait_for(lambda: rpc(target, 39985, 'getblockchaininfo')['blocks'] == 2)
    assert rpc(target, 39985, 'getblockchaininfo')['randomx_header_checkpoint_height'] == 1
    rpc(target, 39985, 'stop')
    tp.wait(timeout=30)
    tp = start(target, 39985, 39984, *target_args)
    wait_for(lambda: rpc(target, 39985, 'getblockchaininfo')['randomx_header_checkpoint_height'] == 2)
    assert rpc(target, 39985, 'getblockchaininfo')['blocks'] == 2
    print('PASS: fresh node selects peer header tip without configured hash; session boundary stays fixed; restart selects new tip')
    print(f'Test data: {ROOT}')
finally:
    for proc, data, port in [(tp, target, 39985), (sp, source, 39982)]:
        if proc and proc.poll() is None:
            rpc(data, port, 'stop')
            proc.wait(timeout=30)
