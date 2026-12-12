#!/usr/bin/env python3
"""Run the Web hybrid worker against a real isolated V3 regtest Core."""

import os
from pathlib import Path
import sys
import threading
import time

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import rpc_port


class HybridRuntimeTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.uses_wallet = True
        self.extra_args = [['-dnarequirecapacityticket=1', '-dnaasiclab=1']]

    def run_test(self):
        source = os.environ['BTCN2_WEB_SOURCE']
        sys.path.insert(0, source)
        import hybrid_cpu
        import server

        node = self.nodes[0]
        node.createwallet('hybrid_runtime')
        address = node.get_wallet_rpc('hybrid_runtime').getnewaddress()
        server.configure_rpc(rpc_port(node.index), Path(node.datadir_path) / node.chain / '.cookie')
        rpc = lambda method, *args: server.rpc(method, *args, timeout=180)
        info = lambda: rpc('getblockchaininfo')
        stop = threading.Event()
        requested = [(4, 2, False)]
        stats = {'rx_attempts': 0, 'sha_attempts': 0, 'blocks': 0}
        rates = {'rx_hps': [], 'sha_hps': []}
        applied = []
        logs = []

        def update(**values):
            for key in stats:
                stats[key] += values.get(key, 0)
            for key in rates:
                if values.get(key, 0) > 0:
                    rates[key].append(values[key])
            if stats['sha_attempts'] > 0 and requested[0] == (4, 2, False):
                requested[0] = (4, 3, False)
            if (4, 3, False) in applied and stats['blocks'] >= 2:
                stop.set()

        def report(effective, metrics, state):
            if state == 'applied':
                applied.append(effective)

        timer = threading.Timer(45, stop.set)
        timer.start()
        started = time.monotonic()
        try:
            hybrid_cpu.run(rpc, info, address, stop, update, logs.append,
                           lambda: requested[0], lambda expected, rx: None, report)
        finally:
            timer.cancel()
        assert (4, 2, False) in applied and (4, 3, False) in applied, applied
        assert stats['rx_attempts'] > 0 and stats['sha_attempts'] > 0, stats
        assert stats['blocks'] >= 2 and node.getblockcount() >= 2, stats
        assert not any('rejected' in line.lower() for line in logs), logs
        self.log.info('Hybrid real RPC: %s, allocations=%s, height=%s, elapsed=%.1fs, last measured H/s=%s',
                      stats, applied, node.getblockcount(), time.monotonic()-started,
                      {k: round(v[-1], 2) if v else None for k, v in rates.items()})


if __name__ == '__main__':
    HybridRuntimeTest(__file__).main()
