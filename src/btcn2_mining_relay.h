// Copyright (c) 2026 BTC Native2 contributors. MIT license.
#ifndef BITCOIN_BTCN2_MINING_RELAY_H
#define BITCOIN_BTCN2_MINING_RELAY_H
#include <hash.h>
#include <key.h>
#include <net.h>
#include <netmessagemaker.h>
#include <streams.h>
#include <univalue.h>
#include <util/strencodings.h>
#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <vector>
namespace btcn2_mining {
inline int64_t Wall(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
inline int64_t Clock(){return 1+std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline bool Eligible(const CNode& p){return p.fSuccessfullyConnected&&!p.fDisconnect&&!p.IsBlockOnlyConn()&&!p.IsAddrFetchConn()&&!p.IsFeelerConn();}
inline bool NameOK(const std::string& name){return !name.empty()&&name.size()<=48&&std::all_of(name.begin(),name.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c==' '||c=='-'||c=='_'||c=='.';});}
struct Report {
    CPubKey sender;int64_t stamp{0};std::string name,mode;bool running{false};int64_t height{0};uint256 parent;int64_t rx{0},sha{0};std::string signature;uint64_t seq{0};int64_t received{0};
    uint256 Digest(const uint256& genesis)const{return (HashWriter{}<<std::string{"BTCN2/MINING/STATUS/V1"}<<genesis<<sender<<stamp<<name<<mode<<running<<height<<parent<<rx<<sha).GetHash();}
    std::vector<unsigned char> Sig()const{return {signature.begin(),signature.end()};}
    CSerializedNetMsg Wire()const{return NetMsg::Make("n2minstatus",sender,stamp,name,mode,running,height,parent,rx,sha,signature);}
    bool Valid()const{return sender.size()==33&&NameOK(name)&&(mode=="cpu"||mode=="hybrid"||mode=="distributed"||mode=="asic"||mode=="asic_multi"||mode=="idle")&&height>0&&height<=2147483647&&!parent.IsNull()&&rx>=-1&&rx<=1000000000000LL&&sha>=-1&&sha<=100000000000000000LL&&(!running?(rx==0&&sha==0&&mode=="idle"):mode!="idle")&&!signature.empty()&&signature.size()<=72;}
};
// Called under its own mutex. No chain, wallet or Community state is mutated.
class Relay {
    std::mutex m_mutex;std::map<CPubKey,Report> m_reports;std::deque<int64_t> m_verify;uint64_t m_seq{0};int64_t m_last_local{0};
    void Prune(){const auto now=Wall(),clock=Clock();std::erase_if(m_reports,[&](const auto& kv){return kv.second.stamp<=now-180||kv.second.received<=clock-180;});}
    void Insert(Report r){r.seq=++m_seq;r.received=Clock();m_reports.insert_or_assign(r.sender,std::move(r));}
public:
    void Clear(){std::lock_guard lock(m_mutex);m_reports.clear();m_verify.clear();m_last_local=0;}
    std::string Publish(Report r,const CKey& key,const CPubKey& pub,const uint256& genesis){
        std::lock_guard lock(m_mutex);Prune();if(!key.IsValid()||pub.size()!=33)return "Node identity unavailable";
        const auto now=Wall();if(now<m_last_local)return "Local clock moved backward";
        if(now==m_last_local)return "Mining heartbeat rate limited";
        r.sender=pub;r.stamp=now;std::vector<unsigned char> sig;if(!key.Sign(r.Digest(genesis),sig))return "Signing failed";r.signature.assign(sig.begin(),sig.end());if(!r.Valid())return "Invalid mining heartbeat";
        if(m_reports.size()>=256&&!m_reports.contains(pub)){auto oldest=std::min_element(m_reports.begin(),m_reports.end(),[](const auto& a,const auto& b){return a.second.received<b.second.received;});m_reports.erase(oldest);}
        Insert(std::move(r));m_last_local=now;return {};
    }
    bool Receive(CNode& p,const std::string& type,DataStream& stream,const CPubKey& local,const uint256& genesis){
        if(type!="n2minhello"&&type!="n2minstatus")return false;if(!Eligible(p))return true;
        std::lock_guard lock(m_mutex);const auto now=Clock();
        if(type=="n2minhello"){if(stream.size()==1){uint8_t version;stream>>version;if(version==1){if(p.m_mining_remote_until<now)p.m_mining_cursor=0;p.m_mining_remote_until=now+75;}}return true;}
        if(p.m_mining_remote_until<now||stream.size()>512)return true;
        if(now-p.m_mining_recv_window>=60){p.m_mining_recv_window=now;p.m_mining_recv_count=0;}if(p.m_mining_recv_count>=180)return true;++p.m_mining_recv_count;
        try{Report r;stream>>r.sender>>r.stamp>>LIMITED_STRING(r.name,48)>>LIMITED_STRING(r.mode,16)>>r.running>>r.height>>r.parent>>r.rx>>r.sha>>LIMITED_STRING(r.signature,72);
            if(!stream.empty()||!r.Valid()||r.sender==local||r.stamp<=Wall()-180||r.stamp>Wall()+10)return true;
            Prune();auto old=m_reports.find(r.sender);if(old!=m_reports.end()&&r.stamp<=old->second.stamp)return true;if(old==m_reports.end()&&m_reports.size()>=256)return true;
            while(!m_verify.empty()&&m_verify.front()<=now-60)m_verify.pop_front();if(m_verify.size()>=600)return true;m_verify.push_back(now);
            if(!CPubKey::CheckLowS(r.Sig())||!r.sender.Verify(r.Digest(genesis),r.Sig()))return true;Insert(std::move(r));
        }catch(const std::exception&){}return true;
    }
    std::vector<CSerializedNetMsg> Tick(CNode& p){
        std::vector<CSerializedNetMsg> out;if(!Eligible(p)||p.fPauseSend)return out;std::lock_guard lock(m_mutex);const auto now=Clock();
        if(!p.m_mining_last_hello||now-p.m_mining_last_hello>=25){out.push_back(NetMsg::Make("n2minhello",uint8_t{1}));p.m_mining_last_hello=now;}
        if(p.m_mining_remote_until<now||now-p.m_mining_last_send<2)return out;Prune();std::vector<const Report*> pending;for(const auto& [id,r]:m_reports)if(r.seq>p.m_mining_cursor)pending.push_back(&r);std::sort(pending.begin(),pending.end(),[](const Report* a,const Report* b){return a->seq<b->seq;});
        for(size_t i=0;i<std::min<size_t>(6,pending.size());++i){out.push_back(pending[i]->Wire());p.m_mining_cursor=pending[i]->seq;}p.m_mining_last_send=now;return out;
    }
    UniValue Status(const CPubKey& local){std::lock_guard lock(m_mutex);Prune();UniValue out(UniValue::VOBJ),rows(UniValue::VARR);out.pushKV("node_id",local.size()==33?HexStr(std::span<const unsigned char>{local.begin(),local.end()}):std::string{});
        for(const auto& [id,r]:m_reports){UniValue o(UniValue::VOBJ);o.pushKV("node_id",HexStr(std::span<const unsigned char>{id.begin(),id.end()}));o.pushKV("name",r.name);o.pushKV("mode",r.mode);o.pushKV("running",r.running);o.pushKV("height",r.height);o.pushKV("parent",r.parent.GetHex());o.pushKV("rx_hps",r.rx);o.pushKV("sha_hps",r.sha);o.pushKV("timestamp",r.stamp);o.pushKV("age",std::max<int64_t>(Clock()-r.received,std::max<int64_t>(0,Wall()-r.stamp)));o.pushKV("local",id==local);rows.push_back(o);}out.pushKV("reports",rows);return out;}
};
}
#endif
