#!/usr/bin/env python3
"""Exercise parallel RandomX ticket search through a real regtest node."""

import hashlib
import struct

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class HybridRXTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.extra_args = [['-dnarequirecapacityticket=1', '-dnaasiclab=1']]

    def run_test(self):
        node = self.nodes[0]
        node.createwallet('hybrid_test')
        address = node.get_wallet_rpc('hybrid_test').getnewaddress()
        assert_raises_rpc_error(-8, 'Parallel RX requires', node.dnacapacitymine,
                                address, 32, 1, 0, False, 2)
        assert_raises_rpc_error(-8, 'Parallel RX requires', node.dnacapacitymine,
                                address, 33, 1, 0, True, 2)
        assert_raises_rpc_error(-8, 'Parallel RX requires', node.dnacapacitymine,
                                address, 32, 1, 0, True, 33)

        cursor = 0
        found = None
        for threads in (1, 2, 4, 2, 1, 4, 2, 4):
            response = node.dnacapacitymine(address, 32, 1, cursor, True, threads)
            if threads > 1:
                assert_equal(response['rx_attempts'], 32)
            assert 0 < response['rx_attempts'] <= 32
            assert_equal(response['next_rx_nonce'], cursor + response['rx_attempts'])
            assert_equal(response['ticket_version'], 3)
            cursor = response['next_rx_nonce']
            if response['status'] == 'work_ready':
                assert response['ticket_nonce'] < cursor
                assert response['block_hex']
                found = response
                break
            assert_equal(response['status'], 'budget_exhausted')
        assert found is not None, 'No ticket found in 256 RandomX tries'

        raw = bytes.fromhex(found['block_hex'])
        bits = struct.unpack_from('<I', raw, 72)[0]
        target = (bits & 0xffffff) * (1 << (8 * ((bits >> 24) - 3)))
        accepted = False
        for nonce in range(10000):
            candidate = bytearray(raw)
            struct.pack_into('<I', candidate, 76, nonce)
            digest = hashlib.sha256(hashlib.sha256(candidate[:80]).digest()).digest()
            if int.from_bytes(digest, 'little') <= target:
                assert_equal(node.submitblock(candidate.hex()), None)
                assert_equal(node.getblockcount(), 1)
                accepted = True
                break
        assert accepted, 'Regtest SHA target not met in 10000 tries'


if __name__ == '__main__':
    HybridRXTest(__file__).main()
