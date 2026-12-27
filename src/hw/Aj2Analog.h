// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "BbdChorus.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace aj2 {

// Hardware-level emulation of the Alpha Juno-2 (JU-2) 6-voice hybrid analog path:
//   - MB87123 (IC5) 6-voice DCO (Pulse 0..3, Saw 0..5, Sub 0..5, Noise 0..3, 4 octave ranges)
//   - 12-bit DAC + 2x NJU7302 16-channel S&H (mux = DPL>>4, val12 = ((DPL&0xF)<<8) | A)
//   - 6x IR3R05 24 dB/oct 4-pole ZDF OTA VCF + VCA
//   - Global post-sum 4-step HPF (IC2 4052 + IC3 4570: bass boost, flat, 236 Hz, 754 Hz)
//   - Dual MN3009 + MN3101 stereo BBD chorus with VCA-based companding
class Aj2Analog {
public:
    static constexpr int kVoices = 6;
    static constexpr int kMaxVoices = 24;
    static constexpr int kScopeSize = 1024;

    struct VoiceTelemetry {
        float freqHz = 0.0f;
        float vcfCv = 0.0f;
        float vcaCv = 0.0f;
        bool active = false;
    };

    Aj2Analog();

    void reset() noexcept;
    void setSampleRate(double sr) noexcept;

    // 8032 hardware bus writes
    void writeDcoReg(uint8_t reg, uint8_t val) noexcept;
    void writeDac(uint8_t dpl, uint8_t dataByte) noexcept;
    void writeLatch(uint8_t val) noexcept;

    // Direct frequency/register calibration constant (verified against v2.5U ROM A4=440 Hz).
    void setVoiceCount(int count) noexcept { voiceCount_ = std::clamp(count, 1, kMaxVoices); }
    int voiceCount() const noexcept { return voiceCount_; }
    void setDirectVoiceFreqHz(int voice, double hz) noexcept;
    void setVoiceVcfDac(int voice, uint16_t val12) noexcept;
    void setVoiceVcaDac(int voice, uint16_t val12) noexcept;
    void setUseDirectFreq(bool direct) noexcept { useDirectFreq_ = direct; }
    void setMasterVolume(float gain01) noexcept { masterVol_ = std::clamp(gain01, 0.0f, 1.0f); }
    void setDcoPitchScale(double hzPerLsb) noexcept { dcoHzPerLsb_ = hzPerLsb; }
    double dcoPitchScale() const noexcept { return dcoHzPerLsb_; }

    // Audio rendering (RT-safe, zero allocations)
    void renderSample(float& outL, float& outR) noexcept;

    // Inspection / telemetry
    uint16_t dcoPitchReg(int voice) const noexcept { return dcoPitch_[static_cast<size_t>(voice % kVoices)]; }
    uint8_t dcoPwmReg() const noexcept { return dcoPwm_; }
    uint8_t dcoWaveReg() const noexcept { return dcoWave_; }
    uint8_t dcoCtrlReg() const noexcept { return dcoCtrl_; }
    uint16_t shChannel(int ch) const noexcept { return sh_[static_cast<size_t>(ch & 15)]; }
    uint8_t latch() const noexcept { return latch_; }
    int hpfStep() const noexcept { return (latch_ >> 5) & 3; }
    bool chorusEnabled() const noexcept { return (latch_ & 0x10) != 0; }
    double voiceFreqHz(int voice) const noexcept;
    VoiceTelemetry voiceTelemetry(int voice) const noexcept;
    void copyScopeSamples(float* dst, int count) const noexcept;
    void copyScopeSamplesStrided(float* dst, int count, int stride) const noexcept {
        if (dst == nullptr || count <= 0 || stride <= 0) return;
        const int span = std::min(kScopeSize, count * stride);
        const int start = (scopePos_ - span + kScopeSize) % kScopeSize;
        for (int i = 0; i < count; ++i)
            dst[i] = scope_[static_cast<size_t>((start + i * stride) % kScopeSize)];
    }

private:
    struct Voice {
        double phase = 0.0;
        double subPhase = 0.0;
        double sub2Phase = 0.0;
        double directHz = 0.0;
        float vcfSm = 0.5f;
        float vcaSm = 0.0f;
        float cachedVcfSm = -1.0f;
        float cachedG = 0.0f;
        float s1 = 0.0f, s2 = 0.0f, s3 = 0.0f, s4 = 0.0f;
        float acIn = 0.0f, acOut = 0.0f;
        float cutoffTrim = 1.0f;
        float gainTrim = 1.0f;
    };

    void updateCoefficients() noexcept;
    static float polyBlep(double t, double dt) noexcept;
    static float polyBlepAt(double phase, double edge, double dt) noexcept;
    float renderDcoVoice(Voice& v, double hz, double pwNorm) noexcept;
    float processGlobalHpf(float x, int step) noexcept;

    double sampleRate_ = 48000.0;
    double invSr_ = 1.0 / 48000.0;
    // Exact MB87123 27-bit phase accumulator clocked from 12.0 MHz EXTAL (4921 -> 440.0 Hz, 4944 -> 442.0 Hz).
    double dcoHzPerLsb_ = 12000000.0 / 134217728.0;
    bool useDirectFreq_ = false;
    float masterVol_ = 0.8f;

    // MB87123 registers
    std::array<uint8_t, 12> dcoPitchBytes_{};
    std::array<uint16_t, kVoices> dcoPitch_{};
    uint8_t dcoPwm_ = 0x80;
    uint8_t dcoWave_ = 0x0D; // Saw 3, Pulse 1
    uint8_t dcoCtrl_ = 0x10; // 8'
    uint32_t noiseLfsr_ = 0x7FFFFFu;
    float cachedNoise_ = 0.0f;
    double prevPwNorm_ = 0.0;

    // 16-channel S&H DAC (0..5 VCF, 6 RES, 7 VCA LVL inv, 8..13 VCA, 14 VOL, 15 CHORUS LFO)
    std::array<uint16_t, 16> sh_{};
    std::array<uint16_t, kMaxVoices> voiceVcfDac_{};
    std::array<uint16_t, kMaxVoices> voiceVcaDac_{};
    int voiceCount_ = kVoices;
    uint8_t latch_ = 0x3F; // LEDs off (active-low), HPF=1 (flat), chorus=1

    float resSm_ = 0.0f;
    float vcaLvlSm_ = 0.7f;
    float volCvSm_ = 1.0f;
    float masterSm_ = 0.8f;
    float shAlpha_ = 0.02f;
    float vcaAlpha_ = 0.03f;
    float vcaRelAlpha_ = 0.0017f;
    float hpfAlpha2_ = 0.97f;
    float hpfAlpha3_ = 0.91f;
    float hpfPrevIn_ = 0.0f;
    float hpfPrevOut_ = 0.0f;
    float acAlpha_ = 0.9992f;
    dsp_detail::BiquadTdf2 bassShelf_;
    float dcR_ = 0.9985f;
    float dcInL_ = 0.0f, dcOutL_ = 0.0f;
    float dcInR_ = 0.0f, dcOutR_ = 0.0f;
    float noiseSrScale_ = 1.0f;

    std::array<Voice, kMaxVoices> voices_{};
    BbdChorus chorus_;
    std::array<float, kScopeSize> scope_{};
    int scopePos_ = 0;
};

} // namespace aj2
