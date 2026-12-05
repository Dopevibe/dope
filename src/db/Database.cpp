#include "Database.hpp"
#include "sqlite3.h"
#include "common/Logger.hpp"

namespace dope {

Database::Database() = default;

Database::~Database() {
    Close();
}

bool Database::Open(const std::string& dbPath) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }

    int rc = sqlite3_open_v2(dbPath.c_str(), &db_,
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                             nullptr);
    if (rc != SQLITE_OK) {
        std::string err = db_ ? sqlite3_errmsg(db_) : "unknown allocation failure";
        int ext = db_ ? sqlite3_extended_errcode(db_) : rc;
        DOPE_LOG_ERROR("Database", "Failed to open SQLite database: " + dbPath + " (rc=" + std::to_string(rc) + ", ext=" + std::to_string(ext) + "): " + err);
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }

    // Enable Write-Ahead Logging (WAL) and synchronous normal for optimal durability and throughput
    char* err = nullptr;
    rc = sqlite3_exec(db_, "PRAGMA journal_mode = WAL;", nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::string errStr = err ? err : "unknown";
        DOPE_LOG_WARN("Database", "PRAGMA journal_mode = WAL failed: " + errStr);
        if (err) sqlite3_free(err);
    }

    err = nullptr;
    rc = sqlite3_exec(db_, "PRAGMA synchronous = NORMAL;", nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::string errStr = err ? err : "unknown";
        DOPE_LOG_WARN("Database", "PRAGMA synchronous = NORMAL failed: " + errStr);
        if (err) sqlite3_free(err);
    }

    // Enable foreign keys
    err = nullptr;
    rc = sqlite3_exec(db_, "PRAGMA foreign_keys = ON;", nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::string errStr = err ? err : "unknown";
        DOPE_LOG_WARN("Database", "PRAGMA foreign_keys = ON failed: " + errStr);
        if (err) sqlite3_free(err);
    }

    DOPE_LOG_INFO("Database", "Database opened in WAL mode: " + dbPath);
    return true;
}

void Database::Close() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
        DOPE_LOG_INFO("Database", "Database connection closed cleanly.");
    }
}

bool Database::ExecuteSimple(const std::string& sql) {
    if (!db_) {
        DOPE_LOG_ERROR("Database", "ExecuteSimple failed: Database connection is null.");
        return false;
    }
    char* err = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::string errStr = err ? err : "unknown";
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "SQL error in ExecuteSimple (rc=" + std::to_string(rc) + ", ext=" + std::to_string(ext) + "): " + errStr + " [SQL: " + sql + "]");
        if (err) sqlite3_free(err);
        return false;
    }
    return true;
}

bool Database::EnsureColumnExists(const std::string& tableName, const std::string& columnName, const std::string& columnDefinition) {
    if (!db_) return false;

    std::string pragmaSql = "PRAGMA table_info(" + tableName + ");";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, pragmaSql.c_str(), -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        DOPE_LOG_ERROR("Database", "Failed to inspect columns for " + tableName + " (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    bool exists = false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char* colName = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        if (colName && columnName == colName) {
            exists = true;
            break;
        }
    }
    sqlite3_finalize(stmt);

    if (!exists) {
        std::string alterSql = "ALTER TABLE " + tableName + " ADD COLUMN " + columnName + " " + columnDefinition + ";";
        char* err = nullptr;
        rc = sqlite3_exec(db_, alterSql.c_str(), nullptr, nullptr, &err);
        if (rc != SQLITE_OK) {
            std::string errStr = err ? err : "unknown";
            int ext = sqlite3_extended_errcode(db_);
            DOPE_LOG_ERROR("Database", "Failed to add column " + columnName + " to " + tableName + " (rc=" + std::to_string(rc) + ", ext=" + std::to_string(ext) + "): " + errStr);
            if (err) sqlite3_free(err);
            return false;
        }
        DOPE_LOG_INFO("Database", "Migrated schema: Added column " + columnName + " to " + tableName);
    }
    return true;
}

bool Database::InitializeSchema() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "InitializeSchema failed: Database is not open.");
        return false;
    }

    const char* schema = R"(
        CREATE TABLE IF NOT EXISTS downloads (
            id TEXT PRIMARY KEY,
            protocol TEXT NOT NULL,
            source_url TEXT NOT NULL,
            target_path TEXT NOT NULL,
            file_name TEXT NOT NULL,
            state TEXT NOT NULL,
            total_bytes INTEGER DEFAULT 0,
            completed_bytes INTEGER DEFAULT 0,
            error_message TEXT DEFAULT '',
            etag TEXT DEFAULT '',
            last_modified TEXT DEFAULT '',
            sha256_hash TEXT DEFAULT '',
            created_at INTEGER NOT NULL,
            updated_at INTEGER NOT NULL
        );

        CREATE TABLE IF NOT EXISTS segments (
            task_id TEXT NOT NULL,
            segment_index INTEGER NOT NULL,
            start_offset INTEGER NOT NULL,
            end_offset INTEGER NOT NULL,
            completed_offset INTEGER NOT NULL,
            is_completed INTEGER DEFAULT 0,
            PRIMARY KEY (task_id, segment_index),
            FOREIGN KEY (task_id) REFERENCES downloads(id) ON DELETE CASCADE
        );

        CREATE TABLE IF NOT EXISTS settings (
            key TEXT PRIMARY KEY,
            value TEXT NOT NULL
        );

        CREATE TABLE IF NOT EXISTS torrent_resume_data (
            task_id TEXT PRIMARY KEY,
            info_hash TEXT NOT NULL,
            magnet_uri TEXT DEFAULT '',
            resume_data BLOB,
            updated_at INTEGER NOT NULL,
            FOREIGN KEY (task_id) REFERENCES downloads(id) ON DELETE CASCADE
        );
    )";

    if (!ExecuteSimple(schema)) {
        DOPE_LOG_ERROR("Database", "Failed to create base tables during InitializeSchema.");
        return false;
    }

    // Run programmatic, idempotent column migrations for existing databases
    EnsureColumnExists("downloads", "etag", "TEXT DEFAULT ''");
    EnsureColumnExists("downloads", "last_modified", "TEXT DEFAULT ''");
    EnsureColumnExists("downloads", "sha256_hash", "TEXT DEFAULT ''");
    EnsureColumnExists("downloads", "category", "TEXT DEFAULT 'General'");
    EnsureColumnExists("downloads", "speed_limit", "INTEGER DEFAULT 0");
    EnsureColumnExists("downloads", "max_connections", "INTEGER DEFAULT 0");
    EnsureColumnExists("downloads", "referrer", "TEXT DEFAULT ''");
    EnsureColumnExists("downloads", "user_agent", "TEXT DEFAULT ''");
    EnsureColumnExists("segments", "is_completed", "INTEGER DEFAULT 0");

    // Idempotent cleanup of legacy synthetic test records (RFC 2606 reserved example domains)
    sqlite3_exec(db_, "DELETE FROM downloads WHERE source_url LIKE '%example.org%' OR source_url LIKE '%example.com%';", nullptr, nullptr, nullptr);

    DOPE_LOG_INFO("Database", "Database schema initialized and verified successfully.");
    return true;
}

bool Database::SaveSegments(const TaskId& taskId, const std::vector<Segment>& segments) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "SaveSegments failed: Database not open.");
        return false;
    }

    if (!ExecuteSimple("BEGIN TRANSACTION;")) {
        DOPE_LOG_ERROR("Database", "Failed to begin transaction for SaveSegments.");
        return false;
    }

    const char* delSql = "DELETE FROM segments WHERE task_id = ?;";
    sqlite3_stmt* delStmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, delSql, -1, &delStmt, nullptr);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(delStmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(delStmt);
        sqlite3_finalize(delStmt);
    } else {
        DOPE_LOG_ERROR("Database", "Failed to prepare segment deletion statement (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
        ExecuteSimple("ROLLBACK;");
        return false;
    }

    const char* insSql = "INSERT INTO segments (task_id, segment_index, start_offset, end_offset, completed_offset, is_completed) VALUES (?, ?, ?, ?, ?, ?);";
    sqlite3_stmt* insStmt = nullptr;
    rc = sqlite3_prepare_v2(db_, insSql, -1, &insStmt, nullptr);
    if (rc != SQLITE_OK) {
        DOPE_LOG_ERROR("Database", "Failed to prepare segment insert statement (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
        ExecuteSimple("ROLLBACK;");
        return false;
    }

    for (const auto& seg : segments) {
        sqlite3_bind_text(insStmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(insStmt, 2, static_cast<int>(seg.index));
        sqlite3_bind_int64(insStmt, 3, static_cast<sqlite3_int64>(seg.startByte));
        sqlite3_bind_int64(insStmt, 4, static_cast<sqlite3_int64>(seg.endByte));
        sqlite3_bind_int64(insStmt, 5, static_cast<sqlite3_int64>(seg.currentByte));
        sqlite3_bind_int(insStmt, 6, seg.isCompleted ? 1 : 0);

        rc = sqlite3_step(insStmt);
        if (rc != SQLITE_DONE) {
            DOPE_LOG_ERROR("Database", "Failed to insert segment " + std::to_string(seg.index) + " for task " + taskId + " (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
            sqlite3_finalize(insStmt);
            ExecuteSimple("ROLLBACK;");
            return false;
        }
        sqlite3_reset(insStmt);
    }

    sqlite3_finalize(insStmt);
    return ExecuteSimple("COMMIT;");
}

std::vector<Segment> Database::LoadSegments(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<Segment> segments;
    if (!db_) {
        DOPE_LOG_ERROR("Database", "LoadSegments failed: Database not open.");
        return segments;
    }

    const char* sql = "SELECT segment_index, start_offset, end_offset, completed_offset, is_completed FROM segments WHERE task_id = ? ORDER BY segment_index ASC;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        DOPE_LOG_ERROR("Database", "Failed to prepare LoadSegments statement (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
        return segments;
    }

    sqlite3_bind_text(stmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        Segment s;
        s.index = static_cast<uint32_t>(sqlite3_column_int(stmt, 0));
        s.startByte = static_cast<uint64_t>(sqlite3_column_int64(stmt, 1));
        s.endByte = static_cast<uint64_t>(sqlite3_column_int64(stmt, 2));
        s.currentByte = static_cast<uint64_t>(sqlite3_column_int64(stmt, 3));
        s.isCompleted = sqlite3_column_int(stmt, 4) != 0;
        segments.push_back(s);
    }

    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        DOPE_LOG_ERROR("Database", "Error stepping LoadSegments for task " + taskId + " (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
    }

    sqlite3_finalize(stmt);
    return segments;
}

bool Database::ClearSegments(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "ClearSegments failed: Database not open.");
        return false;
    }
    const char* sql = "DELETE FROM segments WHERE task_id = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        DOPE_LOG_ERROR("Database", "Failed to prepare ClearSegments statement (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    sqlite3_bind_text(stmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        DOPE_LOG_ERROR("Database", "Failed to execute ClearSegments for task " + taskId + " (rc=" + std::to_string(rc) + "): " + sqlite3_errmsg(db_));
        sqlite3_finalize(stmt);
        return false;
    }

    sqlite3_finalize(stmt);
    return true;
}

bool Database::SaveTask(const DownloadTaskPtr& task) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "SaveTask failed: Database is not open.");
        return false;
    }
    if (!task) {
        DOPE_LOG_ERROR("Database", "SaveTask failed: Task pointer is null.");
        return false;
    }

    const char* sql = R"(
        INSERT OR REPLACE INTO downloads 
        (id, protocol, source_url, target_path, file_name, state, total_bytes, completed_bytes, error_message, etag, last_modified, sha256_hash, category, speed_limit, max_connections, referrer, user_agent, created_at, updated_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 
                COALESCE((SELECT created_at FROM downloads WHERE id = ?), strftime('%s','now')), 
                strftime('%s','now'));
    )";

    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare SaveTask statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    auto prog = task->GetProgress();
    std::string protoStr = ProtocolToString(task->GetProtocol());
    std::string stateStr = DownloadStateToString(task->GetState());

    sqlite3_bind_text(stmt, 1, task->GetId().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, protoStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, task->GetSourceUrl().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, task->GetTargetPath().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, task->GetFileName().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, stateStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(prog.totalBytes));
    sqlite3_bind_int64(stmt, 8, static_cast<sqlite3_int64>(prog.completedBytes));
    sqlite3_bind_text(stmt, 9, task->GetErrorMessage().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 10, task->GetETag().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 11, task->GetLastModified().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 12, task->GetSha256Hash().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 13, task->GetCategory().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 14, static_cast<sqlite3_int64>(task->GetSpeedLimit()));
    sqlite3_bind_int(stmt, 15, static_cast<int>(task->GetMaxConnections()));
    sqlite3_bind_text(stmt, 16, task->GetReferrer().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 17, task->GetUserAgent().c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 18, task->GetId().c_str(), -1, SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to execute SaveTask (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        sqlite3_finalize(stmt);
        return false;
    }

    sqlite3_finalize(stmt);
    return true;
}

bool Database::UpdateTaskState(const TaskId& id, DownloadState state, const std::string& errorMsg) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "UpdateTaskState failed: Database not open.");
        return false;
    }

    const char* sql = "UPDATE downloads SET state = ?, error_message = ?, updated_at = strftime('%s','now') WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare UpdateTaskState statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    std::string stateStr = DownloadStateToString(state);
    sqlite3_bind_text(stmt, 1, stateStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, errorMsg.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, id.c_str(), -1, SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to execute UpdateTaskState (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        sqlite3_finalize(stmt);
        return false;
    }

    sqlite3_finalize(stmt);
    return true;
}

bool Database::UpdateTaskProgress(const TaskId& id, const TaskProgress& progress) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "UpdateTaskProgress failed: Database not open.");
        return false;
    }

    const char* sql = "UPDATE downloads SET total_bytes = ?, completed_bytes = ?, updated_at = strftime('%s','now') WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare UpdateTaskProgress statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(progress.totalBytes));
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(progress.completedBytes));
    sqlite3_bind_text(stmt, 3, id.c_str(), -1, SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to execute UpdateTaskProgress (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        sqlite3_finalize(stmt);
        return false;
    }

    sqlite3_finalize(stmt);
    return true;
}

bool Database::UpdateTaskSourceUrl(const TaskId& id, const std::string& newUrl) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) return false;

    const char* sql = "UPDATE downloads SET source_url = ?, updated_at = strftime('%s','now') WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, newUrl.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, id.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool Database::DeleteTask(const TaskId& id) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "DeleteTask failed: Database not open.");
        return false;
    }

    const char* sql = "DELETE FROM downloads WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare DeleteTask statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to execute DeleteTask (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        sqlite3_finalize(stmt);
        return false;
    }

    sqlite3_finalize(stmt);
    return true;
}

std::vector<DownloadTaskPtr> Database::LoadAllTasks() {
    std::lock_guard<std::mutex> lock(mtx_);
    std::vector<DownloadTaskPtr> tasks;
    if (!db_) {
        DOPE_LOG_ERROR("Database", "LoadAllTasks failed: Database not open.");
        return tasks;
    }

    const char* sql = "SELECT id, protocol, source_url, target_path, file_name, state, total_bytes, completed_bytes, error_message, etag, last_modified, sha256_hash, category, speed_limit, max_connections, referrer, user_agent FROM downloads ORDER BY created_at DESC;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare LoadAllTasks statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return tasks;
    }

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        std::string id = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        std::string protoStr = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        std::string url = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        std::string target = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        std::string name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4));
        std::string stateStr = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
        uint64_t total = static_cast<uint64_t>(sqlite3_column_int64(stmt, 6));
        uint64_t completed = static_cast<uint64_t>(sqlite3_column_int64(stmt, 7));
        const char* err = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
        const char* etag = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
        const char* lastMod = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 10));
        const char* sha256 = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11));
        const char* category = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 12));
        uint64_t speedLimit = static_cast<uint64_t>(sqlite3_column_int64(stmt, 13));
        uint32_t maxConns = static_cast<uint32_t>(sqlite3_column_int(stmt, 14));
        const char* ref = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 15));
        const char* ua = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 16));

        auto task = std::make_shared<DownloadTask>(id, StringToProtocol(protoStr), url, target);
        task->SetFileName(name);
        
        DownloadState state = StringToDownloadState(stateStr);
        // If an unfinished task was interrupted by a process exit/crash while in-flight,
        // restore it cleanly in Paused state so the user or scheduler can resume it without error
        if (state == DownloadState::Downloading || state == DownloadState::Connecting || state == DownloadState::Checking) {
            state = DownloadState::Paused;
        }

        task->ForceState(state);
        task->UpdateProgress(completed, total, 0, 0);
        if (err) task->SetErrorMessage(err);
        if (etag) task->SetETag(etag);
        if (lastMod) task->SetLastModified(lastMod);
        if (sha256) task->SetSha256Hash(sha256);
        if (category && *category) task->SetCategory(category);
        task->SetSpeedLimit(speedLimit);
        task->SetMaxConnections(maxConns);
        if (ref) task->SetReferrer(ref);
        if (ua) task->SetUserAgent(ua);

        tasks.push_back(task);
    }

    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Error stepping LoadAllTasks (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
    }

    sqlite3_finalize(stmt);
    return tasks;
}

bool Database::SetConfigValue(const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "SetConfigValue failed: Database not open.");
        return false;
    }

    const char* sql = "INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?);";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare SetConfigValue statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return false;
    }

    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to execute SetConfigValue (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        sqlite3_finalize(stmt);
        return false;
    }

    sqlite3_finalize(stmt);
    return true;
}

std::string Database::GetConfigValue(const std::string& key, const std::string& defaultValue) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "GetConfigValue failed: Database not open.");
        return defaultValue;
    }

    const char* sql = "SELECT value FROM settings WHERE key = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Failed to prepare GetConfigValue statement (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
        return defaultValue;
    }

    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    std::string result = defaultValue;
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        const char* val = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (val) result = val;
    } else if (rc != SQLITE_DONE) {
        int ext = sqlite3_extended_errcode(db_);
        DOPE_LOG_ERROR("Database", "Error stepping GetConfigValue for key " + key + " (rc=" + std::to_string(rc) + 
                       ", ext=" + std::to_string(ext) + "): " + sqlite3_errmsg(db_));
    }

    sqlite3_finalize(stmt);
    return result;
}

bool Database::SaveTorrentResumeData(const TaskId& taskId, const std::string& infoHash, const std::string& magnetUri, const std::vector<uint8_t>& resumeData) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "SaveTorrentResumeData failed: Database not open.");
        return false;
    }

    const char* sql = "INSERT OR REPLACE INTO torrent_resume_data (task_id, info_hash, magnet_uri, resume_data, updated_at) "
                      "VALUES (?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        DOPE_LOG_ERROR("Database", "Failed to prepare SaveTorrentResumeData statement: " + std::string(sqlite3_errmsg(db_)));
        return false;
    }

    auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    sqlite3_bind_text(stmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, infoHash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, magnetUri.c_str(), -1, SQLITE_TRANSIENT);
    if (!resumeData.empty()) {
        sqlite3_bind_blob(stmt, 4, resumeData.data(), static_cast<int>(resumeData.size()), SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_null(stmt, 4);
    }
    sqlite3_bind_int64(stmt, 5, now);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        DOPE_LOG_ERROR("Database", "Failed to step SaveTorrentResumeData: " + std::string(sqlite3_errmsg(db_)));
        return false;
    }
    return true;
}

bool Database::LoadTorrentResumeData(const TaskId& taskId, std::string& outInfoHash, std::string& outMagnetUri, std::vector<uint8_t>& outResumeData) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) {
        DOPE_LOG_ERROR("Database", "LoadTorrentResumeData failed: Database not open.");
        return false;
    }

    const char* sql = "SELECT info_hash, magnet_uri, resume_data FROM torrent_resume_data WHERE task_id = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        DOPE_LOG_ERROR("Database", "Failed to prepare LoadTorrentResumeData: " + std::string(sqlite3_errmsg(db_)));
        return false;
    }

    sqlite3_bind_text(stmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        const char* hash = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (hash) outInfoHash = hash;
        const char* mag = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        if (mag) outMagnetUri = mag;
        const void* blob = sqlite3_column_blob(stmt, 2);
        int bytes = sqlite3_column_bytes(stmt, 2);
        if (blob && bytes > 0) {
            const uint8_t* bytePtr = static_cast<const uint8_t*>(blob);
            outResumeData.assign(bytePtr, bytePtr + bytes);
        }
        sqlite3_finalize(stmt);
        return true;
    }

    sqlite3_finalize(stmt);
    return false;
}

bool Database::DeleteTorrentResumeData(const TaskId& taskId) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (!db_) return false;

    const char* sql = "DELETE FROM torrent_resume_data WHERE task_id = ?;";
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, taskId.c_str(), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

} // namespace dope
