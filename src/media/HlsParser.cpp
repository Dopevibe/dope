#include "HlsParser.hpp"
#include <sstream>
#include <algorithm>

namespace dope {

std::string HlsParser::ResolveUri(const std::string& base, const std::string& relative) {
    if (relative.rfind("http://", 0) == 0 || relative.rfind("https://", 0) == 0) {
        return relative;
    }
    if (base.empty()) return relative;

    if (relative.rfind("/", 0) == 0) {
        // Absolute path from origin
        auto schemeEnd = base.find("://");
        if (schemeEnd != std::string::npos) {
            auto hostEnd = base.find("/", schemeEnd + 3);
            if (hostEnd != std::string::npos) {
                return base.substr(0, hostEnd) + relative;
            }
            return base + relative;
        }
    }

    // Relative to directory of base
    auto lastSlash = base.find_last_of('/');
    if (lastSlash != std::string::npos) {
        return base.substr(0, lastSlash + 1) + relative;
    }
    return base + "/" + relative;
}

HlsPlaylist HlsParser::Parse(const std::string& manifestContent, const std::string& baseUrl) {
    HlsPlaylist pl;
    std::stringstream ss(manifestContent);
    std::string line;

    bool hasExtM3u = false;
    HlsVariant currentVariant;
    bool expectingVariantUri = false;
    double currentSegmentDuration = 0.0;

    while (std::getline(ss, line)) {
        // Strip trailing CR
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) continue;

        if (line.rfind("#EXTM3U", 0) == 0) {
            hasExtM3u = true;
            continue;
        }

        if (line.rfind("#EXT-X-STREAM-INF:", 0) == 0) {
            pl.isMaster = true;
            expectingVariantUri = true;
            currentVariant = HlsVariant{};

            std::string attrs = line.substr(18);
            // Parse BANDWIDTH=12345
            auto bwPos = attrs.find("BANDWIDTH=");
            if (bwPos != std::string::npos) {
                currentVariant.bandwidth = static_cast<uint32_t>(std::stoul(attrs.substr(bwPos + 10)));
            }

            // Parse RESOLUTION=1920x1080
            auto resPos = attrs.find("RESOLUTION=");
            if (resPos != std::string::npos) {
                auto comma = attrs.find(',', resPos);
                std::string res = attrs.substr(resPos + 11, (comma != std::string::npos) ? (comma - resPos - 11) : std::string::npos);
                currentVariant.resolution = res;
            }

            // Parse CODECS="avc1.4d401f,mp4a.40.2"
            auto codecPos = attrs.find("CODECS=\"");
            if (codecPos != std::string::npos) {
                auto endQuote = attrs.find('\"', codecPos + 8);
                if (endQuote != std::string::npos) {
                    currentVariant.codecs = attrs.substr(codecPos + 8, endQuote - codecPos - 8);
                }
            }
            continue;
        }

        if (line.rfind("#EXT-X-TARGETDURATION:", 0) == 0) {
            pl.targetDuration = static_cast<uint32_t>(std::stoul(line.substr(22)));
            continue;
        }

        if (line.rfind("#EXTINF:", 0) == 0) {
            std::string durStr = line.substr(8);
            auto comma = durStr.find(',');
            if (comma != std::string::npos) durStr = durStr.substr(0, comma);
            try {
                currentSegmentDuration = std::stod(durStr);
            } catch (...) {
                currentSegmentDuration = 0.0;
            }
            continue;
        }

        // Non-tag line
        if (line[0] != '#') {
            if (expectingVariantUri) {
                currentVariant.uri = ResolveUri(baseUrl, line);
                if (currentVariant.resolution.empty() && currentVariant.bandwidth < 128000) {
                    currentVariant.isAudioOnly = true;
                    currentVariant.resolution = "Audio Only";
                }
                pl.variants.push_back(currentVariant);
                expectingVariantUri = false;
            } else {
                HlsSegment seg;
                seg.uri = ResolveUri(baseUrl, line);
                seg.duration = currentSegmentDuration;
                pl.segments.push_back(seg);
                pl.totalDuration += currentSegmentDuration;
                currentSegmentDuration = 0.0;
            }
        }
    }

    return pl;
}

} // namespace dope
