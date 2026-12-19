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

void testHpfStep0FrequencyResponse() {
    auto measureFundamentalAmp = [](double sr, int step, double freqHz) {
        aj2::Aj2Analog a;
        a.setSampleRate(sr);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, freqHz);
        a.writeDcoReg(0x0E, 0x04); // saw 1
        a.writeDcoReg(0x0F, 0x10); // 8'
        a.writeLatch(static_cast<uint8_t>(0x0F | ((step & 3) << 5))); // chorus off
        writeDac(a, 0, 4095); // VCF open
        writeDac(a, 6, 0);
        writeDac(a, 7, 0);    // VCA lvl max (inverted)
        writeDac(a, 8, 256);  // small signal so post-HPF tanh stays linear
        writeDac(a, 14, 3048);
        const int settle = static_cast<int>(sr * 0.15);
        for (int i = 0; i < settle; ++i) {
            float l = 0.0f, r = 0.0f;
            a.renderSample(l, r);
        }
        const int periods = std::max(12, static_cast<int>(std::ceil(freqHz * 0.12)));
        const int count = static_cast<int>(std::llround(static_cast<double>(periods) * sr / freqHz));
        const double w = 2.0 * aj2::dsp_detail::kPi * freqHz / sr;
        double re = 0.0, im = 0.0;
        for (int i = 0; i < count; ++i) {
            float l = 0.0f, r = 0.0f;
            a.renderSample(l, r);
            re += static_cast<double>(l) * std::cos(w * i);
            im += static_cast<double>(l) * std::sin(w * i);
        }
        return std::hypot(re, im) / static_cast<double>(count);
    };
    static constexpr double kFreqs[5] = { 60.0, 100.0, 261.63, 500.0, 1000.0 };
    static constexpr double kExpectedDb[5] = { 6.87, 6.47, 4.32, 2.21, 0.75 };
    // Steps 2/3: C5 / C6 into R20=47k || R16/R17=1M (236.36 / 754.35 Hz), unity gain above the corner.
    static constexpr double kExpectedDb2[5] = { -12.18, -8.19, -2.59, -0.88, -0.24 };
    static constexpr double kExpectedDb3[5] = { -22.02, -17.63, -9.69, -5.15, -1.96 };
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        for (int k = 0; k < 5; ++k) {
            const double a0 = measureFundamentalAmp(sr, 0, kFreqs[k]);
            const double a1 = measureFundamentalAmp(sr, 1, kFreqs[k]);
            const double db = 20.0 * std::log10(a0 / std::max(1e-12, a1));
            check(std::abs(db - kExpectedDb[k]) <= 0.15, "HPF step 0 matches schematic response");
            const double db2 = 20.0 * std::log10(measureFundamentalAmp(sr, 2, kFreqs[k]) / a1);
            const double db3 = 20.0 * std::log10(measureFundamentalAmp(sr, 3, kFreqs[k]) / a1);
            check(std::abs(db2 - kExpectedDb2[k]) <= 0.05, "HPF step 2 matches schematic response");
            check(std::abs(db3 - kExpectedDb3[k]) <= 0.05, "HPF step 3 matches schematic response");
        }
    }
    // Switching away from Step 0 resets bassShelf_ state (no stale z1 jump when re-entering Step 0).
    aj2::Aj2Analog sw;
    sw.setSampleRate(48000.0);
    sw.setUseDirectFreq(true);
    sw.setDirectVoiceFreqHz(0, 60.0);
    sw.writeDcoReg(0x0E, 0x01); // square
    sw.writeLatch(0x0F);        // step 0
    writeDac(sw, 0, 4095);
    writeDac(sw, 7, 0);
    writeDac(sw, 8, 2048);
    writeDac(sw, 14, 3048);
    measureRms(sw, 2600); // stop mid-cycle so the square wave edge does not coincide with switching
    sw.writeLatch(0x2F); // step 1: resets bassShelf_
    float lPrev = 0.0f, rPrev = 0.0f;
    sw.renderSample(lPrev, rPrev);
    sw.renderSample(lPrev, rPrev);
    sw.writeLatch(0x0F); // re-enter step 0: output should start from z1=0, not stale state
    float lBack = 0.0f, rBack = 0.0f;
    sw.renderSample(lBack, rBack);
    const float reenterJump = std::abs(lBack - lPrev);
    check(reenterJump < 0.03f, "HPF step switch clears bassShelf_ state");
    std::printf("[PASS] testHpfStep0FrequencyResponse (reenterJump=%.4f)\n", reenterJump);
}

void testFastTanhAndResonantSweep() {
    double maxErr = 0.0;
    float prev = static_cast<float>(aj2::dsp_detail::fastTanh(-10.0));
    bool mono = true;
    for (int i = -10000; i <= 10000; ++i) {
        const double x = static_cast<double>(i) * 0.001;
        const double y = aj2::dsp_detail::fastTanh(x);
        maxErr = std::max(maxErr, std::abs(y - std::tanh(x)));
        const float yf = static_cast<float>(y);
        if (i > -10000 && yf < prev)
            mono = false;
        prev = yf;
    }
    check(maxErr < 1e-6, "fastTanh error < 1e-6 across [-10, 10]");
    check(mono, "fastTanh is monotonic across [-10, 10] incl. |x|=2.5");

    // High-drive resonant sweep at max resonance (kRes = 3.84) crosses |x|=2.5 cleanly.
    aj2::Aj2Analog vcf;
    vcf.setSampleRate(48000.0);
    vcf.setUseDirectFreq(true);
    vcf.setDirectVoiceFreqHz(0, 110.0);
    vcf.writeDcoReg(0x0E, 0x04);
    vcf.writeDcoReg(0x0F, 0x1C); // saw + sub lvl 3 for high drive
    vcf.writeLatch(0x2F);
    writeDac(vcf, 6, 4095);
    writeDac(vcf, 7, 0);
    writeDac(vcf, 8, 4095);
    writeDac(vcf, 14, 3048);
    float maxJump = 0.0f;
    float last = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        const uint16_t cut = static_cast<uint16_t>(800 + (i * 2800) / 4800);
        writeDac(vcf, 0, cut);
        float l = 0.0f, r = 0.0f;
        vcf.renderSample(l, r);
        check(std::isfinite(l) && std::abs(l) <= 1.0f, "Resonant VCF sweep stays finite and bounded");
        if (i > 0)
            maxJump = std::max(maxJump, std::abs(l - last));
        last = l;
    }
    check(maxJump < 0.75f, "Resonant VCF sweep remains smooth");
    // Ensure silence after removing excitation at max resonance.
    vcf.writeDcoReg(0x0E, 0x00);
    vcf.writeDcoReg(0x0F, 0x10);
    measureRms(vcf, 24000);
    check(measureRms(vcf, 4800) < 1e-3, "Resonant VCF does not self-oscillate after high-drive sweep");
    std::printf("[PASS] testFastTanhAndResonantSweep (maxErr=%.2e, maxJump=%.3f)\n", maxErr, maxJump);
}

void testClosedVcaKeepsVcfLive() {
    // The DCO keeps driving the IR3R05 VCF while the VCA is closed, so a note opens on a live filter.
    // Reference: the same voice held at 1 LSB of VCA CV, which never goes idle.
    auto openVca = [](uint16_t closedVca) {
        aj2::Aj2Analog a;
        a.setSampleRate(48000.0);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 220.0);
        a.writeDcoReg(0x0E, 0x04); // saw 1
        a.writeDcoReg(0x0F, 0x10); // 8'
        a.writeLatch(0x2F);
        writeDac(a, 0, 2000);
        writeDac(a, 6, 3000);
        writeDac(a, 7, 0);
        writeDac(a, 8, closedVca);
        writeDac(a, 14, 3048);
        measureRms(a, 9600);
        a.writeDcoReg(0x0D, 0x00); // same DCO phase in both runs
        writeDac(a, 8, 2048);
        std::vector<float> out(960);
        for (auto& s : out) {
            float r = 0.0f;
            a.renderSample(s, r);
        }
        return out;
    };
    const auto idle = openVca(0);
    const auto live = openVca(1);
    float maxDiff = 0.0f, peak = 0.0f;
    for (size_t i = 0; i < idle.size(); ++i) {
        maxDiff = std::max(maxDiff, std::abs(idle[i] - live[i]));
        peak = std::max(peak, std::abs(live[i]));
    }
    check(maxDiff < 0.01f * peak, "Closed-VCA voice keeps its VCF state live");
    std::printf("[PASS] testClosedVcaKeepsVcfLive (maxDiff=%.4f, peak=%.4f)\n", maxDiff, peak);
}

void testVcfInputCouplingBlocksDcoDc() {
    // C20=2.2uF into R23=12k + R24=100 AC-couples each DCO output into the IR3R05 (5.98 Hz).
    // A narrow pulse then reaches the VCA without DC, so opening the VCA does not thump.
    aj2::Aj2Analog a;
    a.setSampleRate(48000.0);
    a.setUseDirectFreq(true);
    a.setDirectVoiceFreqHz(0, 200.0);
    a.writeDcoReg(0x0C, 254);  // narrowest pulse: 0.88 of full scale is DC
    a.writeDcoReg(0x0E, 0x03); // pulse 3 only
    a.writeDcoReg(0x0F, 0x10); // 8'
    a.writeLatch(0x2F);
    writeDac(a, 0, 4095);
    writeDac(a, 7, 0);
    writeDac(a, 14, 3048);
    measureRms(a, 24000); // VCA closed while C20 settles
    writeDac(a, 8, 2048);
    double sum = 0.0, sumSq = 0.0;
    for (int i = 0; i < 2400; ++i) { // first 10 periods after the VCA opens
        float l = 0.0f, r = 0.0f;
        a.renderSample(l, r);
        sum += l;
        sumSq += static_cast<double>(l) * l;
    }
    const double mean = sum / 2400.0;
    const double rms = std::sqrt(sumSq / 2400.0);
    check(std::abs(mean) < 0.05 * rms, "DCO DC does not reach the VCA");
    std::printf("[PASS] testVcfInputCouplingBlocksDcoDc (mean=%.4f, rms=%.4f)\n", mean, rms);
}

void testVolCvHeadroom() {
    auto rmsForVolDac = [](uint16_t dac14) {
        aj2::Aj2Analog a;
        a.setSampleRate(48000.0);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 220.0);
        a.writeDcoReg(0x0E, 0x01);
        a.writeDcoReg(0x0F, 0x10);
        a.writeLatch(0x2F);
        writeDac(a, 0, 4095);
        writeDac(a, 6, 0);
        writeDac(a, 7, 0);
        writeDac(a, 8, 1024); // keep well below hard clamp so gain step is exact
        writeDac(a, 14, dac14);
        measureRms(a, 2400);
        return measureRms(a, 4800);
    };
    const double rNom = rmsForVolDac(3048); // 0xBE8
    const double rMax = rmsForVolDac(4095); // 0xFFF
    const double gainDb = 20.0 * std::log10(rMax / std::max(1e-12, rNom));
    check(std::abs(gainDb - 2.565) < 0.08, "DAC ch 14 3048 -> 4095 boosts output by ~+2.56 dB");
    std::printf("[PASS] testVolCvHeadroom (%.3f -> %.3f, %+.2f dB)\n", rNom, rMax, gainDb);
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

void testChorusWetHighPass() {
    // Chorus board: C21=0.047uF into R32=100k || (R30 + R24)=49k is a 1-pole 102.97 Hz HPF.
    auto wetAmp = [](double sr, double freqHz, double lfoCv) {
        aj2::BbdChorus c;
        c.setSampleRate(sr);
        const double w = 2.0 * aj2::dsp_detail::kPi * freqHz / sr;
        const int settle = static_cast<int>(sr * 0.3);
        const int count = static_cast<int>(sr); // whole periods of 60 Hz and 1 kHz
        double re = 0.0, im = 0.0;
        for (int i = 0; i < settle + count; ++i) {
            double wetL = 0.0, wetR = 0.0;
            c.process(0.05 * std::sin(w * i), true, lfoCv, wetL, wetR); // below kIdleFloor: fixed compander gain
            if (i < settle)
                continue;
            re += wetL * std::cos(w * i);
            im += wetL * std::sin(w * i);
        }
        return std::hypot(re, im);
    };
    // Pre-BBD chain re 1 kHz: -3.65/-8.63/-13.56/-20.06 dB. The wet sine also passes the post-BBD filters
    // (8b76041) and the BBD hold at CV 0 (1.69 ms, 75.9 kHz clock). Tolerance 0.75 dB, and 1.5 dB at 15 kHz,
    // where the bilinear warp of nine poles at the 176.4/192 kHz rate adds about 1 dB.
    static constexpr double kPreFreqs[4] = { 8000.0, 10000.0, 12000.0, 15000.0 };
    static constexpr double kPreExpectedDb[4] = { -2.66, -11.63, -22.83, -37.71 };
    static constexpr double kPreTolDb[4] = { 0.75, 0.75, 0.75, 1.5 };
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        const double wet1k = wetAmp(sr, 1000.0, 0.5);
        const double db = 20.0 * std::log10(wetAmp(sr, 60.0, 0.5) / wet1k);
        check(std::abs(db + 5.91) <= 0.1, "Chorus wet HPF matches C21 / R32 || (R30 + R24)");
        // Gain = 2 * |X| / (sr * 0.05). Circuit: 0.913 mix level * 0.995 C21 HPF at 1 kHz.
        check(std::abs(40.0 * wet1k / sr - 0.908) <= 0.015, "Chorus wet return level matches the IC3a mix");
        const double shortRef = wetAmp(sr, 1000.0, 0.0);
        for (int k = 0; k < 4; ++k) {
            const double dbPre = 20.0 * std::log10(wetAmp(sr, kPreFreqs[k], 0.0) / shortRef);
            check(std::abs(dbPre - kPreExpectedDb[k]) <= kPreTolDb[k], "Chorus pre-BBD response matches R19/C16, IC5a, R44/C32");
        }
    }
    std::printf("[PASS] testChorusWetHighPass\n");
}

void testChorusPostBbdResponse() {
    // With zero input, only the BBD hiss reaches the wet output. The hiss enters before the post-BBD filters,
    // so its spectrum is their response. Circuit: IC4a 8877.07 Hz Q=1.7992 pair and 26118.91 Hz pole,
    // IC3a 11109.11 Hz and 10261.44 Hz poles, re 1 kHz. Tolerance 0.5 dB: 11 bins x 1000 segments.
    static constexpr double kFreqs[5] = { 1000.0, 4000.0, 8000.0, 12000.0, 15000.0 };
    static constexpr double kExpectedDb[5] = { 0.0, 0.31, 1.16, -8.91, -17.08 };
    for (double sr : { 48000.0, 96000.0 }) {
        aj2::BbdChorus c;
        c.setSampleRate(sr);
        const int seg = static_cast<int>(sr / 50.0);
        std::vector<double> l(static_cast<size_t>(seg));
        for (int i = 0; i < seg; ++i) {
            double r = 0.0;
            c.process(0.0, true, 0.5, l[static_cast<size_t>(i)], r);
        }
        double power[5] = {};
        for (int s = 0; s < 1000; ++s) {
            for (int i = 0; i < seg; ++i) {
                double r = 0.0;
                c.process(0.0, true, 0.5, l[static_cast<size_t>(i)], r);
            }
            for (int k = 0; k < 5; ++k) {
                for (int j = -5; j <= 5; ++j) { // 11 bins, +-250 Hz
                    const double w = 2.0 * aj2::dsp_detail::kPi * (kFreqs[k] + 50.0 * j) / sr;
                    double re = 0.0, im = 0.0;
                    for (int i = 0; i < seg; ++i) {
                        re += l[static_cast<size_t>(i)] * std::cos(w * i);
                        im += l[static_cast<size_t>(i)] * std::sin(w * i);
                    }
                    power[k] += re * re + im * im;
                }
            }
        }
        for (int k = 1; k < 5; ++k) {
            const double db = 10.0 * std::log10(power[k] / power[0]);
            check(std::abs(db - kExpectedDb[k]) <= 0.5, "Chorus post-BBD response matches IC4a + IC3a");
        }
    }
    std::printf("[PASS] testChorusPostBbdResponse\n");
}

void testChorusLowSampleRateStable() {
    // At 8 and 11.025 kHz the 4x chorus rate puts the 26.1 kHz IC4a pole above its Nyquist.
    for (const double sr : { 8000.0, 11025.0 }) {
        aj2::Aj2Analog a;
        a.setSampleRate(sr);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 220.0);
        a.writeDcoReg(0x0E, 0x04); // saw 1
        a.writeDcoReg(0x0F, 0x10); // 8'
        a.writeLatch(0x3F);        // chorus on
        writeDac(a, 0, 4095);
        writeDac(a, 7, 0);
        writeDac(a, 8, 2048);
        writeDac(a, 14, 3048);
        int nonFinite = 0;
        for (int i = 0; i < static_cast<int>(sr); ++i) {
            float l = 0.0f, r = 0.0f;
            a.renderSample(l, r);
            nonFinite += (std::isfinite(l) && std::isfinite(r)) ? 0 : 1;
        }
        std::printf("[INFO] chorus at %.0f Hz: %d non-finite samples in 1 s\n", sr, nonFinite);
        check(nonFinite == 0, "Chorus output stays finite at low sample rates");
    }
    std::printf("[PASS] testChorusLowSampleRateStable\n");
}

void testPwStepAcrossPhase() {
    // A PW step that moves the pulse edge past the phase jumps at the step sample.
    // Compare against the same voice with no PW step: the first sample must carry half the settled jump.
    auto render = [](bool pwStep) {
        aj2::Aj2Analog a;
        a.setSampleRate(48000.0);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 480.0); // 0.01 cycle per sample
        a.writeDcoReg(0x0E, 0x03);        // PWM pulse only
        a.writeDcoReg(0x0F, 0x10);        // 8'
        a.writeDcoReg(0x0C, 254);         // edge at 0.94 of the cycle
        a.writeLatch(0x2F);
        writeDac(a, 0, 4095);
        writeDac(a, 6, 0);
        writeDac(a, 7, 0);
        writeDac(a, 8, 2048);
        writeDac(a, 14, 3048);
        measureRms(a, 9600);
        a.writeDcoReg(0x0D, 0x00);
        measureRms(a, 970); // phase 0.70: low before the 0.94 edge, high after a step to the 0.50 edge
        if (pwStep)
            a.writeDcoReg(0x0C, 0);
        std::vector<float> out(12);
        for (auto& x : out) {
            float r = 0.0f;
            a.renderSample(x, r);
        }
        return out;
    };
    const auto stepped = render(true);
    const auto held = render(false);
    const double firstShare = (stepped[0] - held[0]) / (stepped[10] - held[10]);
    std::printf("[INFO] PW step across the phase: first sample %.3f of the settled jump\n", firstShare);
    check(std::abs(firstShare - 0.30) < 0.05, "PW step across the phase is band-limited (midpoint at the step sample)");
    std::printf("[PASS] testPwStepAcrossPhase\n");
}

void testNoiseSampleRateInvariance() {
    // noiseSrScale_ keeps the noise density per Hz fixed only if the noise is white at every sample rate.
    auto bandRatioDb = [](double sr) {
        aj2::Aj2Analog a;
        a.setSampleRate(sr);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 220.0);
        a.writeDcoReg(0x0E, 0x00); // no pulse, saw or sub
        a.writeDcoReg(0x0F, 0x13); // 8', noise level 3
        a.writeLatch(0x2F);
        writeDac(a, 0, 4095);
        writeDac(a, 6, 0);
        writeDac(a, 7, 0);
        writeDac(a, 8, 2048);
        writeDac(a, 14, 3048);
        measureRms(a, static_cast<int>(sr * 0.2));
        constexpr int kN = 2048;
        std::vector<float> seg(kN);
        double lo = 0.0, hi = 0.0;
        for (int s = 0; s < 256; ++s) {
            for (auto& x : seg) {
                float r = 0.0f;
                a.renderSample(x, r);
            }
            for (int k = 0; k < 16; ++k) {
                for (const double f : { 500.0 + 31.25 * k, 3000.0 + 62.5 * k }) {
                    double re = 0.0, im = 0.0;
                    for (int i = 0; i < kN; ++i) {
                        const double w = 2.0 * aj2::dsp_detail::kPi * f * i / sr;
                        re += seg[static_cast<size_t>(i)] * std::cos(w);
                        im += seg[static_cast<size_t>(i)] * std::sin(w);
                    }
                    (f < 2000.0 ? lo : hi) += re * re + im * im;
                }
            }
        }
        return 10.0 * std::log10(hi / lo);
    };
    const double r48 = bandRatioDb(48000.0);
    for (const double sr : { 44100.0, 96000.0, 192000.0 }) {
        const double r = bandRatioDb(sr);
        std::printf("[INFO] noise 3-4 kHz vs 0.5-1 kHz: %.0f Hz %+.2f dB, 48 kHz %+.2f dB\n", sr, r, r48);
        check(std::abs(r - r48) < 0.5, "Noise spectrum does not depend on the sample rate");
    }
    std::printf("[PASS] testNoiseSampleRateInvariance\n");
}

void testChorusDryLevel() {
    // Q6 switches only the wet return. The dry path stays at R21/R22 = 1 with chorus on.
    auto fundamentalAmp = [](uint8_t latch) {
        aj2::Aj2Analog a;
        a.setSampleRate(48000.0);
        a.setUseDirectFreq(true);
        a.setDirectVoiceFreqHz(0, 5.0); // the C21 HPF holds the wet return 26 dB down
        a.writeDcoReg(0x0E, 0x04); // saw 1
        a.writeDcoReg(0x0F, 0x10); // 8'
        a.writeLatch(latch);
        writeDac(a, 0, 4095);
        writeDac(a, 7, 0);
        writeDac(a, 8, 256);
        writeDac(a, 14, 3048);
        const double w = 2.0 * aj2::dsp_detail::kPi * 5.0 / 48000.0;
        double re = 0.0, im = 0.0;
        for (int i = 0; i < 120000; ++i) { // 0.5 s settle, then 10 periods
            float l = 0.0f, r = 0.0f;
            a.renderSample(l, r);
            if (i < 24000)
                continue;
            re += static_cast<double>(l) * std::cos(w * i);
            im += static_cast<double>(l) * std::sin(w * i);
        }
        return std::hypot(re, im);
    };
    const double db = 20.0 * std::log10(fundamentalAmp(0x3F) / fundamentalAmp(0x2F));
    check(std::abs(db) <= 0.15, "Chorus on keeps the dry path at unity");
    std::printf("[PASS] testChorusDryLevel (on/off %.2f dB)\n", db);
}

} // namespace

int main() {
    testHd44780();
    testDcoWaveforms();
    testHpfAndVcf();
    testHpfStep0FrequencyResponse();
    testFastTanhAndResonantSweep();
    testClosedVcaKeepsVcfLive();
    testVcfInputCouplingBlocksDcoDc();
    testVolCvHeadroom();
    testChorusSampleRates();
    testChorusWetHighPass();
    testChorusPostBbdResponse();
    testChorusDryLevel();
    testNoiseSampleRateInvariance();
    testChorusLowSampleRateStable();
    testPwStepAcrossPhase();
    if (gFailures > 0) {
        std::fprintf(stderr, "TOTAL FAILURES: %d\n", gFailures);
        return 1;
    }
    return 0;
}
