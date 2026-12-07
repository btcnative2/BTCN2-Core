#!/usr/bin/env python3
"""Experimental solo Stratum: login ADDRESS.worker; coinbase pays that address."""
import argparse
import asyncio
import importlib.util
import os
from pathlib import Path
import secrets
import types

spec = importlib.util.spec_from_file_location('ticket_bridge', Path(__file__).with_name('btcn2-v4-stratum-bridge.py'))
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)


class SoloSession(base.Bridge):
    def __init__(self, args, chain_lock):
        super().__init__(types.SimpleNamespace(**vars(args)))
        self.chain_lock = chain_lock
        self.address = None
        self.closed = False

    async def authorize(self, writer, params):
        if not await super().authorize(writer, params) or not isinstance(params[0], str):
            return False
        address = params[0].partition('.')[0]
        if self.address is not None:
            return address == self.address
        if len(params[0]) > 160 or not address:
            return False
        result = await asyncio.to_thread(self.rpc, 'validateaddress', address)
        if not result.get('isvalid'):
            return False
        self.address = self.args.address = address
        print(f'authorized payout={address}', flush=True)
        return True


class SoloServer:
    def __init__(self, args):
        self.args = args
        self.control = base.Bridge(args)
        self.sessions = []
        self.next_nonce = secrets.randbits(48)
        self.sequence = 0

    async def validate_startup(self):
        info = await asyncio.to_thread(self.control.rpc, 'getblockchaininfo')
        self.control.check_chain_ready(info)
        if self.args.network == 'main':
            genesis = await asyncio.to_thread(self.control.rpc, 'getblockhash', 0)
            if genesis != '0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb':
                raise RuntimeError('Unexpected BTCN2 mainnet genesis')
            peers = await asyncio.to_thread(self.control.rpc, 'getnetworkinfo')
            if peers.get('connections', 0) < 1:
                raise RuntimeError('Mainnet node has no peers')

    async def handle(self, reader, writer):
        if len(self.sessions) >= self.args.max_clients:
            writer.close()
            await writer.wait_closed()
            return
        session = SoloSession(self.args, self.control.chain_lock)
        self.sessions.append(session)
        try:
            # Bound unauthenticated sockets; active mining may run indefinitely.
            task = asyncio.create_task(session.handle(reader, writer))
            try:
                await asyncio.wait_for(asyncio.shield(task), timeout=30)
            except asyncio.TimeoutError:
                if not session.clients:
                    task.cancel()
                try:
                    await task
                except asyncio.CancelledError:
                    pass
        finally:
            session.closed = True
            self.sessions.remove(session)

    async def work_loop(self):
        while True:
            for session in list(self.sessions):
                if session.closed or not session.clients:
                    continue
                try:
                    # One shared CPU queue: connected miners receive separate tickets.
                    info = await asyncio.to_thread(self.control.rpc, 'getblockchaininfo')
                    self.control.check_chain_ready(info)
                    result = await asyncio.to_thread(self.control.rpc, 'dnacapacitymine',
                        session.address, self.args.rx_tries, 1, self.next_nonce, 'true')
                    self.next_nonce = int(result['next_rx_nonce'])
                    if result['status'] == 'work_ready' and not session.closed:
                        self.sequence += 1
                        session.sequence = self.sequence - 1
                        await session.publish(result)
                    elif result['status'] not in ('work_ready', 'budget_exhausted'):
                        raise RuntimeError(f"Unexpected work status: {result['status']}")
                except Exception as exc:
                    if 'SHA tip changed' in str(exc):
                        await session.invalidate_job('chain tip changed')
                        continue
                    await session.invalidate_job('work unavailable')
                    print(f'work error: {exc}', flush=True)
                    await asyncio.sleep(1)
            await asyncio.sleep(.1)

    async def tip_loop(self):
        while True:
            try:
                info = await asyncio.to_thread(self.control.rpc, 'getblockchaininfo')
                self.control.check_chain_ready(info)
                tip = info['bestblockhash']
                for session in list(self.sessions):
                    if session.job and session.job['parent'] != tip:
                        await session.invalidate_job('chain tip changed')
            except Exception as exc:
                for session in list(self.sessions):
                    await session.invalidate_job('node not ready')
                print(f'tip check failed: {exc}', flush=True)
            await asyncio.sleep(1)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--network', choices=('regtest', 'main'), default='regtest')
    parser.add_argument('--cli', required=True)
    parser.add_argument('--datadir', required=True)
    parser.add_argument('--rpc-port', type=int, required=True)
    parser.add_argument('--listen', default='127.0.0.1')
    parser.add_argument('--port', type=int, default=3334)
    parser.add_argument('--rx-tries', type=int, default=100)
    parser.add_argument('--share-difficulty', type=float, default=1)
    parser.add_argument('--max-clients', type=int, default=16)
    args = parser.parse_args()
    args.password = os.environ.get('BTCN2_STRATUM_PASSWORD', '')
    args.address = ''
    if not 1 <= args.max_clients <= 64 or not 1 <= args.rx_tries <= 100000:
        parser.error('max-clients must be 1..64 and rx-tries 1..100000')
    if not 0 < args.share_difficulty < float('inf'):
        parser.error('share-difficulty must be finite and positive')
    if not all(1 <= p <= 65535 for p in (args.port, args.rpc_port)):
        parser.error('ports must be 1..65535')
    if not args.password:
        parser.error('Set BTCN2_STRATUM_PASSWORD first')
    bridge = SoloServer(args)
    await bridge.validate_startup()
    server = await asyncio.start_server(bridge.handle, args.listen, args.port)
    print(f'BTCN2 solo Stratum network={args.network} listening on {args.listen}:{args.port}', flush=True)
    async with server:
        await asyncio.gather(server.serve_forever(), bridge.work_loop(), bridge.tip_loop())


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
