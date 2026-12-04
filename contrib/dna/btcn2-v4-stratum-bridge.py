#!/usr/bin/env python3
"""Experimental, localhost-only Stratum V1 bridge for BTC Native2 V4 regtest.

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
        self.job = None
        self.next_rx_nonce = 0
        self.sequence = 0
        self.seen = set()

    def rpc(self, method, *params):
        cmd = [self.args.cli, '-regtest', '-dnaprivatetestnet=1',
               f'-datadir={self.args.datadir}', f'-rpcport={self.args.rpc_port}',
               '-rpcclienttimeout=300', method, *map(str, params)]
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=330)
        if proc.returncode:
            raise RuntimeError(proc.stderr.strip() or proc.stdout.strip())
        # bitcoin-cli prints no output for a successful submitblock (JSON null).
        if method == 'submitblock' and not proc.stdout.strip():
            return None
        return json.loads(proc.stdout)

    async def send(self, writer, payload):
        writer.write((json.dumps(payload, separators=(',', ':')) + '\n').encode())
        await writer.drain()

    def notification(self):
        job = self.job
        header = job['header']
        # Stratum V1 prevhash consists of 4-byte words in network order.
        prev = b''.join(header[4 + i:8 + i][::-1] for i in range(0, 32, 4)).hex()
        return {'id': None, 'method': 'mining.notify', 'params': [
            job['id'], prev, job['coinbase_hex'], '', job['branches'],
            header[0:4][::-1].hex(), header[72:76][::-1].hex(),
            header[68:72][::-1].hex(), True]}

    async def publish(self, result):
        raw = bytes.fromhex(result['block_hex'])
        header = raw[:80]
        branch = branches(result['txids'])
        if merkle_root(result['coinbase_hex'], branch) != header[36:68]:
            raise RuntimeError('Ticketed candidate merkle root mismatch')
        self.sequence += 1
        self.job = {'id': f'{self.sequence:08x}', 'raw': raw, 'header': header,
                    'coinbase_hex': result['coinbase_hex'], 'branches': branch,
                    'time_base': int.from_bytes(header[68:72], 'little') & ~15,
                    'network_target': target_from_bits(int.from_bytes(header[72:76], 'little'))}
        self.seen.clear()
        for writer in list(self.clients):
            try:
                await self.send(writer, self.notification())
            except (OSError, ConnectionError):
                self.clients.discard(writer)
        print(f"job={self.job['id']} height={result['height']} ticket={result['ticket_nonce']} clients={len(self.clients)}", flush=True)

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
                print(f'work error: {exc}', flush=True)
                await asyncio.sleep(3)

    async def handle(self, reader, writer):
        try:
            while line := await reader.readline():
                if len(line) > 65536:
                    break
                try:
                    req = json.loads(line)
                    method = req.get('method')
                    request_id = req.get('id')
                    params = req.get('params') or []
                    if method == 'mining.subscribe':
                        await self.send(writer, {'id': request_id, 'result':
                            [[['mining.set_difficulty', '1'], ['mining.notify', '1']], '', 0], 'error': None})
                        await self.send(writer, {'id': None, 'method': 'mining.set_difficulty',
                                                 'params': [self.args.share_difficulty]})
                        if writer in self.clients and self.job:
                            await self.send(writer, self.notification())
                    elif method == 'mining.authorize':
                        allowed = bool(params) and (not self.args.password or
                            (len(params) > 1 and hmac.compare_digest(str(params[1]), self.args.password)))
                        if allowed:
                            self.clients.add(writer)
                        await self.send(writer, {'id': request_id, 'result': allowed, 'error': None})
                        if allowed and self.job:
                            await self.send(writer, self.notification())
                    elif method == 'mining.submit':
                        accepted = writer in self.clients and await self.submit(params)
                        await self.send(writer, {'id': request_id, 'result': accepted,
                            'error': None if accepted else [20, 'invalid or stale share', None]})
                    elif request_id is not None:
                        await self.send(writer, {'id': request_id, 'result': None,
                            'error': [20, 'unsupported method', None]})
                except (ValueError, TypeError, KeyError, IndexError) as exc:
                    await self.send(writer, {'id': req.get('id') if isinstance(req, dict) else None,
                        'result': None, 'error': [20, str(exc), None]})
        except (ConnectionError, OSError):
            pass
        finally:
            self.clients.discard(writer)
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
        if value > share_target:
            return False
        if value <= job['network_target']:
            try:
                outcome = await asyncio.to_thread(self.rpc, 'submitblock',
                                                   (bytes(header) + job['raw'][80:]).hex())
                if outcome is not None:
                    print(f'block rejected: {outcome}', flush=True)
                    return False
                print(f'BLOCK job={job["id"]} hash={sha256d(header)[::-1].hex()}', flush=True)
            except Exception as exc:
                print(f'block submission failed: {exc}', flush=True)
                return False
        return True


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cli', required=True, help='Path to matching bitcoin-cli.exe')
    parser.add_argument('--datadir', required=True, help='Isolated V4 regtest data directory')
    parser.add_argument('--rpc-port', type=int, default=30551)
    parser.add_argument('--address', required=True, help='BTCN2 regtest payout address')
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
    server = await asyncio.start_server(bridge.handle, args.listen, args.port)
    print(f'BTCN2 V4 Stratum trial listening on {args.listen}:{args.port}', flush=True)
    async with server:
        await asyncio.gather(server.serve_forever(), bridge.work_loop())


if __name__ == '__main__':
    asyncio.run(main())
