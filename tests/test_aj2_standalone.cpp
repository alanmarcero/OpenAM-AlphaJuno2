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
        sweepBank("Alan_M_AlphaJuno2_Bank_A.syx", sr, silent, nans, peak);
        sweepBank("aj2_factory_preset.syx", sr, silent, nans, peak);
        sweepBank("aj2_factory_memory.syx", sr, silent, nans, peak);
        std::printf("[INFO] sr=%.0f silent=%d nans=%d peak=%.4f\n", sr, silent, nans, peak);
        check(silent == 0, "Zero silent Alan M / factory presets at sr=" + std::to_string(int(sr)));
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
        // Let the default T3=48 decay reach L3 before the baseline.
        for (int i = 0; i < 9600; ++i) { float l, r; eng.renderSample(l, r); }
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

    // AJ2-001: VCA Aftertouch (p23) raises DAC ch 14 from 3048 (0xBE8) to 4095 (0xFFF) at default midiVol=1.0
    {
        aj2::Aj2StandaloneEngine eng;
        eng.setSampleRate(48000.0);
        eng.setParamSysex(aj2::kDcoPulse, 1);
        eng.setParamSysex(aj2::kVcfFreq, 127);
        eng.setParamSysex(aj2::kVcaLevel, 50); // keep below output clamp
        eng.setParamSysex(aj2::kVcaEnvMode, 1); // gate mode
        eng.setParamSysex(aj2::kVcaAfter, 120);
        eng.setParamSysex(aj2::kChorusOn, 0);
        eng.noteOn(60, 100);
        auto runRms = [&](int n) {
            double sq = 0.0;
            float pk = 0.0f;
            for (int i = 0; i < n; ++i) {
                float l = 0.0f, r = 0.0f;
                eng.renderSample(l, r);
                check(std::isfinite(l) && std::isfinite(r), "VCA AT sample finite");
                sq += 0.5 * (double(l) * l + double(r) * r);
                pk = std::max(pk, std::max(std::abs(l), std::abs(r)));
            }
            check(pk <= 1.0f, "VCA AT peak <= 1.0");
            return std::sqrt(sq / n);
        };
        runRms(2400);
        const uint16_t dac0 = eng.analog().shChannel(14);
        const double rms0 = runRms(4800);
        eng.setAftertouch(64.0f / 127.0f);
        runRms(2400);
        const uint16_t dacMid = eng.analog().shChannel(14);
        eng.setAftertouch(1.0f);
        runRms(2400);
        const uint16_t dac1 = eng.analog().shChannel(14);
        const double rms1 = runRms(4800);
        check(dac0 == 3048, "Default midiVol=1.0, AT=0 gives DAC ch 14 = 3048 (0xBE8)");
        check(dacMid == 4008, "p23=120, AT=64/127 gives DAC ch 14 = 4008 (0xFA8)");
        check(dac1 == 4095, "p23=120, AT=1.0 gives DAC ch 14 = 4095 (0xFFF)");
        check(rms1 > rms0 * 1.25, "VCA Aftertouch increases RMS at default midiVol=1.0");
        std::printf("[INFO] VCA AT: dac=%u/%u/%u rms=%.4f->%.4f\n", dac0, dacMid, dac1, rms0, rms1);
    }

    // AJ2-004: LFO delay spans ~0..30 s (not capped at 9 s)
    {
        auto measureVcfCvSpan = [](uint8_t p25, double startSec, double durSec) {
            aj2::Aj2StandaloneEngine eng;
            const double sr = 8000.0;
            eng.setSampleRate(sr);
            eng.setParamSysex(aj2::kChorusOn, 0);
            eng.setParamSysex(aj2::kLfoRate, 100);
            eng.setParamSysex(aj2::kLfoDelay, p25);
            eng.setParamSysex(aj2::kVcfFreq, 64);
            eng.setParamSysex(aj2::kVcfEnv, 0);
            eng.setParamSysex(aj2::kVcfLfo, 127);
            eng.setParamSysex(aj2::kVcaEnvMode, 1);
            eng.noteOn(60, 100);
            const int nStart = static_cast<int>(sr * startSec);
            const int nDur = static_cast<int>(sr * durSec);
            for (int i = 0; i < nStart; ++i) { float l, r; eng.renderSample(l, r); }
            float lo = 1.0f, hi = 0.0f;
            for (int i = 0; i < nDur; ++i) {
                float l, r; eng.renderSample(l, r);
                const float cv = eng.analog().voiceTelemetry(0).vcfCv;
                lo = std::min(lo, cv);
                hi = std::max(hi, cv);
            }
            return hi - lo;
        };
        const float span0 = measureVcfCvSpan(0, 0.015, 0.25);
        const float span64Early = measureVcfCvSpan(64, 0.05, 0.20);
        const float span64Late = measureVcfCvSpan(64, 0.80, 0.25);
        const float span127At9s = measureVcfCvSpan(127, 9.2, 0.40);
        const float span127Full = measureVcfCvSpan(127, 31.2, 0.40);
        check(span0 > 0.30f, "LFO delay p25=0 engages immediately");
        check(span64Early < 0.05f && span64Late > 0.30f, "LFO delay p25=64 waits ~0.36..0.72 s");
        check(span127At9s < 0.05f && span127Full > 0.30f, "LFO delay p25=127 waits ~30 s (past old 9 s cap)");
        std::printf("[INFO] LFO delay spans: p0=%.3f p64=%.3f/%.3f p127=%.3f/%.3f\n",
                    span0, span64Early, span64Late, span127At9s, span127Full);
    }

    {
        // v2.5U firmware (ROM probe): a full-scale T1 or T2 ramp takes 365 ms at 64 and 3401 ms at 96.
        auto rampMs = [](uint8_t t1, uint8_t t2) {
            aj2::Aj2StandaloneEngine eng;
            const double sr = 8000.0;
            eng.setSampleRate(sr);
            eng.setParamSysex(aj2::kChorusOn, 0);
            eng.setParamSysex(aj2::kVcfFreq, 0);
            eng.setParamSysex(aj2::kVcfEnv, 127);
            eng.setParamSysex(aj2::kVcfLfo, 0);
            eng.setParamSysex(aj2::kVcfKeyFollow, 0);
            eng.setParamSysex(aj2::kEnvKeyFollow, 0);
            eng.setParamSysex(aj2::kEnvT1, t1);
            eng.setParamSysex(aj2::kEnvL1, t2 == 0 ? 127 : 0);
            eng.setParamSysex(aj2::kEnvT2, t2);
            eng.setParamSysex(aj2::kEnvL2, 127);
            eng.setParamSysex(aj2::kEnvT3, 0);
            eng.setParamSysex(aj2::kEnvL3, 127);
            float l, r;
            for (int i = 0; i < 400; ++i) eng.renderSample(l, r); // settle the VCF CV at 0
            eng.noteOn(60, 100);
            std::vector<float> cv(static_cast<size_t>(sr * 4.5));
            for (auto& c : cv) {
                eng.renderSample(l, r);
                c = eng.analog().voiceTelemetry(0).vcfCv;
            }
            const auto cross = [&](float frac) {
                return std::find_if(cv.begin(), cv.end(), [&](float c) { return c >= frac * cv.back(); }) - cv.begin();
            };
            return static_cast<double>(cross(0.9f) - cross(0.1f)) / sr * 1000.0 / 0.8;
        };
        constexpr uint8_t kTime[2] = { 64, 96 };
        constexpr double kFirmwareMs[2] = { 365.0, 3401.0 };
        for (int k = 0; k < 2; ++k) {
            const double t1 = rampMs(kTime[k], 0);
            const double t2 = rampMs(0, kTime[k]);
            std::printf("[INFO] ENV %u: T1 %.1f ms, T2 %.1f ms (firmware %.1f ms)\n", kTime[k], t1, t2, kFirmwareMs[k]);
            check(std::abs(t1 / kFirmwareMs[k] - 1.0) < 0.05, "ENV T1 matches the v2.5U firmware time");
            check(std::abs(t2 / kFirmwareMs[k] - 1.0) < 0.05, "ENV T2 matches the v2.5U firmware time");
        }

        // The same probe: T3 and T4 fall exponentially and reach 50% at 260 ms at 64 and 2208 ms at 96.
        auto halfFallMs = [](uint8_t t3, uint8_t t4) {
            aj2::Aj2StandaloneEngine eng;
            const double sr = 8000.0;
            eng.setSampleRate(sr);
            eng.setParamSysex(aj2::kChorusOn, 0);
            eng.setParamSysex(aj2::kVcfFreq, 0);
            eng.setParamSysex(aj2::kVcfEnv, 127);
            eng.setParamSysex(aj2::kVcfLfo, 0);
            eng.setParamSysex(aj2::kVcfKeyFollow, 0);
            eng.setParamSysex(aj2::kEnvKeyFollow, 0);
            eng.setParamSysex(aj2::kEnvT1, 0);
            eng.setParamSysex(aj2::kEnvL1, 127);
            eng.setParamSysex(aj2::kEnvT2, 0);
            eng.setParamSysex(aj2::kEnvL2, 127);
            eng.setParamSysex(aj2::kEnvT3, t3);
            eng.setParamSysex(aj2::kEnvL3, t4 == 0 ? 0 : 127);
            eng.setParamSysex(aj2::kEnvT4, t4);
            float l, r;
            for (int i = 0; i < 400; ++i) eng.renderSample(l, r); // settle the VCF CV at 0
            eng.noteOn(60, 100);
            const size_t noteOffAt = static_cast<size_t>(sr * 0.2);
            std::vector<float> cv(static_cast<size_t>(sr * 4.5));
            for (size_t i = 0; i < cv.size(); ++i) {
                if (t4 != 0 && i == noteOffAt) eng.noteOff(60);
                eng.renderSample(l, r);
                cv[i] = eng.analog().voiceTelemetry(0).vcfCv;
            }
            const auto peak = std::max_element(cv.begin(), cv.end());
            const auto fallStart = (t4 != 0) ? cv.begin() + static_cast<std::ptrdiff_t>(noteOffAt) : peak;
            const auto half = std::find_if(fallStart, cv.end(), [&](float c) { return c <= 0.5f * *peak; });
            return static_cast<double>(half - fallStart) / sr * 1000.0;
        };
        constexpr double kFirmwareHalfMs[2] = { 260.0, 2208.0 };
        for (int k = 0; k < 2; ++k) {
            const double t3 = halfFallMs(kTime[k], 0);
            const double t4 = halfFallMs(0, kTime[k]);
            std::printf("[INFO] ENV %u: T3 50%% %.1f ms, T4 50%% %.1f ms (firmware %.1f ms)\n", kTime[k], t3, t4, kFirmwareHalfMs[k]);
            check(std::abs(t3 / kFirmwareHalfMs[k] - 1.0) < 0.10, "ENV T3 50% time matches the v2.5U firmware");
            check(std::abs(t4 / kFirmwareHalfMs[k] - 1.0) < 0.10, "ENV T4 50% time matches the v2.5U firmware");
        }
    }

    {
        // The v2.5U ROM ends a T4 release in finite time: its VCA CV reaches 0.2% of the note-off level at these times.
        constexpr uint8_t kT4[3] = { 96, 112, 127 };
        constexpr double kFirmwareEndSec[3] = { 11.57, 22.96, 39.04 };
        for (int k = 0; k < 3; ++k) {
            aj2::Aj2StandaloneEngine eng;
            const double sr = 8000.0;
            eng.setSampleRate(sr);
            eng.setParamSysex(aj2::kEnvKeyFollow, 0);
            eng.setParamSysex(aj2::kEnvT1, 0);
            eng.setParamSysex(aj2::kEnvL1, 127);
            eng.setParamSysex(aj2::kEnvT2, 0);
            eng.setParamSysex(aj2::kEnvL2, 127);
            eng.setParamSysex(aj2::kEnvT3, 0);
            eng.setParamSysex(aj2::kEnvL3, 127);
            eng.setParamSysex(aj2::kEnvT4, kT4[k]);
            eng.setParamSysex(aj2::kVcaEnvMode, 0);
            float l, r;
            eng.noteOn(36, 127);
            for (int i = 0; i < 8000; ++i) eng.renderSample(l, r);
            const float cv0 = eng.analog().voiceTelemetry(0).vcaCv;
            eng.noteOff(36);
            int n = 0;
            for (; n < static_cast<int>(sr * 150.0) && eng.analog().voiceTelemetry(0).vcaCv >= 0.002f * cv0; ++n)
                eng.renderSample(l, r);
            const double endSec = n / sr;
            std::printf("[INFO] ENV T4 %u: VCA at 0.2%% after %.2f s (firmware %.2f s)\n", kT4[k], endSec, kFirmwareEndSec[k]);
            check(std::abs(endSec / kFirmwareEndSec[k] - 1.0) < 0.10, "ENV T4 release ends at the v2.5U firmware time");
        }
    }

    {
        // Each ENV stage must reach its level, also at its longest time. At DCO ENV 127, one unit of
        // level is 32 semitones, so the pitch against an instant envelope gives the level error.
        auto startNote = [](aj2::Aj2StandaloneEngine& eng, uint8_t t1, uint8_t l1, uint8_t t2, uint8_t l2,
                            uint8_t t3, uint8_t l3, uint8_t t4) {
            eng.setSampleRate(48000.0);
            eng.setParamSysex(aj2::kDcoLfo, 0);
            eng.setParamSysex(aj2::kDcoEnv, 127);
            eng.setParamSysex(aj2::kDcoEnvMode, 0);
            eng.setParamSysex(aj2::kEnvKeyFollow, 0);
            eng.setParamSysex(aj2::kEnvT1, t1);
            eng.setParamSysex(aj2::kEnvL1, l1);
            eng.setParamSysex(aj2::kEnvT2, t2);
            eng.setParamSysex(aj2::kEnvL2, l2);
            eng.setParamSysex(aj2::kEnvT3, t3);
            eng.setParamSysex(aj2::kEnvL3, l3);
            eng.setParamSysex(aj2::kEnvT4, t4);
            eng.noteOn(60, 100);
        };

        float l, r;
        struct EnvCase { const char* stage; uint8_t t1, l1, t2, l2, t3, l3; double secs; };
        // T3 82 and T3 103 are the shortest times at which a float Decay2 did not reach these levels.
        constexpr EnvCase kCases[] = {
            { "Attack T1 127 to L1 127", 127, 127, 0, 127, 0, 127, 35.0 },
            { "Decay1 T2 127 to L2 64", 0, 127, 127, 64, 0, 64, 20.0 },
            { "Decay2 T3 127 to L3 64", 0, 127, 0, 127, 127, 64, 200.0 },
            { "Decay2 T3 82 to L3 127", 0, 0, 0, 0, 82, 127, 15.0 },
            { "Decay2 T3 103 to L3 16", 0, 127, 0, 127, 103, 16, 50.0 },
        };
        for (const auto& c : kCases) {
            aj2::Aj2StandaloneEngine eng, ref;
            startNote(eng, c.t1, c.l1, c.t2, c.l2, c.t3, c.l3, 0);
            startNote(ref, 0, c.l1, 0, c.l2, 0, c.l3, 0);
            for (int i = 0; i < static_cast<int>(c.secs * 48000.0); ++i) eng.renderSample(l, r);
            for (int i = 0; i < 48000; ++i) ref.renderSample(l, r);
            const double levelError = 12.0 / 32.0 * std::log2(static_cast<double>(eng.analog().voiceTelemetry(0).freqHz)
                                                              / ref.analog().voiceTelemetry(0).freqHz);
            std::printf("[INFO] ENV %s: level error %+.3g after %.0f s\n", c.stage, levelError, c.secs);
            check(std::abs(levelError) <= 1e-4, std::string("ENV ") + c.stage + " ends within 1e-4 of its level");
        }

        aj2::Aj2StandaloneEngine eng;
        startNote(eng, 0, 127, 0, 127, 0, 127, 127);
        for (int i = 0; i < 48000; ++i) eng.renderSample(l, r);
        eng.noteOff(60);
        for (int i = 0; i < 260 * 48000; ++i) eng.renderSample(l, r);
        check(eng.activeVoiceCount() == 0, "ENV T4 127 release ends the voice");
    }

    // Smooth 10 ms RMS release tail in both ENV (mode 0) and GATE (mode 1) VCA modes
    {
        int mode = 0;
        while (mode < 2) {
            aj2::Aj2StandaloneEngine eng;
            eng.setSampleRate(48000.0);
            eng.setParamSysex(aj2::kDcoPulse, 1);
            eng.setParamSysex(aj2::kDcoSaw, 1);
            eng.setParamSysex(aj2::kVcfFreq, 110);
            eng.setParamSysex(aj2::kChorusOn, 0);
            eng.setParamSysex(aj2::kEnvT1, 0);
            eng.setParamSysex(aj2::kEnvL1, 127);
            eng.setParamSysex(aj2::kEnvT2, 0);
            eng.setParamSysex(aj2::kEnvL2, 127);
            eng.setParamSysex(aj2::kEnvT3, 0);
            eng.setParamSysex(aj2::kEnvL3, 127);
            eng.setParamSysex(aj2::kEnvT4, 42);
            eng.setParamSysex(aj2::kVcaEnvMode, static_cast<uint8_t>(mode));
            eng.noteOn(60, 110);
            int s = 0;
            while (s < 7200) {
                float l = 0.0f, r = 0.0f;
                eng.renderSample(l, r);
                ++s;
            }
            eng.noteOff(60);
            double firstRms = 0.0, lastRms = 0.0, prevRms = -1.0, maxDropDb = 0.0;
            int quietWins = 0;
            bool cliff = false;
            int w = 0;
            while (w < 100) {
                double sq = 0.0;
                int k = 0;
                while (k < 480) {
                    float l = 0.0f, r = 0.0f;
                    eng.renderSample(l, r);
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
            std::printf("[INFO] Standalone release mode=%d: first=%.4f last=%.7f maxDrop=%.2f dB quietWins=%d\n",
                        mode, firstRms, lastRms, maxDropDb, quietWins);
            check(firstRms > 0.03 && !cliff && maxDropDb < 12.0 && quietWins >= 2 && lastRms < 1.0e-6,
                  "AlphaJuno2 standalone release fades smoothly through <-66 dB tail to silence");
            ++mode;
        }
    }

    // 24-voice polyphony without stealing, finite bounded audio, and clean full release
    {
        aj2::Aj2StandaloneEngine eng;
        eng.setSampleRate(48000.0);
        eng.setParamSysex(aj2::kDcoRange, 1);
        eng.setParamSysex(aj2::kDcoSaw, 1);
        eng.setParamSysex(aj2::kDcoPulse, 0);
        eng.setParamSysex(aj2::kDcoSubLevel, 0);
        eng.setParamSysex(aj2::kDcoLfo, 0);
        eng.setParamSysex(aj2::kDcoEnv, 0);
        eng.setParamSysex(aj2::kVcfFreq, 120);
        eng.setParamSysex(aj2::kVcfRes, 0);
        eng.setParamSysex(aj2::kVcaLevel, 100);
        eng.setParamSysex(aj2::kVcaEnvMode, 0);
        eng.setParamSysex(aj2::kChorusOn, 0);
        eng.setParamSysex(aj2::kEnvT1, 0);
        eng.setParamSysex(aj2::kEnvL1, 127);
        eng.setParamSysex(aj2::kEnvT2, 0);
        eng.setParamSysex(aj2::kEnvL2, 127);
        eng.setParamSysex(aj2::kEnvT3, 0);
        eng.setParamSysex(aj2::kEnvL3, 127);
        eng.setParamSysex(aj2::kEnvT4, 16);

        constexpr int kBaseNote = 36;
        for (int n = 0; n < aj2::Aj2StandaloneEngine::kVoices; ++n)
            eng.noteOn(kBaseNote + n, 100);
        check(eng.activeVoiceCount() == 24, "24 simultaneous notes activate all 24 standalone voices without stealing");

        float peak = 0.0f;
        int nonFinite = 0;
        for (int s = 0; s < 4800; ++s) {
            float l = 0.0f, r = 0.0f;
            eng.renderSample(l, r);
            if (!std::isfinite(l) || !std::isfinite(r)) ++nonFinite;
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
        }
        int analogActive = 0;
        int freqMatches = 0;
        for (int v = 0; v < 24; ++v) {
            const auto vt = eng.analog().voiceTelemetry(v);
            if (vt.active) ++analogActive;
            const double expectedHz = 440.0 * std::exp2((static_cast<double>(kBaseNote + v) - 69.0) / 12.0);
            if (std::abs(static_cast<double>(vt.freqHz) - expectedHz) < 0.5) ++freqMatches;
        }
        std::printf("[INFO] 24-voice polyphony: active=%d freqMatches=%d peak=%.4f nonFinite=%d\n",
                    analogActive, freqMatches, peak, nonFinite);
        check(nonFinite == 0 && peak > 0.05f && peak <= 1.0f, "24 simultaneous voices render finite non-silent bounded audio");
        check(analogActive == 24 && freqMatches == 24, "All 24 analog voices hold distinct pitches without stealing");

        for (int n = 0; n < aj2::Aj2StandaloneEngine::kVoices; ++n)
            eng.noteOff(kBaseNote + n);
        for (int s = 0; s < 24000; ++s) {
            float l = 0.0f, r = 0.0f;
            eng.renderSample(l, r);
        }
        check(eng.activeVoiceCount() == 0, "All 24 standalone voices release cleanly to idle");
    }

    std::printf("[PASS] test_aj2_standalone\n");
    return gFailures > 0 ? 1 : 0;
}
