#!/usr/bin/env python3
"""Local RPC contract plus two-node relay on isolated regtest."""
import time
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error
class PublicationTest(BitcoinTestFramework):
    def set_test_params(self):self.num_nodes=2;self.setup_clean_chain=True
    def run_test(self):
        a,b=self.nodes
        data=a.getminingnetwork();assert_equal(data['managed_publication_policy'],1)
        tip=a.getbestblockhash();h=a.getblockcount()+1;identity=data['node_id']
        assert_raises_rpc_error(-8,'Mining heartbeat must report the current local tip',a.setminingheartbeat,'Miner A','cpu',True,h,'1'*64,1,100)
        assert_raises_rpc_error(-8,'Mining heartbeat must report the current local tip',a.setminingheartbeat,'Miner A','cpu',True,h+1,tip,1,100)
        a.setminingheartbeat('Miner A','idle',False,h,tip,0,0)
        time.sleep(1.1)
        a.setminingheartbeat('Miner A','cpu',True,h,tip,1,100)
        def seen(running):return any(r['node_id']==identity and r['running']==running for r in b.getminingnetwork()['reports'])
        self.wait_until(lambda:seen(True),timeout=90)
        time.sleep(1.1);a.setminingheartbeat('Miner A','idle',False,h,tip,0,0)
        self.wait_until(lambda:seen(False),timeout=90)
if __name__=='__main__':PublicationTest(__file__).main()
