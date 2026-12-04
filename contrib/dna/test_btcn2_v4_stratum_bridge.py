"""Offline checks for the V4 Stratum ticket/header boundary."""
import asyncio
import importlib.util
import json
from pathlib import Path
import struct
import types
import unittest
from unittest import mock

spec = importlib.util.spec_from_file_location(
    'btcn2_bridge', Path(__file__).with_name('btcn2-v4-stratum-bridge.py'))
bridge_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bridge_module)
ui_spec = importlib.util.spec_from_file_location(
    'btcn2_ui', Path(__file__).with_name('btcn2-v4-stratum-ui.py'))
ui_module = importlib.util.module_from_spec(ui_spec)
ui_spec.loader.exec_module(ui_module)


class BridgeTests(unittest.IsolatedAsyncioTestCase):
    def test_cli_empty_success_is_null_only_for_submitblock(self):
        args = types.SimpleNamespace(cli='bitcoin-cli.exe', datadir='unused', rpc_port=30551)
        bridge = bridge_module.Bridge(args)
        with mock.patch.object(bridge_module.subprocess, 'run', return_value=types.SimpleNamespace(returncode=0, stdout='', stderr='')):
            self.assertIsNone(bridge.rpc('submitblock', '00'))
            with self.assertRaises(json.JSONDecodeError):
                bridge.rpc('getblockchaininfo')

    async def test_gui_command_keeps_password_out_of_arguments(self):
        values = {'cli': str(Path(__file__)), 'datadir': str(Path(__file__).parent),
                  'address': 'raw(51)', 'rpc_port': '30651', 'listen': '192.168.1.5',
                  'port': '3333', 'rx_tries': '100', 'share_difficulty': '1',
                  'password': 'secret-for-test'}
        argv, env = ui_module.build_command(values)
        self.assertNotIn('secret-for-test', ' '.join(argv))
        self.assertEqual(env['BTCN2_STRATUM_PASSWORD'], 'secret-for-test')
        values['password'] = ''
        with self.assertRaises(ValueError):
            ui_module.build_command(values)

    async def test_subscribe_authorize_and_job(self):
        args = types.SimpleNamespace(share_difficulty=1000.0, password='test-secret')
        bridge = bridge_module.Bridge(args)
        bridge.job = {'id': '00000001', 'header': bytes(80), 'coinbase_hex': '00',
                      'branches': [], 'time_base': 0, 'network_target': 1}
        server = await asyncio.start_server(bridge.handle, '127.0.0.1', 0)
        try:
            reader, writer = await asyncio.open_connection('127.0.0.1', server.sockets[0].getsockname()[1])
            async def exchange(request):
                writer.write((json.dumps(request) + '\n').encode())
                await writer.drain()
                return json.loads(await reader.readline())
            subscribed = await exchange({'id': 1, 'method': 'mining.subscribe', 'params': []})
            self.assertEqual(subscribed['result'][2], 0)
            self.assertEqual(json.loads(await reader.readline())['method'], 'mining.set_difficulty')
            denied = await exchange({'id': 2, 'method': 'mining.authorize', 'params': ['miner', 'wrong']})
            self.assertFalse(denied['result'])
            accepted = await exchange({'id': 3, 'method': 'mining.authorize', 'params': ['miner', 'test-secret']})
            self.assertTrue(accepted['result'])
            job = json.loads(await reader.readline())
            self.assertEqual(job['method'], 'mining.notify')
            self.assertEqual(job['params'][0], '00000001')
            writer.close()
            await writer.wait_closed()
        finally:
            server.close()
            await server.wait_closed()

    async def test_immutable_ticket_job_and_valid_block_submission(self):
        coinbase = b'coinbase-for-offline-test'
        second = b'second-transaction'
        txids = [bridge_module.sha256d(tx)[::-1].hex() for tx in (coinbase, second)]
        branch = bridge_module.branches(txids)
        root = bridge_module.merkle_root(coinbase.hex(), branch)
        self.assertEqual(root, bridge_module.sha256d(
            bridge_module.sha256d(coinbase) + bridge_module.sha256d(second)))
        ntime = 1795000000
        bits = 0x207fffff
        header = (struct.pack('<I', 4) + bytes(32) + root +
                  struct.pack('<III', ntime, bits, 0))
        raw = header + b'\x02' + coinbase + second
        args = types.SimpleNamespace(share_difficulty=1e-10)
        server = bridge_module.Bridge(args)
        submitted = []
        server.rpc = lambda method, blockhex: submitted.append((method, blockhex))
        await server.publish({'block_hex': raw.hex(), 'coinbase_hex': coinbase.hex(),
                              'txids': txids, 'height': 1, 'ticket_nonce': 4})
        job_id = server.job['id']
        self.assertFalse(await server.submit(['miner', job_id, '01', f'{ntime:08x}', '00000000']))
        self.assertFalse(await server.submit(['miner', job_id, '', f'{ntime + 16:08x}', '00000000']))
        for nonce in range(100):
            candidate = bytearray(header)
            candidate[76:80] = struct.pack('<I', nonce)
            if int.from_bytes(bridge_module.sha256d(candidate), 'little') <= server.job['network_target']:
                break
        self.assertTrue(await server.submit(['miner', job_id, '', f'{ntime:08x}', f'{nonce:08x}']))
        self.assertEqual(len(submitted), 1)
        self.assertEqual(submitted[0][0], 'submitblock')
        self.assertFalse(await server.submit(['miner', job_id, '', f'{ntime:08x}', f'{nonce:08x}']))


if __name__ == '__main__':
    unittest.main()
