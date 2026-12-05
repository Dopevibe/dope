#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace dope {

struct BrowserDownloadRequest {
    std::string url;
    std::string masterUrl;
    std::string audioUrl;
    std::string referrer;
    std::string cookies;
    std::string userAgent;
    std::string suggestedFileName;
    std::string mediaFormat;
    std::string pageUrl;
    std::string quality;
    uint64_t contentLength{0};
    int itag{0};
    bool isYouTube{false};
    bool isMediaStream{false};
};

class IBrowserBridge {
public:
    virtual ~IBrowserBridge() = default;

    using RequestCallback = std::function<void(const BrowserDownloadRequest&)>;

    virtual bool StartListening(RequestCallback onDownloadTriggered) = 0;
    virtual void StopListening() = 0;
    virtual bool IsConnected() const = 0;
};

using BrowserBridgePtr = std::shared_ptr<IBrowserBridge>;

} // namespace dope
