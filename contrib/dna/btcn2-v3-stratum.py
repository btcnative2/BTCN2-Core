#!/usr/bin/env python3
# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
"""BTCN2 ticket V3 Stratum bridge. Mainnet activation at height 18924; one ASIC per process."""
import base64
import http.client
import argparse
import asyncio
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import signal
import struct
import time
from collections import Counter

import btcn2_v4_stratum_core as base
MASK = 0x1fffe000
EXTRANONCE1 = '0000000000000000'
NODE_ID = re.compile(r'0[23][0-9a-f]{64}\Z')
HEARTBEAT_INTERVAL = 30
HEARTBEAT_GRACE = 75


def compact(data, offset):
    first = data[offset]
    size = {253: 2, 254: 4, 255: 8}.get(first, 0)
    if not size:
        return first, offset + 1
    return int.from_bytes(data[offset + 1:offset + size + 1], 'little'), offset + size + 1


def extranonce_offset(data, tx_start):
    pos = tx_start + 4
    if data[pos:pos + 2] == b'\x00\x01':
        pos += 2
    count, pos = compact(data, pos)
    if count != 1:
        raise ValueError('Expected one coinbase input')
    length, pos = compact(data, pos + 36)
    end = pos + length
    if length > 100 or end > len(data) or data[end - 11:end - 2] != b'\x0a' + bytes(8):
        raise ValueError('Expected committed eight-byte prefix and final two-byte extranonce')
    return end - 2


def hex_field(value, size):
    if not isinstance(value, str) or len(value) != 2 * size or any(c not in '0123456789abcdefABCDEF' for c in value):
        raise ValueError('Invalid fixed-width hexadecimal field')
    return bytes.fromhex(value)


class AsicLab(base.Bridge):
    def __init__(self, args):
        super().__init__(args)
        self.sequence = time.time_ns()
        self.masks = {}
        self.share_stats = Counter()
        self.last_share_error = None
        self.publication_node_id = None
        self.publication_ready = False
        self.publication_last_good = 0.0
        self.publication_last_sent = 0.0
        self.publication_state = None
        self.publication_event = asyncio.Event()

    def rpc(self, method, *params):
        values = list(params)
        if method == 'getblockhash':
            values[0] = int(values[0])
        elif method == 'dnacapacitymine':
            values[1:4] = [int(v) for v in values[1:4]]
            values[4] = values[4] == 'true'
        folder = Path(self.args.datadir)
        if self.args.network == 'regtest':
            folder /= 'dna-private-testnet'
        cookie = (folder / '.cookie').read_text(encoding='utf-8').strip()
        auth = base64.b64encode(cookie.encode('utf-8')).decode('ascii')
        timeout = 330 if method in ('dnacapacitymine', 'submitblock') else 8
        conn = http.client.HTTPConnection('127.0.0.1', self.args.rpc_port, timeout=timeout)
        try:
            conn.request('POST', '/', json.dumps({'jsonrpc': '2.0', 'id': 'bridge-v3', 'method': method, 'params': values}),
                         {'Authorization': 'Basic ' + auth, 'Content-Type': 'application/json'})
            response = conn.getresponse()
            if response.status == 401:
                raise RuntimeError('RPC authentication failed; check the Qt datadir and cookie')
            result = json.loads(response.read())
            if result.get('error'):
                raise RuntimeError(str(result['error']))
            return result['result']
        finally:
            conn.close()

    def check_chain_ready(self, info):
        checked = dict(info)
        # This local build warning is informational; preserve all consensus/network warnings.
        build_warning = 'This is a pre-release test build - use at your own risk - do not use for mining or merchant applications'
        checked['warnings'] = [w for w in info.get('warnings', []) if w != build_warning]
        if self.args.allow_stalled_chain and self.args.network == 'main':
            if (info.get('blocks') == 18923 and info.get('headers') == 18923 and
                info.get('bestblockhash') == '0000000000f6ec2cfd4658a2c6473245168fe1b7ffcfeb06b4a36356a106d4ef' and
                (info.get('randomx_background_required') is False or
                 info.get('randomx_background_height') == 18923)):
                checked['initialblockdownload'] = False
        super().check_chain_ready(checked)
        if self.args.network == 'main':
            if info.get('capacity_v3_activation_height') != 18924 or info.get('capacity_ticket_version_next') != 3:
                raise RuntimeError('Requires BTCN2 V4.2 mainnet ticket V3 active for next block at height 18924')
        elif not info.get('asic_ticket_lab'):
            raise RuntimeError('Regtest requires the isolated ASIC laboratory rules')

    async def validate_startup(self):
        info = await super().validate_startup()
        self.args.share_difficulty = min(self.args.share_difficulty, info['difficulty'])
        publication = await asyncio.to_thread(self.rpc, 'getminingnetwork')
        node_id = publication.get('node_id') if isinstance(publication, dict) else None
        if (not isinstance(publication, dict) or publication.get('managed_publication_policy') != 1 or
            not isinstance(node_id, str) or not NODE_ID.fullmatch(node_id)):
            raise RuntimeError('Compatible Core with mandatory P2P mining publication is required')
        self.publication_node_id = node_id
        await self.publish_heartbeat(False, info)
        print(f'V3 network={self.args.network} share difficulty={self.args.share_difficulty}', flush=True)
        return info

    async def publish_heartbeat(self, running, info=None):
        if info is None:
            info = await asyncio.to_thread(self.rpc, 'getblockchaininfo')
        if running:
            self.check_chain_ready(info)
        height = info['blocks'] + 1
        parent = info['bestblockhash']
        mode = 'asic' if running else 'idle'
        rx, sha = (-1, -1) if running else (0, 0)
        result = await asyncio.to_thread(self.rpc, 'setminingheartbeat',
            self.args.name, mode, running, height, parent, rx, sha)
        rows = result.get('reports') if isinstance(result, dict) else None
        if (not isinstance(result, dict) or result.get('node_id') != self.publication_node_id or
            result.get('managed_publication_policy') != 1 or not isinstance(rows, list) or
            not any(r.get('node_id') == self.publication_node_id and r.get('local') is True and
                    r.get('name') == self.args.name and r.get('mode') == mode and
                    r.get('running') is running and r.get('height') == height and
                    r.get('parent') == parent and isinstance(r.get('age'), int) and r['age'] < 10
                    for r in rows if isinstance(r, dict))):
            raise RuntimeError('Core did not confirm the local signed mining heartbeat')
        self.publication_last_good = time.monotonic()
        self.publication_last_sent = self.publication_last_good
        self.publication_state = (running, height, parent)
        self.publication_ready = running

    async def publication_loop(self):
        while True:
            try:
                info = await asyncio.to_thread(self.rpc, 'getblockchaininfo')
                running = bool(self.clients)
                state = (running, info['blocks'] + 1, info['bestblockhash'])
                now = time.monotonic()
                if ((state != self.publication_state or now - self.publication_last_sent >= HEARTBEAT_INTERVAL) and
                    now - self.publication_last_sent >= 1.2):
                    await self.publish_heartbeat(running, info)
            except asyncio.CancelledError:
                raise
            except Exception as exc:
                self.publication_ready = False
                async with self.chain_lock:
                    await self.invalidate_job('mining publication unavailable')
                for writer in list(self.clients):
                    writer.close()
                print(f'V3 publication error: {exc}', flush=True)
            try:
                await asyncio.wait_for(self.publication_event.wait(), timeout=3)
                self.publication_event.clear()
            except asyncio.TimeoutError:
                pass

    async def shutdown_publication(self):
        self.publication_ready = False
        async with self.chain_lock:
            await self.invalidate_job('bridge shutdown')
        if not self.publication_node_id:
            return
        for attempt in range(2):
            try:
                await self.publish_heartbeat(False)
                return
            except Exception as exc:
                # Core accepts one local heartbeat per wall-clock second.
                if attempt == 0 and 'Mining heartbeat rate limited' in str(exc):
                    await asyncio.sleep(1.1)
                    continue
                print(f'V3 idle heartbeat on shutdown unavailable: {exc}', flush=True)
                return

    async def sync_tip_locked(self):
        prior = self.tip
        tip = await super().sync_tip_locked()
        if prior is not None and tip != prior:
            self.publication_ready = False
            self.publication_event.set()
            # A candidate for the new tip must wait for its signed heartbeat.
            return None
        return tip

    async def publish(self, result):
        if not self.publication_ready or time.monotonic() - self.publication_last_good >= HEARTBEAT_GRACE:
            return False
        if result.get('ticket_version') != 3:
            raise RuntimeError('Refusing legacy ticket on V3 bridge')
        raw = bytes.fromhex(result['block_hex'])
        difficulty = (0xffff << 208) / base.target_from_bits(int.from_bytes(raw[72:76], 'little'))
        if self.args.share_difficulty > difficulty:
            self.args.share_difficulty = difficulty
            for writer in list(self.clients):
                await self.send(writer, {'id': None, 'method': 'mining.set_difficulty', 'params': [difficulty]})
        return await super().publish(result)

    def notification(self):
        result = super().notification()
        job = self.job
        job['time_base'] = int.from_bytes(job['header'][68:72], 'little')
        cb = bytes.fromhex(job['coinbase_hex'])
        offset = extranonce_offset(cb, 0)
        _, tx_start = compact(job['raw'], 80)
        job['extra_offset'] = offset
        job['raw_extra_offset'] = extranonce_offset(job['raw'], tx_start)
        # The device inserts the fixed extranonce1 and its two mutable bytes.
        result['params'][2] = cb[:offset - 8].hex()
        result['params'][3] = cb[offset + 2:].hex()
        return result

    def needs_work(self, now):
        return self.job is None or now >= self.job['time_base'] + 12

    def reject_share(self, kind, code, message):
        self.share_stats[kind] += 1
        self.last_share_error = [code, message, None]
        if sum(self.share_stats.values()) % 256 == 0:
            print('V3 shares=' + json.dumps(dict(self.share_stats)), flush=True)
        return False

    async def work_loop(self):
        while True:
            if (not self.clients or not self.publication_ready or
                time.monotonic() - self.publication_last_good >= HEARTBEAT_GRACE or
                self.chain_lock.locked() or not self.needs_work(int(time.time()))):
                await asyncio.sleep(0.1)
                continue
            try:
                result = await asyncio.to_thread(self.rpc, 'dnacapacitymine',
                    self.args.address, self.args.rx_tries, 1, self.next_rx_nonce, 'true')
                self.next_rx_nonce = int(result['next_rx_nonce'])
                if not self.publication_ready or time.monotonic() - self.publication_last_good >= HEARTBEAT_GRACE:
                    continue
                if result['status'] == 'work_ready':
                    anchor = int.from_bytes(bytes.fromhex(result['block_hex'])[68:72], 'little')
                    if int(time.time()) >= anchor + 14:
                        continue
                    await self.publish(result)
                elif result['status'] != 'budget_exhausted':
                    raise RuntimeError(f"Unexpected work status: {result['status']}")
            except Exception as exc:
                if 'SHA tip changed' in str(exc):
                    continue
                print(f'V3 work error: {exc}', flush=True)
                await asyncio.sleep(3)

    async def handle(self, reader, writer):
        self.masks[writer] = 0
        try:
            while True:
                line = await asyncio.wait_for(reader.readline(), timeout=120)
                if not line or len(line) > 65536:
                    break
                req = {}
                try:
                    req = json.loads(line)
                    if not isinstance(req, dict) or not isinstance(req.get('params', []), list):
                        raise ValueError('Expected request object with array params')
                    method, params = req.get('method'), req.get('params', [])
                    result = None
                    share_error = None
                    if method == 'mining.configure':
                        extensions = params[0]
                        if not isinstance(extensions, list) or not all(isinstance(x, str) for x in extensions):
                            raise ValueError('Invalid extensions')
                        result = {name: False for name in extensions}
                        self.masks[writer] = 0
                        if 'version-rolling' in extensions:
                            options = params[1] if len(params) > 1 else {}
                            requested = int.from_bytes(hex_field(options.get('version-rolling.mask', 'ffffffff'), 4), 'big')
                            minimum = options.get('version-rolling.min-bit-count', 0)
                            if type(minimum) is not int or not 0 <= minimum <= 32:
                                raise ValueError('Invalid minimum bit count')
                            mask = MASK & requested
                            if mask.bit_count() >= minimum:
                                self.masks[writer] = mask
                                result.update({'version-rolling': True, 'version-rolling.mask': f'{mask:08x}'})
                    elif method == 'mining.subscribe':
                        result = [[['mining.set_difficulty', 'lab'], ['mining.notify', 'lab']], EXTRANONCE1, 2]
                    elif method == 'mining.authorize':
                        result = (not self.clients or writer in self.clients) and await self.authorize(writer, params)
                        if result:
                            self.clients.add(writer)
                            self.publication_ready = False
                            self.publication_event.set()
                    elif method == 'mining.submit':
                        if writer not in self.clients:
                            result, share_error = False, [24, 'unauthorized worker', None]
                        else:
                            result = await self.submit_share(params, self.masks[writer])
                            share_error = None if result else self.last_share_error
                    elif method == 'mining.extranonce.subscribe':
                        result = True
                    else:
                        raise ValueError('Unsupported method')
                    await self.send(writer, {'id': req.get('id'), 'result': result, 'error': share_error})
                    if method == 'mining.subscribe':
                        await self.send(writer, {'id': None, 'method': 'mining.set_difficulty', 'params': [self.args.share_difficulty]})
                    if (method in ('mining.authorize', 'mining.subscribe') and writer in self.clients and
                        self.publication_ready and self.job):
                        await self.send(writer, self.notification())
                except (ValueError, TypeError, KeyError, IndexError, AttributeError) as exc:
                    await self.send(writer, {'id': req.get('id') if isinstance(req, dict) else None,
                                            'result': False, 'error': [20, str(exc), None]})
        except (ConnectionError, OSError, asyncio.TimeoutError, asyncio.LimitOverrunError):
            pass
        finally:
            self.clients.discard(writer)
            self.publication_event.set()
            self.masks.pop(writer, None)
            writer.close()
            try:
                await writer.wait_closed()
            except (ConnectionError, OSError):
                pass

    async def submit_share(self, params, mask):
        self.last_share_error = None
        job = self.job
        if len(params) not in (5, 6):
            return self.reject_share('invalid', 20, 'invalid share fields')
        if (not self.publication_ready or time.monotonic() - self.publication_last_good >= HEARTBEAT_GRACE or
            not job or params[1] != job['id']):
            return self.reject_share('stale', 21, 'stale job; waiting for current ticket')
        extra = hex_field(params[2], 2)
        ntime = hex_field(params[3], 4)[::-1]
        nonce = hex_field(params[4], 4)[::-1]
        version = int.from_bytes(job['header'][:4], 'little')
        bits = int.from_bytes(hex_field(params[5], 4), 'big') if len(params) == 6 else version & mask
        if (len(params) == 6 and not mask) or bits & ~mask:
            return self.reject_share('invalid', 20, 'version bits outside negotiated mask')
        timestamp = int.from_bytes(ntime, 'little')
        if not job['time_base'] <= timestamp < job['time_base'] + 16:
            return self.reject_share('invalid_time', 20, 'timestamp outside ticket window')
        version = (version & ~mask) | bits
        cb = bytearray.fromhex(job['coinbase_hex'])
        cb[job['extra_offset']:job['extra_offset'] + 2] = extra
        header = bytearray(job['header'])
        header[:4] = struct.pack('<I', version)
        header[36:68] = base.merkle_root(cb.hex(), job['branches'])
        header[68:72] = ntime
        header[76:80] = nonce
        value = int.from_bytes(base.sha256d(header), 'little')
        if value > (0xffff << 208) / self.args.share_difficulty and value > job['network_target']:
            return self.reject_share('low_difficulty', 23, 'low difficulty share')
        key = (job['id'], bytes(header))
        if key in self.seen:
            return self.reject_share('duplicate', 22, 'duplicate share')
        if len(self.seen) >= 100000:
            return self.reject_share('invalid', 20, 'job share limit reached')
        self.seen.add(key)
        if value <= job['network_target']:
            async with self.chain_lock:
                if self.job is not job:
                    return self.reject_share('stale', 21, 'job superseded')
                await self.invalidate_job('candidate submitted')
                if job['parent'] != await self.sync_tip_locked():
                    return self.reject_share('stale', 21, 'parent no longer active')
                raw = bytearray(job['raw'])
                raw[:80] = header
                raw[job['raw_extra_offset']:job['raw_extra_offset'] + 2] = extra
                outcome = await asyncio.to_thread(self.rpc, 'submitblock', raw.hex())
                print(f'V3 submitblock={outcome} hash={base.sha256d(header)[::-1].hex()}', flush=True)
                if outcome is not None:
                    return self.reject_share('node_rejected', 20, 'block rejected by node')
                self.share_stats['blocks'] += 1
        self.share_stats['accepted'] += 1
        print('V3 shares=' + json.dumps(dict(self.share_stats)), flush=True)
        return True


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--network', choices=('main', 'regtest'), default='main')
    parser.add_argument('--allow-stalled-chain', action='store_true', help='Allow the verified known mainnet tip 18923 despite age-based IBD')
    parser.add_argument('--cli', default='', help=argparse.SUPPRESS)
    parser.add_argument('--datadir', required=True)
    parser.add_argument('--rpc-port', type=int, default=19431)
    parser.add_argument('--address', required=True)
    parser.add_argument('--listen', default='127.0.0.1')
    parser.add_argument('--port', type=int, default=3333)
    parser.add_argument('--rx-tries', type=int, default=100)
    parser.add_argument('--share-difficulty', type=float, default=1.0)
    parser.add_argument('--name', default='BTCN2 Linux Miner', help='Public P2P mining node label (1-48 ASCII characters)')
    args = parser.parse_args()

    args.password = os.environ.get('BTCN2_STRATUM_PASSWORD', '')
    if not math.isfinite(args.share_difficulty) or args.share_difficulty <= 0 or not 1 <= args.rx_tries <= 100000:
        parser.error('Invalid share difficulty or RX budget')
    if not re.fullmatch(r'[A-Za-z0-9 ._-]{1,48}', args.name) or not args.name.strip():
        parser.error('Invalid public mining name')
    if args.listen not in ('127.0.0.1', '::1') and not args.password:
        parser.error('Set BTCN2_STRATUM_PASSWORD for a LAN test')
    bridge = AsicLab(args)
    await bridge.validate_startup()
    loop = asyncio.get_running_loop()
    try:
        loop.add_signal_handler(signal.SIGTERM, asyncio.current_task().cancel)
    except (NotImplementedError, RuntimeError):
        pass
    server = await asyncio.start_server(bridge.handle, args.listen, args.port)
    print(f'BTCN2 V3 Stratum listening on {args.listen}:{args.port}; one authorized device', flush=True)
    async with server:
        try:
            await asyncio.gather(server.serve_forever(), bridge.work_loop(), bridge.tip_loop(), bridge.publication_loop())
        except asyncio.CancelledError:
            pass
        finally:
            await bridge.shutdown_publication()
            for writer in list(bridge.masks):
                writer.close()
            await asyncio.gather(*(writer.wait_closed() for writer in list(bridge.masks)), return_exceptions=True)


if __name__ == '__main__':
    asyncio.run(main())
