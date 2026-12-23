// SPDX-License-Identifier: MPL-2.0
#include "Aj2Sysex.h"

#include <algorithm>

namespace aj2 {
namespace {

bool allDataBytesLegal(const uint8_t* body, size_t len) noexcept {
    for (size_t i = 0; i < len; ++i) {
        if (body[i] >= 0x80)
            return false;
    }
    return true;
}

void decodeNibbledTones(const uint8_t* payload, size_t payloadLen, std::vector<Tone>& out) {
    const size_t count = payloadLen / 64u;
    for (size_t t = 0; t < count; ++t) {
        const uint8_t* nib = payload + t * 64u;
        PackedTone31 rec{};
        for (size_t b = 0; b < 31u; ++b) {
            const uint8_t lo = nib[b * 2u] & 0x0F;
            const uint8_t hi = nib[b * 2u + 1u] & 0x0F;
            rec[b] = static_cast<uint8_t>((hi << 4) | lo);
        }
        out.push_back(unpackTone31(rec));
    }
}

void parseAprFrame(const uint8_t* msg, size_t len, ParsedSysex& out) {
    if (len < 44u || msg[5] != kFormatTone || msg[6] != kGroupTone) {
        ++out.invalidFrames;
        return;
    }
    const size_t payloadLen = len - 8u;
    if (payloadLen != 36u && payloadLen != 46u && payloadLen != 48u) {
        ++out.invalidFrames;
        return;
    }
    Tone t;
    for (int i = 0; i < kToneParamCount; ++i)
        t.params[static_cast<size_t>(i)] = quantizeSysexValue(i, msg[7u + static_cast<size_t>(i)]);
    if (payloadLen >= 46u) {
        for (size_t i = 0; i < 10u; ++i)
            t.nameIdx[i] = msg[43u + i] & 0x3F;
    }
    if (payloadLen == 48u) {
        t.hasExtPerf = true;
        t.modSens = msg[53u] & 0x7F;
        t.portaTime = msg[54u] & 0x7F;
    }
    out.tones.push_back(t);
}

void parseIprFrame(const uint8_t* msg, size_t len, ParsedSysex& out) {
    if (len < 10u || msg[5] != kFormatTone || msg[6] != kGroupTone) {
        ++out.invalidFrames;
        return;
    }
    const size_t payloadLen = len - 8u;
    if ((payloadLen & 1u) != 0u) {
        ++out.invalidFrames;
        return;
    }
    for (size_t i = 0; i < payloadLen; i += 2u) {
        const uint8_t p = msg[7u + i];
        const uint8_t v = msg[8u + i];
        if (p < kToneParamCount) {
            out.iprChanges.push_back({p, quantizeSysexValue(p, v)});
            continue;
        }
        if (p == 0x2E || p == 0x2F)
            out.iprChanges.push_back({p, static_cast<uint8_t>(v & 0x7F)});
    }
}

void parseBldFrame(const uint8_t* msg, size_t len, ParsedSysex& out) {
    if (len < 74u || msg[5] != kFormatTone || msg[6] != kGroupTone) {
        ++out.invalidFrames;
        return;
    }
    const size_t payloadLen = len - 10u;
    if ((payloadLen % 64u) != 0u) {
        ++out.invalidFrames;
        return;
    }
    if (out.tones.empty())
        out.firstProgram = msg[8] & 0x3F;
    decodeNibbledTones(msg + 9u, payloadLen, out.tones);
}

void parseDatFrame(const uint8_t* msg, size_t len, ParsedSysex& out) {
    if (len < 71u) {
        ++out.invalidFrames;
        return;
    }
    const size_t payloadLen = len - 7u;
    if ((payloadLen % 64u) != 0u) {
        ++out.invalidFrames;
        return;
    }
    const uint8_t checksum = msg[len - 2u];
    if (!verifySysexChecksum(msg + 5u, payloadLen, checksum)) {
        ++out.invalidFrames;
        return;
    }
    decodeNibbledTones(msg + 5u, payloadLen, out.tones);
}

bool readVlq(const uint8_t* data, size_t len, size_t& pos, uint32_t& value) noexcept {
    value = 0;
    for (int i = 0; i < 4; ++i) {
        if (pos >= len)
            return false;
        const uint8_t b = data[pos++];
        value = (value << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0u)
            return true;
    }
    return false;
}

uint32_t readBe32(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24)
         | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8)
         | static_cast<uint32_t>(p[3]);
}

void appendNibbledRecord(const PackedTone31& rec, std::vector<uint8_t>& out) {
    for (uint8_t b : rec) {
        out.push_back(static_cast<uint8_t>(b & 0x0F));
        out.push_back(static_cast<uint8_t>((b >> 4) & 0x0F));
    }
    out.push_back(0x00);
    out.push_back(0x00);
}

} // namespace

Tone::Tone() {
    for (int i = 0; i < kToneParamCount; ++i)
        params[static_cast<size_t>(i)] = uiToSysexValue(i, kParamSpecs[static_cast<size_t>(i)].defaultUi);
    setName("PolySynth1");
}

std::string Tone::name() const {
    std::string out(10, ' ');
    for (size_t i = 0; i < 10u; ++i)
        out[i] = indexToChar(nameIdx[i]);
    return out;
}

void Tone::setName(const std::string& ascii) {
    nameIdx.fill(62);
    const size_t n = std::min<size_t>(ascii.size(), 10u);
    for (size_t i = 0; i < n; ++i)
        nameIdx[i] = charToIndex(ascii[i]);
}

uint8_t charToIndex(char c) noexcept {
    if (c >= 'A' && c <= 'Z')
        return static_cast<uint8_t>(c - 'A');
    if (c >= 'a' && c <= 'z')
        return static_cast<uint8_t>(26 + (c - 'a'));
    if (c >= '0' && c <= '9')
        return static_cast<uint8_t>(52 + (c - '0'));
    if (c == '-')
        return 63;
    return 62;
}

char indexToChar(uint8_t idx) noexcept {
    return kCharset64[idx & 0x3F];
}

PackedTone31 packTone31(const Tone& tone) noexcept {
    PackedTone31 rec{};
    const auto p = [&](int i) -> uint8_t { return tone.params[static_cast<size_t>(i)] & 0x7F; };

    rec[0] = static_cast<uint8_t>((((p(kDcoAfter) >> 3) & 0x0F) << 4) | ((p(kVcfKeyFollow) >> 3) & 0x0F));
    rec[1] = static_cast<uint8_t>((((p(kVcfAfter) >> 3) & 0x0F) << 4) | ((p(kVcaAfter) >> 3) & 0x0F));
    rec[2] = static_cast<uint8_t>((((p(kEnvKeyFollow) >> 3) & 0x0F) << 4) | (p(kBenderRange) & 0x0F));

    const uint8_t iram2f = static_cast<uint8_t>(
        ((p(kChorusOn) & 1u) << 6)
        | ((p(kDcoEnvMode) & 3u) << 4)
        | ((p(kVcfEnvMode) & 3u) << 2)
        | (p(kVcaEnvMode) & 3u));
    const uint8_t iram30 = static_cast<uint8_t>(
        ((p(kDcoSub) & 7u) << 5)
        | ((p(kDcoSaw) & 7u) << 2)
        | (p(kDcoPulse) & 3u));
    const uint8_t iram31 = static_cast<uint8_t>(
        ((p(kHpfFreq) & 3u) << 6)
        | ((p(kDcoRange) & 3u) << 4)
        | ((p(kDcoSubLevel) & 3u) << 2)
        | (p(kDcoNoiseLevel) & 3u));

    const std::array<uint8_t, 24> body = {
        p(kDcoLfo), p(kDcoEnv), p(kDcoPw), p(kDcoPwmRate),
        p(kVcfFreq), p(kVcfRes), p(kVcfEnv), p(kVcfLfo),
        p(kVcaLevel), p(kLfoRate), p(kLfoDelay), p(kEnvT1),
        p(kEnvL1), p(kEnvT2), p(kEnvL2), p(kEnvT3),
        p(kEnvL3), p(kEnvT4),
        static_cast<uint8_t>(tone.nameIdx[0] & 0x3F),
        static_cast<uint8_t>(tone.nameIdx[1] & 0x3F),
        static_cast<uint8_t>(tone.nameIdx[2] & 0x3F),
        static_cast<uint8_t>(tone.nameIdx[3] & 0x3F),
        static_cast<uint8_t>(tone.nameIdx[4] & 0x3F),
        static_cast<uint8_t>(tone.nameIdx[5] & 0x3F)
    };
    const uint8_t flags[3] = { iram2f, iram30, iram31 };
    for (int g = 0; g < 3; ++g) {
        for (int j = 0; j < 8; ++j) {
            const uint8_t bit = static_cast<uint8_t>((flags[g] >> (7 - j)) & 1u);
            rec[static_cast<size_t>(3 + g * 8 + j)] = static_cast<uint8_t>((body[static_cast<size_t>(g * 8 + j)] & 0x7F) | (bit << 7));
        }
    }

    const uint8_t crsRate = p(kChorusRate) & 0x7F;
    for (int j = 0; j < 4; ++j) {
        const uint8_t pair = static_cast<uint8_t>((crsRate >> (j * 2)) & 3u);
        rec[static_cast<size_t>(27 + j)] = static_cast<uint8_t>((tone.nameIdx[static_cast<size_t>(6 + j)] & 0x3F) | (pair << 6));
    }
    return rec;
}

Tone unpackTone31(const PackedTone31& rec) noexcept {
    Tone t;
    uint8_t flags[3]{};
    uint8_t body[24]{};
    for (int g = 0; g < 3; ++g) {
        uint8_t acc = 0;
        for (int j = 0; j < 8; ++j) {
            const uint8_t b = rec[static_cast<size_t>(3 + g * 8 + j)];
            acc = static_cast<uint8_t>((acc << 1) | ((b >> 7) & 1u));
            body[g * 8 + j] = b & 0x7F;
        }
        flags[g] = acc;
    }

    uint8_t crsRate = 0;
    for (int j = 0; j < 4; ++j) {
        const uint8_t b = rec[static_cast<size_t>(27 + j)];
        crsRate = static_cast<uint8_t>(crsRate | (((b >> 6) & 3u) << (j * 2)));
        t.nameIdx[static_cast<size_t>(6 + j)] = b & 0x3F;
    }
    for (int j = 0; j < 6; ++j)
        t.nameIdx[static_cast<size_t>(j)] = body[18 + j] & 0x3F;

    t.params[kDcoEnvMode] = static_cast<uint8_t>((flags[0] >> 4) & 3u);
    t.params[kVcfEnvMode] = static_cast<uint8_t>((flags[0] >> 2) & 3u);
    t.params[kVcaEnvMode] = static_cast<uint8_t>(flags[0] & 3u);
    t.params[kDcoPulse] = static_cast<uint8_t>(flags[1] & 3u);
    t.params[kDcoSaw] = std::min<uint8_t>(5, static_cast<uint8_t>((flags[1] >> 2) & 7u));
    t.params[kDcoSub] = std::min<uint8_t>(5, static_cast<uint8_t>((flags[1] >> 5) & 7u));
    t.params[kDcoRange] = static_cast<uint8_t>((flags[2] >> 4) & 3u);
    t.params[kDcoSubLevel] = static_cast<uint8_t>((flags[2] >> 2) & 3u);
    t.params[kDcoNoiseLevel] = static_cast<uint8_t>(flags[2] & 3u);
    t.params[kHpfFreq] = static_cast<uint8_t>((flags[2] >> 6) & 3u);
    t.params[kChorusOn] = static_cast<uint8_t>((flags[0] >> 6) & 1u);

    t.params[kDcoLfo] = body[0];
    t.params[kDcoEnv] = body[1];
    t.params[kDcoAfter] = static_cast<uint8_t>((rec[0] & 0xF0) >> 1);
    t.params[kDcoPw] = body[2];
    t.params[kDcoPwmRate] = body[3];
    t.params[kVcfFreq] = body[4];
    t.params[kVcfRes] = body[5];
    t.params[kVcfEnv] = body[6];
    t.params[kVcfLfo] = body[7];
    t.params[kVcfKeyFollow] = static_cast<uint8_t>((rec[0] & 0x0F) << 3);
    t.params[kVcfAfter] = static_cast<uint8_t>((rec[1] & 0xF0) >> 1);
    t.params[kVcaLevel] = body[8];
    t.params[kVcaAfter] = static_cast<uint8_t>((rec[1] & 0x0F) << 3);
    t.params[kLfoRate] = body[9];
    t.params[kLfoDelay] = body[10];
    t.params[kEnvT1] = body[11];
    t.params[kEnvL1] = body[12];
    t.params[kEnvT2] = body[13];
    t.params[kEnvL2] = body[14];
    t.params[kEnvT3] = body[15];
    t.params[kEnvL3] = body[16];
    t.params[kEnvT4] = body[17];
    t.params[kEnvKeyFollow] = static_cast<uint8_t>((rec[2] & 0xF0) >> 1);
    t.params[kChorusRate] = crsRate & 0x7F;
    t.params[kBenderRange] = std::min<uint8_t>(12, static_cast<uint8_t>(rec[2] & 0x0F));
    return t;
}

uint8_t computeSysexChecksum(const uint8_t* data, size_t len) noexcept {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; ++i)
        sum += data[i];
    return static_cast<uint8_t>((128u - (sum & 0x7Fu)) & 0x7Fu);
}

bool verifySysexChecksum(const uint8_t* data, size_t len, uint8_t checksum) noexcept {
    uint32_t sum = checksum;
    for (size_t i = 0; i < len; ++i)
        sum += data[i];
    return (sum & 0x7Fu) == 0u;
}

bool isMidiLegalSysex(const uint8_t* data, size_t len) noexcept {
    if (data == nullptr || len < 2u || data[0] != 0xF0 || data[len - 1u] != 0xF7)
        return false;
    return allDataBytesLegal(data + 1u, len - 2u);
}

std::vector<uint8_t> encodeApr(const Tone& tone, uint8_t channel, bool includeExtPerf) {
    std::vector<uint8_t> out;
    out.reserve(includeExtPerf ? 56u : 54u);
    out.insert(out.end(), {0xF0, kSysexMfrId, kOpApr, static_cast<uint8_t>(channel & 0x0F),
                           kModelAlphaJuno, kFormatTone, kGroupTone});
    for (int i = 0; i < kToneParamCount; ++i)
        out.push_back(quantizeSysexValue(i, tone.params[static_cast<size_t>(i)]));
    for (uint8_t idx : tone.nameIdx)
        out.push_back(static_cast<uint8_t>(idx & 0x3F));
    if (includeExtPerf) {
        out.push_back(static_cast<uint8_t>(tone.modSens & 0x7F));
        out.push_back(static_cast<uint8_t>(tone.portaTime & 0x7F));
    }
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodeIpr(uint8_t param, uint8_t sysexVal, uint8_t channel) {
    const uint8_t val = (param < kToneParamCount) ? quantizeSysexValue(param, sysexVal) : static_cast<uint8_t>(sysexVal & 0x7F);
    return {0xF0, kSysexMfrId, kOpIpr, static_cast<uint8_t>(channel & 0x0F),
            kModelAlphaJuno, kFormatTone, kGroupTone, static_cast<uint8_t>(param & 0x7F), val, 0xF7};
}

std::vector<uint8_t> encodeBldPacket(const std::vector<Tone>& tones, size_t offset, size_t count, uint8_t channel) {
    std::vector<uint8_t> out;
    if (offset >= tones.size() || count == 0u)
        return out;
    const size_t n = std::min(count, tones.size() - offset);
    out.reserve(10u + n * 64u);
    out.insert(out.end(), {0xF0, kSysexMfrId, kOpBld, static_cast<uint8_t>(channel & 0x0F),
                           kModelAlphaJuno, kFormatTone, kGroupTone, 0x00, static_cast<uint8_t>(offset & 0x3F)});
    for (size_t i = 0; i < n; ++i)
        appendNibbledRecord(packTone31(tones[offset + i]), out);
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodeBldBank(const std::vector<Tone>& tones, uint8_t channel) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < tones.size(); i += 4u) {
        const auto pkt = encodeBldPacket(tones, i, std::min<size_t>(4u, tones.size() - i), channel);
        out.insert(out.end(), pkt.begin(), pkt.end());
    }
    return out;
}

std::vector<uint8_t> encodeDatPacket(const std::vector<Tone>& tones, size_t offset, uint8_t channel) {
    std::vector<uint8_t> out;
    out.reserve(263u);
    out.insert(out.end(), {0xF0, kSysexMfrId, kOpDat, static_cast<uint8_t>(channel & 0x0F), kModelAlphaJuno});
    const Tone blank;
    for (size_t i = 0; i < 4u; ++i) {
        const Tone& t = (offset + i < tones.size()) ? tones[offset + i] : blank;
        appendNibbledRecord(packTone31(t), out);
    }
    const uint8_t csum = computeSysexChecksum(out.data() + 5u, 256u);
    out.push_back(csum);
    out.push_back(0xF7);
    return out;
}

std::vector<uint8_t> encodeHandshake(uint8_t opcode, uint8_t channel) {
    return {0xF0, kSysexMfrId, static_cast<uint8_t>(opcode & 0x7F),
            static_cast<uint8_t>(channel & 0x0F), kModelAlphaJuno, 0xF7};
}

ParsedSysex parseSysexStream(const uint8_t* data, size_t len) {
    ParsedSysex out;
    if (data == nullptr || len < 6u)
        return out;
    size_t pos = 0;
    while (pos < len) {
        if (data[pos] != 0xF0) {
            ++pos;
            continue;
        }
        size_t end = pos + 1u;
        while (end < len && data[end] != 0xF7)
            ++end;
        if (end >= len) {
            ++out.invalidFrames;
            break;
        }
        const uint8_t* msg = data + pos;
        const size_t msgLen = end - pos + 1u;
        pos = end + 1u;
        if (msgLen < 6u || msg[1] != kSysexMfrId || msg[4] != kModelAlphaJuno)
            continue;
        if (!allDataBytesLegal(msg + 1u, msgLen - 2u)) {
            ++out.invalidFrames;
            continue;
        }
        const uint8_t op = msg[2];
        if (op == kOpApr) {
            parseAprFrame(msg, msgLen, out);
            continue;
        }
        if (op == kOpIpr) {
            parseIprFrame(msg, msgLen, out);
            continue;
        }
        if (op == kOpBld) {
            parseBldFrame(msg, msgLen, out);
            continue;
        }
        if (op == kOpDat) {
            parseDatFrame(msg, msgLen, out);
            continue;
        }
        if (op == kOpWsf || op == kOpRqf || op == kOpAck || op == kOpEof || op == kOpErr || op == kOpRjc)
            out.handshakes.push_back(op);
    }
    return out;
}

std::vector<uint8_t> extractSysexFromMidi(const uint8_t* data, size_t len) {
    std::vector<uint8_t> out;
    if (data == nullptr || len < 14u)
        return out;
    if (data[0] != 'M' || data[1] != 'T' || data[2] != 'h' || data[3] != 'd')
        return out;
    const uint32_t hdrLen = readBe32(data + 4u);
    size_t pos = 8u + static_cast<size_t>(hdrLen);
    while (pos + 8u <= len) {
        const bool isTrack = (data[pos] == 'M' && data[pos + 1] == 'T' && data[pos + 2] == 'r' && data[pos + 3] == 'k');
        const uint32_t chunkLen = readBe32(data + pos + 4u);
        pos += 8u;
        if (chunkLen > len - pos)
            break;
        const size_t trackEnd = pos + static_cast<size_t>(chunkLen);
        if (!isTrack) {
            pos = trackEnd;
            continue;
        }
        uint8_t runningStatus = 0;
        while (pos < trackEnd) {
            uint32_t delta = 0;
            if (!readVlq(data, trackEnd, pos, delta) || pos >= trackEnd)
                break;
            uint8_t status = data[pos];
            if ((status & 0x80u) != 0u) {
                ++pos;
                if (status < 0xF0)
                    runningStatus = status;
            }
            if ((status & 0x80u) == 0u) {
                status = runningStatus;
                if (status == 0)
                    break;
            }
            if (status == 0xF0 || status == 0xF7) {
                uint32_t evLen = 0;
                if (!readVlq(data, trackEnd, pos, evLen) || evLen > trackEnd - pos)
                    break;
                if (status == 0xF0)
                    out.push_back(0xF0);
                out.insert(out.end(), data + pos, data + pos + evLen);
                pos += evLen;
                continue;
            }
            if (status == 0xFF) {
                if (pos >= trackEnd)
                    break;
                ++pos;
                uint32_t mLen = 0;
                if (!readVlq(data, trackEnd, pos, mLen) || mLen > trackEnd - pos)
                    break;
                pos += mLen;
                continue;
            }
            const uint8_t hi = status & 0xF0;
            const size_t skip = (hi == 0xC0 || hi == 0xD0) ? 1u : 2u;
            if (skip > trackEnd - pos)
                break;
            pos += skip;
        }
        pos = trackEnd;
    }
    return out;
}

uint8_t lcdIndexToSysex(uint8_t lcdIdx) noexcept {
    if (lcdIdx >= kToneParamCount)
        return 0;
    return kLcdToSysex[lcdIdx];
}

uint8_t sysexIndexToLcd(uint8_t sysexIdx) noexcept {
    if (sysexIdx >= kToneParamCount)
        return 0;
    return kSysexToLcd[sysexIdx];
}

} // namespace aj2
