// SPDX-License-Identifier: MPL-2.0
#include "hw/Aj2StandaloneEngine.h"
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

void sweepBank(const std::string& filename, double sr, int& silentCount, int& nanCount, float& globalPeak) {
    const auto bytes = readFile(std::string(AJ2_PRESETS_DIR) + "/" + filename);
    const auto parsed = aj2::parseSysexStream(bytes.data(), bytes.size());
    aj2::Aj2StandaloneEngine eng;
    eng.setSampleRate(sr);
    const int nOn = static_cast<int>(sr * 0.16);
    const int nOff = static_cast<int>(sr * 0.04);
    for (size_t i = 0; i < parsed.tones.size(); ++i) {
        eng.reset();
        eng.setTone(parsed.tones[i]);
        eng.noteOn(60, 110);
        float peak = 0.0f;
        for (int s = 0; s < nOn + nOff; ++s) {
            if (s == nOn) eng.noteOff(60);
            float l = 0.0f, r = 0.0f;
            eng.renderSample(l, r);
            if (!std::isfinite(l) || !std::isfinite(r)) ++nanCount;
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
        }
        globalPeak = std::max(globalPeak, peak);
        if (peak < 1e-4f) {
            // Check if preset actually enables any sound source + nonzero VCA level + nonzero ENV
            const auto& p = parsed.tones[i].params;
            const bool hasSrc = p[aj2::kDcoPulse] > 0 || p[aj2::kDcoSaw] > 0 || p[aj2::kDcoSubLevel] > 0 || p[aj2::kDcoNoiseLevel] > 0;
            const bool hasLvl = p[aj2::kVcaLevel] > 0;
            if (hasSrc && hasLvl)
                ++silentCount;
        }
    }
}

} // namespace

int main() {
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        int silent = 0, nans = 0;
        float peak = 0.0f;
        sweepBank("aj2_factory_preset.syx", sr, silent, nans, peak);
        sweepBank("aj2_factory_memory.syx", sr, silent, nans, peak);
        std::printf("[INFO] sr=%.0f silent=%d nans=%d peak=%.4f\n", sr, silent, nans, peak);
        check(silent == 0, "Zero silent factory presets at sr=" + std::to_string(int(sr)));
        check(nans == 0, "Zero NaN/Inf at sr=" + std::to_string(int(sr)));
        check(peak <= 1.0f, "Peak <= 0.0 dBFS at sr=" + std::to_string(int(sr)));
    }
    // Also sweep all extra bundled banks at 48 kHz
    {
        int silent = 0, nans = 0;
        float peak = 0.0f;
        sweepBank("aj2_factory_alt.syx", 48000.0, silent, nans, peak);
        sweepBank("aj2_mythical.syx", 48000.0, silent, nans, peak);
        sweepBank("aj2_llamamusic_collection.syx", 48000.0, silent, nans, peak);
        std::printf("[INFO] extra banks @ 48k: silent=%d nans=%d peak=%.4f\n", silent, nans, peak);
        check(nans == 0 && peak <= 1.0f, "Extra bundled banks finite and bounded");
    }

    // PWM RATE = 0 manual PW vs modulated PWM
    {
        aj2::Aj2StandaloneEngine eng;
        eng.setSampleRate(48000.0);
        eng.setParamSysex(aj2::kDcoPulse, 3);
        eng.setParamSysex(aj2::kDcoPw, 64);
        eng.setParamSysex(aj2::kDcoPwmRate, 0);
        eng.noteOn(60, 100);
        for (int i = 0; i < 4800; ++i) { float l, r; eng.renderSample(l, r); }
        check(eng.analog().dcoPwmReg() == 128, "PWM RATE=0 gives manual PW = p14 << 1");
        eng.setParamSysex(aj2::kDcoPwmRate, 110);
        uint8_t minP = 255, maxP = 0;
        for (int i = 0; i < 24000; ++i) {
            float l, r; eng.renderSample(l, r);
            minP = std::min(minP, eng.analog().dcoPwmReg());
            maxP = std::max(maxP, eng.analog().dcoPwmReg());
        }
        check(maxP - minP > 40, "PWM RATE>0 modulates PW register");
    }

    // Chord memory, velocity dynamics, aftertouch, Tone Modify
    {
        aj2::Aj2StandaloneEngine eng;
        eng.setSampleRate(48000.0);
        const int triad[3] = { 0, 4, 7 };
        eng.setChordIntervals(triad, 3);
        eng.setChordMemoryOn(true);
        eng.noteOn(60, 100);
        check(eng.activeVoiceCount() == 3, "Chord memory triggers 3 voices");
        eng.noteOff(60);
        eng.setChordMemoryOn(false);

        auto peakForVel = [&](int vel) {
            aj2::Aj2StandaloneEngine e;
            e.setSampleRate(48000.0);
            e.setParamSysex(aj2::kVcaEnvMode, 2); // ENV+DYN
            e.noteOn(60, vel);
            float pk = 0.0f;
            for (int i = 0; i < 4800; ++i) { float l, r; e.renderSample(l, r); pk = std::max(pk, std::abs(l)); }
            return pk;
        };
        check(peakForVel(120) > peakForVel(25) * 1.4f, "Velocity dynamics affect output");

        eng.reset();
        eng.setParamSysex(aj2::kVcfFreq, 40);
        eng.setParamSysex(aj2::kVcfAfter, 120);
        eng.noteOn(60, 100);
        for (int i = 0; i < 2000; ++i) { float l, r; eng.renderSample(l, r); }
        const float cv0 = eng.analog().voiceTelemetry(0).vcfCv;
        eng.setAftertouch(1.0f);
        for (int i = 0; i < 2000; ++i) { float l, r; eng.renderSample(l, r); }
        const float cv1 = eng.analog().voiceTelemetry(0).vcfCv;
        check(cv1 > cv0 + 0.15f, "Aftertouch opens VCF");

        eng.setAftertouch(0.0f);
        eng.setToneModifyOffset(aj2::Aj2StandaloneEngine::ToneModify::Brilliance, 40);
        for (int i = 0; i < 2000; ++i) { float l, r; eng.renderSample(l, r); }
        check(eng.analog().voiceTelemetry(0).vcfCv > cv0 + 0.15f, "Tone Modify Brilliance opens VCF");
    }

    std::printf("[PASS] test_aj2_standalone\n");
    return gFailures > 0 ? 1 : 0;
}
