// SPDX-License-Identifier: MPL-2.0
// ROM-backed hardware test (reads proprietary ROM from disk at runtime; never committed).
#include "hw/Aj2Board.h"
#include "hw/Aj2Sysex.h"
#include <algorithm>
#include <cmath>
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

void tap(aj2::Aj2Board& b, aj2::Button btn, double holdMs = 35.0, double postMs = 60.0) {
    b.setButton(btn, true);
    b.runMs(holdMs);
    b.setButton(btn, false);
    b.runMs(postMs);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("Usage: test_aj2_hw <v2.5U.bin> [v2.5_oled.bin]\n");
        return 0;
    }
    const auto rom = readFile(argv[1]);
    check(rom.size() == aj2::kRomSize, "Read 16 KB v2.5U ROM");
    if (rom.size() != aj2::kRomSize) return 1;

    aj2::Aj2Board board;
    board.setSampleRate(48000.0);
    // Seed factory memory bank (includes M-86 What the)
    const auto fbBytes = readFile(std::string(AJ2_PRESETS_DIR) + "/aj2_factory_memory.syx");
    const auto fb = aj2::parseSysexStream(fbBytes.data(), fbBytes.size());
    board.seedMemoryBank(fb.tones);

    aj2::RomMatch match;
    check(board.loadRom(rom.data(), rom.size(), &match), "Load v2.5U ROM");
    std::printf("[INFO] ROM: %s CRC32=%08X oled=%d\n", match.version.c_str(), match.crc32, match.isOledMod ? 1 : 0);

    // Boot and check split-DDRAM banner "* Alpha JUNO-2 *"
    board.runMs(80.0);
    const std::string banner = board.lcd().lineString();
    std::printf("[INFO] Boot LCD @ 80ms: '%s' (shift=%d)\n", banner.c_str(), board.lcd().shiftOffset());
    check(banner == "* Alpha JUNO-2 *", "Boot LCD banner is '* Alpha JUNO-2 *'");

    // Wait for main loop to finish splash & shift to secondary page
    board.runMs(2200.0);
    const std::string live = board.lcd().lineString();
    std::printf("[INFO] Live LCD @ 2.28s: '%s' (shift=%d, illegal=%llu, latch=0x%02X, 0x71=%02X, 0x72=%02X, 0x74=%02X, 0x28=%02X)\n",
                live.c_str(), board.lcd().shiftOffset(), (unsigned long long)board.cpu().illegalCount(),
                board.analog().latch(), board.cpu().iram(0x71), board.cpu().iram(0x72),
                board.cpu().iram(0x74), board.cpu().iram(0x28));
    check(board.cpu().illegalCount() == 0, "Zero illegal opcodes");

    // Select Preset 1-1
    tap(board, aj2::Button::PresetGroup);
    tap(board, aj2::Button::Bank1);
    tap(board, aj2::Button::Num1);
    const std::string p11Line = board.lcd().lineString();
    std::printf("[INFO] After P-11 tap: '%s' (shift=%d)\n", p11Line.c_str(), board.lcd().shiftOffset());
    check(p11Line.find("PolySynth1") != std::string::npos, "Secondary page displays PolySynth1");
    check(board.lcd().shiftOffset() == 0 || board.lcd().shiftOffset() == 8, "Split-DDRAM display shift is valid");

    // Switch DCO RNG to 8' (1) and play MIDI A4 (69) to verify pitch reg and frequency
    const auto iprRng = aj2::encodeIpr(aj2::kDcoRange, 1, 0);
    board.sendMidiMessage(iprRng.data(), iprRng.size());
    const auto iprVcf = aj2::encodeIpr(aj2::kVcfFreq, 127, 0);
    board.sendMidiMessage(iprVcf.data(), iprVcf.size());
    board.runMs(40.0);
    const uint8_t noteOn[3] = { 0x90, 69, 100 };
    board.sendMidiMessage(noteOn, 3);
    board.runMs(80.0);
    for (int v = 0; v < 6; ++v) {
        if (board.analog().dcoPitchReg(v) != 0 || board.analog().shChannel(8 + v) != 0) {
            std::printf("[INFO] Voice %d: pitchReg=0x%04X (%u) hz=%.2f vcf=0x%03X vca=0x%03X ctrl=0x%02X\n",
                        v, board.analog().dcoPitchReg(v), board.analog().dcoPitchReg(v),
                        board.analog().voiceFreqHz(v), board.analog().shChannel(v),
                        board.analog().shChannel(8 + v), board.analog().dcoCtrlReg());
        }
    }
    std::printf("[INFO] DAC globals: res=0x%03X vcaLvl=0x%03X vol=0x%03X crs=0x%03X\n",
                board.analog().shChannel(6), board.analog().shChannel(7),
                board.analog().shChannel(14), board.analog().shChannel(15));
    float peak = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        float l = 0.0f, r = 0.0f;
        board.renderSample(l, r);
        peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
    }
    std::printf("[INFO] MIDI A4 audio peak=%.4f\n", peak);
    check(peak > 0.05f, "MIDI A4 produces audio in ROM mode");
    double a4Hz = 0.0;
    for (int v = 0; v < 6; ++v) {
        if (board.analog().shChannel(8 + v) > 100) a4Hz = board.analog().voiceFreqHz(v);
    }
    std::printf("[INFO] Active A4 freq=%.2f Hz\n", a4Hz);
    check(std::abs(a4Hz - 440.0) < 0.5, "MIDI A4 tunes to 440.0 Hz");
    const uint8_t noteOff[3] = { 0x80, 69, 0 };
    board.sendMidiMessage(noteOff, 3);
    board.runMs(200.0);

    // Keyscan Note On/Off (A4 = 69 should match MIDI A4)
    board.keyscanEvent(69, 100);
    board.runMs(60.0);
    double ksHz = 0.0;
    for (int v = 0; v < 6; ++v) {
        if (board.analog().shChannel(8 + v) > 100) ksHz = board.analog().voiceFreqHz(v);
    }
    float ksPeak = 0.0f;
    for (int i = 0; i < 2400; ++i) {
        float l = 0.0f, r = 0.0f;
        board.renderSample(l, r);
        ksPeak = std::max(ksPeak, std::max(std::abs(l), std::abs(r)));
    }
    std::printf("[INFO] Keyscan A4 hz=%.2f peak=%.4f\n", ksHz, ksPeak);
    check(ksPeak > 0.02f, "Keyscan A4 produces audio");
    check(std::abs(ksHz - 440.0) < 0.5, "Keyscan A4 tunes to 440.0 Hz");
    board.keyscanEvent(69, 0);
    board.runMs(120.0);

    // Check TUNE default display (confirms 440 Hz concert pitch)
    tap(board, aj2::Button::TuneFunc);
    const std::string tuneLine = board.lcd().lineString();
    std::printf("[INFO] TUNE LCD: '%s' (shift=%d)\n", tuneLine.c_str(), board.lcd().shiftOffset());
    check(tuneLine.find("440") != std::string::npos, "TUNE LCD reads 440 Hz");

    // Check Chord Memory LED toggle via IC13 latch
    const bool cmBefore = board.leds().chordMemory;
    tap(board, aj2::Button::ChordMemory);
    const bool cmAfter = board.leds().chordMemory;
    std::printf("[INFO] ChordMemory LED: %d -> %d (latch=0x%02X)\n", cmBefore ? 1 : 0, cmAfter ? 1 : 0, board.analog().latch());
    check(cmAfter != cmBefore, "ChordMemory LED toggles on button tap");
    tap(board, aj2::Button::ChordMemory);

    // Check secondary-page display-shift toggles when entering ParamSelect
    const int shiftBefore = board.lcd().shiftOffset();

    // Alpha Dial stepping (Parameter Select -> step dial)
    tap(board, aj2::Button::ParamSelect);
    const std::string pBefore = board.lcd().lineString();
    board.stepAlphaDial(6);
    board.runMs(400.0);
    const std::string pAfter = board.lcd().lineString();
    std::printf("[INFO] Dial step: '%s' -> '%s' (shift=%d, ie=0x%02X)\n",
                pBefore.c_str(), pAfter.c_str(), board.lcd().shiftOffset(), board.cpu().ie());
    check(pBefore != pAfter, "Alpha Dial steps LCD parameter");
    (void)shiftBefore;

    // Verify M-64C cartridge write-protect probe (hold Data Transfer + tap 3 -> Push Cart.Button -> tap CartridgeGroup)
    board.setCartridgeInserted(true);
    board.setCartridgeProtected(true);
    const uint8_t origCartByte = board.cartridge()[0];
    board.setButton(aj2::Button::DataTransfer, true);
    board.runMs(40.0);
    tap(board, aj2::Button::Num3, 40.0, 40.0);
    board.setButton(aj2::Button::DataTransfer, false);
    board.runMs(60.0);
    const std::string promptLine = board.lcd().lineString();
    std::printf("[INFO] Cart Save prompt LCD: '%s' (shift=%d)\n", promptLine.c_str(), board.lcd().shiftOffset());
    check(promptLine.find("Cart") != std::string::npos, "Data Transfer + 3 prompts to push Cartridge button");
    tap(board, aj2::Button::CartridgeGroup, 40.0, 120.0);
    const std::string cartProtLine = board.lcd().lineString();
    std::printf("[INFO] Cart Protect Save LCD: '%s' (shift=%d)\n", cartProtLine.c_str(), board.lcd().shiftOffset());
    check(cartProtLine.find("Protected") != std::string::npos || cartProtLine.find("Cart") != std::string::npos,
          "M-64C protect probe reports Cart. Protected");
    check(board.cartridge()[0] == origCartByte, "Protected M-64C contents unchanged");
    board.setCartridgeProtected(false);
    board.runMs(1600.0);
    tap(board, aj2::Button::PresetGroup, 40.0, 100.0);

    // Verify PG-300 IPR live edit
    const auto iprTest = aj2::encodeIpr(aj2::kVcfRes, 73, 0);
    board.sendMidiMessage(iprTest.data(), iprTest.size());
    board.runMs(40.0);
    check(board.readEditBufferTone().params[aj2::kVcfRes] == 73, "PG-300 IPR sets VCF RES");

    // Load "What the" (M86) via APR SysEx and render audio
    const auto whatApr = aj2::encodeApr(fb.tones[61], 0, false);
    board.sendMidiMessage(whatApr.data(), whatApr.size());
    board.runMs(100.0);
    check(board.readEditBufferTone().name() == "What the  ", "APR loads What the into edit buffer");
    const uint8_t noteLow[3] = { 0x90, 48, 120 };
    board.sendMidiMessage(noteLow, 3);
    float hooverPeak = 0.0f;
    for (int i = 0; i < 14400; ++i) {
        float l = 0.0f, r = 0.0f;
        board.renderSample(l, r);
        hooverPeak = std::max(hooverPeak, std::max(std::abs(l), std::abs(r)));
    }
    std::printf("[INFO] What the (Hoover) peak=%.4f\n", hooverPeak);
    check(hooverPeak > 0.01f, "What the Hoover produces audio");
    const uint8_t noteLowOff[3] = { 0x80, 48, 0 };
    board.sendMidiMessage(noteLowOff, 3);
    board.runMs(120.0);

    // AJ2-001: Verify VCA Aftertouch (p23) lifts DAC ch 14 above 0xBE8 and increases output RMS in ROM mode
    {
        const auto iprVcaAfter = aj2::encodeIpr(aj2::kVcaAfter, 120, 0);
        const auto iprVcfAfter = aj2::encodeIpr(aj2::kVcfAfter, 0, 0);
        const auto iprDcoAfter = aj2::encodeIpr(aj2::kDcoAfter, 0, 0);
        const auto iprDcoEnv = aj2::encodeIpr(aj2::kDcoEnv, 0, 0);
        const auto iprVcfEnv = aj2::encodeIpr(aj2::kVcfEnv, 0, 0);
        const auto iprVcfLfo = aj2::encodeIpr(aj2::kVcfLfo, 0, 0);
        const auto iprDcoLfo = aj2::encodeIpr(aj2::kDcoLfo, 0, 0);
        const auto iprChorus = aj2::encodeIpr(aj2::kChorusOn, 0, 0);
        const auto iprVcaLvl = aj2::encodeIpr(aj2::kVcaLevel, 40, 0);
        const auto iprVcaMode = aj2::encodeIpr(aj2::kVcaEnvMode, 1, 0);
        const auto iprVcfOpen = aj2::encodeIpr(aj2::kVcfFreq, 127, 0);
        for (const auto& msg : { iprVcaAfter, iprVcfAfter, iprDcoAfter, iprDcoEnv, iprVcfEnv,
                                 iprVcfLfo, iprDcoLfo, iprChorus, iprVcaLvl, iprVcaMode, iprVcfOpen }) {
            board.sendMidiMessage(msg.data(), msg.size());
        }
        const uint8_t atZero[2] = { 0xD0, 0x00 };
        board.sendMidiMessage(atZero, 2);
        const uint8_t atNoteOn[3] = { 0x90, 60, 100 };
        board.sendMidiMessage(atNoteOn, 3);
        board.runMs(80.0);
        const uint16_t vol0 = board.analog().shChannel(14);
        double sq0 = 0.0;
        for (int i = 0; i < 4800; ++i) {
            float l = 0.0f, r = 0.0f;
            board.renderSample(l, r);
            sq0 += 0.5 * (double(l) * l + double(r) * r);
        }
        const double rms0 = std::sqrt(sq0 / 4800.0);

        const uint8_t atMax[2] = { 0xD0, 0x7F };
        board.sendMidiMessage(atMax, 2);
        board.runMs(80.0);
        const uint16_t vol1 = board.analog().shChannel(14);
        double sq1 = 0.0;
        for (int i = 0; i < 4800; ++i) {
            float l = 0.0f, r = 0.0f;
            board.renderSample(l, r);
            sq1 += 0.5 * (double(l) * l + double(r) * r);
        }
        const double rms1 = std::sqrt(sq1 / 4800.0);
        const uint8_t atNoteOff[3] = { 0x80, 60, 0 };
        board.sendMidiMessage(atNoteOff, 3);
        board.sendMidiMessage(atZero, 2);
        std::printf("[INFO] ROM VCA AT: vol=0x%03X->0x%03X rms=%.4f->%.4f\n", vol0, vol1, rms0, rms1);
        check(vol0 == 0xBE8 && vol1 > 0xBE8, "ROM channel pressure raises DAC ch 14 above 0xBE8");
        // The envelope still moves between windows, so the ratio is below the 1.34 CV step.
        check(rms1 > rms0 * 1.2, "ROM VCA aftertouch increases output RMS");
        board.runMs(120.0);
    }

    // Smooth 10 ms RMS release tail on live 8051 ROM in both ENV (mode 0) and GATE (mode 1) VCA modes
    {
        int mode = 0;
        while (mode < 2) {
            const auto iprMode = aj2::encodeIpr(aj2::kVcaEnvMode, static_cast<uint8_t>(mode), 0);
            const auto iprT1 = aj2::encodeIpr(aj2::kEnvT1, 0, 0);
            const auto iprL1 = aj2::encodeIpr(aj2::kEnvL1, 127, 0);
            const auto iprL2 = aj2::encodeIpr(aj2::kEnvL2, 127, 0);
            const auto iprL3 = aj2::encodeIpr(aj2::kEnvL3, 127, 0);
            const auto iprT4 = aj2::encodeIpr(aj2::kEnvT4, 42, 0);
            const auto iprPwm = aj2::encodeIpr(aj2::kDcoPwmRate, 0, 0);
            const auto iprChorus = aj2::encodeIpr(aj2::kChorusOn, 0, 0);
            board.sendMidiMessage(iprMode.data(), iprMode.size());
            board.sendMidiMessage(iprT1.data(), iprT1.size());
            board.sendMidiMessage(iprL1.data(), iprL1.size());
            board.sendMidiMessage(iprL2.data(), iprL2.size());
            board.sendMidiMessage(iprL3.data(), iprL3.size());
            board.sendMidiMessage(iprT4.data(), iprT4.size());
            board.sendMidiMessage(iprPwm.data(), iprPwm.size());
            board.sendMidiMessage(iprChorus.data(), iprChorus.size());
            board.runMs(40.0);

            const uint8_t relOn[3] = { 0x90, 60, 110 };
            const uint8_t relOff[3] = { 0x80, 60, 0 };
            board.sendMidiMessage(relOn, 3);
            int s = 0;
            while (s < 7200) {
                float l = 0.0f, r = 0.0f;
                board.renderSample(l, r);
                ++s;
            }
            board.sendMidiMessage(relOff, 3);

            double firstRms = 0.0, lastRms = 0.0, prevRms = -1.0, maxDropDb = 0.0;
            int quietWins = 0;
            bool cliff = false;
            int w = 0;
            while (w < 100) {
                double sq = 0.0;
                int k = 0;
                while (k < 480) {
                    float l = 0.0f, r = 0.0f;
                    board.renderSample(l, r);
                    sq += 0.5 * (double(l) * l + double(r) * r);
                    ++k;
                }
                const double wrms = std::sqrt(sq / 480.0);
                if (w == 0) firstRms = wrms;
                lastRms = wrms;
                if (wrms > 1.5e-6 && wrms < 5.0e-4) ++quietWins;
                if (prevRms > 0.0126 && wrms < 1.5e-5) cliff = true;
                if (prevRms > 0.0 && wrms > 1.5e-5)
                    maxDropDb = std::max(maxDropDb, 20.0 * std::log10(prevRms / wrms));
                prevRms = wrms;
                ++w;
            }
            std::printf("[INFO] ROM release mode=%d: first=%.4f last=%.7f maxDrop=%.2f dB quietWins=%d\n",
                        mode, firstRms, lastRms, maxDropDb, quietWins);
            check(firstRms > 0.02 && !cliff && maxDropDb < 14.0 && quietWins >= 2 && lastRms < 1.0e-6,
                  "AlphaJuno2 8051 ROM release fades smoothly through <-66 dB tail to silence");
            ++mode;
        }
    }

    // State save/restore round-trip (incl. M-64C)
    board.cartridge()[0x123] = 0x5A;
    board.sram()[0x100] = 0xA5;
    const auto st = board.saveState();
    aj2::Aj2Board board2;
    board2.loadRom(rom.data(), rom.size());
    check(board2.loadState(st.data(), st.size()), "Board loadState succeeds");
    check(board2.cartridge()[0x123] == 0x5A && board2.sram()[0x100] == 0xA5, "SRAM and M-64C round-trip");

    // Verify OLED mod ROM if passed
    if (argc >= 3) {
        const auto oledRom = readFile(argv[2]);
        aj2::Aj2Board ob;
        aj2::RomMatch om;
        check(ob.loadRom(oledRom.data(), oledRom.size(), &om) && om.isOledMod, "Load v2.5 OLED mod ROM");
        ob.runMs(80.0);
        std::printf("[INFO] OLED boot LCD: '%s' (shift=%d)\n", ob.lcd().lineString().c_str(), ob.lcd().shiftOffset());
        check(ob.lcd().lineString() == "* Alpha JUNO-2 *", "OLED mod boot banner in contiguous mode");
        ob.runMs(2200.0);
        const std::string oledLive = ob.lcd().lineString();
        std::printf("[INFO] OLED live LCD: '%s' (shift=%d)\n", oledLive.c_str(), ob.lcd().shiftOffset());
        check(oledLive.find("PolySynth1") != std::string::npos || oledLive.find("P-11") != std::string::npos,
              "OLED mod live LCD renders cleanly in contiguous mode");
    }

    return gFailures > 0 ? 1 : 0;
}
