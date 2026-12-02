#!/usr/bin/env python3
# Copyright (c) 2026 The BTC Native2 developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
"""Test decentralized Bootstrap Invite discovery and restart persistence."""

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, p2p_port


class BootstrapInviteTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        self.extra_args = [
            ["-dnsseed=0", "-discover=0", "-listen=1"],
            ["-dnsseed=0", "-discover=0", "-listen=1"],
        ]

    def setup_network(self):
        self.setup_nodes()

    def run_test(self):
        endpoint = f"127.0.0.1:{p2p_port(0)}"

        self.log.info("A private endpoint requires explicit approval")
        assert_raises_rpc_error(
            -8,
            "Private or non-routable bootstrap endpoint requires explicit approval",
            self.nodes[0].createbootstrapinvite,
            [endpoint],
        )

        self.log.info("Create and import a versioned Bootstrap Invite")
        created = self.nodes[0].createbootstrapinvite([endpoint], 3600, True)
        assert_equal(created["network"], "BTCN2-regtest")
        imported = self.nodes[1].importbootstrapinvite(created["invite"], True)
        assert_equal(imported["endpoints"], 1)
        assert_equal(imported["resolved"], 1)
        assert_equal(imported["saved"], 1)
        self.wait_until(lambda: self.nodes[1].getconnectioncount() == 1)

        discovery = self.nodes[1].getnetworkdiscoveryinfo()
        assert_equal(discovery["outbound"], 1)
        assert discovery["state"] in ("INBOUND_UNVERIFIED", "OUTBOUND_ONLY")

        self.log.info("The imported endpoint reconnects after restart without reimport")
        self.restart_node(1, self.extra_args[1])
        self.wait_until(lambda: self.nodes[1].getconnectioncount() == 1)
        assert_equal(self.nodes[1].getnetworkdiscoveryinfo()["outbound"], 1)

        self.log.info("A known network with no live peer is DEGRADED, not a fresh DISCOVERING node")
        self.stop_node(0)
        self.wait_until(lambda: self.nodes[1].getconnectioncount() == 0)
        assert_equal(self.nodes[1].getnetworkdiscoveryinfo()["state"], "DEGRADED")
        self.nodes[1].setnetworkactive(False)
        assert_equal(self.nodes[1].getnetworkdiscoveryinfo()["state"], "OFFLINE")
        self.nodes[1].setnetworkactive(True)
        self.start_node(0, self.extra_args[0])
        self.restart_node(1, self.extra_args[1])
        self.wait_until(lambda: self.nodes[1].getconnectioncount() == 1)


if __name__ == "__main__":
    BootstrapInviteTest(__file__).main()
