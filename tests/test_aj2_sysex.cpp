// SPDX-License-Identifier: MPL-2.0
#include "hw/Aj2Sysex.h"
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

void check(bool cond, const std::string& msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg.c_str());
        ++gFailures;
    }
}

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void testLutAndQuantization() {
    // Verified ROM 0x2288 LUT bijection
    bool seen[36]{};
    for (uint8_t lcd = 0; lcd < 36; ++lcd) {
        const uint8_t sx = aj2::lcdIndexToSysex(lcd);
        check(sx < 36 && !seen[sx], "LUT bijection");
        seen[sx] = true;
        check(aj2::sysexIndexToLcd(sx) == lcd, "LUT inverse");
    }
    check(aj2::lcdIndexToSysex(0) == 6 && aj2::lcdIndexToSysex(5) == 35 && aj2::lcdIndexToSysex(35) == 33, "LUT spot checks");

    // 16-step quantization on p13, p20, p21, p23, p33
    for (int idx : { 13, 20, 21, 23, 33 }) {
        check(aj2::quantizeSysexValue(idx, 0) == 0, "16-step 0");
        check(aj2::quantizeSysexValue(idx, 7) == 0, "16-step 7 -> 0");
        check(aj2::quantizeSysexValue(idx, 8) == 8, "16-step 8 -> 8");
        check(aj2::quantizeSysexValue(idx, 127) == 120, "16-step 127 -> 120");
    }
    check(aj2::quantizeSysexValue(35, 12) == 12 && aj2::quantizeSysexValue(35, 99) == 12, "p35 DCO BEND raw 0..12");
    std::printf("[PASS] testLutAndQuantization\n");
}

void testPackAndFrames() {
    aj2::Tone t;
    t.setName("What the  ");
    t.params[aj2::kDcoRange] = 3;
    t.params[aj2::kDcoPulse] = 3;
    t.params[aj2::kDcoSaw] = 3;
    t.params[aj2::kDcoSub] = 5;
    t.params[aj2::kDcoSubLevel] = 3;
    t.params[aj2::kDcoNoiseLevel] = 1;
    t.params[aj2::kHpfFreq] = 0;
    t.params[aj2::kChorusOn] = 1;
    t.params[aj2::kChorusRate] = 92;
    t.params[aj2::kDcoAfter] = 48;
    t.params[aj2::kVcfKeyFollow] = 88;
    t.params[aj2::kVcfAfter] = 72;
    t.params[aj2::kVcaAfter] = 16;
    t.params[aj2::kEnvKeyFollow] = 72;
    t.params[aj2::kBenderRange] = 5;

    const auto packed = aj2::packTone31(t);
    const auto unpacked = aj2::unpackTone31(packed);
    check(unpacked == t, "31-byte pack/unpack exact round-trip");

    // APR 54 B
    const auto apr = aj2::encodeApr(t, 2, false);
    check(apr.size() == 54u && aj2::isMidiLegalSysex(apr.data(), apr.size()), "APR 54 B legal");
    const auto pApr = aj2::parseSysexStream(apr.data(), apr.size());
    check(pApr.tones.size() == 1u && pApr.tones[0] == t, "APR 54 B parse round-trip");

    // APR 56 B extended perf
    t.hasExtPerf = true;
    t.modSens = 77;
    t.portaTime = 33;
    const auto apr56 = aj2::encodeApr(t, 0, true);
    check(apr56.size() == 56u, "APR 56 B size");
    const auto pApr56 = aj2::parseSysexStream(apr56.data(), apr56.size());
    check(pApr56.tones.size() == 1u && pApr56.tones[0].modSens == 77 && pApr56.tones[0].portaTime == 33, "APR 56 B ext perf");
    t.hasExtPerf = false; t.modSens = 0x20; t.portaTime = 0x14;

    // IPR
    const auto ipr = aj2::encodeIpr(aj2::kVcfFreq, 99, 0);
    check(ipr.size() == 10u && aj2::isMidiLegalSysex(ipr.data(), ipr.size()), "IPR size and legality");
    const auto pIpr = aj2::parseSysexStream(ipr.data(), ipr.size());
    check(pIpr.iprChanges.size() == 1u && pIpr.iprChanges[0].param == 16 && pIpr.iprChanges[0].value == 99, "IPR parse");

    // BLD (0x37)
    std::vector<aj2::Tone> bank(4, t);
    bank[1].setName("PolySynth1");
    const auto bld = aj2::encodeBldPacket(bank, 0, 4, 0);
    check(bld.size() == 266u && aj2::isMidiLegalSysex(bld.data(), bld.size()), "BLD 266 B");
    const auto pBld = aj2::parseSysexStream(bld.data(), bld.size());
    check(pBld.tones.size() == 4u && pBld.tones[0].name() == "What the  " && pBld.tones[1].name() == "PolySynth1", "BLD parse");

    // Handshake DAT (0x42) + checksum verification
    auto dat = aj2::encodeDatPacket(bank, 0, 0);
    check(dat.size() == 263u && aj2::verifyRolandChecksum(dat.data() + 5, 256, dat[261]), "DAT 263 B checksum");
    const auto pDat = aj2::parseSysexStream(dat.data(), dat.size());
    check(pDat.tones.size() == 4u && pDat.invalidFrames == 0, "DAT valid parse");
    dat[261] ^= 0x01;
    const auto pBadDat = aj2::parseSysexStream(dat.data(), dat.size());
    check(pBadDat.tones.empty() && pBadDat.invalidFrames == 1, "DAT bad checksum rejected");

    // Handshake opcodes 0x40..0x4F
    for (uint8_t op : { aj2::kOpWsf, aj2::kOpRqf, aj2::kOpAck, aj2::kOpEof, aj2::kOpErr, aj2::kOpRjc }) {
        const auto hs = aj2::encodeHandshake(op, 0);
        const auto ph = aj2::parseSysexStream(hs.data(), hs.size());
        check(ph.handshakes.size() == 1u && ph.handshakes[0] == op, "Handshake parse");
    }
    std::printf("[PASS] testPackAndFrames\n");
}

void testBundledBanks() {
    const std::string dir = AJ2_PRESETS_DIR;
    struct BankSpec { const char* file; size_t expected; };
    const BankSpec banks[] = {
        { "Alan_M_AlphaJuno2_Bank_A.syx", 64 },
        { "aj2_factory_preset.syx", 64 },
        { "aj2_factory_memory.syx", 64 },
        { "aj2_factory_alt.syx", 64 },
        { "aj2_mythical.syx", 64 },
        { "aj2_llamamusic_collection.syx", 964 },
    };
    for (const auto& b : banks) {
        const auto bytes = readFile(dir + "/" + b.file);
        check(!bytes.empty(), std::string("Read ") + b.file);
        for (size_t i = 0; i < bytes.size(); ++i) {
            const uint8_t v = bytes[i];
            check(v < 0x80 || v == 0xF0 || v == 0xF7, std::string("MIDI legal byte in ") + b.file);
        }
        const auto parsed = aj2::parseSysexStream(bytes.data(), bytes.size());
        check(parsed.invalidFrames == 0, std::string("Zero invalid frames in ") + b.file);
        check(parsed.tones.size() == b.expected, std::string("Tone count in ") + b.file);
        if (std::string(b.file) == "aj2_factory_preset.syx" && parsed.tones.size() == 64) {
            check(parsed.tones[0].name() == "PolySynth1", "P11 PolySynth1");
            check(parsed.tones[61].name() == "PolePositn", "P86 PolePositn");
            check(parsed.tones[63].name() == "Timps     ", "P88 Timps");
        }
        if (std::string(b.file) == "aj2_factory_memory.syx" && parsed.tones.size() == 64) {
            check(parsed.tones[61].name() == "What the  ", "M86 What the (Hoover)");
        }
    }
    std::printf("[PASS] testBundledBanks\n");
}

} // namespace

int main() {
    testLutAndQuantization();
    testPackAndFrames();
    testBundledBanks();
    return gFailures > 0 ? 1 : 0;
}
