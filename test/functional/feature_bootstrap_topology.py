#!/usr/bin/env python3
# Copyright (c) 2026 The BTC Native2 developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""Test decentralized invite topology and recovery without the origin node."""

from test_framework.test_framework import BitcoinTestFramework
from test_framework.test_node import ErrorMatch
from test_framework.util import assert_equal, p2p_port


class BootstrapTopologyTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 4
        self.setup_clean_chain = True
        self.extra_args = [["-dnsseed=0", "-discover=0", "-listen=1"] for _ in range(self.num_nodes)]

    def setup_network(self):
        self.setup_nodes()

    def endpoint(self, node_index):
        return f"127.0.0.1:{p2p_port(node_index)}"

    def invite(self, node_index):
        return self.nodes[node_index].createbootstrapinvite([self.endpoint(node_index)], 3600, True)["invite"]

    def wait_connected(self, source, destination):
        endpoint = self.endpoint(destination)
        self.wait_until(lambda: any(peer["addr"] == endpoint for peer in self.nodes[source].getpeerinfo()))

    def run_test(self):
        self.log.info("A starts without a developer bootstrap source")
        assert_equal(self.nodes[0].getnetworkdiscoveryinfo()["state"], "DISCOVERING")

        self.log.info("B joins A, then C joins through B")
        self.nodes[1].importbootstrapinvite(self.invite(0), True)
        self.wait_connected(1, 0)
        self.nodes[2].importbootstrapinvite(self.invite(1), True)
        self.wait_connected(2, 1)

        self.log.info("A goes offline while B and C remain connected")
        self.stop_node(0)
        self.wait_connected(2, 1)

        self.log.info("D joins through C without the origin node")
        self.nodes[3].importbootstrapinvite(self.invite(2), True)
        self.wait_connected(3, 2)

        self.log.info("B, C, and D recover their persisted topology after restart")
        for node_index in (1, 2, 3):
            self.restart_node(node_index, self.extra_args[node_index])
        self.wait_connected(2, 1)
        self.wait_connected(3, 2)
        assert_equal([node.getblockcount() for node in self.nodes[1:]], [0, 0, 0])

        self.log.info("A corrupt peer cache is rejected without resetting chain data or settings")
        self.stop_node(3)
        peers_dat = self.nodes[3].chain_path / "peers.dat"
        peers_dat.write_bytes(b"corrupt peer cache")
        self.nodes[3].assert_start_raises_init_error(
            expected_msg="Error: Invalid or corrupt peers.dat",
            match=ErrorMatch.PARTIAL_REGEX,
        )
        peers_dat.replace(peers_dat.with_suffix(".dat.corrupt"))
        self.start_node(3, self.extra_args[3])
        self.wait_connected(3, 2)
        assert_equal(self.nodes[3].getblockcount(), 0)

        self.log.info("A returns and B reconnects without importing another invite")
        self.start_node(0, self.extra_args[0])
        self.wait_connected(1, 0)

        self.log.info("The network recovers after B temporarily partitions A from C and D")
        self.stop_node(1)
        self.wait_connected(3, 2)
        self.start_node(1, self.extra_args[1])
        self.wait_connected(1, 0)
        self.wait_connected(2, 1)
        self.wait_connected(3, 2)


if __name__ == "__main__":
    BootstrapTopologyTest(__file__).main()
