// SPDX-License-Identifier: MPL-2.0
#include "Aj2Analog.h"

#include <algorithm>
#include <cmath>

namespace aj2 {
namespace {

constexpr float kPiF = 3.14159265358979323846f;

inline float flushDenormal(float x) noexcept {
    return (std::abs(x) < 1.0e-20f) ? 0.0f : x;
}

inline float fastTanhF(float x) noexcept {
    return static_cast<float>(dsp_detail::fastTanh(static_cast<double>(x)));
}

inline float blepKernel(double ph, double edge, double dt) noexcept {
    if (dt <= 0.0)
        return 0.0f;
    double t = ph - edge;
    if (t < 0.0) t += 1.0;
    if (t < dt) {
        const double x = t / dt;
        return static_cast<float>(x + x - x * x - 1.0);
    }
    if (t > 1.0 - dt) {
        const double x = (t - 1.0) / dt;
        return static_cast<float>(x * x + x + x + 1.0);
    }
    return 0.0f;
}

inline float evalPulseWave(double p, double dt, int mode, double pw) noexcept {
    if (mode == 0 || dt <= 0.0)
        return 0.0f;
    const double edge = (mode == 1) ? 0.50 : ((mode == 2) ? 0.75 : std::clamp(pw, 0.50, 0.96));
    float y = (p >= edge) ? 1.0f : -1.0f;
    y += blepKernel(p, edge, dt);
    y -= blepKernel(p, 0.0, dt);
    return y * 0.55f;
}

inline float addGatedSegment(double p, double dt, double a, double b, bool sawAmp, float scale) noexcept {
    const double lo = std::clamp(a, 0.0, 0.999);
    const double hi = std::clamp(b, lo, 1.0);
    if (hi - lo <= 1e-6)
        return 0.0f;
    float y = (p >= lo && p < hi) ? (sawAmp ? static_cast<float>(p) : 1.0f) : 0.0f;
    const float riseJump = sawAmp ? static_cast<float>(lo) : 1.0f;
    const float fallJump = sawAmp ? static_cast<float>(hi) : 1.0f;
    y += 0.5f * riseJump * blepKernel(p, lo, dt);
    y -= 0.5f * fallJump * blepKernel(p, hi >= 1.0 ? 0.0 : hi, dt);
    return y * scale;
}

inline float evalSawWave(double p, double dt, int mode, double pwNorm) noexcept {
    if (mode == 0 || dt <= 0.0)
        return 0.0f;
    if (mode == 1) {
        float y = static_cast<float>(2.0 * p - 1.0);
        y -= blepKernel(p, 0.0, dt);
        return y * 0.60f;
    }
    if (mode == 2) {
        // Two fixed teeth in the upper half of the rising sawtooth (Service Notes / front-panel chart).
        const float s = addGatedSegment(p, dt, 0.50, 0.68, true, 1.0f)
                      + addGatedSegment(p, dt, 0.82, 1.00, true, 1.0f);
        return (s * 1.9f - 0.52f) * 0.72f;
    }
    if (mode == 3) {
        // Iconic Alpha Juno PWM-modulated sawtooth: rising edge sweeps via 0xC00C plus fixed notch.
        const double duty = std::clamp(0.10 + 0.72 * pwNorm, 0.08, 0.88);
        const double split = std::min(0.68, duty * 0.55 + 0.14);
        const float s = addGatedSegment(p, dt, 0.0, split, true, 1.0f)
                      + addGatedSegment(p, dt, split + 0.18, 1.0, true, 1.0f);
        const float dc = static_cast<float>(0.5 * (split * split + (1.0 - (split + 0.18) * (split + 0.18))));
        return (s - dc) * 1.45f;
    }
    if (mode == 4) {
        // Multi-tooth burst on the upper half of the sawtooth (4 narrow PWM-scaled spikes).
        // Use exact band-limited Fourier synthesis when spikes approach a sample width to avoid aliasing.
        const double w = std::clamp(0.03 + 0.06 * (1.0 - pwNorm), 0.025, 0.095);
        if (w < 4.0 * dt) {
            constexpr double kTwoPi = 6.28318530717958647692;
            const int maxH = static_cast<int>(0.46 / dt);
            const int taperStart = static_cast<int>(0.40 / dt);
            const double dcp = std::cos(kTwoPi * p);
            const double dsp = std::sin(kTwoPi * p);
            double epRe = 1.0, epIm = 0.0;
            double acc = 0.0;
            for (int k = 1; k <= maxH; ++k) {
                const double nRe = epRe * dcp - epIm * dsp;
                const double nIm = epRe * dsp + epIm * dcp;
                epRe = nRe;
                epIm = nIm;
                const double wk = kTwoPi * static_cast<double>(k);
                const double invW = 1.0 / wk;
                const double invW2 = invW * invW;
                double ckRe = 0.0, ckIm = 0.0;
                for (int j = 0; j < 4; ++j) {
                    const double a = 0.50 + 0.125 * static_cast<double>(j);
                    const double b = std::min(1.0, a + w);
                    const double ca = std::cos(wk * a), sa = std::sin(wk * a);
                    const double cb = std::cos(wk * b), sb = std::sin(wk * b);
                    ckRe += (b * invW * sb + invW2 * cb) - (a * invW * sa + invW2 * ca);
                    ckIm += (b * invW * cb - invW2 * sb) - (a * invW * ca - invW2 * sa);
                }
                double win = 1.0;
                if (k > taperStart && maxH > taperStart) {
                    const double u = static_cast<double>(k - taperStart) / static_cast<double>(maxH - taperStart);
                    win = 0.5 * (1.0 + std::cos(3.14159265358979323846 * u));
                }
                acc += 2.0 * win * (ckRe * epRe - ckIm * epIm);
            }
            return static_cast<float>(acc * 1.9);
        }
        float s = 0.0f;
        float dc = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const double start = 0.50 + 0.125 * static_cast<double>(k);
            const double end = std::min(1.0, start + w);
            s += addGatedSegment(p, dt, start, end, true, 1.0f);
            dc += static_cast<float>(0.5 * (end * end - start * start));
        }
        return (s - dc) * 1.9f;
    }
    // Mode 5: narrow dual PWM-chopped sawtooth tail.
    const double start = std::clamp(0.54 + 0.28 * pwNorm, 0.54, 0.84);
    const double gap = 0.07;
    const double mid = std::min(0.95, start + 0.08);
    const float s = addGatedSegment(p, dt, start, mid, true, 1.0f)
                  + addGatedSegment(p, dt, std::min(0.99, mid + gap), 1.0, true, 1.0f);
    return (s - 0.18f) * 2.1f;
}

inline float evalSubWave(double p1, double dt1, double p2, double dt2, int mode) noexcept {
    if (mode == 0)
        return evalPulseWave(p1, dt1, 1, 0.5);
    if (mode == 1)
        return evalPulseWave(p1, dt1, 2, 0.75);
    if (mode == 2) {
        const float s = addGatedSegment(p1, dt1, 0.50, 0.66, false, 1.0f)
                      + addGatedSegment(p1, dt1, 0.80, 0.96, false, 1.0f);
        return (s - 0.32f) * 1.05f;
    }
    if (mode == 3) {
        const float s = addGatedSegment(p1, dt1, 0.50, 0.60, false, 1.0f)
                      + addGatedSegment(p1, dt1, 0.68, 0.78, false, 1.0f)
                      + addGatedSegment(p1, dt1, 0.86, 0.96, false, 1.0f);
        return (s - 0.30f) * 1.05f;
    }
    if (mode == 4)
        return evalPulseWave(p2, dt2, 1, 0.5);
    return evalPulseWave(p2, dt2, 2, 0.75);
}

} // namespace

Aj2Analog::Aj2Analog() {
    static constexpr float kCutoffSpread[kVoices] = { 0.986f, 1.012f, 0.994f, 1.018f, 0.990f, 1.006f };
    static constexpr float kGainSpread[kVoices]   = { 0.992f, 1.008f, 0.996f, 1.005f, 0.989f, 1.010f };
    for (int i = 0; i < kMaxVoices; ++i) {
        voices_[static_cast<size_t>(i)].cutoffTrim = kCutoffSpread[i % kVoices];
        voices_[static_cast<size_t>(i)].gainTrim = kGainSpread[i % kVoices];
    }
    updateCoefficients();
    reset();
}

void Aj2Analog::reset() noexcept {
    dcoPitchBytes_.fill(0);
    dcoPitch_.fill(0);
    dcoPwm_ = 0x80;
    dcoWave_ = 0x0D;
    dcoCtrl_ = 0x10;
    noiseLfsr_ = 0x7FFFFFu;
    cachedNoise_ = 0.0f;
    sh_.fill(0);
    voiceVcfDac_.fill(0);
    voiceVcaDac_.fill(0);
    sh_[7] = 0x0400; // VCA level CV inverted (low = loud)
    sh_[14] = 0x0FFF; // Full volume CV
    sh_[15] = 0x0800; // Mid chorus LFO
    latch_ = 0x2F;    // LEDs off, HPF flat, chorus off
    resSm_ = 0.0f;
    vcaLvlSm_ = 0.75f;
    volCvSm_ = 1.0f;
    masterSm_ = masterVol_;
    hpfPrevIn_ = 0.0f;
    hpfPrevOut_ = 0.0f;
    bassShelf_.reset();
    dcInL_ = dcOutL_ = dcInR_ = dcOutR_ = 0.0f;
    scope_.fill(0.0f);
    scopePos_ = 0;
    for (auto& v : voices_) {
        v.phase = 0.0;
        v.subPhase = 0.0;
        v.sub2Phase = 0.0;
        v.directHz = 0.0;
        v.vcfSm = 0.5f;
        v.vcaSm = 0.0f;
        v.cachedVcfSm = -1.0f;
        v.cachedG = 0.0f;
        v.s1 = v.s2 = v.s3 = v.s4 = 0.0f;
        v.acIn = v.acOut = 0.0f;
    }
    chorus_.reset();
}

void Aj2Analog::setSampleRate(double sr) noexcept {
    sampleRate_ = std::max(8000.0, sr);
    invSr_ = 1.0 / sampleRate_;
    for (auto& v : voices_)
        v.cachedVcfSm = -1.0f;
    updateCoefficients();
    chorus_.setSampleRate(sampleRate_);
}

void Aj2Analog::updateCoefficients() noexcept {
    shAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.0022 * sampleRate_)));
    vcaAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.0018 * sampleRate_)));
    vcaRelAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.015 * sampleRate_)));
    // JU-2 schematic HPF Steps 2/3: C5=0.015uF / C6=0.0047uF into R20=47k || R16/R17=1M.
    hpfAlpha2_ = static_cast<float>(std::exp(-2.0 * dsp_detail::kPi * 236.36 / sampleRate_));
    hpfAlpha3_ = static_cast<float>(std::exp(-2.0 * dsp_detail::kPi * 754.35 / sampleRate_));
    // Per-voice C20=2.2uF into R23=12k + R24=100 AC-couples the DCO into the IR3R05 at 5.98 Hz.
    acAlpha_ = static_cast<float>(std::exp(-2.0 * dsp_detail::kPi * 5.98 / sampleRate_));
    // JU-2 schematic (7616111000) HPF Step 0: IC3b inverting T-network (R18=47k, R19=10k, R11=27k, C7=0.1uF).
    // H0(s) = (84k + s*27) / (37k + s*27): DC +7.12 dB, pole 218.10 Hz, zero 495.15 Hz.
    constexpr double kR18 = 47000.0;
    constexpr double kR19 = 10000.0;
    constexpr double kR11 = 27000.0;
    constexpr double kC7 = 0.1e-6;
    constexpr double kNumDc = kR11 + kR19 + kR18;
    constexpr double kDenDc = kR11 + kR19;
    constexpr double kTau = kR11 * kR19 * kC7;
    const double kBil = 2.0 * sampleRate_;
    const double a0 = kDenDc + kBil * kTau;
    bassShelf_.b0 = (kNumDc + kBil * kTau) / a0;
    bassShelf_.b1 = (kNumDc - kBil * kTau) / a0;
    bassShelf_.b2 = 0.0;
    bassShelf_.a1 = (kDenDc - kBil * kTau) / a0;
    bassShelf_.a2 = 0.0;
    dcR_ = static_cast<float>(std::exp(-2.0 * dsp_detail::kPi * 10.0 / sampleRate_));
    noiseSrScale_ = static_cast<float>(std::sqrt(sampleRate_ / 48000.0));
}

void Aj2Analog::writeDcoReg(uint8_t reg, uint8_t val) noexcept {
    const uint8_t r = reg & 0x0F;
    if (r < 12) {
        dcoPitchBytes_[r] = val;
        const size_t vi = static_cast<size_t>(r >> 1);
        dcoPitch_[vi] = static_cast<uint16_t>((static_cast<uint16_t>(dcoPitchBytes_[vi * 2u]) << 8)
                                              | dcoPitchBytes_[vi * 2u + 1u]);
        return;
    }
    if (r == 12) {
        dcoPwm_ = val;
        return;
    }
    if (r == 13) {
        if (val == 0) {
            for (auto& v : voices_) {
                v.phase = 0.0;
                v.subPhase = 0.0;
                v.sub2Phase = 0.0;
            }
        }
        return;
    }
    if (r == 14) {
        dcoWave_ = val;
        return;
    }
    dcoCtrl_ = val & 0x3F;
}

void Aj2Analog::writeDac(uint8_t dpl, uint8_t dataByte) noexcept {
    const size_t ch = static_cast<size_t>((dpl >> 4) & 0x0F);
    const uint16_t val12 = static_cast<uint16_t>((static_cast<uint16_t>(dpl & 0x0F) << 8) | dataByte);
    sh_[ch] = val12;
    if (ch < static_cast<size_t>(kVoices))
        voiceVcfDac_[ch] = val12;
    if (ch >= 8u && ch < static_cast<size_t>(8 + kVoices))
        voiceVcaDac_[ch - 8u] = val12;
}

void Aj2Analog::writeLatch(uint8_t val) noexcept {
    latch_ = val;
}

void Aj2Analog::setDirectVoiceFreqHz(int voice, double hz) noexcept {
    if (voice < 0 || voice >= kMaxVoices)
        return;
    voices_[static_cast<size_t>(voice)].directHz = std::clamp(hz, 0.0, sampleRate_ * 0.45);
}

void Aj2Analog::setVoiceVcfDac(int voice, uint16_t val12) noexcept {
    if (voice < 0 || voice >= kMaxVoices)
        return;
    const uint16_t clamped = static_cast<uint16_t>(val12 & 0x0FFFu);
    voiceVcfDac_[static_cast<size_t>(voice)] = clamped;
    if (voice < kVoices)
        sh_[static_cast<size_t>(voice)] = clamped;
}

void Aj2Analog::setVoiceVcaDac(int voice, uint16_t val12) noexcept {
    if (voice < 0 || voice >= kMaxVoices)
        return;
    const uint16_t clamped = static_cast<uint16_t>(val12 & 0x0FFFu);
    voiceVcaDac_[static_cast<size_t>(voice)] = clamped;
    if (voice < kVoices)
        sh_[static_cast<size_t>(8 + voice)] = clamped;
}

double Aj2Analog::voiceFreqHz(int voice) const noexcept {
    if (voice < 0 || voice >= kMaxVoices)
        return 0.0;
    const size_t vi = static_cast<size_t>(voice);
    if (useDirectFreq_)
        return voices_[vi].directHz;
    if (voice >= kVoices)
        return 0.0;
    const uint16_t reg = dcoPitch_[vi];
    if (reg == 0)
        return 0.0;
    // DCO_RNG (0xC00F[5:4]): 0=4' (x2), 1=8' (x1), 2=16' (x0.5), 3=32' (x0.25)
    static constexpr double kRangeMul[4] = { 2.0, 1.0, 0.5, 0.25 };
    const int rng = (dcoCtrl_ >> 4) & 3;
    return static_cast<double>(reg) * dcoHzPerLsb_ * kRangeMul[rng];
}

float Aj2Analog::polyBlep(double t, double dt) noexcept {
    return blepKernel(t, 0.0, dt);
}

float Aj2Analog::polyBlepAt(double phase, double edge, double dt) noexcept {
    return blepKernel(phase, edge, dt);
}

float Aj2Analog::renderDcoVoice(Voice& v, double hz, double pwNorm) noexcept {
    if (hz <= 0.5)
        return 0.0f;
    const double dt = std::min(hz * invSr_, 0.45);
    const double dt1 = dt * 0.5;
    const double dt2 = dt * 0.25;

    const int pulseMode = dcoWave_ & 3;
    const int sawMode = (dcoWave_ >> 2) & 7;
    const int subMode = (dcoWave_ >> 5) & 7;
    const int subLvlIdx = (dcoCtrl_ >> 2) & 3;
    const int noiseLvlIdx = dcoCtrl_ & 3;

    static constexpr float kLevelTable[4] = { 0.0f, 0.30f, 0.62f, 1.00f };
    const double pw = 0.50 + 0.44 * pwNorm;

    float pOut = evalPulseWave(v.phase, dt, pulseMode, pw);
    float sOut = evalSawWave(v.phase, dt, sawMode, pwNorm);
    // A PW step that moves an edge past the phase jumps at this sample. The polyBLEP value there is the midpoint.
    if (pwNorm != prevPwNorm_) {
        pOut = 0.5f * (pOut + evalPulseWave(v.phase, dt, pulseMode, 0.50 + 0.44 * prevPwNorm_));
        sOut = 0.5f * (sOut + evalSawWave(v.phase, dt, sawMode, prevPwNorm_));
    }
    const float subOut = (subLvlIdx > 0)
        ? evalSubWave(v.subPhase, dt1, v.sub2Phase, dt2, subMode) * kLevelTable[subLvlIdx] * 0.58f
        : 0.0f;
    const float nOut = (noiseLvlIdx > 0) ? cachedNoise_ * kLevelTable[noiseLvlIdx] * 0.42f * noiseSrScale_ : 0.0f;

    v.phase += dt;
    if (v.phase >= 1.0) v.phase -= 1.0;
    v.subPhase += dt1;
    if (v.subPhase >= 1.0) v.subPhase -= 1.0;
    v.sub2Phase += dt2;
    if (v.sub2Phase >= 1.0) v.sub2Phase -= 1.0;

    return (pOut + sOut + subOut + nOut) * 0.42f;
}

float Aj2Analog::processGlobalHpf(float x, int step) noexcept {
    if (step == 0) {
        hpfPrevIn_ = 0.0f;
        hpfPrevOut_ = 0.0f;
        return static_cast<float>(bassShelf_.process(static_cast<double>(x)));
    }
    bassShelf_.reset();
    if (step == 1) {
        hpfPrevIn_ = 0.0f;
        hpfPrevOut_ = 0.0f;
        return x;
    }
    const float alpha = (step == 2) ? hpfAlpha2_ : hpfAlpha3_;
    // Input gain (1 + alpha) / 2 gives the unity passband gain of R18/R20.
    const float hp = flushDenormal(alpha * hpfPrevOut_ + 0.5f * (1.0f + alpha) * (x - hpfPrevIn_));
    hpfPrevIn_ = x;
    hpfPrevOut_ = hp;
    return hp;
}

void Aj2Analog::renderSample(float& outL, float& outR) noexcept {
    // Shift the shared 23-bit MB87123 noise LFSR 16 bits per sample, so each 16-bit noise word is new.
    // One shift per sample gave x[n+1] ~ x[n] / 2, which tied the noise color to the sample rate.
    for (int k = 0; k < 16; ++k) {
        const uint32_t bit = ((noiseLfsr_ >> 0) ^ (noiseLfsr_ >> 5)) & 1u;
        noiseLfsr_ = (noiseLfsr_ >> 1) | (bit << 22);
    }
    if (noiseLfsr_ == 0) noiseLfsr_ = 0x7FFFFFu;
    cachedNoise_ = static_cast<float>(static_cast<int32_t>(noiseLfsr_ & 0xFFFFu) - 32768) * (1.0f / 32768.0f);

    constexpr float kInv4095 = 1.0f / 4095.0f;
    const float resTarget = static_cast<float>(sh_[6]) * kInv4095;
    // DAC ch 7 is inverted VCA Level attenuation CV (0x000 = max level, 0xFFF = silent).
    const float vcaLvlNorm = 1.0f - static_cast<float>(sh_[7]) * kInv4095;
    const float vcaLvlTarget = vcaLvlNorm * (0.25f + 0.75f * vcaLvlNorm);
    // v2.5U ROM uses 0xBE8 (3048) for max volume at zero aftertouch; 0xBE9..0xFFF is VCA Aftertouch (+2.56 dB).
    const float volCvTarget = static_cast<float>(sh_[14]) * (1.0f / 3048.0f);
    const double chorusLfoCv = static_cast<double>(sh_[15]) * static_cast<double>(kInv4095);

    resSm_ += (resTarget - resSm_) * shAlpha_;
    vcaLvlSm_ += (vcaLvlTarget - vcaLvlSm_) * shAlpha_;
    volCvSm_ += (volCvTarget - volCvSm_) * shAlpha_;
    masterSm_ += (masterVol_ - masterSm_) * shAlpha_;

    // IR3R05 resonance: strong vocal peak, calibrated just below factory self-oscillation (<= 3.84).
    const float kRes = std::min(3.84f, resSm_ * 3.84f);
    const float bassComp = 1.0f + kRes * 0.16f;
    const double pwNorm = static_cast<double>(dcoPwm_) * (1.0 / 254.0);

    float voiceSum = 0.0f;
    for (int i = 0; i < voiceCount_; ++i) {
        auto& v = voices_[static_cast<size_t>(i)];
        const float vcfTarget = static_cast<float>(voiceVcfDac_[static_cast<size_t>(i)]) * kInv4095;
        const float vcaTarget = static_cast<float>(voiceVcaDac_[static_cast<size_t>(i)]) * kInv4095;
        const double hz = voiceFreqHz(i);
        // Unused direct-freq voices with zeroed ladder state produce zero output; skip their DCO/VCF work.
        if (hz <= 0.5 && v.vcaSm == 0.0f && vcaTarget == 0.0f
            && v.acIn == 0.0f && v.acOut == 0.0f
            && v.s1 == 0.0f && v.s2 == 0.0f && v.s3 == 0.0f && v.s4 == 0.0f) {
            v.vcfSm += (vcfTarget - v.vcfSm) * shAlpha_;
            continue;
        }
        const float vcaStepAlpha = (vcaTarget >= v.vcaSm) ? vcaAlpha_ : vcaRelAlpha_;
        v.vcfSm += (vcfTarget - v.vcfSm) * shAlpha_;
        v.vcaSm += (vcaTarget - v.vcaSm) * vcaStepAlpha;
        // The DCO keeps driving the VCF while the VCA is closed, so the ladder keeps running.
        if (v.vcaSm < 1e-7f && vcaTarget == 0.0f)
            v.vcaSm = 0.0f;

        const float dco = renderDcoVoice(v, hz, pwNorm);
        const float osc = flushDenormal(acAlpha_ * v.acOut + 0.5f * (1.0f + acAlpha_) * (dco - v.acIn));
        v.acIn = dco;
        v.acOut = osc;

        // IR3R05 24 dB/oct 4-pole ZDF OTA ladder (8 Hz .. 28 kHz)
        if (std::abs(v.vcfSm - v.cachedVcfSm) > 1e-6f) {
            v.cachedVcfSm = v.vcfSm;
            double fc = 12.0 * std::exp2(11.15 * static_cast<double>(v.vcfSm)) * static_cast<double>(v.cutoffTrim);
            fc = std::clamp(fc, 8.0, sampleRate_ * 0.44);
            const float g = std::tan(kPiF * static_cast<float>(fc * invSr_));
            v.cachedG = g / (1.0f + g);
        }
        const float G = v.cachedG;
        const float driveIn = osc * bassComp;
        float u = fastTanhF(driveIn);
        if (kRes > 1.0e-4f) {
            const float G2 = G * G;
            const float G3 = G2 * G;
            const float G4 = G2 * G2;
            const float S = (1.0f - G) * (G3 * v.s1 + G2 * v.s2 + G * v.s3 + v.s4);
            float y4Est = (G4 * driveIn + S) / (1.0f + kRes * G4);
            float th = 0.0f;
            bool converged = false;
            for (int it = 0; it < 2; ++it) {
                th = fastTanhF(driveIn - kRes * y4Est);
                const float err = y4Est - G4 * th - S;
                if (std::abs(err) < 1.0e-6f) {
                    converged = true;
                    break;
                }
                const float dth = 1.0f - th * th;
                y4Est -= err / (1.0f + kRes * G4 * dth);
            }
            u = converged ? th : fastTanhF(driveIn - kRes * y4Est);
        }

        const float v1 = (u - v.s1) * G;
        const float y1 = v1 + v.s1;
        v.s1 = flushDenormal(y1 + v1);
        const float v2 = (y1 - v.s2) * G;
        const float y2 = v2 + v.s2;
        v.s2 = flushDenormal(y2 + v2);
        const float v3 = (y2 - v.s3) * G;
        const float y3 = v3 + v.s3;
        v.s3 = flushDenormal(y3 + v3);
        const float v4 = (y3 - v.s4) * G;
        const float y4 = v4 + v.s4;
        v.s4 = flushDenormal(y4 + v4);

        const float vcaGain = v.vcaSm * vcaLvlSm_ * v.gainTrim;
        voiceSum += fastTanhF(y4 * 1.35f) * vcaGain;
    }
    prevPwNorm_ = pwNorm;

    // Global post-sum 4-step HPF (IC2 4052 + IC3 4570)
    const float postHpf = processGlobalHpf(voiceSum * 1.45f, hpfStep());
    const float mono = fastTanhF(postHpf);

    // Dual MN3009 + MN3101 stereo BBD chorus
    double wetL = 0.0, wetR = 0.0;
    chorus_.process(static_cast<double>(mono), chorusEnabled(), chorusLfoCv, wetL, wetR);
    // The loudest factory P/M tone (UpriteBass, +1.68 dB at 0.663) peaks 0.2 dB below the clamp.
    const float outScale = volCvSm_ * masterSm_ * 0.534f;

    const float rawL = (mono + static_cast<float>(wetL)) * outScale;
    const float rawR = (mono + static_cast<float>(wetR)) * outScale;
    const float yL = flushDenormal(rawL - dcInL_ + dcR_ * dcOutL_);
    const float yR = flushDenormal(rawR - dcInR_ + dcR_ * dcOutR_);
    dcInL_ = rawL;
    dcOutL_ = yL;
    dcInR_ = rawR;
    dcOutR_ = yR;

    outL = std::clamp(yL, -1.0f, 1.0f);
    outR = std::clamp(yR, -1.0f, 1.0f);
    scope_[static_cast<size_t>(scopePos_)] = 0.5f * (outL + outR);
    scopePos_ = (scopePos_ + 1) & (kScopeSize - 1);
}

Aj2Analog::VoiceTelemetry Aj2Analog::voiceTelemetry(int voice) const noexcept {
    VoiceTelemetry t;
    if (voice < 0 || voice >= voiceCount_)
        return t;
    const auto& v = voices_[static_cast<size_t>(voice)];
    t.freqHz = static_cast<float>(voiceFreqHz(voice));
    t.vcfCv = v.vcfSm;
    t.vcaCv = v.vcaSm;
    t.active = v.vcaSm > 0.002f;
    return t;
}

void Aj2Analog::copyScopeSamples(float* dst, int count) const noexcept {
    if (dst == nullptr || count <= 0)
        return;
    const int n = std::min(count, kScopeSize);
    const int start = (scopePos_ - n + kScopeSize) & (kScopeSize - 1);
    for (int i = 0; i < n; ++i)
        dst[i] = scope_[static_cast<size_t>((start + i) & (kScopeSize - 1))];
}

} // namespace aj2
