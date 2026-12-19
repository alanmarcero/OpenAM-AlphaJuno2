// SPDX-License-Identifier: MIT
// Clocked dual MN3009 + MN3101 stereo BBD chorus modeled on the Roland Alpha Juno-2
// Chorus Board 7616114000 (Service Notes p. 20), reusing adaptive oversampling and
// boxcar-integrated MN3009 primitives from OpenAM-SX240 BbdEnsemble / Ssm2044Filter.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace aj2 {

namespace dsp_detail {

inline constexpr double kPi = 3.14159265358979323846;

inline double fastTanh(double x) noexcept {
    if (x >= 18.0) return 1.0;
    if (x <= -18.0) return -1.0;
    if (std::abs(x) <= 2.5) {
        const double x2 = x * x;
        return x * (135135.0 + x2 * (17325.0 + x2 * (378.0 + x2)))
                 / (135135.0 + x2 * (62370.0 + x2 * (3150.0 + 28.0 * x2)));
    }
    return std::tanh(x);
}

inline int oversampleFactor(double sr) noexcept {
    if (sr < 60000.0) return 4;
    if (sr < 120000.0) return 2;
    return 1;
}

template <size_t N>
struct PolyphaseHalfband {
    std::array<double, N> s0{};
    std::array<double, N> s1{};

    void reset() noexcept {
        s0.fill(0.0);
        s1.fill(0.0);
    }

    inline void upsample(double x, const std::array<double, N>& a0,
                         const std::array<double, N>& a1,
                         double& out0, double& out1) noexcept {
        out0 = runBranch(a0, s0, x);
        out1 = runBranch(a1, s1, x);
    }

    inline double downsample(double in0, double in1,
                             const std::array<double, N>& a0,
                             const std::array<double, N>& a1) noexcept {
        return 0.5 * (runBranch(a0, s0, in1) + runBranch(a1, s1, in0));
    }

private:
    static inline double runBranch(const std::array<double, N>& a,
                                   std::array<double, N>& s, double x) noexcept {
        for (size_t i = 0; i < N; ++i) {
            const double y = a[i] * x + s[i];
            double next = x - a[i] * y;
            if (std::abs(next) < 1e-24) next = 0.0;
            s[i] = next;
            x = y;
        }
        return x;
    }
};

struct HalfbandCascade {
    static constexpr std::array<double, 4> kS1A0 = {
        0.0358327884310621, 0.2720401433964575, 0.5720571972357003, 0.8271247619973240
    };
    static constexpr std::array<double, 4> kS1A1 = {
        0.1340901419430668, 0.4243248712718685, 0.7062921421386398, 0.9415030941737562
    };
    static constexpr std::array<double, 2> kS2A0 = {
        0.0424547098652678, 0.3933198931903305
    };
    static constexpr std::array<double, 2> kS2A1 = {
        0.1707398504974998, 0.7457135887202364
    };

    PolyphaseHalfband<4> stg1;
    PolyphaseHalfband<2> stg2;

    void reset() noexcept {
        stg1.reset();
        stg2.reset();
    }

    inline void upsample(double x, int osFactor, double out[4]) noexcept {
        if (osFactor == 4) {
            double m0 = 0.0, m1 = 0.0;
            stg1.upsample(x, kS1A0, kS1A1, m0, m1);
            stg2.upsample(m0, kS2A0, kS2A1, out[0], out[1]);
            stg2.upsample(m1, kS2A0, kS2A1, out[2], out[3]);
            return;
        }
        if (osFactor == 2) {
            stg1.upsample(x, kS1A0, kS1A1, out[0], out[1]);
            return;
        }
        out[0] = x;
    }

    inline double downsample(const double in[4], int osFactor) noexcept {
        if (osFactor == 4) {
            const double m0 = stg2.downsample(in[0], in[1], kS2A0, kS2A1);
            const double m1 = stg2.downsample(in[2], in[3], kS2A0, kS2A1);
            return stg1.downsample(m0, m1, kS1A0, kS1A1);
        }
        if (osFactor == 2)
            return stg1.downsample(in[0], in[1], kS1A0, kS1A1);
        return in[0];
    }
};

struct BiquadTdf2 {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    void setLowPass(double fcHz, double q, double sr) noexcept {
        const double fc = std::clamp(fcHz, 10.0, sr * 0.48);
        const double k = std::tan(kPi * fc / sr);
        const double k2 = k * k;
        const double kOverQ = k / q;
        const double norm = 1.0 / (1.0 + kOverQ + k2);
        b0 = k2 * norm;
        b1 = 2.0 * b0;
        b2 = b0;
        a1 = 2.0 * (k2 - 1.0) * norm;
        a2 = (1.0 - kOverQ + k2) * norm;
    }

    void setHighPass(double fcHz, double q, double sr) noexcept {
        const double fc = std::clamp(fcHz, 1.0, sr * 0.48);
        const double k = std::tan(kPi * fc / sr);
        const double k2 = k * k;
        const double kOverQ = k / q;
        const double norm = 1.0 / (1.0 + kOverQ + k2);
        b0 = norm;
        b1 = -2.0 * norm;
        b2 = norm;
        a1 = 2.0 * (k2 - 1.0) * norm;
        a2 = (1.0 - kOverQ + k2) * norm;
    }

    void setLowShelf(double fcHz, double gainDb, double sr) noexcept {
        const double fc = std::clamp(fcHz, 10.0, sr * 0.45);
        const double a = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * fc / sr;
        const double cw = std::cos(w0);
        const double sw = std::sin(w0);
        const double alpha = sw / 2.0 * std::sqrt(2.0);
        const double twoSqrtAAlpha = 2.0 * std::sqrt(a) * alpha;
        const double a0 = (a + 1.0) + (a - 1.0) * cw + twoSqrtAAlpha;
        const double inv = 1.0 / a0;
        b0 = (a * ((a + 1.0) - (a - 1.0) * cw + twoSqrtAAlpha)) * inv;
        b1 = (2.0 * a * ((a - 1.0) - (a + 1.0) * cw)) * inv;
        b2 = (a * ((a + 1.0) - (a - 1.0) * cw - twoSqrtAAlpha)) * inv;
        a1 = (-2.0 * ((a - 1.0) + (a + 1.0) * cw)) * inv;
        a2 = ((a + 1.0) + (a - 1.0) * cw - twoSqrtAAlpha) * inv;
    }

    void reset() noexcept { z1 = z2 = 0.0; }

    inline double process(double x) noexcept {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        if (std::abs(z1) < 1e-24) z1 = 0.0;
        if (std::abs(z2) < 1e-24) z2 = 0.0;
        return y;
    }
};

} // namespace dsp_detail

// Dual MN3009 + MN3101 stereo analog BBD chorus with anti-phase clock modulation
// and VCA-based companding (matching IR3R05 EXPO compression + M5241L expansion).
class BbdChorus {
public:
    static constexpr int kStages = 128; // MN3009 256 half-stages with 2-phase clock -> 128 / f_CP

    BbdChorus() { resetNoiseSeeds(); }

    void setSampleRate(double sr) noexcept {
        sampleRate_ = std::max(8000.0, sr);
        osFactor_ = dsp_detail::oversampleFactor(sampleRate_);
        osSampleRate_ = sampleRate_ * static_cast<double>(osFactor_);
        hissAmp_ = 0.00018 * std::sqrt(osSampleRate_ / 48000.0);
        // Pre-BBD R19/C16 into the IC5a Sallen-Key (R29, R34, C20, C23): 7318.78 Hz Q=1.1092 pair and a 15766.55 Hz pole.
        // R44/C32 adds 8841.94 Hz. The two real poles share one Q=0.4798 biquad.
        preLpBiquad_.setLowPass(7318.78, 1.1092, osSampleRate_);
        preLpPoles_.setLowPass(11807.07, 0.4798, osSampleRate_);
        // Chorus board wet return: C21=0.047uF into R32=100k || (R30 + R24)=49k is a 1-pole 102.97 Hz HPF.
        const double kHpf = std::tan(dsp_detail::kPi * 102.97 / sampleRate_);
        // Post-BBD IC4a Sallen-Key with R46 || R47, R42 and C30: 8877.07 Hz Q=1.7992 pair and a 26118.91 Hz pole.
        // IC3a wet input: R30/C17/R24 pole at 11109.11 Hz and R21/C12 pole at 10261.44 Hz (one Q=0.4996 biquad).
        // Below 13.06 kHz the 4x rate puts this pole above Nyquist, so cap it at 0.45 * rate.
        const double kIc4aPole = std::tan(dsp_detail::kPi * std::min(26118.91, 0.45 * osSampleRate_) / osSampleRate_);
        for (auto& b : bbd_) {
            b.reconLp.setLowPass(8877.07, 1.7992, osSampleRate_);
            b.ic4aPoleLp.b0 = kIc4aPole / (1.0 + kIc4aPole);
            b.ic4aPoleLp.b1 = b.ic4aPoleLp.b0;
            b.ic4aPoleLp.a1 = (kIc4aPole - 1.0) / (kIc4aPole + 1.0);
            b.ic3aLp.setLowPass(10677.0, 0.4996, osSampleRate_);
            b.coupHpf.b0 = 1.0 / (1.0 + kHpf);
            b.coupHpf.b1 = -b.coupHpf.b0;
            b.coupHpf.a1 = (kHpf - 1.0) / (kHpf + 1.0);
        }
        // Full-wave detector RC (IC1/C3 ~22 ms attack/release) and clickless JFET mute (~16 ms)
        detAlpha_ = 1.0 - std::exp(-1.0 / (0.022 * sampleRate_));
        wetAlpha_ = 1.0 - std::exp(-1.0 / (0.016 * sampleRate_));
        lfoAlpha_ = 1.0 - std::exp(-1.0 / (0.003 * sampleRate_));
        clearAudioState();
    }

    void reset() noexcept {
        clearAudioState();
        resetNoiseSeeds();
        wetSm_ = 0.0;
        lfoSm_ = 0.5;
    }

    void clearAudioState() noexcept {
        for (auto& b : bbd_) {
            b.buckets.fill(0.0f);
            b.idx = 0;
            b.clockPhase = 0.0;
            b.curOut = 0.0;
            b.reconLp.reset();
            b.ic4aPoleLp.reset();
            b.ic3aLp.reset();
            b.downsampler.reset();
            b.coupHpf.reset();
        }
        preLpBiquad_.reset();
        preLpPoles_.reset();
        compEnv_ = kIdleFloor;
        upsampler_.reset();
        lastBbdIn_ = 0.0;
        audioDirty_ = false;
    }

    // Returns wet stereo return scaled for summing with dryIn; clicklessly fades on bypass.
    inline void process(double dryIn, bool enabled, double lfoCv01, double& wetL, double& wetR) noexcept {
        const double targetWet = enabled ? 1.0 : 0.0;
        wetSm_ += (targetWet - wetSm_) * wetAlpha_;
        if (wetSm_ < 1e-6) wetSm_ = 0.0;

        const double clampedCv = std::clamp(lfoCv01, 0.0, 1.0);
        lfoSm_ += (clampedCv - lfoSm_) * lfoAlpha_;

        if (!enabled && wetSm_ == 0.0) {
            if (audioDirty_) clearAudioState();
            wetL = 0.0;
            wetR = 0.0;
            return;
        }
        audioDirty_ = true;

        // VCA companding: shared full-wave detector drives pre-BBD compression and post-BBD M5241L expansion.
        const double detRef = std::max(kIdleFloor, compEnv_);
        const double compGain = std::clamp(std::sqrt(kVref / detRef), 0.35, 2.4);
        const double expGain = 1.0 / compGain;
        const double compSig = dsp_detail::fastTanh(dryIn * compGain * 0.65) * (1.0 / 0.65);
        compEnv_ += (std::abs(dryIn) - compEnv_) * detAlpha_;
        if (compEnv_ < 1e-24) compEnv_ = 0.0;

        // Anti-phase MN3101 clocks (IC8/IC9, C39=68pF, R62=33k): ~1.5 ms .. ~5.5 ms delay sweep.
        const double mod = (lfoSm_ - 0.5) * 2.0; // -1 .. +1
        constexpr double kCenterMs = 3.55;
        constexpr double kDepthMs = 1.85;
        constexpr double kTrim[2] = { 0.992, 1.008 };
        const double delayMs[2] = {
            std::clamp((kCenterMs + kDepthMs * mod) * kTrim[0], 1.25, 7.0),
            std::clamp((kCenterMs - kDepthMs * mod) * kTrim[1], 1.25, 7.0)
        };
        const double invOsSr = 1.0 / osSampleRate_;
        double clkInc[2];
        double invClkInc[2];
        for (int i = 0; i < 2; ++i) {
            const double clkHz = std::clamp((128000.0 / delayMs[i]), 18000.0, 120000.0);
            clkInc[i] = clkHz * invOsSr;
            invClkInc[i] = 1.0 / clkInc[i];
        }

        double subIn[4]{};
        upsampler_.upsample(compSig, osFactor_, subIn);
        double lineSub[2][4]{};
        for (int sub = 0; sub < osFactor_; ++sub) {
            const double bbdIn = preLpBiquad_.process(preLpPoles_.process(subIn[sub]));
            const double prevBbdIn = lastBbdIn_;
            lastBbdIn_ = bbdIn;
            for (int i = 0; i < 2; ++i) {
                auto& b = bbd_[static_cast<size_t>(i)];
                const double boxcar = stepMn3009Line(b, prevBbdIn, bbdIn, clkInc[i], invClkInc[i]);
                const double hiss = nextBipolarNoise(b.noiseState) * hissAmp_;
                lineSub[i][sub] = b.ic3aLp.process(b.ic4aPoleLp.process(b.reconLp.process(boxcar + hiss)));
            }
        }

        const double outA = bbd_[0].coupHpf.process(bbd_[0].downsampler.downsample(lineSub[0], osFactor_));
        const double outB = bbd_[1].coupHpf.process(bbd_[1].downsampler.downsample(lineSub[1], osFactor_));
        // IC3a mix: wet = R42 load (0.952) * R21/(R30+R24) (0.959). Dry = R21/R22 = 1.
        const double g = expGain * wetSm_ * 0.9135;
        wetL = outA * g;
        wetR = outB * g;
    }

private:
    static constexpr double kVref = 0.22;
    static constexpr double kIdleFloor = 0.06;

    struct Mn3009Line {
        std::array<float, kStages> buckets{};
        int idx = 0;
        double clockPhase = 0.0;
        double curOut = 0.0;
        uint32_t noiseState = 0x13579BDFu;
        dsp_detail::BiquadTdf2 reconLp;
        dsp_detail::BiquadTdf2 ic4aPoleLp;
        dsp_detail::BiquadTdf2 ic3aLp;
        dsp_detail::HalfbandCascade downsampler;
        dsp_detail::BiquadTdf2 coupHpf;
    };

    static inline double nextBipolarNoise(uint32_t& state) noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<double>(static_cast<int32_t>(state)) * (1.0 / 2147483648.0);
    }

    static inline double stepMn3009Line(Mn3009Line& b, double prevBbdIn, double bbdIn,
                                        double inc, double invInc) noexcept {
        double nextPhase = b.clockPhase + inc;
        if (nextPhase < 1.0) {
            b.clockPhase = nextPhase;
            return b.curOut;
        }
        double tCursor = 0.0;
        double acc = 0.0;
        double curVal = b.curOut;
        while (nextPhase >= 1.0) {
            nextPhase -= 1.0;
            const double tEdge = std::clamp(1.0 - nextPhase * invInc, tCursor, 1.0);
            acc += curVal * (tEdge - tCursor);
            tCursor = tEdge;
            const double sampled = prevBbdIn + tEdge * (bbdIn - prevBbdIn);
            const double sc = std::clamp(sampled, -4.5, 4.5);
            const double sClip = sc - 0.012 * sc * sc * sc;
            const double popped = static_cast<double>(b.buckets[static_cast<size_t>(b.idx)]);
            curVal = 0.996 * popped + 0.004 * curVal;
            b.buckets[static_cast<size_t>(b.idx)] = static_cast<float>(sClip);
            b.idx = (b.idx + 1) & (kStages - 1);
        }
        acc += curVal * (1.0 - tCursor);
        b.curOut = curVal;
        b.clockPhase = nextPhase;
        return acc;
    }

    void resetNoiseSeeds() noexcept {
        bbd_[0].noiseState = 0x13579BDFu;
        bbd_[1].noiseState = 0x9E3779B9u;
    }

    double sampleRate_ = 48000.0;
    int osFactor_ = 4;
    double osSampleRate_ = 192000.0;
    double hissAmp_ = 0.00036;
    std::array<Mn3009Line, 2> bbd_{};
    dsp_detail::BiquadTdf2 preLpBiquad_;
    dsp_detail::BiquadTdf2 preLpPoles_;
    dsp_detail::HalfbandCascade upsampler_;
    double lastBbdIn_ = 0.0;
    double compEnv_ = kIdleFloor;
    double detAlpha_ = 0.001;
    double wetSm_ = 0.0;
    double wetAlpha_ = 0.0013;
    double lfoSm_ = 0.5;
    double lfoAlpha_ = 0.007;
    bool audioDirty_ = false;
};

} // namespace aj2
