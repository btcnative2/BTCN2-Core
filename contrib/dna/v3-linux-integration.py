#!/usr/bin/env python3
"""Disposable Linux daemon/Stratum protocol test with Bitaxe/S19-style clients."""
import argparse
import asyncio
import hashlib
import http.client
import json
from pathlib import Path
import subprocess
import tempfile


async def run(args):
    root = Path(__file__).resolve().parents[2]
    daemon = Path(args.build) / 'bin' / 'btcnative2d'
    cli = Path(args.build) / 'bin' / 'bitcoin-cli'
    if not daemon.is_file() or not cli.is_file():
        raise RuntimeError('Linux daemon or CLI build is missing')
    with tempfile.TemporaryDirectory(prefix='btcn2-v3-linux-') as tmp:
        data = Path(tmp)
        flags = ['-regtest', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
                 '-dnaasiclab=1', f'-datadir={data}', f'-rpcport={args.rpc_port}',
                 '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1', '-listen=0',
                 '-connect=0', '-dnsseed=0', '-fixedseeds=0', '-landiscovery=0',
                 '-btcn2autobootstrap=0', '-dnadynamiccapacitycheckpoint=0', '-persistmempool=0']
        node = subprocess.Popen([str(daemon), *flags], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        bridge = None

        def rpc(method, *params):
            proc = subprocess.run([str(cli), '-regtest', '-dnaprivatetestnet=1',
                f'-datadir={data}', f'-rpcport={args.rpc_port}', method, *map(str, params)],
                capture_output=True, text=True, timeout=30)
            if proc.returncode:
                raise RuntimeError(proc.stderr.strip())
            return json.loads(proc.stdout)

        async def recv(reader, expect=None, timeout=90):
            while True:
                line = await asyncio.wait_for(reader.readline(), timeout)
                if not line:
                    raise RuntimeError('Stratum bridge closed connection')
                msg = json.loads(line)
                if expect is None or msg.get('method') == expect or msg.get('id') == expect:
                    return msg

        async def send(writer, id, method, params):
            writer.write((json.dumps({'id': id, 'method': method, 'params': params}) + '\n').encode())
            await writer.drain()

        try:
            for _ in range(100):
                if node.poll() is not None:
                    raise RuntimeError('regtest daemon exited during startup')
                try:
                    info = rpc('getblockchaininfo')
                    break
                except Exception:
                    await asyncio.sleep(.2)
            else:
                raise RuntimeError('regtest RPC did not start')
            assert info['chain'] == 'regtest' and info['asic_ticket_lab']
            cookie = data / 'dna-private-testnet' / '.cookie'
            assert cookie.is_file()
            cookie.chmod(0o600)
            unauth = http.client.HTTPConnection('127.0.0.1', args.rpc_port, timeout=3)
            unauth.request('POST', '/', json.dumps({'jsonrpc': '2.0', 'id': 1,
                'method': 'getblockchaininfo', 'params': []}),
                {'Content-Type': 'application/json'})
            assert unauth.getresponse().status == 401
            unauth.close()

            bridge = subprocess.Popen(['bash', str(root / 'start-stratum-linux.sh'),
                '--network', 'regtest', '--datadir', str(data), '--reward-address', 'raw(51)',
                '--rpc-port', str(args.rpc_port), '--listen', '127.0.0.1',
                '--stratum-port', str(args.stratum_port), '--rx-tries', '1000',
                '--name', 'Linux protocol test'], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            for _ in range(100):
                if bridge.poll() is not None:
                    raise RuntimeError('bridge exited: ' + bridge.stderr.read())
                try:
                    reader, writer = await asyncio.open_connection('127.0.0.1', args.stratum_port)
                    break
                except OSError:
                    await asyncio.sleep(.2)
            else:
                raise RuntimeError('Stratum bridge did not listen')

            publication = rpc('getminingnetwork')
            assert publication['managed_publication_policy'] == 1
            node_id = publication['node_id']
            assert len(node_id) == 66 and node_id[:2] in ('02', '03')

            # Bitaxe-style basic subscribe/auth, then disconnect and verify idle.
            await send(writer, 1, 'mining.subscribe', [])
            subscribed = await recv(reader, 1)
            assert subscribed['result'][2] == 2
            await send(writer, 2, 'mining.authorize', ['bitaxe.sim', ''])
            assert (await recv(reader, 2))['result'] is True
            for _ in range(30):
                publication = rpc('getminingnetwork')
                if any(r['node_id'] == node_id and r['running'] for r in publication['reports']):
                    break
                await asyncio.sleep(.3)
            else:
                raise RuntimeError('signed ASIC publication did not appear')
            writer.close()
            await writer.wait_closed()
            for _ in range(30):
                publication = rpc('getminingnetwork')
                if any(r['node_id'] == node_id and r['mode'] == 'idle' for r in publication['reports']):
                    break
                await asyncio.sleep(.3)
            else:
                raise RuntimeError('idle heartbeat did not appear after disconnect')

            # S19-style version rolling/extranonce handshake and a real V3 block.
            reader, writer = await asyncio.open_connection('127.0.0.1', args.stratum_port)
            await send(writer, 3, 'mining.configure', [['version-rolling'],
                {'version-rolling.mask': '1fffe000', 'version-rolling.min-bit-count': 1}])
            configured = await recv(reader, 3)
            assert configured['result']['version-rolling'] is True
            await send(writer, 4, 'mining.subscribe', [])
            subscribed = await recv(reader, 4)
            assert subscribed['result'][2] == 2
            await send(writer, 5, 'mining.authorize', ['s19.sim', ''])
            assert (await recv(reader, 5))['result'] is True
            job = await recv(reader, 'mining.notify', timeout=120)
            params = job['params']
            coinbase = bytes.fromhex(params[2] + '0000000000000000' + 'beef' + params[3])
            def sha256d(b):
                return hashlib.sha256(hashlib.sha256(b).digest()).digest()
            root_hash = sha256d(coinbase)
            for sibling in params[4]:
                root_hash = sha256d(root_hash + bytes.fromhex(sibling))
            prev = bytes.fromhex(params[1])
            prev = b''.join(prev[i:i+4][::-1] for i in range(0, 32, 4))
            version = (int(params[5], 16) | 0x1fffe000).to_bytes(4, 'little')
            timestamp = bytes.fromhex(params[7])[::-1]
            nbits = bytes.fromhex(params[6])[::-1]
            header = bytearray(version + prev + root_hash + timestamp + nbits + bytes(4))
            assert len(header) == 80
            compact = int(params[6], 16)
            target = (compact & 0x007fffff) << (8 * ((compact >> 24) - 3))
            for nonce in range(10_000_000):
                header[76:80] = nonce.to_bytes(4, 'little')
                if int.from_bytes(sha256d(header), 'little') <= target:
                    break
            else:
                raise RuntimeError('SHA regtest search budget exhausted')
            await send(writer, 6, 'mining.submit', ['s19.sim', params[0], 'beef',
                params[7], f'{nonce:08x}', '1fffe000'])
            share = await recv(reader, 6)
            assert share['result'] is True, share
            for _ in range(50):
                info = rpc('getblockchaininfo')
                if info['blocks'] >= 1:
                    break
                await asyncio.sleep(.2)
            assert info['blocks'] == 1, info
            # Submitted old job must no longer be accepted after the tip moves.
            await send(writer, 7, 'mining.submit', ['s19.sim', params[0], 'beef',
                params[7], f'{nonce:08x}', '1fffe000'])
            stale = await recv(reader, 7)
            assert stale['result'] is False and stale['error'][0] == 21, stale
            summary = rpc('getminingnetworksummary')
            assert summary['supported'] is True
            # A daemon restart replaces the RPC cookie. The bridge must reconnect
            # through the new cookie and issue fresh work only after publication.
            try: rpc('stop')
            except Exception: pass
            node.wait(timeout=15)
            node = subprocess.Popen([str(daemon), *flags], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for _ in range(100):
                try:
                    restarted = rpc('getblockchaininfo')
                    break
                except Exception:
                    await asyncio.sleep(.2)
            else:
                raise RuntimeError('daemon RPC did not recover after restart')
            assert restarted['blocks'] == 1
            assert rpc('getminingnetwork')['node_id'] == node_id
            writer.close()
            await writer.wait_closed()
            await asyncio.sleep(4)
            reader, writer = await asyncio.open_connection('127.0.0.1', args.stratum_port)
            await send(writer, 8, 'mining.subscribe', [])
            await recv(reader, 8)
            await send(writer, 9, 'mining.authorize', ['s19.reconnect', ''])
            assert (await recv(reader, 9))['result'] is True
            fresh = await recv(reader, 'mining.notify', timeout=120)
            assert fresh['params'][0] != params[0]
            for _ in range(30):
                publication = rpc('getminingnetwork')
                if any(r['node_id'] == node_id and r['running'] for r in publication['reports']):
                    break
                await asyncio.sleep(.3)
            else:
                raise RuntimeError('publication did not recover after daemon restart')
            await asyncio.sleep(2)
            bridge.terminate()
            bridge.wait(timeout=15)
            writer.close()
            await writer.wait_closed()
            for _ in range(30):
                publication = rpc('getminingnetwork')
                if any(r['node_id'] == node_id and r['mode'] == 'idle' for r in publication['reports']):
                    break
                await asyncio.sleep(.3)
            else:
                raise RuntimeError('bridge shutdown did not publish idle')
            print(json.dumps({'passed': True, 'regtest_height': info['blocks'],
                'node_id': node_id, 'cookie_rpc': True, 'bitaxe_protocol': True,
                's19_version_rolling': True, 'stale_job_rejected': True,
                'daemon_reconnect': True, 'shutdown_idle': True,
                'hardware_tested': False}))
        finally:
            if bridge is not None:
                if bridge.poll() is None:
                    bridge.terminate()
                    try: bridge.wait(timeout=10)
                    except subprocess.TimeoutExpired: bridge.kill(); bridge.wait()
                diagnostics = bridge.stdout.read() + bridge.stderr.read()
                if diagnostics:
                    print('bridge stderr: ' + diagnostics[-4000:])
            try: rpc('stop')
            except Exception: pass
            try: node.wait(timeout=10)
            except subprocess.TimeoutExpired: node.terminate(); node.wait(timeout=10)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', required=True)
    parser.add_argument('--rpc-port', type=int, default=39655)
    parser.add_argument('--stratum-port', type=int, default=39656)
    asyncio.run(run(parser.parse_args()))
