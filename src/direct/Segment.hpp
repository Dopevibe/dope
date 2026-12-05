#pragma once

#include <cstdint>
#include <string>

namespace dope {

struct Segment {
    uint32_t index{0};
    uint64_t startByte{0};
    uint64_t endByte{0};
    uint64_t currentByte{0};
    bool isCompleted{false};
    bool isActive{false};
    uint64_t speedBytesPerSec{0};
    std::string statusText{"Pending"};
    uint32_t retryCount{0};

    uint64_t Length() const {
        return (endByte >= startByte) ? (endByte - startByte + 1) : 0;
    }

    uint64_t Downloaded() const {
        if (isCompleted) return Length();
        if (currentByte >= startByte) {
            uint64_t diff = currentByte - startByte;
            return (diff > Length()) ? Length() : diff;
        }
        return 0;
    }
};

} // namespace dope
