#pragma once

#include "model/DownloadTask.hpp"
#include "Segment.hpp"
#include <vector>
#include <memory>

namespace dope {

class IDirectDownloader {
public:
    virtual ~IDirectDownloader() = default;

    virtual bool Start(const DownloadTaskPtr& task) = 0;
    virtual bool Pause(const TaskId& taskId) = 0;
    virtual bool Resume(const TaskId& taskId) = 0;
    virtual bool Cancel(const TaskId& taskId) = 0;

    virtual std::vector<Segment> GetSegments(const TaskId& taskId) const = 0;
    virtual void SetMaxConnections(uint32_t maxConns) = 0;
    virtual void SetGlobalSpeedLimit(uint64_t bytesPerSec) = 0;
    virtual void SetTaskSpeedLimit(const TaskId& taskId, uint64_t bytesPerSec) = 0;
    virtual bool RefreshUrl(const TaskId& taskId, const std::string& newUrl) = 0;
};

using DirectDownloaderPtr = std::shared_ptr<IDirectDownloader>;

} // namespace dope
