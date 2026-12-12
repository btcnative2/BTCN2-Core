#!/usr/bin/env python3
"""A Community node must remain connected to an unmodified V4.2.0 peer."""
import os
import time

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class CommunityCompatibilityTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        self.extra_args = [[], ['-rpcdoccheck=0']]

    def setup_network(self):
        self.add_nodes(self.num_nodes, self.extra_args)
        old_daemon = os.environ['BTCN2_V420_DAEMON']
        assert os.path.isfile(old_daemon)
        self.nodes[1].args[0] = old_daemon
        self.start_nodes()
        self.connect_nodes(0, 1)

    def run_test(self):
        preview, old = self.nodes
        assert_equal(preview.getblockchaininfo()['bestblockhash'], old.getblockchaininfo()['bestblockhash'])
        assert_raises_rpc_error(-32601, 'Method not found', old.getcommunityinfo)
        preview.setcommunityenabled(True)
        preview.sendcommunitymessage('Preview to old peer')
        time.sleep(5)
        self.wait_until(lambda: preview.getconnectioncount() == 1 and old.getconnectioncount() == 1, timeout=30)
        assert_equal(preview.getcommunityinfo()['compatible_peers'], 0)
        assert_equal(preview.getblockchaininfo()['bestblockhash'], old.getblockchaininfo()['bestblockhash'])


if __name__ == '__main__':
    CommunityCompatibilityTest(__file__).main()
