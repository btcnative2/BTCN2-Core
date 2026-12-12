// MIT license. Standalone bounded SQLite storage for BTCN2 Community.
#ifndef BITCOIN_BTCN2_COMMUNITY_STORE_H
#define BITCOIN_BTCN2_COMMUNITY_STORE_H
#include "btcn2_community_sqlite_runtime.h"
#include <sqlite3.h>
#include <utility>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
namespace btcn2_community {
constexpr int64_t HISTORY_TTL{30 * 86400};
constexpr int64_t HISTORY_MAX{100000};
struct Record {int64_t seq{0}, timestamp{0}; std::string id; std::vector<unsigned char> wire;};
class Store {
    sqlite3* db{nullptr};bool leased{false};
    using Stmt=std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)>;
    void Check(int rc) {if(rc!=SQLITE_OK)throw std::runtime_error("Community database operation failed");}
    Stmt Prepare(const char* sql) {sqlite3_stmt* s=nullptr;int rc=sqlite3_prepare_v2(db,sql,-1,&s,nullptr);Stmt stmt{s,sqlite3_finalize};Check(rc);return stmt;}
    void Exec(const char* sql) {Check(sqlite3_exec(db,sql,nullptr,nullptr,nullptr));}
    void Done(sqlite3_stmt* s) {if(sqlite3_step(s)!=SQLITE_DONE)throw std::runtime_error("Community database write failed");}
    static std::vector<unsigned char> Blob(sqlite3_stmt* s,int col,size_t max) {
        const int n=sqlite3_column_bytes(s,col);const auto* p=static_cast<const unsigned char*>(sqlite3_column_blob(s,col));
        if(n<=0||static_cast<size_t>(n)>max||!p)throw std::runtime_error("Invalid Community database record");
        return {p,p+n};
    }
public:
    Store()=default;Store(const Store&)=delete;Store& operator=(const Store&)=delete;
    ~Store(){Close();}
    void Close(){if(db){sqlite3_close(db);db=nullptr;}if(leased){SQLiteRuntime::Release();leased=false;}}
    void Open(const std::string& path,const std::string& network){
        if(db||leased)throw std::runtime_error("Community database already open");
        try {
            SQLiteRuntime::Acquire();leased=true;
            Check(sqlite3_open_v2(path.c_str(),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,nullptr));
            Check(sqlite3_busy_timeout(db,1000));
            Exec("PRAGMA page_size=4096; PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL; PRAGMA max_page_count=48828;");
            Exec("CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v BLOB NOT NULL);"
                 "CREATE TABLE IF NOT EXISTS messages(seq INTEGER PRIMARY KEY AUTOINCREMENT,id TEXT UNIQUE NOT NULL,timestamp INTEGER NOT NULL,wire BLOB NOT NULL CHECK(length(wire) BETWEEN 1 AND 1200));"
                 "CREATE INDEX IF NOT EXISTS community_timestamp ON messages(timestamp);");
            {auto s=Prepare("INSERT OR IGNORE INTO meta(k,v) VALUES('network',?)");Check(sqlite3_bind_blob(s.get(),1,network.data(),static_cast<int>(network.size()),SQLITE_TRANSIENT));Done(s.get());}
            {auto s=Prepare("SELECT v FROM meta WHERE k='network'");if(sqlite3_step(s.get())!=SQLITE_ROW)throw std::runtime_error("Community database missing network");auto b=Blob(s.get(),0,128);if(std::string(b.begin(),b.end())!=network)throw std::runtime_error("Community database network mismatch");}
        }catch(...){Close();throw;}
    }
    std::vector<unsigned char> Identity(){auto s=Prepare("SELECT v FROM meta WHERE k='identity'");int rc=sqlite3_step(s.get());if(rc==SQLITE_DONE)return {};if(rc!=SQLITE_ROW)throw std::runtime_error("Community identity read failed");return Blob(s.get(),0,32);}
    void SetIdentity(const void* key,size_t size){if(size!=32)throw std::runtime_error("Invalid Community identity");auto s=Prepare("INSERT INTO meta(k,v) VALUES('identity',?)");Check(sqlite3_bind_blob(s.get(),1,key,static_cast<int>(size),SQLITE_TRANSIENT));Done(s.get());}
    void Prune(int64_t now){auto s=Prepare("DELETE FROM messages WHERE timestamp<=?");Check(sqlite3_bind_int64(s.get(),1,now-HISTORY_TTL));Done(s.get());}
    // Commit before exposing or relaying. Returns zero for duplicate IDs.
    int64_t Insert(const Record& r,int64_t now){
        if(r.id.size()!=64||r.wire.empty()||r.wire.size()>1200)throw std::runtime_error("Invalid Community message record");
        Exec("BEGIN IMMEDIATE");try{
            auto s=Prepare("INSERT OR IGNORE INTO messages(id,timestamp,wire) VALUES(?,?,?)");
            Check(sqlite3_bind_text(s.get(),1,r.id.data(),static_cast<int>(r.id.size()),SQLITE_TRANSIENT));Check(sqlite3_bind_int64(s.get(),2,r.timestamp));Check(sqlite3_bind_blob(s.get(),3,r.wire.data(),static_cast<int>(r.wire.size()),SQLITE_TRANSIENT));Done(s.get());
            const int64_t seq=sqlite3_changes(db)?sqlite3_last_insert_rowid(db):0;s.reset();
            if(seq>0){Prune(now);if(seq>HISTORY_MAX)Exec("DELETE FROM messages WHERE seq <= (SELECT seq FROM messages ORDER BY seq DESC LIMIT 1 OFFSET 100000)");}
            Exec("COMMIT");return seq;
        }catch(...){sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);throw;}
    }
    // Stable cursor: seq < before. Always bound rows and bytes returned.
    std::vector<Record> Read(int64_t before,int limit,int64_t since){
        if(limit<1||limit>1000||before<0)throw std::runtime_error("Invalid Community history range");
        auto s=Prepare("SELECT seq,timestamp,id,wire FROM messages WHERE (?=0 OR seq<?) AND timestamp>? ORDER BY seq DESC LIMIT ?");
        Check(sqlite3_bind_int64(s.get(),1,before));Check(sqlite3_bind_int64(s.get(),2,before));Check(sqlite3_bind_int64(s.get(),3,since));Check(sqlite3_bind_int(s.get(),4,limit));
        std::vector<Record> rows;int rc;while((rc=sqlite3_step(s.get()))==SQLITE_ROW){Record r;r.seq=sqlite3_column_int64(s.get(),0);r.timestamp=sqlite3_column_int64(s.get(),1);auto id=Blob(s.get(),2,64);r.id.assign(id.begin(),id.end());r.wire=Blob(s.get(),3,1200);rows.push_back(std::move(r));}if(rc!=SQLITE_DONE)throw std::runtime_error("Community history read failed");return rows;
    }
};
}
#endif
