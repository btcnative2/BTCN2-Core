#!/usr/bin/env python3
"""A fully verified but old tip must still relay pending transactions."""

import time

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal


class StalledTxRelayTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        sender, receiver = self.nodes
        sender.setmocktime(int(time.time()) - 2 * 24 * 60 * 60)
        self.generate(sender, 101)
        sender.setmocktime(0)
        address = receiver.getnewaddress()

        self.restart_node(0)
        self.restart_node(1)
        self.connect_nodes(0, 1)
        self.sync_blocks()
        assert_equal(sender.getblockchaininfo()["initialblockdownload"], True)
        assert_equal(receiver.getblockchaininfo()["initialblockdownload"], True)
        assert_equal(sender.getbestblockhash(), receiver.getbestblockhash())

        txid = sender.sendtoaddress(address, 1)
        self.wait_until(lambda: txid in receiver.getrawmempool(), timeout=120)
        assert_equal(receiver.gettransaction(txid)["confirmations"], 0)
        assert_equal(receiver.getbalances()["mine"]["untrusted_pending"], 1)


if __name__ == '__main__':
    StalledTxRelayTest(__file__).main()
