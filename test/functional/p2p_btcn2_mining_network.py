#!/usr/bin/env python3
"""Run with the patched BTCN2 Core functional framework, on isolated regtest only."""
import time
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error
class MiningNetworkTest(BitcoinTestFramework):
    def set_test_params(self): self.num_nodes=3;self.setup_clean_chain=True
    def setup_network(self):
        self.setup_nodes();self.connect_nodes(0,1);self.connect_nodes(1,2)
    def run_test(self):
        a,b,c=self.nodes
        # Community chat remains disabled; mining relay is independent of Join.
        assert_equal(a.getcommunityinfo()['running'],False)
        identity=a.getminingnetwork()['node_id']
        assert_equal(identity,a.getcommunityinfo()['sender'])
        tip=a.getbestblockhash();height=a.getblockcount()+1
        a.setminingheartbeat('Miner A','hybrid',True,height,tip,2,10000)
        def observed(n):return [r for r in n.getminingnetwork()['reports'] if r['node_id']==identity]
        self.wait_until(lambda:len(observed(c))==1,timeout=90)
        assert_equal(observed(c)[0]['sha_hps'],10000)
        assert_equal(observed(c)[0]['running'],True)
        assert_equal(observed(c)[0]['parent'],tip)
        time.sleep(1.1)
        assert_raises_rpc_error(-8,'Invalid mining heartbeat',a.setminingheartbeat,'<invalid>','hybrid',True,height,tip,2,10000)
        a.setminingheartbeat('Miner A','idle',False,height,tip,0,0)
        self.wait_until(lambda:len(observed(c))==1 and not observed(c)[0]['running'],timeout=90)
        self.restart_node(0);a=self.nodes[0];assert_equal(a.getminingnetwork()['node_id'],identity)
if __name__=='__main__':MiningNetworkTest(__file__).main()
