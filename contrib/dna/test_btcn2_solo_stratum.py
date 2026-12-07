"""Solo payout isolation checks, without a live node."""
import asyncio
import importlib.util
from pathlib import Path
import struct
import types
import unittest
from unittest.mock import AsyncMock

spec = importlib.util.spec_from_file_location('solo', Path(__file__).with_name('btcn2-solo-stratum.py'))
solo = importlib.util.module_from_spec(spec)
spec.loader.exec_module(solo)


def args():
    return types.SimpleNamespace(network='regtest', address='', password='test-only',
        share_difficulty=1e-10, rx_tries=1, max_clients=2)


def work(address):
    coinbase = address.encode()
    header = struct.pack('<I', 4) + bytes(32) + solo.base.sha256d(coinbase) + struct.pack('<III', 1795000000, 0x207fffff, 0)
    return {'block_hex': (header + coinbase).hex(), 'coinbase_hex': coinbase.hex(),
        'txids': [solo.base.sha256d(coinbase)[::-1].hex()], 'height': 1, 'ticket_nonce': 1}


class SoloTests(unittest.IsolatedAsyncioTestCase):
    async def test_mainnet_startup_rejects_wrong_chain_genesis_and_missing_peers(self):
        options = args()
        options.network = 'main'
        server = solo.SoloServer(options)
        info = dict(chain='main', blocks=10, headers=10, initialblockdownload=False,
            randomx_header_checkpoint_height=-1, warnings=[])
        genesis = '0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb'
        replies = {'getblockchaininfo':info, 'getblockhash':genesis, 'getnetworkinfo':{'connections':1}}
        server.control.rpc = lambda method, *p: replies[method]
        await server.validate_startup()
        for method, replacement in [('getblockchaininfo',dict(info, chain='regtest')),
                                    ('getblockchaininfo',dict(info, initialblockdownload=True)),
                                    ('getblockhash','00'*32), ('getnetworkinfo',{'connections':0})]:
            previous = replies[method]
            replies[method] = replacement
            with self.assertRaises(RuntimeError):
                await server.validate_startup()
            replies[method] = previous

    async def test_auth_checks_password_address_and_reauth(self):
        s = solo.SoloSession(args(), asyncio.Lock())
        calls = []
        s.rpc = lambda method, address: calls.append(address) or {'isvalid': address == 'walletA'}
        self.assertFalse(await s.authorize(None, ['walletA.rig', 'wrong']))
        self.assertEqual(calls, [])
        self.assertFalse(await s.authorize(None, ['invalid.rig', 'test-only']))
        self.assertTrue(await s.authorize(None, ['walletA.rig', 'test-only']))
        self.assertEqual(s.args.address, 'walletA')
        self.assertFalse(await s.authorize(None, ['walletB.rig', 'test-only']))
        self.assertEqual(s.args.address, 'walletA')

    async def test_two_wallet_jobs_are_isolated_and_cross_submit_denied(self):
        lock = asyncio.Lock()
        a, b = (solo.SoloSession(args(), lock) for _ in range(2))
        submitted = []
        for s in (a, b):
            s.rpc = lambda method, *p: {'bestblockhash': '00'*32} if method == 'getblockchaininfo' else submitted.append(p[0])
        a.sequence = 0
        b.sequence = 1
        await a.publish(work('walletA'))
        await b.publish(work('walletB'))
        self.assertNotEqual(a.job['id'], b.job['id'])
        self.assertNotEqual(a.job['coinbase_hex'], b.job['coinbase_hex'])
        self.assertIs(a.chain_lock, b.chain_lock)
        job = a.job
        nonce = next(n for n in range(100) if int.from_bytes(solo.base.sha256d(job['header'][:76]+struct.pack('<I', n)), 'little') <= job['network_target'])
        params = ['walletA.rig', job['id'], '', f'{1795000000:08x}', f'{nonce:08x}']
        self.assertFalse(await b.submit(params))
        self.assertEqual(submitted, [])
        self.assertTrue(await a.submit(params))
        self.assertEqual(bytes.fromhex(submitted[0])[80:], b'walletA')

    async def test_scheduler_uses_each_wallet_and_disjoint_ticket_nonce_ranges(self):
        server = solo.SoloServer(args())
        sessions = [solo.SoloSession(args(), server.control.chain_lock) for _ in range(2)]
        calls = []
        for index, session in enumerate(sessions):
            session.address = f'wallet{index}'
            session.clients.add(None)
            session.publish = AsyncMock(return_value=True)
        server.sessions = sessions
        def rpc(method, *p):
            if method == 'getblockchaininfo':
                return {'chain': 'regtest', 'bestblockhash': '00'*32}
            calls.append(p)
            if len(calls) == 2:
                for session in sessions:
                    session.closed = True
            return dict(work(p[0]), status='work_ready', next_rx_nonce=p[3]+7)
        server.control.rpc = rpc
        task = asyncio.create_task(server.work_loop())
        for _ in range(100):
            if len(calls) >= 2:
                break
            await asyncio.sleep(.01)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await task
        self.assertEqual([p[0] for p in calls], ['wallet0', 'wallet1'])
        self.assertEqual(calls[1][3], calls[0][3]+7)

    async def test_client_limit_rejects_connection_without_creating_work(self):
        server = solo.SoloServer(args())
        server.sessions = [object(), object()]
        writer = types.SimpleNamespace(close=lambda: None, wait_closed=AsyncMock())
        await server.handle(None, writer)
        writer.wait_closed.assert_awaited_once()
        self.assertEqual(len(server.sessions), 2)

    async def test_tip_change_cancels_all_sessions(self):
        server = solo.SoloServer(args())
        s = solo.SoloSession(args(), server.control.chain_lock)
        s.job = {'parent': 'old'}
        s.invalidate_job = AsyncMock()
        server.sessions = [s]
        server.control.rpc = lambda *p: {'chain':'regtest', 'bestblockhash':'new'}
        task = asyncio.create_task(server.tip_loop())
        for _ in range(100):
            if s.invalidate_job.called:
                break
            await asyncio.sleep(.01)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await task
        s.invalidate_job.assert_awaited_once_with('chain tip changed')


if __name__ == '__main__':
    unittest.main()
