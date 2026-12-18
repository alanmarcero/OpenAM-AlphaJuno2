// SPDX-License-Identifier: MPL-2.0
#include "Aj2Rom.h"

#include <array>
#include <cstring>

namespace aj2 {
namespace {

struct KnownRom {
    const char* label;
    uint32_t crc32;
    const char* sha256;
    bool isOledMod;
};

constexpr std::array<KnownRom, 3> kKnownRoms {{
    {"Alpha Juno-2 v2.5U (Ver 4.3 2.12 86)", 0x13B9E68Eu,
     "b548d6b2f201b77d493a78a72e4cd0ad401d938fbe3039fdd9de323dd648daf1", false},
    {"Alpha Juno-2 v2.4 (Ver 4.2 12.21 85)", 0xBFEDDA17u,
     "9841078b463ef76cf3da988131fd7bd254b902269bf9764e5f8c161f8f10648d", false},
    {"Alpha Juno-2 v2.5 OLED Mod", 0x1BCA5BC6u,
     "be253622959eec8a85e0d68f9a79f96c497f6a93edc1295f09d66b1ba25b77fc", true},
}};

constexpr uint32_t rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

constexpr uint32_t kShaK[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

void sha256Transform(uint32_t state[8], const uint8_t block[64]) {
    uint32_t w[64]{};
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24)
             | (static_cast<uint32_t>(block[i * 4 + 1]) << 16)
             | (static_cast<uint32_t>(block[i * 4 + 2]) << 8)
             | static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t t1 = h + s1 + ch + kShaK[i] + w[i];
        const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

bool containsAscii(const uint8_t* data, size_t len, const char* needle) {
    const size_t nlen = std::strlen(needle);
    if (nlen == 0 || len < nlen)
        return false;
    for (size_t i = 0; i + nlen <= len; ++i) {
        if (std::memcmp(data + i, needle, nlen) == 0)
            return true;
    }
    return false;
}

} // namespace

uint32_t computeCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = static_cast<uint32_t>(-static_cast<int32_t>(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

std::string computeSha256Hex(const uint8_t* data, size_t len) {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    uint8_t tail[128]{};
    const size_t full = (len / 64u) * 64u;
    for (size_t i = 0; i < full; i += 64u)
        sha256Transform(state, data + i);
    const size_t rem = len - full;
    if (rem > 0)
        std::memcpy(tail, data + full, rem);
    tail[rem] = 0x80;
    const size_t totalTail = (rem < 56u) ? 64u : 128u;
    const uint64_t bitLen = static_cast<uint64_t>(len) * 8u;
    for (int i = 0; i < 8; ++i)
        tail[totalTail - 8 + i] = static_cast<uint8_t>((bitLen >> (56 - i * 8)) & 0xFF);
    sha256Transform(state, tail);
    if (totalTail == 128u)
        sha256Transform(state, tail + 64);

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 8; ++i) {
        for (int n = 0; n < 8; ++n)
            out[static_cast<size_t>(i * 8 + n)] = kHex[(state[i] >> (28 - n * 4)) & 0xF];
    }
    return out;
}

RomMatch identifyAj2Rom(const uint8_t* data, size_t len) {
    RomMatch m;
    if (data == nullptr || len != kRomSize)
        return m;
    m.crc32 = computeCrc32(data, len);
    m.sha256 = computeSha256Hex(data, len);
    for (const auto& k : kKnownRoms) {
        if (m.crc32 == k.crc32 && m.sha256 == k.sha256) {
            m.valid = true;
            m.knownHash = true;
            m.isOledMod = k.isOledMod;
            m.version = k.label;
            return m;
        }
    }
    if (data[0] == 0x01 && containsAscii(data, len, "* Alpha JUNO-2 *")) {
        m.valid = true;
        m.isOledMod = (data[0x1775] == 0x10 && data[0x1782] == 0x90);
        m.version = m.isOledMod ? "Alpha Juno-2 (Custom OLED ROM)" : "Alpha Juno-2 (Custom ROM)";
    }
    return m;
}

} // namespace aj2
