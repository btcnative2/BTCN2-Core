"""Linux V3 bridge readiness and publication regression tests."""
import asyncio
import importlib.util
from pathlib import Path
import sys
import time
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, patch

sys.path.insert(0, str(Path(__file__).parent))
spec = importlib.util.spec_from_file_location('btcn2_v3', Path(__file__).with_name('btcn2-v3-stratum.py'))
v3 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v3)

TIP = '0000000000f6ec2cfd4658a2c6473245168fe1b7ffcfeb06b4a36356a106d4ef'
NODE = '02' + 'a' * 64


def args():
    return SimpleNamespace(network='main', allow_stalled_chain=True, share_difficulty=1,
        name='Linux miner', address='unused', rx_tries=10, password='test')


def chain(required=False, background=0):
    return {'chain': 'main', 'blocks': 18923, 'headers': 18923, 'bestblockhash': TIP,
        'initialblockdownload': True, 'randomx_background_required': required,
        'randomx_background_height': background, 'warnings': [], 'difficulty': 67.58,
        'capacity_v3_activation_height': 18924, 'capacity_ticket_version_next': 3}


class V3LinuxTests(unittest.IsolatedAsyncioTestCase):
    def test_foreground_verification_satisfies_known_stalled_tip(self):
        bridge = v3.AsicLab(args())
        bridge.check_chain_ready(chain(False, 0))
        with self.assertRaisesRegex(RuntimeError, 'not synchronized'):
            bridge.check_chain_ready(chain(True, 0))
        bridge.check_chain_ready(chain(True, 18923))
        bad = chain(False, 0)
        bad['bestblockhash'] = '11' * 32
        with self.assertRaisesRegex(RuntimeError, 'not synchronized'):
            bridge.check_chain_ready(bad)
        bridge.args.allow_stalled_chain = False
        with self.assertRaisesRegex(RuntimeError, 'not synchronized'):
            bridge.check_chain_ready(chain(False, 0))

    async def test_same_core_node_id_signed_publication_and_tip_change(self):
        bridge = v3.AsicLab(args())
        bridge.publication_node_id = NODE
        current = chain(False, 0)
        calls = []

        def rpc(method, *params):
            calls.append((method, params))
            if method == 'setminingheartbeat':
                name, mode, running, height, parent, rx, sha = params
                return {'node_id': NODE, 'managed_publication_policy': 1,
                    'reports': [{'node_id': NODE, 'local': True, 'name': name,
                        'mode': mode, 'running': running, 'height': height,
                        'parent': parent, 'age': 0}]}
            if method == 'getblockchaininfo':
                return current
            raise AssertionError(method)

        bridge.rpc = rpc
        await bridge.publish_heartbeat(True, current)
        self.assertTrue(bridge.publication_ready)
        self.assertEqual(calls[-1][1][1:3], ('asic', True))
        self.assertEqual(calls[-1][1][-2:], (-1, -1))
        bridge.tip = TIP
        current = dict(current, bestblockhash='22' * 32, initialblockdownload=False)
        self.assertIsNone(await bridge.sync_tip_locked())
        self.assertFalse(bridge.publication_ready)
        self.assertTrue(bridge.publication_event.is_set())
        await bridge.publish_heartbeat(False, current)
        self.assertEqual(calls[-1][1][1:3], ('idle', False))
        self.assertEqual(calls[-1][1][-2:], (0, 0))

    async def test_shutdown_retries_rate_limited_idle(self):
        bridge = v3.AsicLab(args())
        bridge.publication_node_id = NODE
        bridge.publish_heartbeat = AsyncMock(side_effect=[RuntimeError('Mining heartbeat rate limited'), None])
        with patch.object(asyncio, 'sleep', new_callable=AsyncMock) as sleep:
            await bridge.shutdown_publication()
        sleep.assert_awaited_once_with(1.1)
        self.assertEqual(bridge.publish_heartbeat.await_count, 2)
        bridge.publish_heartbeat.assert_awaited_with(False)

    async def test_missing_signed_local_report_fails_closed(self):
        bridge = v3.AsicLab(args())
        bridge.publication_node_id = NODE
        bridge.rpc = lambda method, *params: {'node_id': NODE, 'managed_publication_policy': 1,
            'reports': []}
        with self.assertRaisesRegex(RuntimeError, 'local signed mining heartbeat'):
            await bridge.publish_heartbeat(True, chain(False, 0))
        self.assertFalse(bridge.publication_ready)

    async def test_heartbeat_expiry_rejects_stale_share(self):
        bridge = v3.AsicLab(args())
        bridge.publication_ready = True
        bridge.publication_last_good = time.monotonic() - v3.HEARTBEAT_GRACE - 1
        bridge.job = {'id': 'job'}
        self.assertFalse(await bridge.submit_share(['miner', 'job', '0000', '00000000', '00000000'], 0))
        self.assertEqual(bridge.last_share_error[0], 21)


if __name__ == '__main__':
    unittest.main()
