#!/usr/bin/env python3
"""A live same-height reorg must discard Hybrid work for the old parent."""

import hashlib
import os
from pathlib import Path
import struct
import sys
import threading
from unittest.mock import patch

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, rpc_port


def solve(raw):
    bits = struct.unpack_from('<I', raw, 72)[0]
    target = (bits & 0xffffff) * (1 << (8 * ((bits >> 24) - 3)))
    for nonce in range(10000):
        candidate = bytearray(raw)
        struct.pack_into('<I', candidate, 76, nonce)
        digest = hashlib.sha256(hashlib.sha256(candidate[:80]).digest()).digest()
        if int.from_bytes(digest, 'little') <= target:
            return nonce, bytes(candidate)
    raise AssertionError('Easy regtest SHA target was not met')


class HybridReorgTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.extra_args = [['-dnarequirecapacityticket=1', '-dnaasiclab=1']]

    def run_test(self):
        sys.path.insert(0, os.environ['BTCN2_WEB_SOURCE'])
        import hybrid_cpu
        import server

        node = self.nodes[0]
        node.createwallet('hybrid_reorg')
        wallet = node.get_wallet_rpc('hybrid_reorg')
        address_a, address_b = wallet.getnewaddress(), wallet.getnewaddress()

        def mine(address, cursor):
            for _ in range(20):
                result = node.dnacapacitymine(address, 32, 1, cursor, True, 2)
                cursor = result['next_rx_nonce']
                if result['status'] == 'work_ready':
                    _, block = solve(bytes.fromhex(result['block_hex']))
                    assert_equal(node.submitblock(block.hex()), None)
                    return node.getbestblockhash()
            raise AssertionError('No regtest ticket in 640 tries')

        old_tip = mine(address_a, 0)
        assert_equal(node.getblockcount(), 1)
        server.configure_rpc(rpc_port(node.index), Path(node.datadir_path) / node.chain / '.cookie')
        submitted = []
        tips = []

        def rpc(method, *args):
            if method == 'submitblock':
                submitted.append(bytes.fromhex(args[0])[4:36][::-1].hex())
            return server.rpc(method, *args, timeout=180)

        class Engine:
            scans = 0
            def __init__(self, threads):
                assert_equal(threads, 1)
            def __enter__(self):
                return self
            def __exit__(self, *args):
                pass
            def scan(self, block, target, pos, count, stop):
                parent = block[4:36][::-1].hex()
                tips.append(parent)
                Engine.scans += 1
                if Engine.scans == 1:
                    assert_equal(parent, old_tip)
                    node.invalidateblock(old_tip)
                    new_tip = mine(address_b, 100000)
                    assert new_tip != old_tip
                    assert_equal(node.getblockcount(), 1)
                nonce, _ = solve(block)
                return nonce, 1

        stop = threading.Event()
        blocks = [0]
        def update(**values):
            blocks[0] += values.get('blocks', 0)
            if blocks[0]:
                stop.set()
        timer = threading.Timer(90, stop.set)
        timer.start()
        try:
            with patch.object(hybrid_cpu, 'ParallelSHA', Engine):
                hybrid_cpu.run(rpc, lambda: rpc('getblockchaininfo'), address_a,
                               stop, update, lambda _: None, lambda: (1, 1, False),
                               lambda *_: None, lambda *_: None)
        finally:
            timer.cancel()
        assert_equal(blocks[0], 1)
        assert_equal(len(submitted), 1)
        assert_equal(submitted[0], tips[-1])
        assert submitted[0] != old_tip
        assert_equal(node.getblockcount(), 2)
        self.log.info('Discarded old parent %s; accepted new parent %s', old_tip, submitted[0])


if __name__ == '__main__':
    HybridReorgTest(__file__).main()
