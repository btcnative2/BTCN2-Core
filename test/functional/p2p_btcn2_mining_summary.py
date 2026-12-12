#!/usr/bin/env python3
"""Isolated regtest: compare report summary and reject a wrong parent tip."""
import time
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error
class MiningSummaryTest(BitcoinTestFramework):
    def set_test_params(self):self.num_nodes=3;self.setup_clean_chain=True
    def setup_network(self):
        self.setup_nodes();self.connect_nodes(0,1);self.connect_nodes(1,2)
    def run_test(self):
        a,b,c=self.nodes
        tip=a.getbestblockhash();h=a.getblockcount()+1
        assert_equal(c.getminingnetworksummary()['sha_hps'],None)
        a.setminingheartbeat('Miner A','hybrid',True,h,tip,2,10000)
        b.setminingheartbeat('Miner B','hybrid',True,h,tip,-1,20000)
        self.wait_until(lambda:c.getminingnetworksummary()['same_tip_miners']==2,timeout=90)
        s=c.getminingnetworksummary();assert_equal(s['sha_hps'],30000);assert_equal(s['rx_hps'],2);assert_equal(s['rx_hps_reporters'],1)
        # A new heartbeat from the same signed node replaces its old rate.
        time.sleep(1.1)
        a.setminingheartbeat('Miner A','hybrid',True,h,tip,4,11000)
        self.wait_until(lambda:c.getminingnetworksummary()['sha_hps']==31000,timeout=90)
        assert_equal(c.getminingnetworksummary()['same_tip_miners'],2)
        time.sleep(1.1)
        assert_raises_rpc_error(-8,'Mining heartbeat must report the current local tip',
                                b.setminingheartbeat,'Miner B','hybrid',True,h,'11'*32,3,20000)
        assert_equal(c.getminingnetworksummary()['sha_hps'],31000)
        b.setminingheartbeat('Miner B','idle',False,h,tip,0,0)
        self.wait_until(lambda:c.getminingnetworksummary()['same_tip_miners']==1,timeout=90)
        assert_equal(c.getminingnetworksummary()['sha_hps'],11000)
        a.setminingheartbeat('Miner A','idle',False,h,tip,0,0)
        self.wait_until(lambda:c.getminingnetworksummary()['same_tip_miners']==0,timeout=90)
        assert_equal(c.getminingnetworksummary()['sha_hps'],None)
if __name__=='__main__':MiningSummaryTest(__file__).main()
