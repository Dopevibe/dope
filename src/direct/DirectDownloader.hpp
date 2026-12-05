#pragma once

#include "IDirectDownloader.hpp"
#include "Segment.hpp"
#include "model/DownloadTask.hpp"
#include <unordered_map>
#include <vector>
#include <string>
#include <mutex>
#include <atomic>
#include <thread>
#include <memory>
#include <chrono>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#endif

namespace dope {

struct SharedCurlContext;

enum class StorageStrategy {
    Auto,
    ForceSparseNtfs,
    ForceSegmentedExFat
};

struct HttpProbeResult {
    long httpCode{0};
    uint64_t totalBytes{0};
    bool supportsRange{false};
    bool isChunked{false};
    long retryAfterSeconds{0};
    std::string etag;
    std::string lastModified;
    std::string suggestedFileName;
    std::string contentType;
    std::string finalUrl;
    std::string errorMsg;
};

struct TaskContext {
    DownloadTaskPtr task;
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> isPaused{false};
    std::atomic<bool> isCompleted{false};
    std::atomic<bool> diskError{false};

    HttpProbeResult probe;
    mutable std::mutex urlMtx;
    std::string activeUrl;
    std::chrono::steady_clock::time_point lastUrlRefresh{};
    std::shared_ptr<SharedCurlContext> curlShare;
    std::string partFilePath;
    std::string segmentDirPath;
    bool useSegmentedParts{false};
    bool useSparseFile{false};
    bool expectBinaryPayload{false};

    mutable std::mutex segmentsMtx;
    std::vector<Segment> segments;
    std::vector<std::thread> workers;
    std::thread coordinatorThread;

    std::atomic<uint32_t> activeWorkers{0};
    std::atomic<uint64_t> totalDownloadedBytes{0};
    std::atomic<uint64_t> speedLimitBytesPerSec{0};
    std::atomic<uint32_t> rateLimitHits{0};
    uint64_t speedBytesPerSec{0};

    // Token bucket for smooth speed limiting
    std::mutex bucketMtx;
    double bucketTokens{0.0};
    std::chrono::steady_clock::time_point lastBucketRefill{std::chrono::steady_clock::now()};

    uint32_t maxConnections{16};
};

class DirectDownloader : public IDirectDownloader {
public:
    DirectDownloader();
    ~DirectDownloader() override;

    bool Start(const DownloadTaskPtr& task) override;
    bool Pause(const TaskId& taskId) override;
    bool Resume(const TaskId& taskId) override;
    bool Cancel(const TaskId& taskId) override;

    std::vector<Segment> GetSegments(const TaskId& taskId) const override;
    void SetMaxConnections(uint32_t maxConns) override;
    void SetGlobalSpeedLimit(uint64_t bytesPerSec) override;
    void SetTaskSpeedLimit(const TaskId& taskId, uint64_t bytesPerSec) override;
    bool RefreshUrl(const TaskId& taskId, const std::string& newUrl) override;

    void SetStorageStrategyForTesting(StorageStrategy strategy) { storageStrategy_ = strategy; }
    static bool VolumeSupportsSparseFiles(const std::string& filePathUtf8);
    static bool EnsureParentDirectories(const std::string& filePathUtf8);

    // Direct synchronous or probe inspection
    static HttpProbeResult ProbeUrl(const std::string& url,
                                    const std::string& referrer = "",
                                    const std::string& cookies = "",
                                    const std::string& userAgent = "",
                                    std::shared_ptr<SharedCurlContext> sharedCtx = nullptr);

private:
    void RunTaskCoordinator(std::shared_ptr<TaskContext> ctx);
    void WorkerLoop(std::shared_ptr<TaskContext> ctx, uint32_t initialSegmentIndex);
    bool TryStealWork(std::shared_ptr<TaskContext> ctx, uint32_t& outNewSegmentIndex);

    bool PrepareStorage(std::shared_ptr<TaskContext> ctx);
    bool FinalizeFile(std::shared_ptr<TaskContext> ctx);
    bool TryRefreshEffectiveUrl(std::shared_ptr<TaskContext> ctx);
    void ThrottleWrite(std::shared_ptr<TaskContext> ctx, size_t bytes);
    uint64_t EffectiveTaskSpeedLimit(const std::shared_ptr<TaskContext>& ctx) const;

    mutable std::mutex tasksMtx_;
    std::unordered_map<TaskId, std::shared_ptr<TaskContext>> activeContexts_;
    std::unordered_map<TaskId, std::vector<Segment>> cachedSegments_;
    std::atomic<uint32_t> defaultMaxConnections_{16};
    std::atomic<uint64_t> globalSpeedLimit_{0};
    std::atomic<StorageStrategy> storageStrategy_{StorageStrategy::Auto};

    std::mutex hashThreadsMtx_;
    std::vector<std::thread> hashThreads_;
};

} // namespace dope
