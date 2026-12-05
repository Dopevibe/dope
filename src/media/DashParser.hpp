#pragma once

#include <string>
#include <vector>
#include <cstdint>

namespace dope {

struct DashRepresentation {
    std::string id;
    uint32_t bandwidth{0};
    uint32_t width{0};
    uint32_t height{0};
    std::string mimeType;
    std::string codecs;
    std::string baseUrl;
    bool isAudio{false};
};

struct DashManifest {
    std::string mediaDuration;
    std::vector<DashRepresentation> videoRepresentations;
    std::vector<DashRepresentation> audioRepresentations;
};

class DashParser {
public:
    static DashManifest Parse(const std::string& mpdXmlContent, const std::string& baseUrl = "");
    static std::string ResolveUri(const std::string& base, const std::string& relative);
};

} // namespace dope
