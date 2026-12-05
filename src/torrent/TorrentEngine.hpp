#pragma once

#include "ITorrentEngine.hpp"
#include "TorrentTypes.hpp"
#include "common/Logger.hpp"
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/write_resume_data.hpp>
#include <libtorrent/alert_types.hpp>

#include <thread>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <memory>
#include <vector>
#include <string>

namespace dope {

class TorrentEngine : public ITorrentEngine {
public:
    TorrentEngine();
    ~TorrentEngine() override;

    bool Initialize(uint16_t listenPort = 6881, bool enableDht = true, bool enablePex = true) override;
    void Shutdown() override;

    bool AddTorrentFile(const TaskId& taskId, const std::string& torrentFilePath, const std::string& savePath, bool sequential = false) override;
    bool AddMagnetUri(const TaskId& taskId, const std::string& magnetUri, const std::string& savePath, bool sequential = false) override;

    bool Pause(const TaskId& taskId) override;
    virtual bool Resume(const TaskId& taskId) override;
    bool Cancel(const TaskId& taskId, bool deleteFiles = false) override;

    bool SetSequentialDownload(const TaskId& taskId, bool sequential) override;
    bool SetFirstLastPiecePriority(const TaskId& taskId, bool enabled) override;
    bool SetFilePriorities(const TaskId& taskId, const std::vector<int>& priorities) override;
    bool ForceRecheck(const TaskId& taskId) override;
    bool ForceReannounce(const TaskId& taskId) override;
    bool ForceStart(const TaskId& taskId) override;
    bool MoveStorage(const TaskId& taskId, const std::string& newSavePath) override;
    bool RenameFile(const TaskId& taskId, int fileIndex, const std::string& newRelativePath) override;
    bool SetTrackers(const TaskId& taskId, const std::vector<std::string>& trackerUrls) override;
    bool ExportTorrentFile(const TaskId& taskId, const std::string& outputPath) const override;
    std::string GetMagnetUri(const TaskId& taskId) const override;
    void SetGlobalLimits(int downloadBytesPerSec, int uploadBytesPerSec) override;
    void SetTaskLimits(const TaskId& taskId, int downloadBytesPerSec, int uploadBytesPerSec) override;

    static TorrentPreviewInfo InspectTorrentFile(const std::string& torrentFilePath);
    static TorrentPreviewInfo InspectMagnetUri(const std::string& magnetUri);

    TorrentStats GetStats(const TaskId& taskId) const override;
    std::vector<PeerInfo> GetPeers(const TaskId& taskId) const override;
    std::vector<TrackerInfo> GetTrackers(const TaskId& taskId) const override;
    std::vector<TorrentFileInfo> GetFiles(const TaskId& taskId) const override;
    std::vector<int> GetPieceAvailability(const TaskId& taskId) const override;
    bool HasTask(const TaskId& taskId) const override;

    TaskId FindTaskByInfoHash(const std::string& infoHashHex) const override;
    bool MergeTrackersFromSource(const TaskId& existingTaskId, const std::string& source) override;
    std::string StartMetadataPreview(const std::string& magnetUri) override;
    TorrentPreviewInfo PollMetadataPreview(const std::string& infoHashHex) const override;
    void CancelMetadataPreview(const std::string& infoHashHex) override;

    // Helper for direct session access in tests if needed
    lt::session* GetSession() { return session_.get(); }

private:
    struct TaskHandleEntry {
        TaskId taskId;
        lt::torrent_handle handle;
        std::string source; // file path or magnet
        std::string savePath;
        bool isMagnet{false};
        bool sequential{false};
        std::string infoHash;
    };

    void AlertWorkerThread();
    void HandleAlert(lt::alert* alert);
    std::string SanitizeRelativePath(const std::string& rawPath) const;

    std::unique_ptr<lt::session> session_;
    std::thread alertThread_;
    std::atomic<bool> running_{false};

    mutable std::mutex mtx_;
    std::unordered_map<TaskId, TaskHandleEntry> tasksById_;
    std::unordered_map<std::string, TaskId> taskByHashHex_; // lowercase sha1 hex -> TaskId
    std::unordered_map<std::string, lt::torrent_handle> previewHandlesByHash_;
    std::unordered_map<std::string, std::shared_ptr<const lt::torrent_info>> cachedMetadataByHash_;
};

} // namespace dope
