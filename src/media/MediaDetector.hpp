#pragma once

#include "IMediaDetector.hpp"
#include <string>
#include <vector>

namespace dope {

class MediaDetector : public IMediaDetector {
public:
    MediaDetector() = default;
    ~MediaDetector() override = default;

    std::vector<MediaStreamInfo> InspectUrl(const std::string& pageUrl) override;
    bool RemuxAudioVideo(const std::string& videoFile,
                         const std::string& audioFile,
                         const std::string& outputFile) override;

    // Direct manifest parsing helpers
    std::vector<MediaStreamInfo> ParseHlsManifest(const std::string& manifestText, const std::string& baseUrl);
    std::vector<MediaStreamInfo> ParseDashManifest(const std::string& mpdText, const std::string& baseUrl);

    static bool IsMediaUrl(const std::string& url);
    static std::string DetectFormat(const std::string& url);
};

} // namespace dope
