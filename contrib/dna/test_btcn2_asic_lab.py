"""Protocol boundaries for the regtest ASIC laboratory."""
import asyncio
import importlib.util
import json
from pathlib import Path
import struct
import types
import unittest

spec = importlib.util.spec_from_file_location('asic_lab', Path(__file__).with_name('btcn2-asic-lab.py'))
lab = importlib.util.module_from_spec(spec)
spec.loader.exec_module(lab)


class LabTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.bridge = lab.AsicLab(types.SimpleNamespace(network='regtest', password='test', share_difficulty=1))
        self.submitted = []
        def rpc(method, *params):
            if method == 'getblockchaininfo':
                return {'chain': 'regtest', 'asic_ticket_lab': True, 'bestblockhash': '01' * 32}
            if method == 'submitblock':
                self.submitted.append(bytes.fromhex(params[0]))
                return None
            raise AssertionError(method)
        self.bridge.rpc = rpc
        script = b'\x51\x0a' + bytes(10)
        self.cb = (struct.pack('<I', 2) + b'\x01' + bytes(32) + b'\xff' * 4 + bytes([len(script)]) + script +
                   b'\xff' * 4 + b'\x01' + struct.pack('<q', 5000000000) + b'\x01\x51' + bytes(4))
        header = (struct.pack('<I', 0x20000000) + b'\x01' * 32 + lab.base.sha256d(self.cb) +
                  struct.pack('<III', 1795000001, 0x207fffff, 0))
        self.result = {'block_hex': (header + b'\x01' + self.cb).hex(), 'coinbase_hex': self.cb.hex(),
                       'txids': [lab.base.sha256d(self.cb)[::-1].hex()], 'height': 1, 'ticket_nonce': 1, 'ticket_version': 3}
        await self.bridge.publish(self.result)

    def test_mainnet_and_old_node_refused(self):
        for info in ({'chain': 'main', 'asic_ticket_lab': True}, {'chain': 'regtest'}):
            with self.assertRaises(RuntimeError):
                self.bridge.check_chain_ready(info)

    async def test_easy_regtest_share_target_does_not_exceed_network_difficulty(self):
        await self.bridge.validate_startup()
        target = (0xffff << 208) / self.bridge.args.share_difficulty
        self.assertGreater(target, 0x7fffff << 232)
        self.assertLessEqual(target, (1 << 256) - 1)

    async def test_legacy_ticket_refused(self):
        with self.assertRaises(RuntimeError):
            await self.bridge.publish(dict(self.result, ticket_version=1))

    def test_notify_reconstructs_exact_coinbase(self):
        params = self.bridge.notification()['params']
        assembled = bytes.fromhex(params[2] + lab.EXTRANONCE1 + '0000' + params[3])
        self.assertEqual(assembled, self.cb)
        with self.assertRaises(ValueError):
            lab.extranonce_offset(self.cb[:50], 0)

    def test_keep_current_job_until_window_nears_expiry(self):
        start = self.bridge.job['time_base']
        self.assertFalse(self.bridge.needs_work(start + 1))
        self.assertFalse(self.bridge.needs_work(start + 11))
        self.assertTrue(self.bridge.needs_work(start + 12))
        self.bridge.job = None
        self.assertTrue(self.bridge.needs_work(start + 1))

    async def test_stale_share_has_standard_error_code(self):
        self.assertFalse(await self.bridge.submit_share(['worker', 'old', '0000', '00000000', '00000000'], lab.MASK))
        self.assertEqual(self.bridge.last_share_error[0], 21)
        self.assertEqual(self.bridge.share_stats['stale'], 1)

    async def test_version_extranonce_rebuild_and_submit(self):
        job = self.bridge.job
        mask = lab.MASK
        cb = bytearray(self.cb)
        cb[job['extra_offset']:job['extra_offset'] + 2] = b'\x12\x34'
        header = bytearray(job['header'])
        header[68:72] = (job['time_base'] + 2).to_bytes(4, 'little')
        header[:4] = struct.pack('<I', 0x20000000 | mask)
        header[36:68] = lab.base.sha256d(cb)
        for nonce in range(1000):
            header[76:80] = struct.pack('<I', nonce)
            if int.from_bytes(lab.base.sha256d(header), 'little') <= job['network_target']:
                break
        else:
            self.fail('Could not solve easy fixture')
        params = ['worker', job['id'], '1234', header[68:72][::-1].hex(), f'{nonce:08x}', f'{mask:08x}']
        self.assertTrue(await self.bridge.submit_share(params, mask))
        self.assertEqual(self.submitted, [bytes(header) + b'\x01' + cb])
        self.assertFalse(await self.bridge.submit_share(params, mask))

    async def test_rejects_outside_mask_time_and_field_sizes(self):
        job = self.bridge.job
        params = ['worker', job['id'], '0000', job['header'][68:72][::-1].hex(), '00000000', '00000001']
        self.assertFalse(await self.bridge.submit_share(params, lab.MASK))
        params[-1] = '00000000'
        params[3] = '00000000'
        self.assertFalse(await self.bridge.submit_share(params, lab.MASK))
        params[2] = '00'
        with self.assertRaises(ValueError):
            await self.bridge.submit_share(params, lab.MASK)
        self.assertFalse(self.submitted)

    async def test_stock_handshake_and_single_device(self):
        server = await asyncio.start_server(self.bridge.handle, '127.0.0.1', 0)
        readers_writers = []
        async def request(reader, writer, ident, method, params):
            writer.write((json.dumps({'id': ident, 'method': method, 'params': params}) + '\n').encode())
            await writer.drain()
            while True:
                response = json.loads(await asyncio.wait_for(reader.readline(), 3))
                if response.get('id') == ident:
                    return response['result']
        try:
            for _ in range(2):
                readers_writers.append(await asyncio.open_connection('127.0.0.1', server.sockets[0].getsockname()[1]))
            r, w = readers_writers[0]
            result = await request(r, w, 1, 'mining.configure', [['version-rolling'],
                {'version-rolling.mask': '1fffe000', 'version-rolling.min-bit-count': 16}])
            self.assertEqual(result, {'version-rolling': True, 'version-rolling.mask': '1fffe000'})
            subscribe = await request(r, w, 2, 'mining.subscribe', ['Antminer laboratory simulator'])
            self.assertEqual(subscribe[1:], [lab.EXTRANONCE1, 2])
            self.assertFalse(await request(r, w, 3, 'mining.authorize', ['worker', 'wrong']))
            self.assertTrue(await request(r, w, 4, 'mining.authorize', ['worker', 'test']))
            w.write((json.dumps({'id': 5, 'method': 'mining.submit', 'params': ['worker', 'old', '0000', '00000000', '00000000']}) + '\n').encode())
            await w.drain()
            while True:
                reply = json.loads(await asyncio.wait_for(r.readline(), 3))
                if reply.get('id') == 5:
                    break
            self.assertEqual(reply['error'][0], 21)
            r2, w2 = readers_writers[1]
            self.assertFalse(await request(r2, w2, 1, 'mining.authorize', ['other', 'test']))
        finally:
            for _, w in readers_writers:
                w.close()
                await w.wait_closed()
            server.close()
            await server.wait_closed()


if __name__ == '__main__':
    unittest.main()
