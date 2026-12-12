// Copyright (c) 2026 BTC Native2 contributors
// Distributed under the MIT software license, see COPYING.
#ifndef BITCOIN_BTCN2_COMMUNITY_RELAY_H
#define BITCOIN_BTCN2_COMMUNITY_RELAY_H

#include <btcn2_community_store.h>
#include <btcn2_mining_relay.h>
#include <hash.h>
#include <util/fs.h>
#include <support/cleanse.h>
#include <condition_variable>
#include <future>
#include <thread>
#include <set>
#include <memory>
#include <key.h>
#include <net.h>
#include <netmessagemaker.h>
#include <random.h>
#include <serialize.h>
#include <streams.h>
#include <univalue.h>
#include <util/strencodings.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <span>
#include <exception>
#include <utility>
#include <vector>

// Experimental off-chain relay. Never touches wallet or chain state.
namespace btcn2_community {
constexpr int64_t TTL{86400};
constexpr size_t MAX_TEXT{1024}, MAX_MESSAGES{1000}, MAX_SEEN{4000};
inline int64_t Wall() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
inline int64_t Clock() { return 1 + std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
inline bool Eligible(const CNode& p) { return p.fSuccessfullyConnected && !p.fDisconnect && !p.IsBlockOnlyConn() && !p.IsAddrFetchConn() && !p.IsFeelerConn(); }
// Validate UTF-8, reject C0/C1 controls (except tab/newline), surrogates, and overlong encodings.
inline bool TextOK(const std::string& s) {
    if (s.empty() || s.size() > MAX_TEXT) return false;
    bool content{false};
    for (size_t i=0;i<s.size();) {
        uint32_t cp=static_cast<unsigned char>(s[i++]); unsigned n=0; uint32_t min=0;
        if (cp>=0xc2 && cp<=0xdf) {cp&=31;n=1;min=0x80;}
        else if (cp>=0xe0 && cp<=0xef) {cp&=15;n=2;min=0x800;}
        else if (cp>=0xf0 && cp<=0xf4) {cp&=7;n=3;min=0x10000;}
        else if (cp>=0x80) return false;
        if (i+n>s.size()) return false;
        for (unsigned j=0;j<n;++j) {uint32_t b=static_cast<unsigned char>(s[i++]);if ((b&0xc0)!=0x80)return false;cp=(cp<<6)|(b&63);}
        if (cp<min || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff) || (cp<32 && cp!=9 && cp!=10) || (cp>=127 && cp<=159)) return false;
        if (cp!=32 && cp!=9 && cp!=10) content=true;
    }
    return content;
}
struct Message {
    int64_t timestamp{0}; uint256 nonce; CPubKey sender; std::string text, signature; uint256 id; uint64_t seq{0};
    uint256 Digest(const uint256& network) const {return (HashWriter{} << std::string{"BTCN2/COMMUNITY/V1"} << network << timestamp << nonce << sender << text).GetHash();}
    std::vector<unsigned char> Sig() const {return {signature.begin(), signature.end()};}
    CSerializedNetMsg Wire() const {return NetMsg::Make("n2cmmsg",timestamp,nonce,sender,text,signature);}
};
// The SQL writer runs outside the message processing thread. Pending remote messages
// are not visible or relayed until committed. Only the local send RPC waits for commit.
class Relay {
    std::mutex m_mutex,m_store_mutex;
    std::condition_variable m_cv;
    bool m_enabled{false},m_ready{false},m_stop{false};
    std::string m_error;uint256 m_network;CKey m_key;CPubKey m_pub;
    uint64_t m_epoch{0};
    std::deque<Message> m_messages;
    std::map<uint256,int64_t> m_seen;
    std::set<uint256> m_pending_ids;
    std::deque<int64_t> m_local,m_verify;
    struct Pending {Message message;std::shared_ptr<std::promise<std::string>> done;};
    std::deque<Pending> m_queue;
    Store m_store;std::thread m_writer;btcn2_mining::Relay m_mining;
    void Prune(int64_t now){std::erase_if(m_messages,[&](const Message& m){return m.timestamp<=now-TTL;});std::erase_if(m_seen,[&](const auto& kv){return kv.second<=now-TTL;});}
    static bool Budget(std::deque<int64_t>& q,size_t max,int64_t now){while(!q.empty()&&q.front()<=now-60)q.pop_front();if(q.size()>=max)return false;
        q.push_back(now);return true;}
    static Message Decode(DataStream& stream){Message m;stream>>m.timestamp>>m.nonce>>m.sender>>LIMITED_STRING(m.text,1024)>>LIMITED_STRING(m.signature,72);if(!stream.empty())throw std::runtime_error("Trailing Community data");return m;}
    Message DecodeRecord(const Record& r) const {
        DataStream stream{std::span<const unsigned char>{r.wire}};Message m=Decode(stream);m.seq=static_cast<uint64_t>(r.seq);m.id=m.Digest(m_network);
        if(m.id.GetHex()!=r.id||m.timestamp!=r.timestamp||!TextOK(m.text)||m.sender.size()!=33||m.signature.empty())throw std::runtime_error("Invalid Community history record");
        return m;
    }
    void Remember(const Message& m){m_seen.emplace(m.id,m.timestamp);while(m_seen.size()>MAX_SEEN)m_seen.erase(m_seen.begin());}
    void Publish(Message m){Remember(m);if(m.timestamp>Wall()-TTL){m_messages.push_back(std::move(m));while(m_messages.size()>MAX_MESSAGES)m_messages.pop_front();}}
    bool Queue(Message m,bool remote,std::shared_ptr<std::promise<std::string>> done={}) {
        const auto now=Wall();
        if(!m_ready||m_stop||!TextOK(m.text)||m.timestamp<=now-TTL||m.timestamp>now+60||m.sender.size()!=33||m.signature.size()>72||m.signature.empty())return false;
        Prune(now);m.id=m.Digest(m_network);
        if(m_seen.contains(m.id)||m_pending_ids.contains(m.id)||m_queue.size()>=256)return false;
        if(remote&&!Budget(m_verify,180,Clock()))return false;
        if(!CPubKey::CheckLowS(m.Sig())||!m.sender.Verify(m.id,m.Sig()))return false;
        size_t count=0;for(const auto& e:m_messages)if(e.sender==m.sender&&e.timestamp>=m.timestamp-59&&e.timestamp<=m.timestamp+59)++count;
        for(const auto& e:m_queue)if(e.message.sender==m.sender&&e.message.timestamp>=m.timestamp-59&&e.message.timestamp<=m.timestamp+59)++count;
        if(count>=6)return false;
        m_pending_ids.insert(m.id);m_queue.push_back({std::move(m),std::move(done)});m_cv.notify_one();return true;
    }
    void Fail(){m_ready=false;m_enabled=false;++m_epoch;m_error="Community storage unavailable. Check disk space, permissions and database; restart Core.";}
    void Writer(){
        while(true){
            Pending p;bool have=false;
            {std::unique_lock lock(m_mutex);m_cv.wait_for(lock,std::chrono::seconds(60),[&]{return m_stop||!m_queue.empty();});if(m_queue.empty()&&m_stop)return;if(!m_queue.empty()){p=std::move(m_queue.front());m_queue.pop_front();have=true;}}
            int64_t seq=0;bool ok=true;
            try{std::lock_guard disk(m_store_mutex);if(have){auto wire=p.message.Wire();Record r{0,p.message.timestamp,p.message.id.GetHex(),std::move(wire.data)};seq=m_store.Insert(r,Wall());}else m_store.Prune(Wall());}catch(...){ok=false;}
            {std::lock_guard lock(m_mutex);if(!ok){Fail();m_stop=true;for(auto& pending:m_queue){m_pending_ids.erase(pending.message.id);if(pending.done)pending.done->set_value(m_error);}m_queue.clear();}if(have){m_pending_ids.erase(p.message.id);if(ok&&seq>0){p.message.seq=static_cast<uint64_t>(seq);Publish(std::move(p.message));}else if(ok)Remember(p.message);if(p.done)p.done->set_value(!ok?m_error:seq==0?"Duplicate Community message.":std::string{});} }
        }
    }
public:
    ~Relay(){Stop();}
    std::string PublishMining(btcn2_mining::Report r){std::lock_guard lock(m_mutex);if(!m_ready)return "Node identity unavailable";return m_mining.Publish(std::move(r),m_key,m_pub,m_network);}
    UniValue MiningStatus(){std::lock_guard lock(m_mutex);return m_mining.Status(m_pub);}
    bool ReceiveMining(CNode& p,const std::string& type,DataStream& stream){if(type!="n2minhello"&&type!="n2minstatus")return false;std::lock_guard lock(m_mutex);if(!m_ready)return true;return m_mining.Receive(p,type,stream,m_pub,m_network);}
    std::vector<CSerializedNetMsg> TickMining(CNode& p){std::lock_guard lock(m_mutex);if(!m_ready)return {};return m_mining.Tick(p);}
    void Start(const fs::path& datadir,const uint256& network,bool autojoin){
        std::lock_guard lock(m_mutex);m_network=network;
        try{
            const fs::path dir=datadir/"community";fs::create_directories(dir);
#ifndef WIN32
            fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);
#endif
            const fs::path file=dir/"messages.sqlite";m_store.Open(fs::PathToString(file),network.GetHex());
#ifndef WIN32
            fs::permissions(file,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
#endif
            auto secret=m_store.Identity();if(secret.empty()){m_key.MakeNewKey(true);m_store.SetIdentity(m_key.data(),m_key.size());}else{m_key.Set(secret.begin(),secret.end(),true);memory_cleanse(secret.data(),secret.size());if(!m_key.IsValid())throw std::runtime_error("Invalid Community identity");}
            m_pub=m_key.GetPubKey();m_store.Prune(Wall());auto records=m_store.Read(0,MAX_MESSAGES,Wall()-TTL);
            for(auto it=records.rbegin();it!=records.rend();++it){auto m=DecodeRecord(*it);if(m.timestamp<=Wall()+60&&CPubKey::CheckLowS(m.Sig())&&m.sender.Verify(m.id,m.Sig()))Publish(std::move(m));}
            m_stop=false;m_ready=true;m_enabled=autojoin;m_error.clear();++m_epoch;m_writer=std::thread([this]{Writer();});
        }catch(...){Fail();m_store.Close();m_key=CKey{};m_pub=CPubKey{};}
    }
    void Stop(){
        {std::lock_guard lock(m_mutex);m_enabled=false;m_stop=true;++m_epoch;m_cv.notify_all();}
        if(m_writer.joinable())m_writer.join();
        {std::lock_guard disk(m_store_mutex);m_store.Close();}
        {std::lock_guard lock(m_mutex);m_ready=false;m_mining.Clear();m_key=CKey{};m_pub=CPubKey{};m_messages.clear();m_seen.clear();m_pending_ids.clear();m_local.clear();m_verify.clear();}
    }
    std::string Enable(bool enabled){std::lock_guard lock(m_mutex);if(!m_ready)return m_error.empty()?"Community storage not initialized.":m_error;if(enabled!=m_enabled){m_enabled=enabled;++m_epoch;}return {};}
    std::string Send(const std::string& text){
        auto done=std::make_shared<std::promise<std::string>>();auto result=done->get_future();
        {std::lock_guard lock(m_mutex);if(!m_ready)return m_error.empty()?"Community storage not initialized.":m_error;if(!m_enabled)return "Join Community first.";if(!TextOK(text))return "Enter 1–1024 UTF-8 bytes of plain text.";if(!Budget(m_local,3,Clock()))return "Rate limit: 3 messages/minute.";
        Message m;m.timestamp=Wall();m.nonce=GetRandHash();m.sender=m_pub;m.text=text;std::vector<unsigned char> sig;if(!m_key.Sign(m.Digest(m_network),sig))return "Signing failed.";m.signature.assign(sig.begin(),sig.end());if(!Queue(std::move(m),false,done))return "Community cache or message limit reached.";}
        // Do not wait holding the relay mutex. A timeout is not a cancellation.
        if(result.wait_for(std::chrono::seconds(5))!=std::future_status::ready)return "Community save pending; refresh history before retrying.";
        return result.get();
    }
    bool Receive(CNode& p,const std::string& type,DataStream& stream){
        if(type!="n2cmhello"&&type!="n2cmmsg")return false;
        if(!Eligible(p))return true;
        std::lock_guard lock(m_mutex);const auto now=Clock();
        if(type=="n2cmhello"){if(stream.size()!=1)return true;uint8_t v;stream>>v;if(v==0)p.m_community_remote_until=0;else if(v==1){if(p.m_community_remote_until.load()<now)p.m_community_cursor=0;p.m_community_remote_until=now+65;}return true;}
        if(!m_ready||!m_enabled||p.m_community_remote_until.load()<now||stream.size()>1200)return true;
        if(now-p.m_community_recv_window>=60){p.m_community_recv_window=now;p.m_community_recv_count=0;}if(p.m_community_recv_count>=40)return true;
        ++p.m_community_recv_count;
        try{Queue(Decode(stream),true);}catch(const std::exception&){}return true;
    }
    std::vector<CSerializedNetMsg> Tick(CNode& p){
        std::vector<CSerializedNetMsg> out;if(!Eligible(p)||p.fPauseSend)return out;
        std::lock_guard lock(m_mutex);const auto now=Clock();if(p.m_community_epoch!=m_epoch){p.m_community_epoch=m_epoch;p.m_community_cursor=0;p.m_community_last_hello=0;}
        if(!m_ready||!m_enabled){if(p.m_community_announced){out.push_back(NetMsg::Make("n2cmhello",uint8_t{0}));p.m_community_announced=false;}return out;}
        if(now-p.m_community_last_hello>=20||!p.m_community_last_hello){out.push_back(NetMsg::Make("n2cmhello",uint8_t{1}));p.m_community_announced=true;p.m_community_last_hello=now;}
        if(p.m_community_remote_until.load()<now||now-p.m_community_last_send<2)return out;
        Prune(Wall());
        for(const auto& m:m_messages)if(m.seq>p.m_community_cursor){out.push_back(m.Wire());p.m_community_cursor=m.seq;p.m_community_last_send=now;break;}
        return out;
    }
    UniValue History(int64_t before=0){
        UniValue out(UniValue::VOBJ),messages(UniValue::VARR);int64_t cursor=0;
        {std::lock_guard lock(m_mutex);if(!m_ready){out.pushKV("messages",messages);out.pushKV("next_before",cursor);return out;}}
        try{std::vector<Record> records;{std::lock_guard disk(m_store_mutex);records=m_store.Read(before,101,Wall()-HISTORY_TTL);}
            size_t count=0;for(const auto& r:records){if(count==100)break;auto m=DecodeRecord(r);UniValue o(UniValue::VOBJ);o.pushKV("id",m.id.GetHex());o.pushKV("sender",HexStr(std::span<const unsigned char>{m.sender.begin(),m.sender.end()}));o.pushKV("timestamp",m.timestamp);o.pushKV("text",m.text);messages.push_back(o);cursor=r.seq;++count;}if(records.size()<=100)cursor=0;
        }catch(...){std::lock_guard lock(m_mutex);Fail();messages=UniValue(UniValue::VARR);cursor=0;}
        out.pushKV("messages",messages);out.pushKV("next_before",cursor);return out;
    }
    UniValue Status(){
        auto out=History();std::lock_guard lock(m_mutex);out.pushKV("running",m_enabled&&m_ready);out.pushKV("persistent",true);out.pushKV("storage_ready",m_ready);out.pushKV("storage_error",m_error);out.pushKV("sender",m_pub.size()==33?HexStr(std::span<const unsigned char>{m_pub.begin(),m_pub.end()}):std::string{});return out;
    }
};
inline Relay g_relay;
inline UniValue Status(CConnman& connman){auto result=g_relay.Status();int64_t peers=0;const auto now=Clock();if(result["running"].get_bool())connman.ForEachNode([&](CNode* p){if(Eligible(*p)&&p->m_community_remote_until.load()>=now)++peers;});result.pushKV("compatible_peers",peers);result.pushKV("connected_peers",static_cast<int64_t>(connman.GetNodeCount(ConnectionDirection::Both)));return result;}
}
#endif
