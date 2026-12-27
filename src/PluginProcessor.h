// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "Aj2Params.h"
#include "hw/Aj2Board.h"
#include "hw/Aj2Rom.h"
#include "hw/Aj2StandaloneEngine.h"
#include "hw/Aj2Sysex.h"
#include "suite/AbSlots.h"
#include "suite/AnalogUnisonEnsemble.h"
#include "suite/AnalogUnisonStrip.h"
#include "suite/ExtendedSettings.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/MidiOutFramer.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct Aj2UiSnapshotPod {
    bool romLoaded = false;
    bool isOledMod = false;
    char romSource[96]{};
    aj2::HD44780::Snapshot lcd{};
    aj2::PanelLeds leds{};
    uint8_t activeGroup = 2; // 0=Preset, 1=Memory, 2=Cartridge
    uint8_t activeSlot = 0;  // 0..63
    int currentProgram = 128;
    char activeBankId[48] = "alan_m";
    char activeBankName[48] = "Alan M Bank A";
    char activeProgramName[24] = "BA 01A 101";
    char activePatchUri[96] = "alan_m::001";
    bool patchDirty = false;
    std::array<uint8_t, aj2::kToneParamCount> toneSysex{};
    std::array<uint8_t, 10> toneNameIdx{};
    std::array<bool, 128> activeNotes{};
    float pitchBend = 0.0f;
    float modWheel = 0.0f;
    float aftertouch = 0.0f;
    bool holdPedal = false;
    bool portaOn = false;
    uint8_t portaTime = 0x14;
    uint8_t modSens = 0x20;
    uint8_t midiChannel = 0;
    bool memProtect = false;
    bool cartInserted = true;
    bool cartProtect = false;
    int hpfStep = 1;
    bool chorusOn = true;
    std::array<aj2::Aj2Analog::VoiceTelemetry, aj2::Aj2Analog::kMaxVoices> voices{};
    std::array<float, 256> scope{};
    float peakL = 0.0f;
    float peakR = 0.0f;
    float limiterGrDb = 0.0f;
    bool clipped = false;
    float cpuLoadPct = 0.0f;
    uint64_t cpuCycles = 0;
    uint64_t illegalCount = 0;
    char statusToast[128]{};
    uint32_t editGen = 0;
};

struct BundledPresetBank {
    juce::String id;
    juce::String name;
    suite::BankKind kind = suite::BankKind::Factory;
    std::vector<aj2::Tone> tones;
};

class OpenAlphaJuno2Processor : public juce::AudioProcessor {
public:
    static juce::String toneParamIdFor(int sysexIdx);

    OpenAlphaJuno2Processor();
    ~OpenAlphaJuno2Processor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-AlphaJuno2"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    // ENV T4 = 127 releases with a 21.6 s time constant (30 s x 0.72) and reaches -60 dB after 149.2 s; the chorus has no ring.
    double getTailLengthSeconds() const override { return 150.0; }

    int getNumPrograms() override { return 192; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Test isolation seam so headless tests never touch ~/Documents or ~/Library.
    void setTestStorageRoot(const juce::File& rootDir);
    void setAutoDiscoverEnabled(bool enabled) noexcept { autoDiscoverEnabled_ = enabled; }

    // ROM / SysEx / NVRAM / Cartridge I/O
    bool autoDiscoverAndLoadRoms();
    bool loadRomFromFile(const juce::File& file);
    bool loadRomFromMemory(const uint8_t* data, size_t size, const juce::String& sourceLabel);
    bool loadSysexFromFile(const juce::File& file);
    bool exportCurrentToneSysex(const juce::File& file);
    bool exportCurrentBankSysex(const juce::File& file);
    bool exportNvramBackup(const juce::File& file);
    bool importNvramBackup(const juce::File& file);

    // Lock-free UI actions (never lock boardMutex_ from UI paint/timer)
    void pressButton(aj2::Button btn, bool down);
    void tapButton(aj2::Button btn);
    void stepAlphaDial(int detents);
    void setPitchBend(float bipolar);
    void setModWheel(float norm01);
    void setAftertouch(float norm01);
    void setHoldPedal(bool down);
    void setPortamentoOn(bool on);
    void setMemoryProtect(bool protect);
    void setCartridgeInserted(bool inserted);
    void setCartridgeProtect(bool protect);
    void sendPg300Param(uint8_t sysexIdx, uint8_t sysexVal);
    void sendPg300Manual();
    void sendLocalKey(int midiNote, int velocity);
    void triggerAuditionChord(bool down);
    void allNotesOff();
    void uiBeginParamGesture(const juce::String& id);
    void uiEndParamGesture(const juce::String& id);
    void pushUndoCheckpoint(const char* label = "edit");
    void syncApvtsFromSnapshotIfNeeded(const Aj2UiSnapshotPod& snap);

    Aj2UiSnapshotPod getUiSnapshot() const noexcept;
    suite::HardwareRomInfo buildHardwareRomInfo() const;

    // Preset / Bank navigation
    const std::vector<BundledPresetBank>& bundledBanks() const noexcept { return bundledBanks_; }
    bool selectBankAndSlot(const juce::String& bankId, int slotIdx);
    void stepPatch(int delta);
    void setDemoSnapshotState(bool frozen);
    void setDemoActiveNotes(const std::vector<int>& notes);

    // Shared Suite API
    MidiCcMapping& midiCc() { return midiCc_; }
    const suite::ExtendedSettings& getExtendedSettings() const noexcept { return extSettings_; }
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUserBank(const juce::String& name, const juce::String& category,
                                    const juce::String& bankId = "user_default");
    void revertToSavedPatch();
    void initPatch();
    void mutateCurrentPatch(float amount);
    void copyPatchToClipboard();
    bool pastePatchFromClipboard();
    bool importPatchFile(const juce::File& file);
    bool exportPatchPackZip(const juce::File& destZip);
    bool createUserPatchBank(const juce::String& name);
    bool renameUserPatchBank(const juce::String& bankId, const juce::String& newName);
    bool duplicateUserPatchBank(const juce::String& bankId);
    bool deleteUserPatchBank(const juce::String& bankId);
    bool performUndo();
    bool performRedo();
    bool canUndo() const;
    bool canRedo() const;
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    bool isPatchDirty() const noexcept { return patchDirty_.load(std::memory_order_relaxed); }

    // Renders a deterministic preview clip on an isolated offline engine instance.
    juce::File renderPreviewWav();

    // Collapsed-only editor size persistence (never save expanded PG-300 height).
    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    void setSavedCollapsedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }
    bool isPg300Expanded() const noexcept { return pg300Expanded_.load(std::memory_order_relaxed); }
    void setPg300Expanded(bool expanded) noexcept { pg300Expanded_.store(expanded, std::memory_order_relaxed); }

    // Test seam verifying processBlock clears midiMessages when try_to_lock misses.
    std::unique_lock<std::mutex> acquireBoardLockForTest() { return std::unique_lock<std::mutex>(boardMutex_); }

    juce::AudioProcessorValueTreeState apvts;

private:
    struct UiCmd {
        enum class Type : uint8_t {
            PressBtn, TapBtn, DialStep, PitchBend, ModWheel, Aftertouch, HoldPedal,
            PortaOn, MemProtect, CartIns, CartProt, Pg300Param, Pg300Manual,
            LocalKey, Audition, Panic
        } type = Type::Panic;
        int i1 = 0;
        int i2 = 0;
        float f1 = 0.0f;
    };

    struct ProgNamesPod {
        std::array<std::array<char, 11>, 64> memory{};
        std::array<std::array<char, 11>, 64> cart{};
    };

    static constexpr int kRomBoards = 4;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void loadBundledPresetBanks();
    void enqueueCmd(const UiCmd& cmd) noexcept;
    void drainUiCommandsLocked();
    void syncApvtsToEngineLocked();
    void applyToneToActiveEngineLocked(const aj2::Tone& tone);
    void setActiveBankMetaLocked(const char* bankId, const char* bankName, int slotIdx, const char* customUri = nullptr) noexcept;
    void syncLastToneUiLocked(const aj2::Tone& tone) noexcept;
    void queueRomParamLocked(uint8_t param, uint8_t sysexValue) noexcept;
    void feedRomParamsLocked(int maxQueuedBytes);
    void sendExtraRomToneMsgLocked(const uint8_t* data, size_t len);
    void sendRomCtrlMsgLocked(const uint8_t* data, size_t len, bool preserveChannel = false);
    void sendNoteOnToRomLocked(int note, int vel);
    void sendNoteOffToRomLocked(int note);
    void applyStandalonePanelButtonLocked(aj2::Button btn, bool down);
    void sendMidiToActiveEngineLocked(const juce::MidiMessage& msg, const suite::RtSettings& rt);
    void emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing, bool forwardClock);
    void sendPanicLocked();
    void setToastLocked(const juce::String& msg, double seconds = 3.0);
    void refreshSnapshotLocked();
    bool tryLoadZipRom(const juce::File& zipFile);
    bool tryLoadDirRom(const juce::File& dir);
    bool importSysexBytes(const uint8_t* data, size_t len, const juce::String& label);
    juce::MemoryBlock capturePatchStateBlock();
    void applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked);
    void writeMemoryAndCartToBoardLocked();
    void readMemoryAndCartFromBoardLocked(bool force = false);

    mutable std::mutex boardMutex_;
    aj2::Aj2Board board_;
    std::array<std::unique_ptr<aj2::Aj2Board>, kRomBoards - 1> extraBoards_;
    std::array<aj2::Aj2Board*, kRomBoards> romBoards_{};
    aj2::Aj2StandaloneEngine standalone_;
    std::vector<BundledPresetBank> bundledBanks_;
    std::array<aj2::Tone, 64> memoryTones_{};
    std::array<aj2::Tone, 64> cartTones_{};

    MidiCcMapping midiCc_{ apvts };
    const MidiCcMapping::Entry* ccMasterVol_ = nullptr;
    const MidiCcMapping::Entry* ccPortaTime_ = nullptr;
    const MidiCcMapping::Entry* ccModSens_ = nullptr;
    const MidiCcMapping::Entry* ccPortaOn_ = nullptr;
    const MidiCcMapping::Entry* ccMasterTune_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonOn_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonModel_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonVoices_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonDetune_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonSpread_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonBody_ = nullptr;
    const MidiCcMapping::Entry* ccUnisonVintage_ = nullptr;
    std::array<const MidiCcMapping::Entry*, aj2::kToneParamCount> ccTone_{};
    suite::StateUndoManager undo_;
    suite::AbCompareSlots abSlots_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::AnalogUnisonEnsemble unisonEnsemble_;
    suite::SafetyLimiter safetyLimiter_;
    suite::MidiOutFramer<16384> midiOutFramer_;
    suite::PatchBankManager patchManager_{ "OpenAM-AlphaJuno2" };
    juce::File userBanksRoot_;
    juce::MemoryBlock lastSavedBlock_;
    juce::MemoryBlock clipboardBlock_;

    suite::SpscRing<UiCmd, 256> uiCmdFifo_;
    std::atomic<bool> uiCmdDropped_{ false };
    mutable suite::TripleBuffer<Aj2UiSnapshotPod> snapPodBuf_;
    mutable suite::TripleBuffer<ProgNamesPod> progNamesBuf_;
    mutable std::mutex progNamesReadMutex_;
    bool progNamesDirty_ = true;
    std::atomic<int> currentProgramAtomic_{ 128 };

    std::array<int, aj2::kToneParamCount> lastToneUi_{};
    int lastPortaTimeUi_ = 0x14;
    int lastModSensUi_ = 0x20;
    bool lastPortaOnUi_ = false;
    float lastMasterTuneUi_ = 440.0f;
    uint32_t lastSyncedEditGen_ = 0;
    uint32_t editGen_ = 1;
    std::atomic<bool> suppressApvtsPush_{ false };

    std::array<bool, 128> activeNotes_{};
    std::array<int8_t, 128> mappedNoteForInput_{};
    std::array<int8_t, 128> romNoteBoard_{};
    std::array<uint8_t, 128> romNoteSustainedMask_{};
    std::array<int, kRomBoards> boardHeldCount_{};
    std::array<int, kRomBoards> boardSustainedCount_{};
    std::array<bool, kRomBoards> boardAwake_{ true, false, false, false };
    std::array<bool, kRomBoards> boardToneDirty_{};
    std::array<bool, kRomBoards> boardCtrlDirty_{};
    std::array<int, kRomBoards> boardKeepAwakeSamples_{};
    std::array<int, kRomBoards> boardTailSamples_{};
    int romRrCursor_ = 0;
    uint8_t midiVolCc_ = 127;
    std::array<float, aj2::Aj2Analog::kScopeSize> romMixScope_{};
    int romMixScopePos_ = 0;
    float pitchBend_ = 0.0f;
    float modWheel_ = 0.0f;
    float aftertouch_ = 0.0f;
    bool holdPedal_ = false;

    // Standalone front-panel edit cursor state
    uint8_t standaloneGroup_ = 2; // 0=Preset, 1=Memory, 2=Cartridge
    uint8_t standaloneBank_ = 0;  // 0..7
    uint8_t standaloneNum_ = 0;   // 0..7
    int standaloneLcdParam_ = 0;  // 0..35
    bool standaloneEditingValue_ = false;
    bool standaloneWriteArmed_ = false;
    aj2::Aj2StandaloneEngine::ToneModify activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::None;

    // Timed tap release for ROM-mode tapButton()
    aj2::Button pendingTapBtn_ = aj2::Button::Count;
    int pendingTapSamples_ = 0;

    char activeBankIdBuf_[48] = "alan_m";
    char activeBankNameBuf_[48] = "Alan M Bank A";
    char activePatchUriBuf_[96] = "alan_m::001";
    int activeBankSlot_ = 0;

    char romSourceBuf_[96]{};
    juce::String loadedRomPath_;
    char statusToastBuf_[128]{};
    int toastBlocksRemaining_ = 0;
    double sampleRate_ = 48000.0;
    bool hostWasPlaying_ = false;
    bool bypassReleased_ = false;
    juce::MidiBuffer pendingMidi_;
    double midiClockPhase_ = 0.0;
    float lastCpuPct_ = 0.0f;
    bool demoFrozen_ = false;
    bool autoDiscoverEnabled_ = true;
    int romSyncDecim_ = 0;
    uint8_t prevRomPatchCode_ = 0xFF;
    bool prevRomCart_ = false;
    bool prevRomPorta_ = false;
    std::array<uint8_t, aj2::kToneParamCount> prevRomParams_{};
    // With a ROM, tone edits wait here in first-edit order, one entry per parameter, for the 31.25 kbps MIDI link.
    // A new edit of a waiting parameter replaces its value.
    std::array<uint8_t, aj2::kToneParamCount> romParamOrder_{};
    std::array<uint8_t, aj2::kToneParamCount> romParamValue_{};
    std::array<bool, aj2::kToneParamCount> romParamWaiting_{};
    int romParamHead_ = 0;
    int romParamCount_ = 0;

    std::atomic<bool> patchDirty_{ false };
    std::atomic<int> savedEditorW_{ 0 };
    std::atomic<int> savedEditorH_{ 0 };
    std::atomic<bool> pg300Expanded_{ false };

    suite::LastSessionState lastSession_{ *this, "OpenAM-AlphaJuno2" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAlphaJuno2Processor)
};
