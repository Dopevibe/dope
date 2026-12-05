#pragma once

#include <string>
#include <vector>
#include <cstdint>

namespace dope {

struct HlsVariant {
    std::string uri;
    uint32_t bandwidth{0};
    std::string resolution; // "1920x1080", "1280x720", etc.
    std::string codecs;
    bool isAudioOnly{false};
};

struct HlsSegment {
    std::string uri;
    double duration{0.0};
    uint64_t byteOffset{0};
    uint64_t byteLength{0};
};

struct HlsPlaylist {
    bool isMaster{false};
    std::vector<HlsVariant> variants;
    std::vector<HlsSegment> segments;
    double totalDuration{0.0};
    uint32_t targetDuration{0};
};

class HlsParser {
public:
    static HlsPlaylist Parse(const std::string& manifestContent, const std::string& baseUrl = "");
    static std::string ResolveUri(const std::string& base, const std::string& relative);
};

} // namespace dope
