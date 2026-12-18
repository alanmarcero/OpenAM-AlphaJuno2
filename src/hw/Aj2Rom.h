// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace aj2 {

constexpr size_t kRomSize = 16384;

struct RomMatch {
    bool valid = false;
    bool knownHash = false;
    bool isOledMod = false;
    std::string version;
    std::string sha256;
    uint32_t crc32 = 0;
};

uint32_t computeCrc32(const uint8_t* data, size_t len);
std::string computeSha256Hex(const uint8_t* data, size_t len);
RomMatch identifyAj2Rom(const uint8_t* data, size_t len);

} // namespace aj2
