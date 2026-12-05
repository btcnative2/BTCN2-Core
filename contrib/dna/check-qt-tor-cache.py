"""Check standalone Qt extraction while a different legacy Tor executable is running.

Uses an isolated DNA regtest datadir. The legacy cache is never overwritten.
The test Tor uses no SOCKS listener or external network. Qt may reuse the
host's existing Tor proxy, without replacing it or stopping its process.
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import urllib.request

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--qt', type=Path, required=True)
parser.add_argument('--tor', type=Path, required=True, help='Prepared Tor executable embedded by this build')
parser.add_argument('--geoip-dir', type=Path, required=True)
parser.add_argument('--legacy-cache', type=Path, default=Path(os.environ['LOCALAPPDATA'])/'BTCNative2/BTCNative2-Qt-private-V4/EmbeddedTor')
parser.add_argument('--output', type=Path)
args = parser.parse_args()
root = Path(tempfile.mkdtemp(prefix='btcn2-qt-tor-cache-'))
data = root / 'Тест 中文 😀'
data.mkdir()
tor_data = root / 'old-tor-state'
tor_data.mkdir()
legacy = args.legacy_cache / 'tor.exe'
expected = {'tor.exe': args.tor.read_bytes(), 'data/geoip': (args.geoip_dir/'geoip').read_bytes(), 'data/geoip6': (args.geoip_dir/'geoip6').read_bytes()}
old_hash = hashlib.sha256(legacy.read_bytes()).digest()
assert old_hash != hashlib.sha256(expected['tor.exe']).digest(), 'Test requires a different legacy Tor build'
digest = hashlib.sha256(b''.join(expected.values())).hexdigest()
cache = args.legacy_cache / digest
qt = old_tor = None


def rpc(method):
    cookie = (data/'dna-private-testnet/.cookie').read_text().strip()
    request = urllib.request.Request('http://127.0.0.1:39634/', json.dumps({'jsonrpc':'2.0','id':1,'method':method,'params':[]}).encode(), {'Authorization':'Basic '+base64.b64encode(cookie.encode()).decode(), 'Content-Type':'application/json'})
    with urllib.request.urlopen(request, timeout=5) as response:
        result = json.load(response)
    if result.get('error'):
        raise RuntimeError(result['error'])
    return result['result']


def start_qt():
    process = subprocess.Popen([str(args.qt), '-regtest=1', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1', f'-datadir={data}', '-rpcport=39634', '-server=1', '-autotor=1', '-disablewallet=1', '-splash=0', '-listen=0', '-listenonion=0', '-connect=0', '-dnsseed=0', '-fixedseeds=0', '-landiscovery=0', '-btcn2autobootstrap=0', '-natpmp=0'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)
    deadline = time.monotonic()+45
    while time.monotonic() < deadline:
        try:
            rpc('getblockchaininfo')
            return process
        except (OSError, RuntimeError):
            assert process.poll() is None, 'Qt exited before RPC startup'
            time.sleep(.2)
    process.terminate()
    process.wait(timeout=15)
    raise RuntimeError('Qt did not reach RPC startup with automatic Tor enabled')


try:
    with (root/'legacy-tor.log').open('wb') as log:
        old_tor = subprocess.Popen([str(legacy), '--DataDirectory', str(tor_data), '--SocksPort','0', '--ControlPort','auto', '--CookieAuthentication','1', '--DisableNetwork','1'], stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW)
    deadline = time.monotonic()+15
    while not (tor_data/'control_auth_cookie').exists():
        assert old_tor.poll() is None and time.monotonic() < deadline, 'Legacy test Tor did not start'
        time.sleep(.1)
    qt = start_qt()
    for name, content in expected.items():
        assert (cache/name).read_bytes() == content, name
    timestamps = {name: (cache/name).stat().st_mtime_ns for name in expected}
    assert old_tor.poll() is None and hashlib.sha256(legacy.read_bytes()).digest() == old_hash
    network = rpc('getnetworkinfo')
    assert any(n['name']=='onion' and n['proxy']=='127.0.0.1:39050' for n in network['networks']), network
    rpc('stop')
    qt.wait(timeout=30)
    qt = start_qt()
    assert timestamps == {name: (cache/name).stat().st_mtime_ns for name in expected}, 'Matching cache was unnecessarily replaced'
    assert old_tor.poll() is None and hashlib.sha256(legacy.read_bytes()).digest() == old_hash
    result = {'status':'PASS', 'legacy_tor_left_running_and_unchanged':True, 'all_embedded_files_match':True, 'restart_reuses_matching_cache':True, 'automatic_tor_enabled':True, 'unicode_datadir':True}
    if args.output:
        args.output.write_text(json.dumps(result,indent=2),encoding='utf-8')
    print(json.dumps(result))
finally:
    if qt and qt.poll() is None:
        try:
            rpc('stop')
            qt.wait(timeout=30)
        except (OSError, RuntimeError, subprocess.TimeoutExpired):
            qt.terminate()
            qt.wait(timeout=15)
    if old_tor and old_tor.poll() is None:
        old_tor.terminate()
        old_tor.wait(timeout=15)
