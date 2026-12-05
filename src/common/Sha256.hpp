#pragma once

#include <string>
#include <vector>
#include <cstdint>

namespace dope {

class Sha256 {
public:
    Sha256();
    void Update(const uint8_t* data, size_t length);
    void Update(const std::string& data);
    std::string Final();

    static std::string Compute(const std::string& input);
    static std::string Compute(const uint8_t* data, size_t length);
    static std::string ComputeFile(const std::string& filePath);

private:
    void Transform(const uint8_t chunk[64]);

    uint32_t state_[8];
    uint64_t bitCount_{0};
    uint8_t buffer_[64];
};

} // namespace dope
