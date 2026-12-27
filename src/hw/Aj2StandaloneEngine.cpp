// SPDX-License-Identifier: MPL-2.0
#include "Aj2StandaloneEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aj2 {
namespace {

inline double triangle01(double phase) noexcept {
    const double p = phase - std::floor(phase);
    return (p < 0.5) ? (p * 2.0) : (2.0 - p * 2.0);
}

inline uint8_t dacDpl(int ch, uint16_t val12) noexcept {
    return static_cast<uint8_t>(((ch & 0x0F) << 4) | ((val12 >> 8) & 0x0F));
}

inline uint16_t floatToDac12(double norm01) noexcept {
    const int v = static_cast<int>(std::lround(std::clamp(norm01, 0.0, 1.0) * 4095.0));
    return static_cast<uint16_t>(std::clamp(v, 0, 4095));
}

} // namespace

Aj2StandaloneEngine::Aj2StandaloneEngine() {
    setSampleRate(48000.0);
    reset();
}

void Aj2StandaloneEngine::reset() noexcept {
    analog_.reset();
    analog_.setVoiceCount(kVoices);
    analog_.setUseDirectFreq(true);
    for (auto& v : voices_)
        v = Voice{};
    voiceAgeCounter_ = 0;
    lfoPhase_ = 0.0;
    lfoDelaySec_ = 0.0;
    lfoDelayEnv_ = 0.0;
    anyKeyHeld_ = false;
    pwmPhase_ = 0.0;
    chorusPhase_ = 0.0;
    pitchBend_ = 0.0f;
    modWheel_ = 0.0f;
    aftertouch_ = 0.0f;
    holdPedal_ = false;
    midiVol_ = 1.0f;
    ctrlCounter_ = 0;
    transientTicks_ = 0;
    transientLcd_[0] = '\0';
    syncDcoWaveRegs();
}

void Aj2StandaloneEngine::setSampleRate(double sr) noexcept {
    sampleRate_ = std::max(8000.0, sr);
    ctrlInterval_ = std::max(8, static_cast<int>(std::round(sampleRate_ / 3000.0)));
    analog_.setSampleRate(sampleRate_);
    analog_.setVoiceCount(kVoices);
    analog_.setUseDirectFreq(true);
}

void Aj2StandaloneEngine::setTone(const Tone& tone) noexcept {
    tone_ = tone;
    if (tone.hasExtPerf) {
        modSens_ = tone.modSens & 0x7F;
        portaTime_ = tone.portaTime & 0x7F;
    }
    syncDcoWaveRegs();
}

void Aj2StandaloneEngine::setParamSysex(uint8_t paramIdx, uint8_t sysexVal) noexcept {
    if (paramIdx >= kToneParamCount)
        return;
    tone_.params[paramIdx] = quantizeSysexValue(paramIdx, sysexVal);
    syncDcoWaveRegs();
}

uint8_t Aj2StandaloneEngine::paramSysex(uint8_t paramIdx) const noexcept {
    if (paramIdx >= kToneParamCount)
        return 0;
    return tone_.params[paramIdx];
}

void Aj2StandaloneEngine::applyIpr(uint8_t paramIdx, uint8_t val) noexcept {
    if (paramIdx < kToneParamCount) {
        setParamSysex(paramIdx, val);
        return;
    }
    if (paramIdx == 0x2E)
        modSens_ = val & 0x7F;
    if (paramIdx == 0x2F)
        portaTime_ = val & 0x7F;
}

void Aj2StandaloneEngine::syncDcoWaveRegs() noexcept {
    const uint8_t regE = static_cast<uint8_t>(
        ((tone_.params[kDcoSub] & 7u) << 5)
        | ((tone_.params[kDcoSaw] & 7u) << 2)
        | (tone_.params[kDcoPulse] & 3u));
    const uint8_t regF = static_cast<uint8_t>(
        ((tone_.params[kDcoRange] & 3u) << 4)
        | ((tone_.params[kDcoSubLevel] & 3u) << 2)
        | (tone_.params[kDcoNoiseLevel] & 3u));
    analog_.writeDcoReg(0x0E, regE);
    analog_.writeDcoReg(0x0F, regF);
    const uint8_t hpf = tone_.params[kHpfFreq] & 3u;
    const uint8_t crs = (tone_.params[kChorusOn] != 0u) ? 0x10u : 0x00u;
    analog_.writeLatch(static_cast<uint8_t>(0x0Fu | crs | (hpf << 5)));
}

void Aj2StandaloneEngine::setChordIntervals(const int* semitones, int count) noexcept {
    if (semitones == nullptr || count <= 0)
        return;
    chordCount_ = std::clamp(count, 1, kMaxChordNotes);
    for (int i = 0; i < chordCount_; ++i)
        chordIntervals_[static_cast<size_t>(i)] = std::clamp(semitones[i], -24, 36);
}

void Aj2StandaloneEngine::setToneModifyOffset(ToneModify tm, int offset) noexcept {
    const size_t idx = static_cast<size_t>(tm);
    if (idx < toneModOffsets_.size())
        toneModOffsets_[idx] = std::clamp(offset, -64, 63);
}

int Aj2StandaloneEngine::toneModifyOffset(ToneModify tm) const noexcept {
    const size_t idx = static_cast<size_t>(tm);
    return (idx < toneModOffsets_.size()) ? toneModOffsets_[idx] : 0;
}

int Aj2StandaloneEngine::allocateVoice(int ownerNote, int midiNote) noexcept {
    for (int i = 0; i < kVoices; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        if (v.ownerNote == ownerNote && v.note == midiNote && v.stage != EnvStage::Idle)
            return i;
    }
    int bestIdle = -1;
    uint64_t oldestIdle = UINT64_MAX;
    for (int i = 0; i < kVoices; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        if (v.stage == EnvStage::Idle && v.age < oldestIdle) {
            oldestIdle = v.age;
            bestIdle = i;
        }
    }
    if (bestIdle >= 0)
        return bestIdle;

    int bestRel = -1;
    uint64_t oldestRel = UINT64_MAX;
    for (int i = 0; i < kVoices; ++i) {
        const auto& v = voices_[static_cast<size_t>(i)];
        if (!v.gate && v.age < oldestRel) {
            oldestRel = v.age;
            bestRel = i;
        }
    }
    if (bestRel >= 0)
        return bestRel;

    int oldest = 0;
    uint64_t oldestAge = voices_[0].age;
    for (int i = 1; i < kVoices; ++i) {
        if (voices_[static_cast<size_t>(i)].age < oldestAge) {
            oldestAge = voices_[static_cast<size_t>(i)].age;
            oldest = i;
        }
    }
    return oldest;
}

void Aj2StandaloneEngine::triggerSingleVoice(int ownerNote, int midiNote, int velocity) noexcept {
    const int idx = allocateVoice(ownerNote, midiNote);
    auto& v = voices_[static_cast<size_t>(idx)];
    const bool startFromPrev = portaOn_ && portaTime_ > 0;
    v.ownerNote = ownerNote;
    v.note = midiNote;
    v.currentNote = startFromPrev ? static_cast<double>(lastTriggeredNote_) : static_cast<double>(midiNote);
    v.velocity = std::clamp(static_cast<float>(velocity) / 127.0f, 0.01f, 1.0f);
    v.gate = true;
    v.heldByPedal = false;
    v.stage = EnvStage::Attack;
    v.age = ++voiceAgeCounter_;
    lastTriggeredNote_ = midiNote;
}

void Aj2StandaloneEngine::noteOn(int midiNote, int velocity) noexcept {
    if (velocity <= 0) {
        noteOff(midiNote);
        return;
    }
    if (!anyKeyHeld_) {
        lfoDelaySec_ = 0.0;
        lfoDelayEnv_ = 0.0;
    }
    anyKeyHeld_ = true;
    const int base = std::clamp(midiNote + keyTranspose_ + (octDown_ ? -12 : 0), 12, 115);
    if (!chordOn_) {
        triggerSingleVoice(midiNote, base, velocity);
        return;
    }
    for (int i = 0; i < chordCount_; ++i) {
        const int n = std::clamp(base + chordIntervals_[static_cast<size_t>(i)], 12, 115);
        triggerSingleVoice(midiNote, n, velocity);
    }
}

void Aj2StandaloneEngine::noteOff(int midiNote) noexcept {
    for (auto& v : voices_) {
        if (v.ownerNote == midiNote && v.gate) {
            if (holdPedal_) {
                v.heldByPedal = true;
                continue;
            }
            v.gate = false;
            if (v.stage != EnvStage::Idle)
                v.stage = EnvStage::Release;
        }
    }
    bool stillHeld = false;
    for (const auto& v : voices_) {
        if (v.gate) stillHeld = true;
    }
    anyKeyHeld_ = stillHeld;
}

void Aj2StandaloneEngine::setHoldPedal(bool down) noexcept {
    holdPedal_ = down;
    if (down)
        return;
    for (auto& v : voices_) {
        if (v.heldByPedal) {
            v.heldByPedal = false;
            v.gate = false;
            if (v.stage != EnvStage::Idle)
                v.stage = EnvStage::Release;
        }
    }
}

void Aj2StandaloneEngine::allNotesOff() noexcept {
    holdPedal_ = false;
    anyKeyHeld_ = false;
    for (auto& v : voices_) {
        v.gate = false;
        v.heldByPedal = false;
        if (v.stage != EnvStage::Idle)
            v.stage = EnvStage::Release;
    }
}

double Aj2StandaloneEngine::envTimeSec(int val0to127, double minSec, double kybdScale) noexcept {
    const double norm = std::clamp(static_cast<double>(val0to127) / 127.0, 0.0, 1.0);
    // Exponential mapping matching Service Notes p. 1 (4 ms .. 30 s for T1/T2, 8 ms .. 30 s for T3/T4).
    const double ratio = 30.0 / minSec;
    return std::clamp(minSec * std::pow(ratio, norm) * kybdScale, 0.002, 30.0);
}

void Aj2StandaloneEngine::stepControlTick(double dtSec) noexcept {
    if (transientTicks_ > 0)
        --transientTicks_;

    const auto pEff = [&](int idx, ToneModify tm) -> int {
        const int base = static_cast<int>(tone_.params[static_cast<size_t>(idx)]);
        return std::clamp(base + toneModOffsets_[static_cast<size_t>(tm)], 0, 127);
    };

    // LFO (0.03 .. 60 Hz triangle) with delay ramp
    const int lfoRateVal = pEff(kLfoRate, ToneModify::ModRate);
    const double lfoHz = 0.03 * std::pow(2000.0, static_cast<double>(lfoRateVal) / 127.0);
    lfoPhase_ += lfoHz * dtSec;
    if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
    const int lfoDlyVal = static_cast<int>(tone_.params[kLfoDelay]);
    // Service Notes 0..30 s delay plus ROM-matched fade-in capped at 1.024 s.
    const double waitSec = 0.004 * std::pow(7500.0, static_cast<double>(lfoDlyVal) / 127.0);
    const double fadeSec = std::min(1.024, waitSec);
    if (anyKeyHeld_) {
        lfoDelaySec_ = std::min(waitSec + fadeSec, lfoDelaySec_ + dtSec);
        lfoDelayEnv_ = (lfoDelaySec_ <= waitSec)
            ? 0.0
            : std::min(1.0, (lfoDelaySec_ - waitSec) / fadeSec);
    }
    const double lfoTri = (triangle01(lfoPhase_) * 2.0 - 1.0) * lfoDelayEnv_;

    // Dedicated PWM LFO (PWM RATE == 0 -> static manual PW = p14 << 1, matching ROM 0x0CC3)
    const int pwVal = static_cast<int>(tone_.params[kDcoPw]);
    const int pwmRateVal = static_cast<int>(tone_.params[kDcoPwmRate]);
    uint8_t pwmByte = static_cast<uint8_t>(std::min(254, pwVal << 1));
    if (pwmRateVal > 0) {
        const double pwmHz = 0.08 * std::pow(180.0, static_cast<double>(pwmRateVal) / 127.0);
        pwmPhase_ += pwmHz * dtSec;
        if (pwmPhase_ >= 1.0) pwmPhase_ -= std::floor(pwmPhase_);
        const double tri = triangle01(pwmPhase_);
        pwmByte = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(tri * static_cast<double>(pwVal << 1))), 1, 254));
    }
    analog_.writeDcoReg(0x0C, pwmByte);

    // Chorus LFO (0..127 -> ~0.08 .. 8.5 Hz triangle)
    const double crsHz = 0.08 * std::pow(110.0, static_cast<double>(tone_.params[kChorusRate]) / 127.0);
    chorusPhase_ += crsHz * dtSec;
    if (chorusPhase_ >= 1.0) chorusPhase_ -= std::floor(chorusPhase_);
    const uint16_t crsDac = floatToDac12(triangle01(chorusPhase_));
    analog_.writeDac(dacDpl(15, crsDac), static_cast<uint8_t>(crsDac & 0xFF));

    // Global DACs: Res (6), VCA Level inverted (7), Volume (14)
    const uint16_t resDac = floatToDac12(static_cast<double>(tone_.params[kVcfRes]) / 127.0);
    analog_.writeDac(dacDpl(6, resDac), static_cast<uint8_t>(resDac & 0xFF));
    const double vcaLvlNorm = static_cast<double>(tone_.params[kVcaLevel]) / 127.0;
    const uint16_t vcaLvlDac = floatToDac12(1.0 - vcaLvlNorm);
    analog_.writeDac(dacDpl(7, vcaLvlDac), static_cast<uint8_t>(vcaLvlDac & 0xFF));
    // Match v2.5U ROM additive DAC ch 14 scaling: min(0x7FFF, 0xC0*vol + (p23&0x78)*AT) >> 3.
    const double volLv = static_cast<double>(midiVol_) * 127.0;
    const double p23Step = static_cast<double>((tone_.params[kVcaAfter] >> 3) << 3);
    const double atVal = static_cast<double>(aftertouch_) * 127.0;
    const int volSum = std::min(0x7FFF, static_cast<int>(std::lround(192.0 * volLv + p23Step * atVal)));
    const uint16_t volDac = static_cast<uint16_t>(std::clamp(volSum >> 3, 0, 4095));
    analog_.writeDac(dacDpl(14, volDac), static_cast<uint8_t>(volDac & 0xFF));

    static constexpr double kRangeSt[4] = { 12.0, 0.0, -12.0, -24.0 };
    const double rangeShift = kRangeSt[tone_.params[kDcoRange] & 3u];
    const double bendSt = static_cast<double>(pitchBend_) * static_cast<double>(tone_.params[kBenderRange]);
    const double modDepthWheel = static_cast<double>(modWheel_) * (static_cast<double>(modSens_) / 127.0);
    const double dcoLfoSt = (static_cast<double>(pEff(kDcoLfo, ToneModify::ModDepth)) / 127.0 * 4.0
                           + modDepthWheel * 3.0
                           + static_cast<double>(tone_.params[kDcoAfter] >> 3) / 15.0 * static_cast<double>(aftertouch_) * 4.0) * lfoTri;
    const double dcoEnvDepthSt = std::pow(static_cast<double>(tone_.params[kDcoEnv]) / 127.0, 1.4) * 32.0;
    const int dcoEnvMode = tone_.params[kDcoEnvMode] & 3;
    const int vcfEnvMode = tone_.params[kVcfEnvMode] & 3;
    const int vcaEnvMode = tone_.params[kVcaEnvMode] & 3;

    const double vcfBase = static_cast<double>(pEff(kVcfFreq, ToneModify::Brilliance)) / 127.0;
    const double vcfEnvDepth = static_cast<double>(tone_.params[kVcfEnv]) / 127.0 * 0.99;
    const double vcfLfoDepth = static_cast<double>(pEff(kVcfLfo, ToneModify::ModDepth)) / 127.0 * 0.42 * lfoTri;
    const double vcfKybd = static_cast<double>(tone_.params[kVcfKeyFollow] >> 3) / 15.0;
    const double vcfAt = static_cast<double>(tone_.params[kVcfAfter] >> 3) / 15.0 * static_cast<double>(aftertouch_) * 0.45;
    const double envKybd = static_cast<double>(tone_.params[kEnvKeyFollow] >> 3) / 15.0;

    const int t1v = pEff(kEnvT1, ToneModify::EnvTime);
    const int t2v = pEff(kEnvT2, ToneModify::EnvTime);
    const int t3v = pEff(kEnvT3, ToneModify::EnvTime);
    const int t4v = pEff(kEnvT4, ToneModify::EnvTime);
    const float l1 = static_cast<float>(tone_.params[kEnvL1]) / 127.0f;
    const float l2 = static_cast<float>(tone_.params[kEnvL2]) / 127.0f;
    const float l3 = static_cast<float>(tone_.params[kEnvL3]) / 127.0f;

    const double portaSec = (portaOn_ && portaTime_ > 0)
        ? 0.008 * std::pow(180.0, static_cast<double>(portaTime_) / 127.0)
        : 0.0;
    const double portaAlpha = (portaSec > 0.0) ? (1.0 - std::exp(-dtSec / portaSec)) : 1.0;

    for (int i = 0; i < kVoices; ++i) {
        auto& v = voices_[static_cast<size_t>(i)];
        if (v.stage == EnvStage::Idle && v.gateLevel <= 1.5e-5f) {
            analog_.setVoiceVcaDac(i, 0);
            if (analog_.voiceTelemetry(i).vcaCv == 0.0f)
                analog_.setDirectVoiceFreqHz(i, 0.0);
            continue;
        }

        const double kybdMul = std::pow(0.5, envKybd * std::max(0.0, static_cast<double>(v.note - 36) / 36.0));
        if (v.stage == EnvStage::Attack) {
            const double step = dtSec / envTimeSec(t1v, 0.004, kybdMul);
            v.envLevel += (l1 >= v.envLevel) ? std::min(step, l1 - v.envLevel) : -std::min(step, v.envLevel - l1);
            if (std::abs(v.envLevel - l1) <= 1e-4f) v.stage = EnvStage::Decay1;
        }
        if (v.stage == EnvStage::Decay1) {
            const double step = dtSec / envTimeSec(t2v, 0.004, kybdMul);
            v.envLevel += (l2 >= v.envLevel) ? std::min(step, l2 - v.envLevel) : -std::min(step, v.envLevel - l2);
            if (std::abs(v.envLevel - l2) <= 1e-4f) v.stage = EnvStage::Decay2;
        }
        if (v.stage == EnvStage::Decay2) {
            const double tau = envTimeSec(t3v, 0.008, kybdMul) * 0.72;
            const float alpha = static_cast<float>(1.0 - std::exp(-dtSec / tau));
            v.envLevel += (l3 - v.envLevel) * alpha;
            if (std::abs(v.envLevel - l3) <= 1e-4f) {
                v.envLevel = l3;
                v.stage = EnvStage::Sustain;
            }
        }
        if (v.stage == EnvStage::Release) {
            // The v2.5U release also falls 0.0106 of full level per second, so T4 127 ends after about 39 s (ROM fit).
            const double tau = envTimeSec(t4v, 0.00577, kybdMul) * 0.887;
            v.envLevel -= v.envLevel * (1.0 - std::exp(-dtSec / tau)) + 0.0106 * dtSec;
            if (v.envLevel < 1.5e-5f) {
                v.envLevel = 0.0f;
                v.stage = EnvStage::Idle;
            }
        }

        const float gateTarget = v.gate ? 1.0f : 0.0f;
        const double gateTau = v.gate ? 0.0025 : 0.012;
        const float gateAlpha = static_cast<float>(1.0 - std::exp(-dtSec / gateTau));
        v.gateLevel += (gateTarget - v.gateLevel) * gateAlpha;
        if (!v.gate && v.gateLevel < 1.5e-5f) v.gateLevel = 0.0f;

        v.currentNote += (static_cast<double>(v.note) - v.currentNote) * portaAlpha;

        const double envVal = static_cast<double>(v.envLevel);
        const double vel = static_cast<double>(v.velocity);
        const double dcoDyn = ((dcoEnvMode & 2) != 0) ? vel : 1.0;
        const double dcoSign = ((dcoEnvMode & 1) != 0) ? -1.0 : 1.0;
        const double pitchSt = v.currentNote + rangeShift + bendSt + dcoLfoSt + dcoSign * dcoEnvDepthSt * envVal * dcoDyn;
        const double hz = masterTuneHz_ * std::exp2((pitchSt - 69.0) / 12.0);
        analog_.setDirectVoiceFreqHz(i, hz);

        double vcfEnvTerm = envVal;
        if (vcfEnvMode == 1) vcfEnvTerm = -envVal;
        if (vcfEnvMode == 2) vcfEnvTerm = envVal * vel;
        if (vcfEnvMode == 3) vcfEnvTerm = vel;
        const double kybdCv = vcfKybd * ((static_cast<double>(v.note) - 60.0) / 128.0);
        const double vcfCv = std::clamp(vcfBase + vcfEnvDepth * vcfEnvTerm + vcfLfoDepth + kybdCv + vcfAt, 0.0, 1.0);
        const uint16_t vcfDac = floatToDac12(vcfCv);
        analog_.setVoiceVcfDac(i, vcfDac);

        const double vcaSrc = ((vcaEnvMode & 1) != 0) ? static_cast<double>(v.gateLevel) : envVal;
        const double vcaDyn = ((vcaEnvMode & 2) != 0) ? (0.18 + 0.82 * vel) : 1.0;
        const uint16_t vcaDac = floatToDac12(vcaSrc * vcaDyn);
        analog_.setVoiceVcaDac(i, vcaDac);
    }
}

void Aj2StandaloneEngine::renderSample(float& outL, float& outR) noexcept {
    if (ctrlCounter_ <= 0) {
        stepControlTick(static_cast<double>(ctrlInterval_) / sampleRate_);
        ctrlCounter_ = ctrlInterval_;
    }
    --ctrlCounter_;
    analog_.renderSample(outL, outR);
}

void Aj2StandaloneEngine::setDisplaySlot(char prefix, int slot0to63) noexcept {
    slotPrefix_ = prefix;
    slotIndex_ = std::clamp(slot0to63, 0, 63);
}

void Aj2StandaloneEngine::showTransientLcd(const std::string& text, double seconds) {
    std::memset(transientLcd_, ' ', 16u);
    transientLcd_[16] = '\0';
    const size_t n = std::min<size_t>(text.size(), 16u);
    std::memcpy(transientLcd_, text.data(), n);
    transientTicks_ = std::max(1, static_cast<int>(seconds * sampleRate_ / static_cast<double>(ctrlInterval_)));
}

std::string Aj2StandaloneEngine::lcdString() const {
    if (transientTicks_ > 0)
        return std::string(transientLcd_, 16u);
    std::string out = formatSlotLabel(slotPrefix_, slotIndex_) + "  " + tone_.name();
    out.resize(16u, ' ');
    return out;
}

PanelLeds Aj2StandaloneEngine::leds() const noexcept {
    PanelLeds l;
    l.octDown = octDown_;
    l.octNormal = !octDown_;
    l.keyTranspose = keyTranspose_ != 0;
    l.portamento = portaOn_;
    l.chordMemory = chordOn_;
    return l;
}

int Aj2StandaloneEngine::activeVoiceCount() const noexcept {
    int n = 0;
    for (const auto& v : voices_) {
        if (v.stage != EnvStage::Idle || v.gateLevel > 1.5e-5f)
            ++n;
    }
    return n;
}

} // namespace aj2
