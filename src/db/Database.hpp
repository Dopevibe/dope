#pragma once

#include "model/DownloadTask.hpp"
#include "direct/Segment.hpp"
#include <string>
#include <vector>
#include <mutex>
#include <memory>

struct sqlite3;
struct sqlite3_stmt;

namespace dope {

class Database {
public:
    static Database& Instance() {
        static Database instance;
        return instance;
    }

    bool Open(const std::string& dbPath);
    void Close();
    bool IsOpen() const { return db_ != nullptr; }

    bool InitializeSchema();

    // Task CRUD operations
    bool SaveTask(const DownloadTaskPtr& task);
    bool UpdateTaskState(const TaskId& id, DownloadState state, const std::string& errorMsg = "");
    bool UpdateTaskProgress(const TaskId& id, const TaskProgress& progress);
    bool UpdateTaskSourceUrl(const TaskId& id, const std::string& newUrl);
    bool DeleteTask(const TaskId& id);
    std::vector<DownloadTaskPtr> LoadAllTasks();

    // Segment state persistence
    bool SaveSegments(const TaskId& taskId, const std::vector<Segment>& segments);
    std::vector<Segment> LoadSegments(const TaskId& taskId);
    bool ClearSegments(const TaskId& taskId);

    // Torrent resume data persistence
    bool SaveTorrentResumeData(const TaskId& taskId, const std::string& infoHash, const std::string& magnetUri, const std::vector<uint8_t>& resumeData);
    bool LoadTorrentResumeData(const TaskId& taskId, std::string& outInfoHash, std::string& outMagnetUri, std::vector<uint8_t>& outResumeData);
    bool DeleteTorrentResumeData(const TaskId& taskId);

    // Key-value settings table
    bool SetConfigValue(const std::string& key, const std::string& value);
    std::string GetConfigValue(const std::string& key, const std::string& defaultValue = "");

    // Schema inspection & migration
    bool EnsureColumnExists(const std::string& tableName, const std::string& columnName, const std::string& columnDefinition);

private:
    Database();
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool ExecuteSimple(const std::string& sql);

    sqlite3* db_{nullptr};
    mutable std::mutex mtx_;
};

} // namespace dope
