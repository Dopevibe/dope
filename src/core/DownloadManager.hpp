#pragma once

#include "model/DownloadTask.hpp"
#include "direct/IDirectDownloader.hpp"
#include "torrent/ITorrentEngine.hpp"
#include "media/IMediaDetector.hpp"
#include "media/StreamDownloader.hpp"
#include "ipc/IBrowserBridge.hpp"
#include "db/Database.hpp"
#include <unordered_map>
#include <mutex>
#include <vector>
#include <memory>

namespace dope {

class DownloadManager {
public:
    static DownloadManager& Instance() {
        static DownloadManager instance;
        return instance;
    }

    bool Initialize(const std::string& databasePath);
    void Shutdown();

    DownloadTaskPtr CreateTask(Protocol protocol, const std::string& sourceUrl, const std::string& targetPath);
    bool StartTask(const TaskId& taskId);
    bool PauseTask(const TaskId& taskId);
    bool ResumeTask(const TaskId& taskId);
    bool CancelTask(const TaskId& taskId);
    bool DeleteTask(const TaskId& taskId, bool deleteFileFromDisk = false);
    int DeleteCompletedTasks(bool deleteFilesFromDisk = false);
    int DeleteFailedTasks(bool deleteFilesFromDisk = false);
    void PauseAllTasks();
    void ResumeAllTasks();
    void SetGlobalSpeedLimit(uint64_t downloadBps, uint64_t uploadBps = 0);
    void SetTaskSpeedLimit(const TaskId& taskId, uint64_t downloadBps);
    bool RefreshTaskUrl(const TaskId& taskId, const std::string& newUrl);

    DownloadTaskPtr GetTask(const TaskId& taskId) const;
    std::vector<DownloadTaskPtr> GetAllTasks() const;

    void SetDirectDownloader(DirectDownloaderPtr downloader);
    DirectDownloaderPtr GetDirectDownloader() const;
    void SetTorrentEngine(TorrentEnginePtr torrentEngine);
    TorrentEnginePtr GetTorrentEngine() const;
    void SetMediaDetector(MediaDetectorPtr mediaDetector);
    MediaDetectorPtr GetMediaDetector() const;
    void SetStreamDownloader(StreamDownloaderPtr streamDownloader);
    StreamDownloaderPtr GetStreamDownloader() const;
    void SetBrowserBridge(BrowserBridgePtr browserBridge);
    BrowserBridgePtr GetBrowserBridge() const;

private:
    DownloadManager() = default;
    ~DownloadManager();
    DownloadManager(const DownloadManager&) = delete;
    DownloadManager& operator=(const DownloadManager&) = delete;

    mutable std::mutex mtx_;
    std::unordered_map<TaskId, DownloadTaskPtr> tasks_;

    DirectDownloaderPtr directDownloader_;
    TorrentEnginePtr torrentEngine_;
    MediaDetectorPtr mediaDetector_;
    StreamDownloaderPtr streamDownloader_;
    BrowserBridgePtr browserBridge_;
    bool initialized_{false};
};

} // namespace dope
