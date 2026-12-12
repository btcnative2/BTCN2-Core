#!/usr/bin/env python3
"""Isolated regtest: signed relay across an existing Core peer path."""
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

class CommunityTest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes=4
        self.setup_clean_chain=True
        self.uses_wallet=True
    def setup_network(self):
        self.setup_nodes()
        for i in range(3):self.connect_nodes(i,i+1)
    def run_test(self):
        a,b,c,d=self.nodes
        assert_equal(a.getcommunityinfo()['running'],False)
        assert_raises_rpc_error(-8,'Join Community first.',a.sendcommunitymessage,'hello')
        for n in (a,b,c):n.setcommunityenabled(True)
        self.wait_until(lambda:a.getcommunityinfo()['compatible_peers']>=1 and b.getcommunityinfo()['compatible_peers']>=2,timeout=90)
        a.sendcommunitymessage('Xin chào BTCN2')
        self.wait_until(lambda:any(m['text']=='Xin chào BTCN2' for m in c.getcommunityinfo()['messages']),timeout=90)
        assert_equal(len(d.getcommunityinfo()['messages']),0)
        d.setcommunityenabled(True)
        self.wait_until(lambda:any(m['text']=='Xin chào BTCN2' for m in d.getcommunityinfo()['messages']),timeout=90)
        c.sendcommunitymessage('Reply from C')
        self.wait_until(lambda:any(m['text']=='Reply from C' for m in a.getcommunityinfo()['messages']),timeout=90)
        assert_equal(sum(m['text']=='Xin chào BTCN2' for m in a.getcommunityinfo()['messages']),1)
        a.sendcommunitymessage('second');a.sendcommunitymessage('third')
        assert_raises_rpc_error(-8,'Rate limit',a.sendcommunitymessage,'fourth')
        assert_raises_rpc_error(-8,'1024',b.sendcommunitymessage,'a'*1025)
        self.wait_until(lambda: any(m['text']=='third' for m in b.getcommunityhistory()['messages']),timeout=90)
        identity=b.getcommunityinfo()['sender']
        b.setcommunityenabled(False)
        history={m['id'] for m in b.getcommunityhistory()['messages']}
        assert history
        assert_equal(b.getcommunityinfo()['running'],False)
        assert_equal(b.getcommunityinfo()['sender'],identity)
        assert_equal({m['id'] for m in b.getcommunityhistory()['messages']},history)
        b.createwallet('community_wallet')
        assert_equal(b.get_wallet_rpc('community_wallet').getwalletinfo()['walletname'],'community_wallet')
        b.unloadwallet('community_wallet')
        assert_equal({m['id'] for m in b.getcommunityhistory()['messages']},history)
        b.loadwallet('community_wallet')
        assert_equal(b.get_wallet_rpc('community_wallet').getwalletinfo()['walletname'],'community_wallet')
        b.unloadwallet('community_wallet')
        self.restart_node(1)
        b=self.nodes[1]
        assert_equal(b.getcommunityinfo()['running'],False)
        assert_equal(b.getcommunityinfo()['sender'],identity)
        assert_equal({m['id'] for m in b.getcommunityhistory()['messages']},history)
        self.connect_nodes(0,1);self.connect_nodes(1,2)
        b.setcommunityenabled(True)
        self.wait_until(lambda:b.getcommunityinfo()['compatible_peers']>=2,timeout=90)
        d.sendcommunitymessage('After restart')
        self.wait_until(lambda:any(m['text']=='After restart' for m in a.getcommunityinfo()['messages']),timeout=120)
        assert_equal(sum(m['text']=='Xin chào BTCN2' for m in b.getcommunityhistory()['messages']),1)
        self.restart_node(1,extra_args=['-communityautojoin=1'])
        assert_equal(self.nodes[1].getcommunityinfo()['running'],True)
        assert_equal(self.nodes[1].getcommunityinfo()['sender'],identity)

if __name__=='__main__':CommunityTest(__file__).main()
