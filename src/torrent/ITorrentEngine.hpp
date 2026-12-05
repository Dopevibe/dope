#pragma once

#include "model/DownloadTask.hpp"
#include "TorrentTypes.hpp"
#include <string>
#include <vector>
#include <memory>

namespace dope {

class ITorrentEngine {
public:
    virtual ~ITorrentEngine() = default;

    virtual bool Initialize(uint16_t listenPort = 6881, bool enableDht = true, bool enablePex = true) = 0;
    virtual void Shutdown() = 0;

    virtual bool AddTorrentFile(const TaskId& taskId, const std::string& torrentFilePath, const std::string& savePath, bool sequential = false) = 0;
    virtual bool AddMagnetUri(const TaskId& taskId, const std::string& magnetUri, const std::string& savePath, bool sequential = false) = 0;

    virtual bool Pause(const TaskId& taskId) = 0;
    virtual bool Resume(const TaskId& taskId) = 0;
    virtual bool Cancel(const TaskId& taskId, bool deleteFiles = false) = 0;

    virtual bool SetSequentialDownload(const TaskId& taskId, bool sequential) = 0;
    virtual bool SetFirstLastPiecePriority(const TaskId& taskId, bool enabled) { (void)taskId; (void)enabled; return false; }
    virtual bool SetFilePriorities(const TaskId& taskId, const std::vector<int>& priorities) = 0;
    virtual bool ForceRecheck(const TaskId& taskId) = 0;
    virtual bool ForceReannounce(const TaskId& taskId) { (void)taskId; return false; }
    virtual bool ForceStart(const TaskId& taskId) { return Resume(taskId); }
    virtual bool MoveStorage(const TaskId& taskId, const std::string& newSavePath) { (void)taskId; (void)newSavePath; return false; }
    virtual bool RenameFile(const TaskId& taskId, int fileIndex, const std::string& newRelativePath) { (void)taskId; (void)fileIndex; (void)newRelativePath; return false; }
    virtual bool SetTrackers(const TaskId& taskId, const std::vector<std::string>& trackerUrls) { (void)taskId; (void)trackerUrls; return false; }
    virtual bool ExportTorrentFile(const TaskId& taskId, const std::string& outputPath) const { (void)taskId; (void)outputPath; return false; }
    virtual std::string GetMagnetUri(const TaskId& taskId) const { (void)taskId; return {}; }
    virtual void SetGlobalLimits(int downloadBytesPerSec, int uploadBytesPerSec) = 0;
    virtual void SetTaskLimits(const TaskId& taskId, int downloadBytesPerSec, int uploadBytesPerSec) = 0;

    virtual TorrentStats GetStats(const TaskId& taskId) const = 0;
    virtual std::vector<PeerInfo> GetPeers(const TaskId& taskId) const = 0;
    virtual std::vector<TrackerInfo> GetTrackers(const TaskId& taskId) const = 0;
    virtual std::vector<TorrentFileInfo> GetFiles(const TaskId& taskId) const = 0;
    virtual std::vector<int> GetPieceAvailability(const TaskId& taskId) const = 0;
    virtual bool HasTask(const TaskId& taskId) const = 0;

    // Duplicate detection, tracker merge, and live magnet metadata preview (qBittorrent-style)
    virtual TaskId FindTaskByInfoHash(const std::string& infoHashHex) const { (void)infoHashHex; return {}; }
    virtual bool MergeTrackersFromSource(const TaskId& existingTaskId, const std::string& source) { (void)existingTaskId; (void)source; return false; }
    virtual std::string StartMetadataPreview(const std::string& magnetUri) { (void)magnetUri; return {}; }
    virtual TorrentPreviewInfo PollMetadataPreview(const std::string& infoHashHex) const { (void)infoHashHex; return {}; }
    virtual void CancelMetadataPreview(const std::string& infoHashHex) { (void)infoHashHex; }
};

using TorrentEnginePtr = std::shared_ptr<ITorrentEngine>;

} // namespace dope
