#include "TrackRateStoreBridge.h"
#include "UnfairLock.hpp"
#include <memory>

#include <sqlite3.h>
#include <sys/stat.h>

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <new>
#include <string>
#include <system_error>
#include <unordered_map>

namespace {

constexpr int32_t kSchemaUserVersion = 1;
constexpr int32_t kBusyTimeoutMs = 2000;
constexpr int kPragmaCacheSizeKiB = 2000;
constexpr int kPragmaMmapSizeBytes = 268435456;
constexpr int64_t kRateMin = 0;
constexpr int64_t kRateMax = 5;

class TrackRateStore {
  public:
    explicit TrackRateStore(std::string path) : mPath(std::move(path)) {}

    TrackRateStore(const TrackRateStore&) = delete;
    TrackRateStore& operator=(const TrackRateStore&) = delete;

    ~TrackRateStore() {
        std::lock_guard<std::mutex> lock(mMutex);
        closeLocked();
    }

    bool warmOpen() {
        std::lock_guard<std::mutex> lock(mMutex);
        return openAndPrepareLocked();
    }

    bool isReady() {
        std::lock_guard<std::mutex> lock(mMutex);
        return isReadyLocked();
    }

    bool lookup(int64_t key, int64_t* outRate) {
        {
            quantap::support::UnfairLockGuard cacheLock(mCacheMutex);
            const auto it = mCache.find(key);
            if (it != mCache.end()) {
                if (it->second < 0) {
                    return false;
                }
                if (outRate != nullptr) {
                    *outRate = it->second;
                }
                return true;
            }
        }
        int64_t foundRate = -1;
        bool hit = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (!openAndPrepareLocked() || mSelect == nullptr) {
                return false;
            }
            sqlite3_reset(mSelect);
            sqlite3_clear_bindings(mSelect);
            sqlite3_bind_int64(mSelect, 1, key);
            hit = sqlite3_step(mSelect) == SQLITE_ROW;
            if (hit) {
                foundRate = sqlite3_column_int64(mSelect, 0);
            }
            sqlite3_reset(mSelect);
            cacheStore(key, hit ? foundRate : -1);
        }
        if (hit && outRate != nullptr) {
            *outRate = foundRate;
        }
        return hit;
    }

    bool remember(int64_t key, int64_t rate) {
        if (rate < kRateMin || rate > kRateMax) {
            return false;
        }
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (!openAndPrepareLocked() || mUpsert == nullptr) {
                return false;
            }
            sqlite3_reset(mUpsert);
            sqlite3_clear_bindings(mUpsert);
            sqlite3_bind_int64(mUpsert, 1, key);
            sqlite3_bind_int64(mUpsert, 2, rate);
            ok = sqlite3_step(mUpsert) == SQLITE_DONE;
            sqlite3_reset(mUpsert);
            if (ok) {
                cacheStore(key, rate);
            }
        }
        return ok;
    }

    bool remove(int64_t key) {
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mDB == nullptr && !fileExists()) {
                cacheStore(key, -1);
                return true;
            }
            if (!openAndPrepareLocked() || mDelete == nullptr) {
                return false;
            }
            sqlite3_reset(mDelete);
            sqlite3_clear_bindings(mDelete);
            sqlite3_bind_int64(mDelete, 1, key);
            ok = sqlite3_step(mDelete) == SQLITE_DONE;
            sqlite3_reset(mDelete);
            if (ok) {
                cacheStore(key, -1);
            }
        }
        return ok;
    }

    bool clearAll() {
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mDB == nullptr && !fileExists()) {
                ok = true;
            } else if (!openAndPrepareLocked()) {
                return false;
            } else {
                ok = execLocked("DELETE FROM track_rate;");
            }
            if (ok) {
                quantap::support::UnfairLockGuard cacheLock(mCacheMutex);
                mCache.clear();
            }
        }
        return ok;
    }

  private:
    bool isReadyLocked() const {
        return mDB != nullptr && mSelect != nullptr && mUpsert != nullptr && mDelete != nullptr;
    }

    bool fileExists() const {
        std::error_code ec;
        return std::filesystem::exists(mPath, ec) && !ec;
    }

    bool ensureParentDirectory() const {
        const std::filesystem::path path(mPath);
        if (!path.has_parent_path() || path.parent_path().empty()) {
            return true;
        }
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        return !ec;
    }

    bool openAndPrepareLocked() {
        if (!openLocked()) {
            return false;
        }
        return prepareStatementsLocked();
    }

    static bool statInode(const std::string& dbPath, dev_t& outDev, ino_t& outIno) {
        if (dbPath.empty() || dbPath == ":memory:") {
            return false;
        }
        struct stat st{};
        if (::stat(dbPath.c_str(), &st) != 0) {
            return false;
        }
        outDev = st.st_dev;
        outIno = st.st_ino;
        return true;
    }

    static void removeSQLiteSidecars(const std::string& dbPath) {
        std::error_code ec;
        std::filesystem::remove(dbPath + "-wal", ec);
        std::filesystem::remove(dbPath + "-shm", ec);
        std::filesystem::remove(dbPath + "-journal", ec);
    }

    bool prepareOpenedDBLocked() {
        return migrateLocked() && applyPerfPragmasLocked();
    }

    void recordOpenInodeLocked() {
        mHasFileInode = statInode(mPath, mFileDev, mFileIno);
    }

    bool openLocked() {
        if (mDB != nullptr) {
            if (!mHasFileInode) {
                return true;
            }
            dev_t curDev = 0;
            ino_t curIno = 0;
            // Reopen if another opener (e.g. LocalLibraryStore) replaced the underlying file inode.
            if (statInode(mPath, curDev, curIno) && curDev == mFileDev && curIno == mFileIno) {
                return true;
            }
            closeLocked();
            quantap::support::UnfairLockGuard cacheLock(mCacheMutex);
            mCache.clear();
        }
        if (!ensureParentDirectory()) {
            return false;
        }
        if (!openAtPathLocked()) {
            return false;
        }
        if (prepareOpenedDBLocked()) {
            recordOpenInodeLocked();
            return true;
        }
        const int firstCode = sqlite3_errcode(mDB);
        closeLocked();
        if (!recreatesAfterOpenFailure(firstCode)) {
            return false;
        }
        // Stage 1: remove orphaned/corrupt WAL/SHM/journal sidecars first so shared tables survive.
        removeSQLiteSidecars(mPath);
        if (openAtPathLocked()) {
            if (prepareOpenedDBLocked()) {
                recordOpenInodeLocked();
                return true;
            }
            const int secondCode = sqlite3_errcode(mDB);
            closeLocked();
            if (!recreatesAfterOpenFailure(secondCode)) {
                return false;
            }
        }
        // Stage 2: main database itself is corrupt/non-SQLite; remove DB and all sidecars cleanly.
        std::error_code ec;
        std::filesystem::remove(mPath, ec);
        removeSQLiteSidecars(mPath);
        if (!openAtPathLocked()) {
            return false;
        }
        if (!prepareOpenedDBLocked()) {
            closeLocked();
            return false;
        }
        recordOpenInodeLocked();
        return true;
    }

    bool openAtPathLocked() {
        sqlite3* handle = nullptr;
        const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX;
        if (sqlite3_open_v2(mPath.c_str(), &handle, flags, nullptr) != SQLITE_OK || handle == nullptr) {
            if (handle != nullptr) {
                sqlite3_close(handle);
            }
            return false;
        }
        mDB = handle;
        sqlite3_busy_timeout(handle, kBusyTimeoutMs);
        return true;
    }

    bool migrateLocked() {
        if (!execLocked("CREATE TABLE IF NOT EXISTS track_rate ("
                        "  key INTEGER PRIMARY KEY NOT NULL,"
                        "  rate INTEGER NOT NULL CHECK (rate BETWEEN 0 AND 5)"
                        ");")) {
            return false;
        }
        int32_t version = 0;
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(mDB, "PRAGMA user_version;", -1, &stmt, nullptr) == SQLITE_OK && stmt != nullptr) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                version = sqlite3_column_int(stmt, 0);
            }
            sqlite3_finalize(stmt);
        }
        if (version < kSchemaUserVersion) {
            const std::string pragma = "PRAGMA user_version = " + std::to_string(kSchemaUserVersion) + ";";
            return execLocked(pragma.c_str());
        }
        return true;
    }

    bool applyPerfPragmasLocked() {
        const std::string cache = "PRAGMA cache_size = -" + std::to_string(kPragmaCacheSizeKiB) + ";";
        const std::string mmap = "PRAGMA mmap_size = " + std::to_string(kPragmaMmapSizeBytes) + ";";
        if (!execLocked("PRAGMA temp_store = MEMORY;") || !execLocked(cache.c_str())) {
            return false;
        }
        (void)execLocked(mmap.c_str());
        (void)execLocked("PRAGMA journal_mode = WAL;");
        (void)execLocked("PRAGMA synchronous = NORMAL;");
        return true;
    }

    bool prepareStatementsLocked() {
        if (mSelect != nullptr && mUpsert != nullptr && mDelete != nullptr) {
            return true;
        }
        finalizeStatementsLocked();
        sqlite3_stmt* select = nullptr;
        sqlite3_stmt* upsert = nullptr;
        sqlite3_stmt* deleteStmt = nullptr;
        if (sqlite3_prepare_v2(
                mDB, "SELECT rate FROM track_rate WHERE key = ? LIMIT 1;", -1, &select, nullptr) != SQLITE_OK ||
            select == nullptr) {
            return false;
        }
        if (sqlite3_prepare_v2(
                mDB,
                "INSERT OR REPLACE INTO track_rate(key, rate) VALUES (?, ?);",
                -1,
                &upsert,
                nullptr) != SQLITE_OK ||
            upsert == nullptr) {
            sqlite3_finalize(select);
            return false;
        }
        if (sqlite3_prepare_v2(
                mDB, "DELETE FROM track_rate WHERE key = ?;", -1, &deleteStmt, nullptr) != SQLITE_OK ||
            deleteStmt == nullptr) {
            sqlite3_finalize(select);
            sqlite3_finalize(upsert);
            return false;
        }
        mSelect = select;
        mUpsert = upsert;
        mDelete = deleteStmt;
        return true;
    }

    void finalizeStatementsLocked() {
        if (mSelect != nullptr) {
            sqlite3_finalize(mSelect);
            mSelect = nullptr;
        }
        if (mUpsert != nullptr) {
            sqlite3_finalize(mUpsert);
            mUpsert = nullptr;
        }
        if (mDelete != nullptr) {
            sqlite3_finalize(mDelete);
            mDelete = nullptr;
        }
    }

    void closeLocked() {
        finalizeStatementsLocked();
        if (mDB != nullptr) {
            sqlite3_close(mDB);
            mDB = nullptr;
        }
        mHasFileInode = false;
        mFileDev = 0;
        mFileIno = 0;
    }

    bool execLocked(const char* sql) {
        char* err = nullptr;
        const int rc = sqlite3_exec(mDB, sql, nullptr, nullptr, &err);
        if (err != nullptr) {
            sqlite3_free(err);
        }
        return rc == SQLITE_OK;
    }

    static bool recreatesAfterOpenFailure(int code) {
        const int primary = code & 0xFF;
        return primary == SQLITE_CORRUPT || primary == SQLITE_NOTADB;
    }

    void cacheStore(int64_t key, int64_t value) {
        quantap::support::UnfairLockGuard cacheLock(mCacheMutex);
        if (mCache.size() >= 4096 && mCache.find(key) == mCache.end()) {
            mCache.clear();
        }
        mCache[key] = value;
    }

    quantap::support::UnfairLock mCacheMutex;
    std::unordered_map<int64_t, int64_t> mCache;
    std::mutex mMutex;
    std::string mPath;
    sqlite3* mDB = nullptr;
    sqlite3_stmt* mSelect = nullptr;
    sqlite3_stmt* mUpsert = nullptr;
    sqlite3_stmt* mDelete = nullptr;
    dev_t mFileDev = 0;
    ino_t mFileIno = 0;
    bool mHasFileInode = false;
};

} // namespace

struct QuantapTrackRateStore {
    TrackRateStore store;
    explicit QuantapTrackRateStore(std::string path) : store(std::move(path)) {}
};

extern "C" {

QuantapTrackRateStore* quantap_track_rate_store_create(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        return nullptr;
    }
    return std::unique_ptr<QuantapTrackRateStore>(new (std::nothrow) QuantapTrackRateStore(path)).release();
}

void quantap_track_rate_store_close(QuantapTrackRateStore* store) {
    auto owned = std::unique_ptr<QuantapTrackRateStore>(store);
}

int32_t quantap_track_rate_store_warm_open(QuantapTrackRateStore* store) {
    return store != nullptr && store->store.warmOpen() ? 1 : 0;
}

int32_t quantap_track_rate_store_is_ready(QuantapTrackRateStore* store) {
    return store != nullptr && store->store.isReady() ? 1 : 0;
}

int32_t quantap_track_rate_store_lookup(
    QuantapTrackRateStore* store, int64_t key, int64_t* outRate) {
    return store != nullptr && store->store.lookup(key, outRate) ? 1 : 0;
}

int32_t quantap_track_rate_store_remember(
    QuantapTrackRateStore* store, int64_t key, int64_t rate) {
    return store != nullptr && store->store.remember(key, rate) ? 1 : 0;
}

int32_t quantap_track_rate_store_remove(QuantapTrackRateStore* store, int64_t key) {
    return store != nullptr && store->store.remove(key) ? 1 : 0;
}

int32_t quantap_track_rate_store_clear_all(QuantapTrackRateStore* store) {
    return store != nullptr && store->store.clearAll() ? 1 : 0;
}

int32_t quantap_track_rate_store_recreates_after_open_failure(int32_t code) {
    const int primary = static_cast<int>(code) & 0xFF;
    return (primary == SQLITE_CORRUPT || primary == SQLITE_NOTADB) ? 1 : 0;
}

int32_t quantap_track_rate_store_busy_timeout_ms(void) { return kBusyTimeoutMs; }

} // extern "C"
