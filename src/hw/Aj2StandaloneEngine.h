// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Aj2Analog.h"
#include "Aj2Board.h"
#include "Aj2Sysex.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace aj2 {

// Zero-ROM 24-voice Alpha Juno-2 engine driving the exact same Aj2Analog silicon
// (MB87123 DCO + 24x IR3R05 VCF/VCA + global 4-step HPF + dual MN3009 BBD chorus).
class Aj2StandaloneEngine {
public:
    static constexpr int kVoices = 24;
    static constexpr int kMaxChordNotes = 6;

    enum class ToneModify : uint8_t { None = 0, ModRate, ModDepth, Brilliance, EnvTime };
    enum class Group : uint8_t { Preset = 0, Memory, Cartridge };

    Aj2StandaloneEngine();

    void reset() noexcept;
    void setSampleRate(double sr) noexcept;

    void setTone(const Tone& tone) noexcept;
    const Tone& tone() const noexcept { return tone_; }
    void setParamSysex(uint8_t paramIdx, uint8_t sysexVal) noexcept;
    uint8_t paramSysex(uint8_t paramIdx) const noexcept;
    void applyIpr(uint8_t paramIdx, uint8_t val) noexcept;

    void noteOn(int midiNote, int velocity) noexcept;
    void noteOff(int midiNote) noexcept;
    void allNotesOff() noexcept;
    void setPitchBend(float bipolar) noexcept { pitchBend_ = std::clamp(bipolar, -1.0f, 1.0f); }
    void setModWheel(float norm01) noexcept { modWheel_ = std::clamp(norm01, 0.0f, 1.0f); }
    void setAftertouch(float norm01) noexcept { aftertouch_ = std::clamp(norm01, 0.0f, 1.0f); }
    void setHoldPedal(bool down) noexcept;
    void setMidiVolume(uint8_t cc7) noexcept { midiVol_ = static_cast<float>(cc7 & 0x7F) / 127.0f; }
    void setMasterVolume(float gain01) noexcept { analog_.setMasterVolume(gain01); }
    void setMasterTuneHz(double hz) noexcept { masterTuneHz_ = std::clamp(hz, 415.0, 466.0); }
    void setModSens(uint8_t val) noexcept { modSens_ = val & 0x7F; }
    void setPortamentoOn(bool on) noexcept { portaOn_ = on; }
    void setPortamentoTime(uint8_t val) noexcept { portaTime_ = val & 0x7F; }
    void setOctaveDown(bool down) noexcept { octDown_ = down; }
    void setKeyTranspose(int semitones) noexcept { keyTranspose_ = std::clamp(semitones, -12, 12); }
    void setChordMemoryOn(bool on) noexcept { chordOn_ = on; }
    void setChordIntervals(const int* semitones, int count) noexcept;
    void setToneModifyOffset(ToneModify tm, int offset) noexcept;
    int toneModifyOffset(ToneModify tm) const noexcept;
    void resetToneModify() noexcept { toneModOffsets_.fill(0); }

    bool portamentoOn() const noexcept { return portaOn_; }
    bool octaveDown() const noexcept { return octDown_; }
    int keyTranspose() const noexcept { return keyTranspose_; }
    bool chordMemoryOn() const noexcept { return chordOn_; }
    uint8_t modSens() const noexcept { return modSens_; }
    uint8_t portaTime() const noexcept { return portaTime_; }
    double masterTuneHz() const noexcept { return masterTuneHz_; }

    void setDisplaySlot(char prefix, int slot0to63) noexcept;
    void showTransientLcd(const std::string& text, double seconds = 1.6);
    std::string lcdString() const;
    PanelLeds leds() const noexcept;

    void renderSample(float& outL, float& outR) noexcept;
    const Aj2Analog& analog() const noexcept { return analog_; }
    int activeVoiceCount() const noexcept;

private:
    enum class EnvStage : uint8_t { Idle = 0, Attack, Decay1, Decay2, Sustain, Release };

    struct Voice {
        int ownerNote = -1;     // Triggering MIDI note (for chord-memory release)
        int note = 60;
        double currentNote = 60.0;
        float velocity = 0.0f;
        bool gate = false;
        bool heldByPedal = false;
        EnvStage stage = EnvStage::Idle;
        double envLevel = 0.0;  // Double: in float, Decay2 stops before L3 at long T3
        float gateLevel = 0.0f;
        uint64_t age = 0;
    };

    void triggerSingleVoice(int ownerNote, int midiNote, int velocity) noexcept;
    int allocateVoice(int ownerNote, int midiNote) noexcept;
    void stepControlTick(double dtSec) noexcept;
    void syncDcoWaveRegs() noexcept;
    static double envTimeSec(int val0to127, double minSec, double kybdScale) noexcept;

    Aj2Analog analog_;
    Tone tone_;
    std::array<Voice, kVoices> voices_{};
    uint64_t voiceAgeCounter_ = 0;
    int lastTriggeredNote_ = 60;

    double sampleRate_ = 48000.0;
    int ctrlCounter_ = 0;
    int ctrlInterval_ = 16; // ~3 kHz control rate (smoother than hardware 250 Hz, very fast)

    double lfoPhase_ = 0.0;
    double lfoDelaySec_ = 0.0;
    double lfoDelayEnv_ = 0.0;
    bool anyKeyHeld_ = false;
    double pwmPhase_ = 0.0;
    double chorusPhase_ = 0.0;

    float pitchBend_ = 0.0f;
    float modWheel_ = 0.0f;
    float aftertouch_ = 0.0f;
    bool holdPedal_ = false;
    float midiVol_ = 1.0f;
    double masterTuneHz_ = 440.0;
    uint8_t modSens_ = 0x20;
    bool portaOn_ = false;
    uint8_t portaTime_ = 0x14;
    bool octDown_ = false;
    int keyTranspose_ = 0;
    bool chordOn_ = false;
    std::array<int, kMaxChordNotes> chordIntervals_{ 0, 4, 7, 11, 0, 0 };
    int chordCount_ = 3;
    std::array<int, 5> toneModOffsets_{};

    char slotPrefix_ = 'P';
    int slotIndex_ = 0;
    char transientLcd_[17]{};
    int transientTicks_ = 0;
};

} // namespace aj2
