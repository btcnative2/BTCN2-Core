// Shared SQLite library lifecycle for wallet databases and off-chain Community.
// Database connections remain independent. Do not call SQLite global shutdown
// while another component owns a lease.
#ifndef BITCOIN_BTCN2_COMMUNITY_SQLITE_RUNTIME_H
#define BITCOIN_BTCN2_COMMUNITY_SQLITE_RUNTIME_H
#include <sqlite3.h>
#include <mutex>
#include <stdexcept>
namespace btcn2_community {
class SQLiteRuntime {
    inline static std::mutex mutex;
    inline static unsigned count{0};
public:
    using Logger=void(*)(void*,int,const char*);
    static void Acquire(Logger logger=nullptr){
        std::lock_guard lock(mutex);
        if(count==0){
            if(logger&&sqlite3_config(SQLITE_CONFIG_LOG,logger,nullptr)!=SQLITE_OK)throw std::runtime_error("SQLite logging initialization failed");
            if(sqlite3_config(SQLITE_CONFIG_SERIALIZED)!=SQLITE_OK)throw std::runtime_error("SQLite serialized initialization failed");
            if(sqlite3_initialize()!=SQLITE_OK)throw std::runtime_error("SQLite initialization failed");
        }
        ++count;
    }
    static void Release() noexcept {std::lock_guard lock(mutex);if(count&&--count==0)sqlite3_shutdown();}
};
}
#endif
