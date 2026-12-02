import io
import json
import pathlib
import subprocess
import sys
import tempfile
import time

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'test' / 'functional'))
from test_framework.messages import CBlock, CBlockHeader

import argparse
parser = argparse.ArgumentParser(description='Isolated V4 regtest checkpoint smoke test')
parser.add_argument('--bin', type=pathlib.Path, required=True, help='Directory containing btcnative2d.exe and bitcoin-cli.exe')
options = parser.parse_args()
BIN = options.bin.resolve()
DATA = pathlib.Path(tempfile.mkdtemp(prefix='background-rx-'))
BASE = ['-regtest', '-dnaprivatetestnet=1', f'-datadir={DATA}', '-rpcport=39986']

def rpc(method, *args):
    result = subprocess.run([str(BIN / 'bitcoin-cli.exe'), *BASE, method, *map(str, args)], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr)
    try:
        return json.loads(result.stdout)
    except json.JSONDecodeError:
        return result.stdout.strip()

def start(checkpoint=None):
    args = [str(BIN / 'btcnative2d.exe'), *BASE, '-dnarequirecapacityticket=1', '-server=1', '-listen=0', '-dnsseed=0', '-fixedseeds=0', '-connect=0']
    if checkpoint:
        args.append(f'-dnatrustedcapacitycheckpoint={checkpoint}')
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    for _ in range(150):
        try:
            rpc('getblockcount')
            return proc
        except RuntimeError:
            if proc.poll() is not None:
                raise RuntimeError('test daemon exited during startup')
            time.sleep(0.2)
    raise RuntimeError('test daemon startup timeout')

def stop(proc):
    if proc and proc.poll() is None:
        rpc('stop')
        proc.wait(timeout=30)

proc = None
try:
    proc = start()
    mined = rpc('dnacapacitymine', 'raw(51)', 300, 100, 0)
    assert mined['status'] == 'block_mined', mined
    candidate = rpc('dnacapacitymine', 'raw(51)', 300, 100, 300, 'true')
    block = CBlock()
    block.deserialize(io.BytesIO(bytes.fromhex(candidate['block_hex'])))
    # A structurally valid SHA block with its mandatory RX ticket removed.
    block.vtx[0].vout.pop()
    block.hashMerkleRoot = block.calc_merkle_root()
    block.solve()
    stop(proc)
    proc = start(mined['blockhash'])
    deadline = time.monotonic() + 45
    while rpc('getblockchaininfo')['randomx_background_height'] < 1:
        assert time.monotonic() < deadline, 'background verifier did not advance'
        time.sleep(0.2)
    stop(proc)
    settings = json.loads((DATA / 'dna-private-testnet' / 'settings.json').read_text(encoding='utf-8-sig'))
    assert settings['dnabackgroundrxhash'] == mined['blockhash']
    proc = start(block.hash_hex)
    assert rpc('getblockchaininfo')['randomx_background_height'] == 1
    rpc('submitheader', CBlockHeader(block).serialize().hex())
    rpc('submitblock', block.serialize().hex())
    proc.wait(timeout=45)
    log = (DATA / 'dna-private-testnet' / 'debug.log').read_text(errors='replace')
    assert 'Background RandomX found an invalid capacity ticket' in log, log[-3000:]
    assert 'InvalidChainFound' in log or 'InvalidateBlock' in log or 'height=1' in log
    proc = start()
    assert rpc('getblockcount') == 1, 'invalid block remained active after restart'
    stop(proc)
    print('PASS: valid history audited, progress restored, invalid ticket detected and shutdown requested')
    print(f'Test data: {DATA}')
finally:
    stop(proc)
