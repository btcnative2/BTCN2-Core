"""Exercise Qt Explorer's C++ lookup backend against an isolated regtest node."""
import argparse
import base64
import json
from pathlib import Path
import subprocess
import tempfile
import time
import urllib.request

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--bin', type=Path, required=True)
parser.add_argument('--output', type=Path)
options = parser.parse_args()
data = Path(tempfile.mkdtemp(prefix='btcn2-explorer-'))
port = 39624


def rpc(method, *params):
    cookie = (data / 'dna-private-testnet/.cookie').read_text(encoding='utf-8').strip()
    request = urllib.request.Request(
        f'http://127.0.0.1:{port}/',
        json.dumps({'jsonrpc': '2.0', 'id': 1, 'method': method, 'params': params}).encode(),
        {'Authorization': 'Basic ' + base64.b64encode(cookie.encode()).decode(),
         'Content-Type': 'application/json'})
    with urllib.request.urlopen(request, timeout=120) as response:
        result = json.load(response)
    assert not result.get('error'), result.get('error')
    return result['result']


def search(query, context='', success=True):
    result = subprocess.run([str(options.bin / 'test_btcn2_explorer.exe'), '--rpc',
                             str(options.bin / 'bitcoin-cli.exe'), str(data), str(port), query, context],
                            capture_output=True, text=True, encoding='utf-8', timeout=150)
    assert (result.returncode == 0) == success, (query, result.stdout, result.stderr)
    return result.stdout if success else result.stderr


process = subprocess.Popen([
    str(options.bin / 'btcnative2d.exe'), '-regtest=1', '-dnaprivatetestnet=1',
    f'-datadir={data}', f'-rpcport={port}', '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1',
    '-server=1', '-txindex=0', '-dnarequirecapacityticket=1', '-dnadynamiccapacitycheckpoint=0',
    '-listen=0', '-listenonion=0', '-connect=0', '-dnsseed=0', '-fixedseeds=0',
    '-discover=0', '-landiscovery=0', '-btcn2autobootstrap=0', '-natpmp=0'],
    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
ready = False
try:
    for _ in range(600):
        try:
            rpc('getblockchaininfo')
            ready = True
            break
        except OSError:
            assert process.poll() is None, 'Isolated node exited during startup'
            time.sleep(0.1)
    assert ready, 'Isolated node startup timed out'
    rpc('createwallet', 'explorer-test')
    address = rpc('getnewaddress')
    mined = rpc('dnacapacitymine', f'addr({address})', 300, 100, 0)
    assert mined['height'] == 1, mined
    block_hash = mined['blockhash']
    block = rpc('getblock', block_hash, 2)
    txid = block['tx'][0]['txid']
    assert 'decoded transactions' in search('1')
    assert txid in search(block_hash)
    assert 'confirmations' in search(txid, '1')
    assert txid in search(txid, block_hash)
    assert 'txindex' in search(txid, success=False)
    utxos = search(address)
    assert txid in utxos and 'total_amount' in utxos and 'immature' in utxos
    assert 'Invalid BTCN2' in search('bad-address', success=False)
    assert 'out of range' in search('999999', success=False)
    result = {'status': 'PASS', 'height': 1, 'txindex': False,
              'checks': ['block height', 'block hash with decoded coinbase', 'TXID with height',
                         'TXID with block hash', 'missing txindex guidance', 'address UTXO scan',
                         'invalid address', 'out-of-range block'], 'isolated_data': str(data)}
    if options.output:
        options.output.write_text(json.dumps(result, indent=2), encoding='utf-8')
    print('PASS: real regtest Explorer lookups without txindex (8 checks)')
finally:
    if process.poll() is None:
        if ready:
            rpc('stop')
        else:
            process.terminate()
        process.wait(timeout=30)
