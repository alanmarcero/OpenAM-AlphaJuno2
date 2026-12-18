// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Aj2Params.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aj2 {

constexpr uint8_t kRolandId = 0x41;
constexpr uint8_t kModelAlphaJuno = 0x23;
constexpr uint8_t kFormatTone = 0x20;
constexpr uint8_t kGroupTone = 0x01;

constexpr uint8_t kOpApr = 0x35;
constexpr uint8_t kOpIpr = 0x36;
constexpr uint8_t kOpBld = 0x37;
constexpr uint8_t kOpWsf = 0x40;
constexpr uint8_t kOpRqf = 0x41;
constexpr uint8_t kOpDat = 0x42;
constexpr uint8_t kOpAck = 0x43;
constexpr uint8_t kOpEof = 0x45;
constexpr uint8_t kOpErr = 0x4E;
constexpr uint8_t kOpRjc = 0x4F;

// Verified 6-bit Alpha Juno-2 charset at ROM 0x3441.
constexpr char kCharset64[65] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -";

using PackedTone31 = std::array<uint8_t, 31>;

struct Tone {
    std::array<uint8_t, kToneParamCount> params{}; // Stored in quantized SysEx byte range (0..127)
    std::array<uint8_t, 10> nameIdx{};             // 6-bit indices into kCharset64
    bool hasExtPerf = false;
    uint8_t modSens = 0x20;                        // Optional APR byte 0x2E -> IRAM 0x6D
    uint8_t portaTime = 0x14;                      // Optional APR byte 0x2F -> IRAM 0x6C

    Tone();
    std::string name() const;
    void setName(const std::string& ascii);
    bool operator==(const Tone& o) const = default;
};

struct IprChange {
    uint8_t param = 0;
    uint8_t value = 0;
};

struct ParsedSysex {
    std::vector<Tone> tones;
    std::vector<IprChange> iprChanges;
    std::vector<uint8_t> handshakes;
    int firstProgram = 0;
    int invalidFrames = 0;
};

uint8_t charToIndex(char c) noexcept;
char indexToChar(uint8_t idx) noexcept;

PackedTone31 packTone31(const Tone& tone) noexcept;
Tone unpackTone31(const PackedTone31& rec) noexcept;

uint8_t computeRolandChecksum(const uint8_t* data, size_t len) noexcept;
bool verifyRolandChecksum(const uint8_t* data, size_t len, uint8_t checksum) noexcept;
bool isMidiLegalSysex(const uint8_t* data, size_t len) noexcept;

std::vector<uint8_t> encodeApr(const Tone& tone, uint8_t channel = 0, bool includeExtPerf = false);
std::vector<uint8_t> encodeIpr(uint8_t param, uint8_t sysexVal, uint8_t channel = 0);
std::vector<uint8_t> encodeBldPacket(const std::vector<Tone>& tones, size_t offset, size_t count, uint8_t channel = 0);
std::vector<uint8_t> encodeBldBank(const std::vector<Tone>& tones, uint8_t channel = 0);
std::vector<uint8_t> encodeDatPacket(const std::vector<Tone>& tones, size_t offset, uint8_t channel = 0);
std::vector<uint8_t> encodeHandshake(uint8_t opcode, uint8_t channel = 0);

ParsedSysex parseSysexStream(const uint8_t* data, size_t len);
std::vector<uint8_t> extractSysexFromMidi(const uint8_t* data, size_t len);

// LCD menu index (0..35) <-> SysEx parameter index (0..35) via ROM 0x2288 table.
uint8_t lcdIndexToSysex(uint8_t lcdIdx) noexcept;
uint8_t sysexIndexToLcd(uint8_t sysexIdx) noexcept;

} // namespace aj2
