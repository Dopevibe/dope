#pragma once

#include <string>
#include <vector>
#include <memory>
#include <cstdint>

namespace dope {

struct MediaStreamInfo {
    std::string streamId;
    std::string format;
    std::string resolution; // e.g. "1080p", "4K", "Audio Only"
    uint32_t fps{0};
    uint64_t estimatedSizeBytes{0};
    std::string videoUrl;
    std::string audioUrl;
    bool requiresMuxing{false};
};

class IMediaDetector {
public:
    virtual ~IMediaDetector() = default;

    virtual std::vector<MediaStreamInfo> InspectUrl(const std::string& pageUrl) = 0;
    virtual bool RemuxAudioVideo(const std::string& videoFile,
                                const std::string& audioFile,
                                const std::string& outputFile) = 0;
};

using MediaDetectorPtr = std::shared_ptr<IMediaDetector>;

} // namespace dope
