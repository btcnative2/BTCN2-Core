#!/usr/bin/env python3
"""Experimental BTCN2 V4 Stratum bridge; regtest and localhost by default.

Coinbase is immutable under the current ticket rule. This bridge advertises a
zero-length extranonce and rejects submitted extranonces. ASIC compatibility
must be tested; standard firmware may require extranonce rolling.
"""
import argparse
import asyncio
import hashlib
import hmac
import json
import os
import struct
import subprocess
import time


def sha256d(data):
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def target_from_bits(bits):
    exponent, mantissa = bits >> 24, bits & 0x007fffff
    return mantissa << (8 * (exponent - 3)) if exponent >= 3 else mantissa >> (8 * (3 - exponent))


def branches(txids):
    layer = [bytes.fromhex(txid)[::-1] for txid in txids]
    result = []
    while len(layer) > 1:
        if len(layer) & 1:
            layer.append(layer[-1])
        result.append(layer[1].hex())
        layer = [sha256d(layer[i] + layer[i + 1]) for i in range(0, len(layer), 2)]
    return result


def merkle_root(coinbase_hex, branch):
    root = sha256d(bytes.fromhex(coinbase_hex))
    for sibling in branch:
        root = sha256d(root + bytes.fromhex(sibling))
    return root


class Bridge:
    def __init__(self, args):
        self.args = args
        self.clients = set()
        self.cancel_clients = set()
        self.chain_lock = asyncio.Lock()
        self.tip = None
        self.job = None
        self.next_rx_nonce = 0
        self.sequence = 0
        self.seen = set()

    def rpc(self, method, *params):
        network = getattr(self.args, 'network', 'regtest')
        flags = ['-chain=main', '-dnaprivatetestnet=0'] if network == 'main' else ['-regtest', '-dnaprivatetestnet=1']
        cmd = [self.args.cli, *flags,
               f'-datadir={self.args.datadir}', f'-rpcport={self.args.rpc_port}',
               '-rpcclienttimeout=300', method, *map(str, params)]
        proc = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', timeout=330)
        if proc.returncode:
            raise RuntimeError(proc.stderr.strip() or proc.stdout.strip())
        # bitcoin-cli prints null as empty output and rejection strings without JSON quotes.
        output = proc.stdout.strip()
        if method == 'submitblock':
            if not output:
                return None
            try:
                value = json.loads(output)
            except json.JSONDecodeError:
                return output
            if value is None or isinstance(value, str):
                return value
            raise RuntimeError('Unexpected submitblock result type')
        if method == 'getblockhash':
            if len(output) != 64 or any(c not in '0123456789abcdefABCDEF' for c in output):
                raise RuntimeError('Unexpected block hash response')
            return output.lower()
        return json.loads(output)

    def check_chain_ready(self, info):
        network = getattr(self.args, 'network', 'regtest')
        if info.get('chain') != network:
            raise RuntimeError('Node chain does not match the selected network')
        if network != 'main':
            return
        if info.get('initialblockdownload', True) or info['blocks'] != info['headers']:
            raise RuntimeError('Mainnet node is not synchronized')
        audit_required = info.get('randomx_background_required', info.get('randomx_header_checkpoint_height', -1) >= 0)
        if audit_required and info.get('randomx_background_height', -1) < info['blocks']:
            raise RuntimeError('Mainnet RandomX audit is still provisional')
        if info.get('warnings'):
            raise RuntimeError('Mainnet node reports warnings; review before mining')

    async def validate_startup(self):
        info = await asyncio.to_thread(self.rpc, 'getblockchaininfo')
        self.check_chain_ready(info)
        if getattr(self.args, 'network', 'regtest') == 'main':
            genesis = await asyncio.to_thread(self.rpc, 'getblockhash', 0)
            if genesis != '0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb':
                raise RuntimeError('Unexpected BTCN2 mainnet genesis')
            peers = await asyncio.to_thread(self.rpc, 'getnetworkinfo')
            if peers.get('connections', 0) < 1:
                raise RuntimeError('Mainnet node has no peer connections')
            payout = await asyncio.to_thread(self.rpc, 'validateaddress', self.args.address)
            if not payout.get('isvalid'):
                raise RuntimeError('Expected a valid mainnet payout address, not a regtest address or descriptor')
        return info

    async def send(self, writer, payload):
        writer.write((json.dumps(payload, separators=(',', ':')) + '\n').encode())
        await asyncio.wait_for(writer.drain(), timeout=5)

    def notification(self):
        job = self.job
        header = job['header']
        # Stratum V1 prevhash consists of 4-byte words in network order.
        prev = b''.join(header[4 + i:8 + i][::-1] for i in range(0, 32, 4)).hex()
        return {'id': None, 'method': 'mining.notify', 'params': [
            job['id'], prev, job['coinbase_hex'], '', job['branches'],
            header[0:4][::-1].hex(), header[72:76][::-1].hex(),
            header[68:72][::-1].hex(), True]}

    async def invalidate_job(self, reason):
        old = self.job
        self.job = None
        self.seen.clear()
        if not old:
            return
        payload = {'id': None, 'method': 'btcn2.job_invalidated', 'params': [old['id'], reason]}
        for writer in list(self.clients & self.cancel_clients):
            try:
                await self.send(writer, payload)
            except (ConnectionError, OSError, asyncio.TimeoutError):
                self.clients.discard(writer)
                self.cancel_clients.discard(writer)
                writer.close()
        print(f"job invalidated: {old['id']} reason={reason}", flush=True)

    async def sync_tip_locked(self):
        info = await asyncio.to_thread(self.rpc, 'getblockchaininfo')
        if getattr(self.args, 'network', 'regtest') == 'main':
            try:
                self.check_chain_ready(info)
            except RuntimeError:
                await self.invalidate_job('mainnet node not ready')
                raise
        tip = info['bestblockhash']
        self.tip = tip
        if self.job and self.job['parent'] != tip:
            await self.invalidate_job('chain tip changed')
        return tip

    async def tip_loop(self):
        while True:
            try:
                async with self.chain_lock:
                    await self.sync_tip_locked()
            except Exception as exc:
                print(f'tip check failed: {exc}', flush=True)
            await asyncio.sleep(1)

    async def publish(self, result):
        raw = bytes.fromhex(result['block_hex'])
        header = raw[:80]
        branch = branches(result['txids'])
        if len(header) != 80 or merkle_root(result['coinbase_hex'], branch) != header[36:68]:
            raise RuntimeError('Ticketed candidate merkle root mismatch')
        parent = header[4:36][::-1].hex()
        async with self.chain_lock:
            if parent != await self.sync_tip_locked():
                print('work discarded: parent no longer active', flush=True)
                return False
            self.sequence += 1
            self.job = {'id': f'{self.sequence:08x}', 'raw': raw, 'header': header,
                        'parent': parent, 'coinbase_hex': result['coinbase_hex'], 'branches': branch,
                        'time_base': int.from_bytes(header[68:72], 'little') & ~15,
                        'network_target': target_from_bits(int.from_bytes(header[72:76], 'little'))}
            self.seen.clear()
            notification = self.notification()
            for writer in list(self.clients):
                try:
                    await self.send(writer, notification)
                except (ConnectionError, OSError, asyncio.TimeoutError):
                    self.clients.discard(writer)
                    self.cancel_clients.discard(writer)
                    writer.close()
            print(f"job={self.job['id']} height={result['height']} ticket={result['ticket_nonce']} clients={len(self.clients)}", flush=True)
        return True

    async def work_loop(self):
        while True:
            try:
                result = await asyncio.to_thread(self.rpc, 'dnacapacitymine',
                    self.args.address, self.args.rx_tries, 1, self.next_rx_nonce, 'true')
                self.next_rx_nonce = int(result['next_rx_nonce'])
                if result['status'] == 'work_ready':
                    await self.publish(result)
                elif result['status'] != 'budget_exhausted':
                    raise RuntimeError(f"unexpected work status: {result['status']}")
            except Exception as exc:
                if 'SHA tip changed' in str(exc):
                    print('work superseded by a new tip; retrying', flush=True)
                    continue
                print(f'work error: {exc}', flush=True)
                await asyncio.sleep(3)

    async def authorize(self, writer, params):
        return bool(params) and (not self.args.password or
            (len(params) > 1 and hmac.compare_digest(str(params[1]), self.args.password)))

    async def handle(self, reader, writer):
        try:
            while line := await reader.readline():
                if len(line) > 65536:
                    break
                req = None
                try:
                    req = json.loads(line)
                    if not isinstance(req, dict) or not isinstance(req.get('params', []), list):
                        raise ValueError('Expected a request object with array params')
                    method = req.get('method')
                    request_id = req.get('id')
                    params = req.get('params') or []
                    if method == 'mining.configure':
                        extensions = params[0] if params else []
                        if not isinstance(extensions, list) or not all(isinstance(x, str) for x in extensions):
                            raise ValueError('Expected extension names')
                        if 'btcn2-job-invalidation' in extensions:
                            self.cancel_clients.add(writer)
                        await self.send(writer, {'id': request_id, 'result':
                            {name: name == 'btcn2-job-invalidation' for name in extensions}, 'error': None})
                    elif method == 'mining.subscribe':
                        await self.send(writer, {'id': request_id, 'result':
                            [[['mining.set_difficulty', '1'], ['mining.notify', '1']], '', 0], 'error': None})
                        await self.send(writer, {'id': None, 'method': 'mining.set_difficulty',
                                                 'params': [self.args.share_difficulty]})
                        if writer in self.clients and self.job:
                            await self.send(writer, self.notification())
                    elif method == 'mining.authorize':
                        allowed = await self.authorize(writer, params)
                        if allowed:
                            self.clients.add(writer)
                        await self.send(writer, {'id': request_id, 'result': allowed, 'error': None})
                        if allowed and self.job:
                            await self.send(writer, self.notification())
                    elif method == 'mining.submit':
                        accepted = writer in self.clients and await self.submit(params)
                        stale = len(params) == 5 and (not self.job or params[1] != self.job['id'])
                        await self.send(writer, {'id': request_id, 'result': accepted,
                            'error': None if accepted else [21 if stale else 20,
                                'stale job' if stale else 'invalid or duplicate share', None]})
                    elif request_id is not None:
                        await self.send(writer, {'id': request_id, 'result': None,
                            'error': [20, 'unsupported method', None]})
                except (ValueError, TypeError, KeyError, IndexError) as exc:
                    await self.send(writer, {'id': req.get('id') if isinstance(req, dict) else None,
                        'result': None, 'error': [20, str(exc), None]})
        except (ConnectionError, OSError, asyncio.TimeoutError, asyncio.LimitOverrunError):
            pass
        finally:
            self.clients.discard(writer)
            self.cancel_clients.discard(writer)
            writer.close()
            try:
                await writer.wait_closed()
            except (ConnectionError, OSError):
                pass

    async def submit(self, params):
        if len(params) != 5 or not self.job or params[1] != self.job['id'] or params[2] != '':
            return False
        ntime, nonce = int(params[3], 16), int(params[4], 16)
        job = self.job
        if not job['time_base'] <= ntime < job['time_base'] + 16 or not 0 <= nonce <= 0xffffffff:
            return False
        key = (job['id'], ntime, nonce)
        if key in self.seen:
            return False
        self.seen.add(key)
        header = bytearray(job['header'])
        header[68:72] = struct.pack('<I', ntime)
        header[76:80] = struct.pack('<I', nonce)
        value = int.from_bytes(sha256d(header), 'little')
        share_target = (0xffff << 208) / self.args.share_difficulty
        if value > share_target and value > job['network_target']:
            return False
        if value <= job['network_target']:
            async with self.chain_lock:
                # One node submission at a time; queued shares must recheck the active job.
                if self.job is not job:
                    return False
                try:
                    # Pause capable clients before the potentially slow node verification.
                    await self.invalidate_job('block candidate under verification; waiting for a fresh ticket')
                    if job['parent'] != await self.sync_tip_locked():
                        return False
                    outcome = await asyncio.to_thread(self.rpc, 'submitblock',
                                                       (bytes(header) + job['raw'][80:]).hex())
                    if outcome is not None:
                        print(f'block rejected: {outcome}', flush=True)
                        await self.sync_tip_locked()
                        return False
                    print(f'BLOCK job={job["id"]} hash={sha256d(header)[::-1].hex()}', flush=True)
                except Exception as exc:
                    print(f'block submission failed: {exc}', flush=True)
                    return False
        return True


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--network', choices=('regtest', 'main'), default='regtest', help='Explicit node network; mainnet startup validates genesis and readiness')
    parser.add_argument('--cli', required=True, help='Path to matching bitcoin-cli.exe')
    parser.add_argument('--datadir', required=True, help='Data directory of the selected running V4 node')
    parser.add_argument('--rpc-port', type=int, default=30551)
    parser.add_argument('--address', required=True, help='BTCN2 payout address for the selected network')
    parser.add_argument('--listen', default='127.0.0.1')
    parser.add_argument('--port', type=int, default=3333)
    parser.add_argument('--rx-tries', type=int, default=100)
    parser.add_argument('--share-difficulty', type=float, default=1.0)
    parser.add_argument('--password', default=os.environ.get('BTCN2_STRATUM_PASSWORD', ''),
                        help='Stratum password; use BTCN2_STRATUM_PASSWORD to avoid shell history')
    args = parser.parse_args()
    if not 1 <= args.rx_tries <= 100000 or args.share_difficulty <= 0:
        parser.error('rx-tries must be 1..100000 and share-difficulty must be positive')
    if args.listen not in ('127.0.0.1', '::1') and not args.password:
        parser.error('set BTCN2_STRATUM_PASSWORD when listening outside localhost')
    bridge = Bridge(args)
    await bridge.validate_startup()
    server = await asyncio.start_server(bridge.handle, args.listen, args.port)
    print(f'BTCN2 V4 Stratum network={args.network} listening on {args.listen}:{args.port}', flush=True)
    async with server:
        await asyncio.gather(server.serve_forever(), bridge.work_loop(), bridge.tip_loop())


if __name__ == '__main__':
    asyncio.run(main())
