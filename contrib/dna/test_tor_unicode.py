"""Real bundled-Tor checks: Unicode paths, GeoIP loading and cookie authentication.

Run with Python 3 on Windows: test_tor_unicode.py --tor <prepared tor.exe>
--geoip-dir <directory containing geoip and geoip6>. No external network is used.
"""
import argparse
import concurrent.futures
import json
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import time


def check(tor, geoip, root, name):
    folder = root / name
    runtime, data = folder / 'runtime', folder / 'data'
    runtime.mkdir(parents=True)
    data.mkdir()
    shutil.copyfile(tor, runtime / 'tor.exe')
    for filename in ('geoip', 'geoip6'):
        shutil.copyfile(geoip / filename, runtime / filename)
    portfile = data / 'control-port'
    with (folder / 'tor.log').open('wb') as log:
        process = subprocess.Popen([
            str(runtime / 'tor.exe'), '--DataDirectory', str(data),
            '--GeoIPFile', str(runtime / 'geoip'), '--GeoIPv6File', str(runtime / 'geoip6'),
            '--SocksPort', '0', '--ControlPort', 'auto', '--ControlPortWriteToFile', str(portfile),
            '--CookieAuthentication', '1', '--DisableNetwork', '1'],
            cwd=runtime, stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            deadline = time.monotonic() + 15
            while not portfile.exists() or not (data / 'control_auth_cookie').exists():
                if process.poll() is not None:
                    raise AssertionError(f'Tor exited for {name}; inspect {folder / "tor.log"}')
                if time.monotonic() > deadline:
                    raise TimeoutError(name)
                time.sleep(.1)
            port = int(portfile.read_text().strip().rsplit(':', 1)[1])
            cookie = (data / 'control_auth_cookie').read_bytes()
            assert len(cookie) == 32
            with socket.create_connection(('127.0.0.1', port), timeout=5) as connection:
                stream = connection.makefile('rwb')
                stream.write(b'PROTOCOLINFO 1\r\n')
                stream.flush()
                lines = []
                while True:
                    line = stream.readline()
                    lines.append(line)
                    if line.startswith(b'250 '):
                        break
                auth = next(line for line in lines if b'COOKIEFILE=' in line)
                # Tor quotes UTF-8 bytes using C-style octal escapes.
                import ast
                encoded_path = auth.split(b'COOKIEFILE=', 1)[1].strip().decode('ascii')
                advertised = ast.literal_eval('b' + encoded_path).decode('utf-8')
                assert Path(advertised).resolve() == (data / 'control_auth_cookie').resolve()
                stream.write(b'AUTHENTICATE ' + cookie.hex().encode() + b'\r\n')
                stream.flush()
                assert stream.readline().strip() == b'250 OK'
                stream.close()
            return {'case': name, 'startup': 'PASS', 'cookie_path': 'PASS', 'authentication': 'PASS'}
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tor', type=Path, required=True)
    parser.add_argument('--geoip-dir', type=Path, required=True)
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix='btcn2-tor-unicode-'))
    cases = ['ASCII control', 'Русский Українська', 'Tiếng Việt', '中文 日本語 한국어',
             'العربية עברית', 'हिन्दी ไทย', "O'Brien & [test] 😀"]
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda name: check(args.tor, args.geoip_dir, root, name), cases))
    (root / 'results.json').write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding='utf-8')
    print(json.dumps({'root': str(root), 'results': results}, ensure_ascii=True, indent=2))
