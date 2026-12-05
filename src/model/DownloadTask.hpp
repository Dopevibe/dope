#pragma once

#include "common/Types.hpp"
#include "DownloadState.hpp"
#include <string>
#include <vector>
#include <cstdint>
#include <mutex>
#include <memory>

namespace dope {

struct TaskProgress {
    uint64_t totalBytes{0};
    uint64_t completedBytes{0};
    uint64_t downloadSpeedBytesPerSec{0};
    uint64_t uploadSpeedBytesPerSec{0};
    uint32_t activeConnections{0};
    uint32_t seeds{0};
    uint32_t peers{0};
    double progressPercent{0.0};
    int64_t etaSeconds{-1};
    // Live exFAT / post-download rebuild telemetry (kept separate from network speed)
    uint64_t mergeBytesCompleted{0};
    uint64_t mergeBytesTotal{0};
    uint64_t mergeDiskSpeedBps{0};
    int64_t mergeEtaSeconds{-1};
};

class DownloadTask {
public:
    DownloadTask(TaskId id, Protocol protocol, std::string sourceUrl, std::string targetPath)
        : id_(std::move(id)),
          protocol_(protocol),
          sourceUrl_(std::move(sourceUrl)),
          targetPath_(std::move(targetPath)),
          state_(DownloadState::Queued) {}

    const TaskId& GetId() const { return id_; }
    Protocol GetProtocol() const { return protocol_; }
    std::string GetSourceUrl() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return sourceUrl_;
    }
    void SetSourceUrl(std::string url) {
        std::lock_guard<std::mutex> lock(mtx_);
        sourceUrl_ = std::move(url);
    }
    std::string GetTargetPath() const { 
        std::lock_guard<std::mutex> lock(mtx_);
        return targetPath_; 
    }
    void SetTargetPath(std::string path) {
        std::lock_guard<std::mutex> lock(mtx_);
        targetPath_ = std::move(path);
    }
    std::string GetFileName() const { 
        std::lock_guard<std::mutex> lock(mtx_);
        return fileName_; 
    }
    void SetFileName(std::string name) { 
        std::lock_guard<std::mutex> lock(mtx_);
        fileName_ = std::move(name); 
    }

    std::string GetReferrer() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return referrer_;
    }
    void SetReferrer(std::string r) {
        std::lock_guard<std::mutex> lock(mtx_);
        referrer_ = std::move(r);
    }

    std::string GetCookies() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return cookies_;
    }
    void SetCookies(std::string c) {
        std::lock_guard<std::mutex> lock(mtx_);
        cookies_ = std::move(c);
    }

    std::string GetUserAgent() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return userAgent_;
    }
    void SetUserAgent(std::string ua) {
        std::lock_guard<std::mutex> lock(mtx_);
        userAgent_ = std::move(ua);
    }

    std::string GetMasterUrl() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return masterUrl_;
    }
    void SetMasterUrl(std::string m) {
        std::lock_guard<std::mutex> lock(mtx_);
        masterUrl_ = std::move(m);
    }

    std::string GetAudioUrl() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return audioUrl_;
    }
    void SetAudioUrl(std::string a) {
        std::lock_guard<std::mutex> lock(mtx_);
        audioUrl_ = std::move(a);
    }

    std::string GetCategory() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return category_;
    }
    void SetCategory(std::string cat) {
        std::lock_guard<std::mutex> lock(mtx_);
        category_ = std::move(cat);
    }

    uint64_t GetSpeedLimit() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return speedLimitBytesPerSec_;
    }
    void SetSpeedLimit(uint64_t bytesPerSec) {
        std::lock_guard<std::mutex> lock(mtx_);
        speedLimitBytesPerSec_ = bytesPerSec;
    }

    uint32_t GetMaxConnections() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return maxConnections_;
    }
    void SetMaxConnections(uint32_t conns) {
        std::lock_guard<std::mutex> lock(mtx_);
        maxConnections_ = conns;
    }

    int GetCompletionAction() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return completionAction_;
    }
    void SetCompletionAction(int actionMask) {
        std::lock_guard<std::mutex> lock(mtx_);
        completionAction_ = actionMask;
    }

    std::string GetStorageMode() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return storageMode_;
    }
    void SetStorageMode(std::string mode) {
        std::lock_guard<std::mutex> lock(mtx_);
        storageMode_ = std::move(mode);
    }

    int GetResumeCapable() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return resumeCapable_;
    }
    void SetResumeCapable(int cap) {
        std::lock_guard<std::mutex> lock(mtx_);
        resumeCapable_ = cap;
    }

    std::string GetStreamStage() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return streamStage_;
    }
    void SetStreamStage(std::string stage) {
        std::lock_guard<std::mutex> lock(mtx_);
        streamStage_ = std::move(stage);
    }

    std::string GetSpeculativeTempPath() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return speculativeTempPath_;
    }
    void SetSpeculativeTempPath(std::string path) {
        std::lock_guard<std::mutex> lock(mtx_);
        speculativeTempPath_ = std::move(path);
    }

    struct CachedHttpProbe {
        bool valid{false};
        long httpCode{0};
        uint64_t totalBytes{0};
        bool supportsRange{false};
        bool isChunked{false};
        std::string etag;
        std::string lastModified;
        std::string contentType;
        std::string finalUrl;
    };

    CachedHttpProbe TakeCachedProbe() {
        std::lock_guard<std::mutex> lock(mtx_);
        CachedHttpProbe out = std::move(cachedProbe_);
        cachedProbe_ = CachedHttpProbe{};
        return out;
    }
    void SetCachedProbe(CachedHttpProbe p) {
        std::lock_guard<std::mutex> lock(mtx_);
        cachedProbe_ = std::move(p);
    }

    DownloadState GetState() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return state_;
    }

    bool SetState(DownloadState newState) {
        std::lock_guard<std::mutex> lock(mtx_);
        if (IsValidTransition(state_, newState)) {
            state_ = newState;
            if (newState == DownloadState::Completed) {
                if (progress_.totalBytes > 0) {
                    progress_.completedBytes = progress_.totalBytes;
                    progress_.progressPercent = 100.0;
                } else if (progress_.completedBytes > 0) {
                    progress_.progressPercent = 100.0;
                }
                progress_.downloadSpeedBytesPerSec = 0;
                progress_.activeConnections = 0;
                progress_.etaSeconds = 0;
            }
            return true;
        }
        return false;
    }

    void ForceState(DownloadState state) {
        std::lock_guard<std::mutex> lock(mtx_);
        state_ = state;
        if (state == DownloadState::Completed) {
            if (progress_.totalBytes > 0) {
                progress_.completedBytes = progress_.totalBytes;
                progress_.progressPercent = 100.0;
            } else if (progress_.completedBytes > 0) {
                progress_.progressPercent = 100.0;
            }
            progress_.downloadSpeedBytesPerSec = 0;
            progress_.activeConnections = 0;
            progress_.etaSeconds = 0;
        }
    }

    TaskProgress GetProgress() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return progress_;
    }

    void SetProgress(const TaskProgress& prog) {
        std::lock_guard<std::mutex> lock(mtx_);
        progress_ = prog;
    }

    void UpdateProgress(uint64_t completed, uint64_t total, uint64_t speed, uint32_t activeConns) {
        std::lock_guard<std::mutex> lock(mtx_);
        progress_.completedBytes = completed;
        progress_.totalBytes = total;
        progress_.downloadSpeedBytesPerSec = speed;
        progress_.activeConnections = activeConns;

        if (total > 0) {
            double pct = (static_cast<double>(completed) / static_cast<double>(total)) * 100.0;
            if (pct > 100.0) pct = 100.0;
            if (state_ != DownloadState::Completed && pct >= 100.0) {
                pct = 99.9;
            }
            progress_.progressPercent = pct;
            if (speed > 0 && completed < total) {
                progress_.etaSeconds = static_cast<int64_t>((total - completed) / speed);
            } else if (state_ == DownloadState::Completed) {
                progress_.etaSeconds = 0;
            } else {
                progress_.etaSeconds = -1;
            }
        } else {
            progress_.progressPercent = 0.0;
            progress_.etaSeconds = -1;
        }
    }

    std::string GetErrorMessage() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return errorMessage_;
    }

    void SetErrorMessage(std::string err) {
        std::lock_guard<std::mutex> lock(mtx_);
        errorMessage_ = std::move(err);
    }

    std::string GetETag() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return etag_;
    }

    void SetETag(std::string etag) {
        std::lock_guard<std::mutex> lock(mtx_);
        etag_ = std::move(etag);
    }

    std::string GetLastModified() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return lastModified_;
    }

    void SetLastModified(std::string lm) {
        std::lock_guard<std::mutex> lock(mtx_);
        lastModified_ = std::move(lm);
    }

    std::string GetSha256Hash() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return sha256Hash_;
    }

    void SetSha256Hash(std::string hash) {
        std::lock_guard<std::mutex> lock(mtx_);
        sha256Hash_ = std::move(hash);
    }

private:
    TaskId id_;
    Protocol protocol_;
    std::string sourceUrl_;
    std::string targetPath_;
    std::string fileName_{"download.bin"};
    std::string referrer_;
    std::string cookies_;
    std::string userAgent_;
    std::string masterUrl_;
    std::string audioUrl_;
    std::string category_{"General"};
    uint64_t speedLimitBytesPerSec_{0};
    uint32_t maxConnections_{0};
    int completionAction_{0};
    std::string storageMode_{"Auto"};
    int resumeCapable_{-1}; // -1 = Checking, 0 = No, 1 = Yes
    std::string streamStage_;
    std::string speculativeTempPath_;
    CachedHttpProbe cachedProbe_;

    mutable std::mutex mtx_;
    DownloadState state_;
    TaskProgress progress_;
    std::string errorMessage_;
    std::string etag_;
    std::string lastModified_;
    std::string sha256Hash_;
};

using DownloadTaskPtr = std::shared_ptr<DownloadTask>;

// Events published to EventBus
struct TaskAddedEvent {
    DownloadTaskPtr task;
};

struct TaskStateChangedEvent {
    TaskId taskId;
    DownloadState oldState;
    DownloadState newState;
};

struct TaskProgressUpdatedEvent {
    TaskId taskId;
    TaskProgress progress;
};

struct TaskRemovedEvent {
    TaskId taskId;
};

} // namespace dope
