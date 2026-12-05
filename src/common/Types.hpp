#pragma once

#include <cstdint>
#include <string>
#include <chrono>
#include <optional>
#include <vector>

namespace dope {

using TaskId = std::string;
using Timestamp = std::chrono::system_clock::time_point;

enum class Protocol {
    DirectHttp,
    BitTorrent,
    MediaStream
};

inline std::string ProtocolToString(Protocol proto) {
    switch (proto) {
        case Protocol::DirectHttp: return "DirectHttp";
        case Protocol::BitTorrent: return "BitTorrent";
        case Protocol::MediaStream: return "MediaStream";
    }
    return "Unknown";
}

inline Protocol StringToProtocol(const std::string& str) {
    if (str == "BitTorrent") return Protocol::BitTorrent;
    if (str == "MediaStream") return Protocol::MediaStream;
    return Protocol::DirectHttp;
}

} // namespace dope
