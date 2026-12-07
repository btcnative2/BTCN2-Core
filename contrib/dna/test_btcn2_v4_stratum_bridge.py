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
        server.rpc = lambda method, *args: ({'bestblockhash':'00'*32} if method=='getblockchaininfo' else submitted.append((method, args[0])))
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


    def test_cli_submitblock_string_results_and_strict_other_json(self):
        args = types.SimpleNamespace(cli='bitcoin-cli.exe', datadir='unused', rpc_port=30551)
        bridge = bridge_module.Bridge(args)
        for output, expected in [('null', None), ('duplicate\n', 'duplicate'),
                                 ('inconclusive', 'inconclusive'), ('"bad-ticket"', 'bad-ticket')]:
            with self.subTest(output=output), mock.patch.object(bridge_module.subprocess, 'run',
                    return_value=types.SimpleNamespace(returncode=0, stdout=output, stderr='')):
                self.assertEqual(bridge.rpc('submitblock', '00'), expected)
        with mock.patch.object(bridge_module.subprocess, 'run', return_value=types.SimpleNamespace(returncode=0, stdout='{}', stderr='')):
            with self.assertRaisesRegex(RuntimeError, 'Unexpected submitblock'):
                bridge.rpc('submitblock', '00')
        with mock.patch.object(bridge_module.subprocess, 'run', return_value=types.SimpleNamespace(returncode=0, stdout='duplicate', stderr='')):
            with self.assertRaises(json.JSONDecodeError):
                bridge.rpc('getblockchaininfo')

    def work_fixture(self):
        coinbase = b'offline-ticketed-coinbase'
        root = bridge_module.sha256d(coinbase)
        header = struct.pack('<I', 4) + bytes(32) + root + struct.pack('<III', 1795000000, 0x207fffff, 0)
        result = {'block_hex':(header+b'\x01'+coinbase).hex(), 'coinbase_hex':coinbase.hex(),
                  'txids':[root[::-1].hex()], 'height':1, 'ticket_nonce':4}
        bridge = bridge_module.Bridge(types.SimpleNamespace(share_difficulty=1e-10))
        return bridge, result, header

    async def test_concurrent_winners_submit_only_once_and_clear_job(self):
        bridge, result, header = self.work_fixture()
        submissions = []
        def rpc(method, *params):
            if method == 'getblockchaininfo':
                return {'bestblockhash':'00'*32}
            self.assertEqual(method,'submitblock')
            submissions.append(params[0])
            return None
        bridge.rpc = rpc
        await bridge.publish(result)
        job = bridge.job
        nonces = [n for n in range(100) if int.from_bytes(bridge_module.sha256d(header[:76]+struct.pack('<I',n)),'little') <= job['network_target']][:3]
        self.assertEqual(len(nonces),3)
        args = [['miner',job['id'],'',f'{1795000000:08x}',f'{n:08x}'] for n in nonces]
        outcomes = await asyncio.gather(*(bridge.submit(p) for p in args))
        self.assertEqual(outcomes.count(True),1)
        self.assertEqual(len(submissions),1)
        self.assertIsNone(bridge.job)
        self.assertFalse(await bridge.submit(args[0]))

    async def test_pause_is_sent_before_slow_node_verification(self):
        bridge, result, header = self.work_fixture()
        packets = []
        phase = [False]
        class Writer:
            def write(self, data): packets.append(json.loads(data))
            async def drain(self): pass
        writer = Writer()
        bridge.clients.add(writer);bridge.cancel_clients.add(writer)
        def rpc(method, *params):
            if phase[0]:
                self.assertTrue(any(p.get('method')=='btcn2.job_invalidated' for p in packets))
            return {'bestblockhash':'00'*32} if method=='getblockchaininfo' else None
        bridge.rpc=rpc
        await bridge.publish(result)
        job=bridge.job
        packets.clear();phase[0]=True
        nonce=next(n for n in range(100) if int.from_bytes(bridge_module.sha256d(header[:76]+struct.pack('<I',n)),'little')<=job['network_target'])
        self.assertTrue(await bridge.submit(['miner',job['id'],'',f'{1795000000:08x}',f'{nonce:08x}']))
        self.assertIsNone(bridge.job)

    async def test_external_tip_cancels_and_discards_inflight_work(self):
        bridge, result, _ = self.work_fixture()
        tip = ['00'*32]
        bridge.rpc = lambda method,*args: {'bestblockhash':tip[0]}
        self.assertTrue(await bridge.publish(result))
        old_id = bridge.job['id']
        tip[0] = '11'*32
        async with bridge.chain_lock:
            await bridge.sync_tip_locked()
        self.assertIsNone(bridge.job)
        self.assertFalse(await bridge.publish(result))
        self.assertEqual(bridge.sequence,1)
        self.assertFalse(await bridge.submit(['miner',old_id,'','00000000','00000000']))

    async def test_rejected_block_is_not_reported_as_accepted(self):
        bridge, result, header = self.work_fixture()
        bridge.rpc = lambda method,*args: {'bestblockhash':'00'*32} if method=='getblockchaininfo' else 'inconclusive'
        await bridge.publish(result)
        job = bridge.job
        nonce = next(n for n in range(100) if int.from_bytes(bridge_module.sha256d(header[:76]+struct.pack('<I',n)),'little') <= job['network_target'])
        self.assertFalse(await bridge.submit(['miner',job['id'],'',f'{1795000000:08x}',f'{nonce:08x}']))

    async def test_opt_in_job_cancel_and_stale_error_code(self):
        bridge = bridge_module.Bridge(types.SimpleNamespace(password='test-only', share_difficulty=1))
        bridge.job = {'id':'old','header':bytes(80),'coinbase_hex':'00','branches':[],'time_base':0,'network_target':1,'parent':'00'*32}
        server = await asyncio.start_server(bridge.handle,'127.0.0.1',0)
        reader,writer = await asyncio.open_connection('127.0.0.1',server.sockets[0].getsockname()[1])
        async def exchange(identifier,method,params):
            writer.write((json.dumps({'id':identifier,'method':method,'params':params})+'\n').encode())
            await writer.drain()
            return json.loads(await asyncio.wait_for(reader.readline(),2))
        try:
            config = await exchange(0,'mining.configure',[['btcn2-job-invalidation','version-rolling'],{}])
            self.assertEqual(config['result'],{'btcn2-job-invalidation':True,'version-rolling':False})
            self.assertTrue((await exchange(2,'mining.authorize',['worker','test-only']))['result'])
            self.assertEqual(json.loads(await reader.readline())['method'],'mining.notify')
            await bridge.invalidate_job('unit-test tip change')
            cancel = json.loads(await reader.readline())
            self.assertEqual(cancel['method'],'btcn2.job_invalidated')
            self.assertEqual(cancel['params'][0],'old')
            rejected = await exchange(3,'mining.submit',['worker','old','','00000000','00000000'])
            self.assertFalse(rejected['result'])
            self.assertEqual(rejected['error'][0],21)
            writer.write(b'not-json\n');await writer.drain()
            self.assertEqual(json.loads(await reader.readline())['error'][0],20)
        finally:
            writer.close();await writer.wait_closed()
            server.close();await server.wait_closed()


    def test_mainnet_cli_flags_and_raw_genesis_hash(self):
        args=types.SimpleNamespace(cli='bitcoin-cli.exe',datadir='unused',rpc_port=19531,network='main')
        bridge=bridge_module.Bridge(args)
        with mock.patch.object(bridge_module.subprocess,'run',return_value=types.SimpleNamespace(returncode=0,stdout='ab'*32+'\n',stderr='')) as run:
            self.assertEqual(bridge.rpc('getblockhash',0),'ab'*32)
            command=run.call_args.args[0]
            self.assertIn('-chain=main',command)
            self.assertIn('-dnaprivatetestnet=0',command)
            self.assertNotIn('-regtest',command)

    async def test_mainnet_startup_guard(self):
        ready={'chain':'main','blocks':123,'headers':123,'initialblockdownload':False,
               'randomx_background_required':True,'randomx_background_height':123,'warnings':[]}
        expected='0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb'
        async def check(overrides=None,genesis=expected,peers=1,valid=True):
            args=types.SimpleNamespace(network='main',address='test-payout')
            bridge=bridge_module.Bridge(args)
            info={**ready,**(overrides or {})}
            calls=[]
            def rpc(method,*params):
                calls.append(method)
                return {'getblockchaininfo':info,'getblockhash':genesis,
                        'getnetworkinfo':{'connections':peers},'validateaddress':{'isvalid':valid}}[method]
            bridge.rpc=rpc
            result=await bridge.validate_startup()
            self.assertNotIn('dnacapacitymine',calls)
            self.assertNotIn('submitblock',calls)
            return result
        self.assertEqual((await check())['chain'],'main')
        for overrides,genesis,peers,valid in [
                ({'chain':'regtest'},expected,1,True),
                ({'initialblockdownload':True},expected,1,True),
                ({'headers':124},expected,1,True),
                ({'randomx_background_height':122},expected,1,True),
                ({'warnings':['test warning']},expected,1,True),
                ({},'00'*32,1,True),({},expected,0,True),({},expected,1,False)]:
            with self.subTest(overrides=overrides,genesis=genesis,peers=peers,valid=valid):
                with self.assertRaises(RuntimeError): await check(overrides,genesis,peers,valid)

    async def test_mainnet_old_rpc_audit_fields_are_checked(self):
        bridge=bridge_module.Bridge(types.SimpleNamespace(network='main'))
        info={'chain':'main','blocks':100,'headers':100,'initialblockdownload':False,
              'randomx_header_checkpoint_height':90,'randomx_background_height':99,'warnings':[]}
        with self.assertRaisesRegex(RuntimeError,'provisional'): bridge.check_chain_ready(info)
        info['randomx_background_height']=100
        bridge.check_chain_ready(info)


    async def test_valid_block_not_lost_to_stricter_pool_share_target(self):
        bridge,result,header=self.work_fixture()
        bridge.args.share_difficulty=1
        bridge.rpc=lambda method,*args: {'bestblockhash':'00'*32} if method=='getblockchaininfo' else None
        await bridge.publish(result)
        job=bridge.job
        nonce=next(n for n in range(100) if (0xffff<<208)<int.from_bytes(bridge_module.sha256d(header[:76]+struct.pack('<I',n)),'little')<=job['network_target'])
        self.assertTrue(await bridge.submit(['miner',job['id'],'',f'{1795000000:08x}',f'{nonce:08x}']))


if __name__ == '__main__':
    unittest.main()
