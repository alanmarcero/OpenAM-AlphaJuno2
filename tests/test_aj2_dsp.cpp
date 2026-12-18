// SPDX-License-Identifier: MPL-2.0
#include "hw/Aj2Analog.h"
#include "hw/HD44780.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        ++gFailures;
    }
}

void writeDac(aj2::Aj2Analog& a, int ch, uint16_t v) {
    a.writeDac(static_cast<uint8_t>(((ch & 0xF) << 4) | ((v >> 8) & 0xF)), static_cast<uint8_t>(v & 0xFF));
}

double measureRms(aj2::Aj2Analog& a, int samples, double* outDiffLr = nullptr, float* outPeak = nullptr) {
    double sumSq = 0.0;
    double sumDiff = 0.0;
    float peak = 0.0f;
    for (int i = 0; i < samples; ++i) {
        float l = 0.0f, r = 0.0f;
        a.renderSample(l, r);
        check(std::isfinite(l) && std::isfinite(r), "renderSample produced NaN/Inf");
        sumSq += 0.5 * (double(l) * l + double(r) * r);
        sumDiff += double(l - r) * double(l - r);
        peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
    }
    if (outDiffLr != nullptr) *outDiffLr = std::sqrt(sumDiff / samples);
    if (outPeak != nullptr) *outPeak = peak;
    return std::sqrt(sumSq / samples);
}

void testHd44780() {
    aj2::HD44780 lcd;
    lcd.setContiguous16x1(false);
    lcd.writeCommand(0x01);
    lcd.writeCommand(0x80);
    const char* left = "* Alpha ";
    for (int i = 0; i < 8; ++i) lcd.writeData(static_cast<uint8_t>(left[i]));
    lcd.writeCommand(0xC0);
    const char* right = "JUNO-2 *";
    for (int i = 0; i < 8; ++i) lcd.writeData(static_cast<uint8_t>(right[i]));
    check(lcd.lineString() == "* Alpha JUNO-2 *", "HD44780 split 16x1 banner");

    // Secondary page at 0x88 / 0xC8, shift left 8x (0x18)
    lcd.writeCommand(0x88);
    const char* p2l = "P-11  Po";
    for (int i = 0; i < 8; ++i) lcd.writeData(static_cast<uint8_t>(p2l[i]));
    lcd.writeCommand(0xC8);
    const char* p2r = "lySynth1";
    for (int i = 0; i < 8; ++i) lcd.writeData(static_cast<uint8_t>(p2r[i]));
    for (int i = 0; i < 8; ++i) lcd.writeCommand(0x18);
    check(lcd.lineString() == "P-11  PolySynth1", "HD44780 split 16x1 shift left 8x");

    // Shift right 8x returns to banner
    for (int i = 0; i < 8; ++i) lcd.writeCommand(0x1C);
    check(lcd.lineString() == "* Alpha JUNO-2 *", "HD44780 split 16x1 shift right 8x");

    // Contiguous 16x1 OLED mod mode
    lcd.setContiguous16x1(true);
    lcd.writeCommand(0x01);
    lcd.writeCommand(0x80);
    const char* oled1 = "* Alpha JUNO-2 *";
    for (int i = 0; i < 16; ++i) lcd.writeData(static_cast<uint8_t>(oled1[i]));
    check(lcd.lineString() == "* Alpha JUNO-2 *", "HD44780 contiguous 16x1 OLED banner");
    lcd.writeCommand(0x90);
    const char* oled2 = "M-86  What the  ";
    for (int i = 0; i < 16; ++i) lcd.writeData(static_cast<uint8_t>(oled2[i]));
    for (int i = 0; i < 16; ++i) lcd.writeCommand(0x18);
    check(lcd.lineString() == "M-86  What the  ", "HD44780 contiguous 16x1 shift left 16x");
    lcd.writeCommand(0x02);
    check(lcd.shiftOffset() == 0, "HD44780 return home resets shift");

    // CGRAM custom glyph
    lcd.writeCommand(0x40);
    for (int r = 0; r < 8; ++r) lcd.writeData(static_cast<uint8_t>(r + 1));
    const auto snap = lcd.snapshot();
    const auto g = aj2::HD44780::getGlyph(0, snap.cgram);
    check(g[0] == 1 && g[7] == 8, "HD44780 CGRAM custom glyph");
    std::printf("[PASS] testHd44780\n");
}

void testDcoWaveforms() {
    aj2::Aj2Analog a;
    a.setSampleRate(48000.0);
    a.setUseDirectFreq(true);
    a.setDirectVoiceFreqHz(0, 220.0);
    a.writeLatch(0x2F); // HPF=1 flat, chorus off
    writeDac(a, 0, 4095); // VCF fully open
    writeDac(a, 6, 0);    // Res 0
    writeDac(a, 7, 0);    // VCA lvl max (inverted)
    writeDac(a, 8, 4095); // Voice 0 VCA max
    writeDac(a, 14, 4095);

    for (int p = 1; p <= 3; ++p) {
        a.writeDcoReg(0x0E, static_cast<uint8_t>(p));
        a.writeDcoReg(0x0F, 0x10);
        a.writeDcoReg(0x0C, 0xB0);
        check(measureRms(a, 2400) > 0.02, "MB87123 pulse mode produces audio");
    }
    for (int s = 1; s <= 5; ++s) {
        a.writeDcoReg(0x0E, static_cast<uint8_t>(s << 2));
        a.writeDcoReg(0x0F, 0x10);
        a.writeDcoReg(0x0C, 0x90);
        check(measureRms(a, 2400) > 0.008, "MB87123 saw mode produces audio");
    }
    // Verify PWM-saw (mode 3) waveform actually changes with 0xC00C
    a.writeDcoReg(0x0E, static_cast<uint8_t>(3 << 2));
    a.writeDcoReg(0x0C, 0x10);
    std::vector<float> bufA(512), bufB(512);
    for (auto& x : bufA) { float r; a.renderSample(x, r); }
    a.writeDcoReg(0x0D, 0x00);
    a.writeDcoReg(0x0C, 0xE0);
    for (auto& x : bufB) { float r; a.renderSample(x, r); }
    double diff = 0.0;
    for (size_t i = 0; i < 512; ++i) diff += std::abs(bufA[i] - bufB[i]);
    check(diff > 1.0, "MB87123 PWM-saw changes with 0xC00C");

    for (int sub = 0; sub <= 5; ++sub) {
        a.writeDcoReg(0x0E, static_cast<uint8_t>(sub << 5));
        a.writeDcoReg(0x0F, 0x1C); // sub lvl 3
        check(measureRms(a, 2400) > 0.01, "MB87123 sub mode produces audio");
    }
    // Noise
    a.writeDcoReg(0x0E, 0x00);
    a.writeDcoReg(0x0F, 0x13); // noise lvl 3
    check(measureRms(a, 2400) > 0.005, "MB87123 noise produces audio");
    std::printf("[PASS] testDcoWaveforms\n");
}

void testHpfAndVcf() {
    auto measureAtHpf = [](int step) {
        aj2::Aj2Analog a;
        a.setSampleRate(48000.0);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 65.4); // C2
        a.writeDcoReg(0x0E, 0x01); // square
        a.writeDcoReg(0x0F, 0x10);
        a.writeLatch(static_cast<uint8_t>(0x0F | ((step & 3) << 5)));
        writeDac(a, 0, 2000); // moderate lowpass so fundamental dominates
        writeDac(a, 7, 0);
        writeDac(a, 8, 4095);
        writeDac(a, 14, 4095);
        measureRms(a, 2400); // settle
        return measureRms(a, 4800);
    };
    const double h0 = measureAtHpf(0);
    const double h1 = measureAtHpf(1);
    const double h2 = measureAtHpf(2);
    const double h3 = measureAtHpf(3);
    check(h0 > h1 * 1.10, "HPF step 0 boosts bass relative to flat step 1");
    check(h1 > h2 * 1.15 && h2 > h3 * 1.15, "HPF steps 2 and 3 progressively attenuate bass");

    // IR3R05 non-self-oscillation at max resonance with zero input
    aj2::Aj2Analog vcf;
    vcf.setSampleRate(48000.0);
    vcf.setUseDirectFreq(true);
    vcf.setDirectVoiceFreqHz(0, 220.0);
    vcf.writeDcoReg(0x0E, 0x00);
    vcf.writeDcoReg(0x0F, 0x10);
    vcf.writeLatch(0x2F);
    writeDac(vcf, 0, 2200);
    writeDac(vcf, 6, 4095); // max res
    writeDac(vcf, 7, 0);
    writeDac(vcf, 8, 4095);
    writeDac(vcf, 14, 4095);
    // Ping with brief pulse then silence
    vcf.writeDcoReg(0x0E, 0x01);
    measureRms(vcf, 64);
    vcf.writeDcoReg(0x0E, 0x00);
    measureRms(vcf, 24000);
    const double tail = measureRms(vcf, 4800);
    check(tail < 1e-3, "IR3R05 does not self-oscillate at max resonance");
    std::printf("[PASS] testHpfAndVcf (hpf rms %.3f / %.3f / %.3f / %.3f, tail %.2e)\n", h0, h1, h2, h3, tail);
}

void testChorusSampleRates() {
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        aj2::Aj2Analog a;
        a.setSampleRate(sr);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 261.63);
        a.writeDcoReg(0x0E, 0x04); // saw 1
        a.writeDcoReg(0x0F, 0x10);
        a.writeLatch(0x3F); // HPF=1, chorus ON
        writeDac(a, 0, 3200);
        writeDac(a, 7, 0);
        writeDac(a, 8, 3000);
        writeDac(a, 14, 4095);
        writeDac(a, 15, 3600); // offset chorus LFO so L/R delays differ
        double diffLr = 0.0;
        float peak = 0.0f;
        const double rms = measureRms(a, static_cast<int>(sr * 0.12), &diffLr, &peak);
        check(rms > 0.02 && diffLr > 0.005 && peak <= 1.0f, "Dual MN3009 chorus creates stereo spread and stays bounded");
        // Verify clickless bypass step delta is tiny
        a.writeLatch(0x2F); // chorus OFF
        float prevL = 0.0f, prevR = 0.0f;
        a.renderSample(prevL, prevR);
        float maxStep = 0.0f;
        for (int i = 0; i < 200; ++i) {
            float l = 0.0f, r = 0.0f;
            a.renderSample(l, r);
            maxStep = std::max(maxStep, std::max(std::abs(l - prevL), std::abs(r - prevR)));
            prevL = l; prevR = r;
        }
        check(maxStep < 0.25f, "Chorus bypass is clickless");
    }
    std::printf("[PASS] testChorusSampleRates\n");
}

} // namespace

int main() {
    testHd44780();
    testDcoWaveforms();
    testHpfAndVcf();
    testChorusSampleRates();
    if (gFailures > 0) {
        std::fprintf(stderr, "TOTAL FAILURES: %d\n", gFailures);
        return 1;
    }
    return 0;
}
