// SPDX-License-Identifier: MPL-2.0
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Aj2PresetData.h"
#ifdef OPENAM_AJ2_HAS_EMBEDDED_ROM
#include "Aj2EmbeddedRomData.h"
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif
#include <limits>
#include <memory>
#include <optional>

namespace {

constexpr int64_t kMaxImportBytes = 16 * 1024 * 1024;
// An IPR message is 10 bytes: F0 41 36 0n 23 20 01 pp vv F7.
constexpr int kIprBytes = 10;
constexpr int kAllQueuedParams = std::numeric_limits<int>::max();

template <size_t N>
void copyCStr(char (&dst)[N], const char* src) noexcept {
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    const size_t n = std::min(std::strlen(src), N - 1u);
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void setParamPlainUnlocked(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float plainVal) {
    auto* p = apvts.getParameter(id);
    if (p == nullptr)
        return;
    const float norm = std::clamp(p->convertTo0to1(plainVal), 0.0f, 1.0f);
    if (std::abs(p->getValue() - norm) < 1e-5f)
        return;
    p->setValueNotifyingHost(norm);
}

juce::String inferCategory(const juce::String& name) {
    const auto u = name.toUpperCase();
    if (u.contains("PIANO") || u.contains("CLAV") || u.contains("ORGAN") || u.contains("EP") || u.contains("HARPSI") || u.contains("WURL"))
        return "Keys";
    if (u.contains("BASS") || u.contains("SLAP"))
        return "Bass";
    if (u.contains("BRASS") || u.contains("HORN") || u.contains("TRUMP") || u.contains("SAX") || u.contains("FLUTE"))
        return "Brass";
    if (u.contains("STR") || u.contains("VIOL") || u.contains("CELLO") || u.contains("ORCH") || u.contains("CHOIR") || u.contains("VOX"))
        return "Strings";
    if (u.contains("LEAD") || u.contains("SOLO") || u.contains("SYN"))
        return "Lead";
    if (u.contains("BELL") || u.contains("VIBE") || u.contains("XYLO") || u.contains("MARIMB") || u.contains("GUIT") || u.contains("HARP") || u.contains("PLUCK"))
        return "Pluck";
    if (u.contains("DRUM") || u.contains("TIMP") || u.contains("TOM") || u.contains("KICK") || u.contains("SNARE") || u.contains("PERC"))
        return "Percussion/Drum";
    if (u.contains("UFO") || u.contains("FX") || u.contains("WHAT") || u.contains("SCARY") || u.contains("WIND") || u.contains("SPACE") || u.contains("NOISE") || u.contains("POLE"))
        return "FX";
    if (u.contains("PAD") || u.contains("POLY") || u.contains("SWEEP") || u.contains("WARM"))
        return "Pad";
    return {};
}

uint64_t toneHash64(const aj2::Tone& t) noexcept {
    const auto rec = aj2::packTone31(t);
    uint8_t key[31];
    std::memcpy(key, rec.data(), 31u);
    for (int i = 21; i < 31; ++i)
        key[i] &= 0xC0u;
    return suite::fnv1a64(key, 31u);
}

const BundledPresetBank* findBundled(const std::vector<BundledPresetBank>& banks, const juce::String& id) {
    for (const auto& b : banks) {
        if (b.id == id)
            return &b;
    }
    return nullptr;
}

bool envDisablesRomDiscovery() {
    const char* v = std::getenv("OPENAM_AJ2_NOROM");
    return v != nullptr && v[0] == '1';
}

juce::File getPluginBinaryDir() {
    return juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
}

} // namespace

juce::String OpenAlphaJuno2Processor::toneParamIdFor(int sysexIdx) {
    if (sysexIdx < 0 || sysexIdx >= aj2::kToneParamCount)
        return {};
    return aj2::kParamSpecs[static_cast<size_t>(sysexIdx)].id;
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAlphaJuno2Processor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto pctFmt = [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto pctParse = [](const juce::String& s) {
        return std::clamp(s.trim().trimCharactersAtEnd(" %").getFloatValue() * 0.01f, 0.0f, 1.5f);
    };

    auto perf = std::make_unique<juce::AudioProcessorParameterGroup>("perf", "Master & Performance", "|");
    perf->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "master_volume", 1 }, "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.5f, 0.01f), 0.85f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction(pctFmt)
            .withValueFromStringFunction(pctParse)));
    perf->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "porta_on", 1 }, "Portamento", false));
    perf->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "porta_time", 1 }, "Portamento Time", 0, 127, 0x14));
    perf->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "mod_sens", 1 }, "Mod Sensitivity", 0, 127, 0x20));
    perf->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "master_tune", 1 }, "Master Tune A4",
        juce::NormalisableRange<float>(430.0f, 454.0f, 0.1f), 440.0f));
    layout.add(std::move(perf));

    auto tone = std::make_unique<juce::AudioProcessorParameterGroup>("tone", "PG-300 Tone Parameters", "|");
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
        const juce::String fullName = juce::String(sp.section) + " " + juce::String(sp.shortLabel);
        const int maxUi = static_cast<int>(sp.uiMax);
        auto attrs = juce::AudioParameterIntAttributes()
            .withStringFromValueFunction([i](int v, int) { return juce::String(aj2::formatParamValue(i, v)); })
            .withValueFromStringFunction([i, maxUi](const juce::String& s) {
                const auto trimmed = s.trim();
                for (int v = 0; v <= maxUi; ++v) {
                    if (juce::String(aj2::formatParamValue(i, v)).equalsIgnoreCase(trimmed))
                        return v;
                }
                const auto head = trimmed.upToFirstOccurrenceOf(" ", false, false);
                if (head.isNotEmpty()) {
                    for (int v = 0; v <= maxUi; ++v) {
                        const auto fmt = juce::String(aj2::formatParamValue(i, v));
                        if (fmt.upToFirstOccurrenceOf(" ", false, false).equalsIgnoreCase(head))
                            return v;
                    }
                }
                return std::clamp(trimmed.getIntValue(), 0, maxUi);
            });
        tone->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ sp.id, 1 }, fullName, 0, maxUi,
            static_cast<int>(sp.defaultUi), attrs));
    }
    layout.add(std::move(tone));
    layout.add(suite::createAnalogUnisonParamGroup());
    return layout;
}

OpenAlphaJuno2Processor::OpenAlphaJuno2Processor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "OpenAlphaJuno2State", createParameterLayout()) {
    mappedNoteForInput_.fill(-1);
    romNoteBoard_.fill(-1);
    romBoards_[0] = &board_;
    for (int i = 0; i < kRomBoards - 1; ++i) {
        extraBoards_[static_cast<size_t>(i)] = std::make_unique<aj2::Aj2Board>();
        romBoards_[static_cast<size_t>(i + 1)] = extraBoards_[static_cast<size_t>(i)].get();
    }
    ccMasterVol_ = midiCc_.findEntry("master_volume");
    ccPortaTime_ = midiCc_.findEntry("porta_time");
    ccModSens_ = midiCc_.findEntry("mod_sens");
    ccPortaOn_ = midiCc_.findEntry("porta_on");
    ccMasterTune_ = midiCc_.findEntry("master_tune");
    ccUnisonOn_ = midiCc_.findEntry(suite::kParamUnisonOn);
    ccUnisonModel_ = midiCc_.findEntry(suite::kParamUnisonModel);
    ccUnisonVoices_ = midiCc_.findEntry(suite::kParamUnisonVoices);
    ccUnisonDetune_ = midiCc_.findEntry(suite::kParamUnisonDetune);
    ccUnisonSpread_ = midiCc_.findEntry(suite::kParamUnisonSpread);
    ccUnisonBody_ = midiCc_.findEntry(suite::kParamUnisonBody);
    ccUnisonVintage_ = midiCc_.findEntry(suite::kParamUnisonVintage);
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        lastToneUi_[static_cast<size_t>(i)] = static_cast<int>(aj2::kParamSpecs[static_cast<size_t>(i)].defaultUi);
        ccTone_[static_cast<size_t>(i)] = midiCc_.findEntry(aj2::kParamSpecs[static_cast<size_t>(i)].id);
    }

    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-AlphaJuno2")
                         .getChildFile("UserBanks");
    extSettings_.loadDefaults("OpenAM-AlphaJuno2");
    rtSettings_.publish(extSettings_.rt);

    loadBundledPresetBanks();
    if (const auto* mem = findBundled(bundledBanks_, "memory")) {
        for (size_t i = 0; i < std::min<size_t>(64u, mem->tones.size()); ++i)
            memoryTones_[i] = mem->tones[i];
    }
    const auto* startupBank = findBundled(bundledBanks_, "alan_m");
    if (startupBank == nullptr || startupBank->tones.empty())
        startupBank = findBundled(bundledBanks_, "preset");
    if (startupBank != nullptr) {
        for (size_t i = 0; i < std::min<size_t>(64u, startupBank->tones.size()); ++i)
            cartTones_[i] = startupBank->tones[i];
    }
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        standalone_.setSampleRate(sampleRate_);
        for (auto* brd : romBoards_)
            brd->setSampleRate(sampleRate_);
        writeMemoryAndCartToBoardLocked();
        if (startupBank != nullptr && !startupBank->tones.empty()) {
            const bool isAlanM = (startupBank->id == "alan_m");
            standalone_.setTone(startupBank->tones[0]);
            syncLastToneUiLocked(startupBank->tones[0]);
            standaloneGroup_ = isAlanM ? 2 : 0;
            standalone_.setDisplaySlot(isAlanM ? 'C' : 'P', 0);
            setActiveBankMetaLocked(startupBank->id.toRawUTF8(), startupBank->name.toRawUTF8(), 0);
        }
        refreshSnapshotLocked();
    }
    syncApvtsFromSnapshotIfNeeded(getUiSnapshot());

    if (wrapperType != wrapperType_Undefined)
        patchManager_.loadDatabase();
    rebuildPatchManagerBanks();
    lastSavedBlock_ = capturePatchStateBlock();
    undo_.reset(lastSavedBlock_);
    abSlots_.captureCurrentIntoActive(lastSavedBlock_);
    if (!envDisablesRomDiscovery())
        autoDiscoverAndLoadRoms();
    lastSession_.initialize();
}

OpenAlphaJuno2Processor::~OpenAlphaJuno2Processor() {
    lastSession_.shutdown();
}

void OpenAlphaJuno2Processor::setTestStorageRoot(const juce::File& rootDir) {
    rootDir.createDirectory();
    userBanksRoot_ = rootDir.getChildFile("UserBanks");
    patchManager_.setDatabaseFile(rootDir.getChildFile("patch-db.xml"));
    rebuildPatchManagerBanks();
}

void OpenAlphaJuno2Processor::loadBundledPresetBanks() {
    bundledBanks_.clear();
    auto addBank = [&](const char* id, const char* name, suite::BankKind kind, const char* data, int size) {
        const auto parsed = aj2::parseSysexStream(reinterpret_cast<const uint8_t*>(data), static_cast<size_t>(size));
        BundledPresetBank b;
        b.id = id;
        b.name = name;
        b.kind = kind;
        b.tones = parsed.tones;
        bundledBanks_.push_back(std::move(b));
    };
    addBank("alan_m", "Alan M Bank A", suite::BankKind::Factory,
            Aj2PresetData::Alan_M_AlphaJuno2_Bank_A_syx, Aj2PresetData::Alan_M_AlphaJuno2_Bank_A_syxSize);
    addBank("preset", "Factory Preset (P11-P88)", suite::BankKind::Factory,
            Aj2PresetData::aj2_factory_preset_syx, Aj2PresetData::aj2_factory_preset_syxSize);
    addBank("memory", "Factory Memory (M11-M88)", suite::BankKind::Factory,
            Aj2PresetData::aj2_factory_memory_syx, Aj2PresetData::aj2_factory_memory_syxSize);
    addBank("factory_alt", "Factory Alt (FACTORY2)", suite::BankKind::Factory,
            Aj2PresetData::aj2_factory_alt_syx, Aj2PresetData::aj2_factory_alt_syxSize);
    addBank("mythical", "Mythical Factory Bank", suite::BankKind::Factory,
            Aj2PresetData::aj2_mythical_syx, Aj2PresetData::aj2_mythical_syxSize);
    addBank("llamamusic", "LlamaMusic Vintage Collection", suite::BankKind::Factory,
            Aj2PresetData::aj2_llamamusic_collection_syx, Aj2PresetData::aj2_llamamusic_collection_syxSize);
}

void OpenAlphaJuno2Processor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    sampleRate_ = std::max(8000.0, sampleRate);
    for (auto* brd : romBoards_)
        brd->setSampleRate(sampleRate_);
    standalone_.setSampleRate(sampleRate_);
    unisonEnsemble_.prepare(sampleRate_);
    safetyLimiter_.prepare(sampleRate_);
    const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
    safetyLimiter_.setMode(mode);
    safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
    safetyLimiter_.setMasterVolumeDb(0.0f);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    midiOutFramer_.reset();
    pendingMidi_.ensureSize(4096);
    refreshSnapshotLocked();
}

void OpenAlphaJuno2Processor::releaseResources() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    unisonEnsemble_.reset();
}

void OpenAlphaJuno2Processor::reset() {
    std::lock_guard<std::mutex> lock(boardMutex_);
    sendPanicLocked();
    unisonEnsemble_.reset();
    safetyLimiter_.reset();
    refreshSnapshotLocked();
}

bool OpenAlphaJuno2Processor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto& out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void OpenAlphaJuno2Processor::enqueueCmd(const UiCmd& cmd) noexcept {
    // A full ring drops the command, which can be a note-off, so processBlock then releases all notes.
    if (!uiCmdFifo_.push(cmd))
        uiCmdDropped_.store(true, std::memory_order_release);
}

void OpenAlphaJuno2Processor::drainUiCommandsLocked() {
    UiCmd cmd;
    while (uiCmdFifo_.pop(cmd)) {
        switch (cmd.type) {
            case UiCmd::Type::PressBtn: {
                const auto btn = static_cast<aj2::Button>(cmd.i1);
                const bool down = cmd.i2 != 0;
                if (board_.isRomLoaded()) {
                    board_.setButton(btn, down);
                    break;
                }
                applyStandalonePanelButtonLocked(btn, down);
                break;
            }
            case UiCmd::Type::TapBtn: {
                const auto btn = static_cast<aj2::Button>(cmd.i1);
                if (board_.isRomLoaded()) {
                    if (pendingTapBtn_ != aj2::Button::Count)
                        board_.setButton(pendingTapBtn_, false);
                    board_.setButton(btn, true);
                    pendingTapBtn_ = btn;
                    pendingTapSamples_ = static_cast<int>(sampleRate_ * 0.045);
                    break;
                }
                applyStandalonePanelButtonLocked(btn, true);
                applyStandalonePanelButtonLocked(btn, false);
                break;
            }
            case UiCmd::Type::DialStep: {
                if (board_.isRomLoaded()) {
                    board_.stepAlphaDial(cmd.i1);
                    break;
                }
                if (activeToneMod_ != aj2::Aj2StandaloneEngine::ToneModify::None) {
                    const int cur = standalone_.toneModifyOffset(activeToneMod_);
                    const int nxt = std::clamp(cur + cmd.i1 * 2, -64, 63);
                    standalone_.setToneModifyOffset(activeToneMod_, nxt);
                    static constexpr const char* kTmNames[5] = { "", "MOD RATE", "MOD DPTH", "BRLLANCE", "ENV TIME" };
                    char buf[24];
                    std::snprintf(buf, sizeof(buf), "%s %+03d   ", kTmNames[static_cast<size_t>(activeToneMod_)], nxt);
                    standalone_.showTransientLcd(buf, 1.8);
                    break;
                }
                if (standaloneEditingValue_) {
                    const uint8_t sx = aj2::lcdIndexToSysex(static_cast<uint8_t>(standaloneLcdParam_));
                    const auto& sp = aj2::kParamSpecs[sx];
                    const int curUi = aj2::sysexToUiValue(sx, standalone_.paramSysex(sx));
                    const int nxtUi = std::clamp(curUi + cmd.i1, 0, static_cast<int>(sp.uiMax));
                    standalone_.setParamSysex(sx, aj2::uiToSysexValue(sx, nxtUi));
                    lastToneUi_[sx] = nxtUi;
                    ++editGen_;
                    patchDirty_.store(true, std::memory_order_relaxed);
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%s= %3s   ", sp.lcdLabel, aj2::formatParamValue(sx, nxtUi).c_str());
                    standalone_.showTransientLcd(buf, 2.5);
                    break;
                }
                standaloneLcdParam_ = std::clamp(standaloneLcdParam_ + cmd.i1, 0, aj2::kToneParamCount - 1);
                const uint8_t sx = aj2::lcdIndexToSysex(static_cast<uint8_t>(standaloneLcdParam_));
                const auto& sp = aj2::kParamSpecs[sx];
                const int curUi = aj2::sysexToUiValue(sx, standalone_.paramSysex(sx));
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%s= %3s   ", sp.lcdLabel, aj2::formatParamValue(sx, curUi).c_str());
                standalone_.showTransientLcd(buf, 2.5);
                break;
            }
            case UiCmd::Type::PitchBend: {
                pitchBend_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                if (board_.isRomLoaded()) {
                    const int pb14 = std::clamp(static_cast<int>(std::lround((pitchBend_ + 1.0f) * 8191.5f)), 0, 16383);
                    const uint8_t msg[3] = { 0xE0, static_cast<uint8_t>(pb14 & 0x7F), static_cast<uint8_t>((pb14 >> 7) & 0x7F) };
                    sendRomCtrlMsgLocked(msg, 3);
                    break;
                }
                standalone_.setPitchBend(pitchBend_);
                break;
            }
            case UiCmd::Type::ModWheel: {
                modWheel_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                if (board_.isRomLoaded()) {
                    const uint8_t v = static_cast<uint8_t>(std::lround(modWheel_ * 127.0f));
                    const uint8_t msg[3] = { 0xB0, 1, v };
                    sendRomCtrlMsgLocked(msg, 3);
                    break;
                }
                standalone_.setModWheel(modWheel_);
                break;
            }
            case UiCmd::Type::Aftertouch: {
                aftertouch_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                if (board_.isRomLoaded()) {
                    const uint8_t v = static_cast<uint8_t>(std::lround(aftertouch_ * 127.0f));
                    const uint8_t msg[2] = { 0xD0, v };
                    sendRomCtrlMsgLocked(msg, 2);
                    break;
                }
                standalone_.setAftertouch(aftertouch_);
                break;
            }
            case UiCmd::Type::HoldPedal:
                holdPedal_ = cmd.i1 != 0;
                for (int b = 0; b < kRomBoards; ++b) {
                    romBoards_[static_cast<size_t>(b)]->setHoldPedal(holdPedal_);
                    if (b > 0 && !boardAwake_[static_cast<size_t>(b)])
                        boardCtrlDirty_[static_cast<size_t>(b)] = true;
                    if (b > 0 && boardAwake_[static_cast<size_t>(b)] && !holdPedal_)
                        boardKeepAwakeSamples_[static_cast<size_t>(b)] = std::max(boardKeepAwakeSamples_[static_cast<size_t>(b)],
                                                                                  static_cast<int>(sampleRate_ * 0.08));
                }
                if (!holdPedal_) {
                    romNoteSustainedMask_.fill(0);
                    boardSustainedCount_.fill(0);
                }
                standalone_.setHoldPedal(holdPedal_);
                break;
            case UiCmd::Type::PortaOn:
                standalone_.setPortamentoOn(cmd.i1 != 0);
                if (board_.isRomLoaded()) {
                    const uint8_t msg[3] = { 0xB0, 65, static_cast<uint8_t>(cmd.i1 != 0 ? 127 : 0) };
                    sendRomCtrlMsgLocked(msg, 3);
                }
                break;
            case UiCmd::Type::MemProtect:
                board_.setMemoryProtect(cmd.i1 != 0);
                break;
            case UiCmd::Type::CartIns:
                board_.setCartridgeInserted(cmd.i1 != 0);
                break;
            case UiCmd::Type::CartProt:
                board_.setCartridgeProtected(cmd.i1 != 0);
                break;
            case UiCmd::Type::Pg300Param: {
                const uint8_t p = static_cast<uint8_t>(cmd.i1);
                const uint8_t v = static_cast<uint8_t>(cmd.i2);
                if (p < aj2::kToneParamCount) {
                    const uint8_t qv = aj2::quantizeSysexValue(p, v);
                    lastToneUi_[p] = aj2::sysexToUiValue(p, qv);
                    patchDirty_.store(true, std::memory_order_relaxed);
                    if (board_.isRomLoaded()) {
                        queueRomParamLocked(p, qv);
                        prevRomParams_[p] = qv;
                        break;
                    }
                    standalone_.setParamSysex(p, qv);
                }
                break;
            }
            case UiCmd::Type::Pg300Manual: {
                aj2::Tone t = board_.isRomLoaded() ? board_.readEditBufferTone() : standalone_.tone();
                for (int i = 0; i < aj2::kToneParamCount; ++i)
                    t.params[static_cast<size_t>(i)] = aj2::uiToSysexValue(i, lastToneUi_[static_cast<size_t>(i)]);
                applyToneToActiveEngineLocked(t);
                setToastLocked("PG-300 MANUAL snapshot sent");
                break;
            }
            case UiCmd::Type::LocalKey: {
                const int note = std::clamp(cmd.i1, 0, 127);
                const int vel = std::clamp(cmd.i2, 0, 127);
                activeNotes_[static_cast<size_t>(note)] = vel > 0;
                if (board_.isRomLoaded()) {
                    if (vel > 0) sendNoteOnToRomLocked(note, vel);
                    if (vel == 0) sendNoteOffToRomLocked(note);
                    break;
                }
                if (vel > 0) standalone_.noteOn(note, vel);
                if (vel == 0) standalone_.noteOff(note);
                break;
            }
            case UiCmd::Type::Audition: {
                static constexpr int kChord[4] = { 48, 55, 60, 64 };
                const int vel = cmd.i1 != 0 ? 104 : 0;
                for (int n : kChord) {
                    activeNotes_[static_cast<size_t>(n)] = vel > 0;
                    if (board_.isRomLoaded()) {
                        if (vel > 0) sendNoteOnToRomLocked(n, vel);
                        if (vel == 0) sendNoteOffToRomLocked(n);
                        continue;
                    }
                    if (vel > 0) standalone_.noteOn(n, vel);
                    if (vel == 0) standalone_.noteOff(n);
                }
                break;
            }
            case UiCmd::Type::Panic:
                sendPanicLocked();
                break;
        }
    }
}

void OpenAlphaJuno2Processor::setActiveBankMetaLocked(const char* bankId, const char* bankName,
                                                      int slotIdx, const char* customUri) noexcept {
    copyCStr(activeBankIdBuf_, bankId != nullptr ? bankId : "preset");
    copyCStr(activeBankNameBuf_, bankName != nullptr ? bankName : "Factory Preset (P11-P88)");
    activeBankSlot_ = slotIdx;
    if (customUri != nullptr && customUri[0] != '\0') {
        copyCStr(activePatchUriBuf_, customUri);
        return;
    }
    std::snprintf(activePatchUriBuf_, sizeof(activePatchUriBuf_), "%s::%03d", activeBankIdBuf_, slotIdx + 1);
}

void OpenAlphaJuno2Processor::syncLastToneUiLocked(const aj2::Tone& tone) noexcept {
    for (int i = 0; i < aj2::kToneParamCount; ++i)
        lastToneUi_[static_cast<size_t>(i)] = aj2::sysexToUiValue(i, tone.params[static_cast<size_t>(i)]);
}

void OpenAlphaJuno2Processor::queueRomParamLocked(uint8_t param, uint8_t sysexValue) noexcept {
    romParamValue_[param] = sysexValue;
    if (romParamWaiting_[param])
        return;
    romParamWaiting_[param] = true;
    romParamOrder_[static_cast<size_t>((romParamHead_ + romParamCount_) % aj2::kToneParamCount)] = param;
    ++romParamCount_;
}

void OpenAlphaJuno2Processor::feedRomParamsLocked(int maxQueuedBytes) {
    while (romParamCount_ > 0 && board_.midiInQueued() < maxQueuedBytes) {
        const uint8_t param = romParamOrder_[static_cast<size_t>(romParamHead_)];
        romParamHead_ = (romParamHead_ + 1) % aj2::kToneParamCount;
        --romParamCount_;
        romParamWaiting_[param] = false;
        const uint8_t val = romParamValue_[param];
        const auto ipr = aj2::encodeIpr(param, val, board_.midiChannel());
        board_.sendMidiMessage(ipr.data(), ipr.size());
        for (int b = 1; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            if (!boardAwake_[bi]) {
                boardToneDirty_[bi] = true;
                continue;
            }
            const auto bIpr = aj2::encodeIpr(param, val, romBoards_[bi]->midiChannel());
            romBoards_[bi]->sendMidiMessage(bIpr.data(), bIpr.size());
        }
    }
}

void OpenAlphaJuno2Processor::sendExtraRomToneMsgLocked(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0)
        return;
    for (int b = 1; b < kRomBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        if (!boardAwake_[bi]) {
            boardToneDirty_[bi] = true;
            continue;
        }
        romBoards_[bi]->sendMidiMessage(data, len);
    }
}

void OpenAlphaJuno2Processor::sendRomCtrlMsgLocked(const uint8_t* data, size_t len, bool preserveChannel) {
    if (data == nullptr || len == 0 || !board_.isRomLoaded())
        return;
    for (int b = 0; b < kRomBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        if (b > 0 && !boardAwake_[bi]) {
            boardCtrlDirty_[bi] = true;
            continue;
        }
        if (preserveChannel || (data[0] & 0x80u) == 0u || data[0] >= 0xF0u) {
            romBoards_[bi]->sendMidiMessage(data, len);
            continue;
        }
        uint8_t buf[16]{};
        const size_t n = std::min(len, sizeof(buf));
        std::memcpy(buf, data, n);
        buf[0] = static_cast<uint8_t>((buf[0] & 0xF0u) | romBoards_[bi]->midiChannel());
        romBoards_[bi]->sendMidiMessage(buf, n);
    }
}

void OpenAlphaJuno2Processor::sendNoteOnToRomLocked(int note, int vel) {
    const size_t nIdx = static_cast<size_t>(note);
    int chosen = romNoteBoard_[nIdx];
    if (chosen < 0 && board_.leds().chordMemory)
        chosen = 0;
    if (chosen < 0) {
        std::array<int, kRomBoards> loads{};
        for (int b = 0; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            int sounding = 0;
            if (b == 0 || boardAwake_[bi]) {
                for (int v = 0; v < aj2::Aj2Analog::kVoices; ++v)
                    sounding += romBoards_[bi]->analog().voiceTelemetry(v).active ? 1 : 0;
            }
            loads[bi] = std::max(boardHeldCount_[bi] + boardSustainedCount_[bi], sounding);
        }
        // Prefer the least-busy already-awake board with a free voice so <=6-voice play keeps extra boards asleep.
        int bestAwakeLoad = aj2::Aj2Analog::kVoices;
        for (int b = 0; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            if ((b == 0 || boardAwake_[bi]) && loads[bi] < bestAwakeLoad) {
                bestAwakeLoad = loads[bi];
                chosen = b;
            }
        }
        if (chosen < 0) {
            for (int b = 1; b < kRomBoards; ++b) {
                if (!boardAwake_[static_cast<size_t>(b)]) {
                    chosen = b;
                    break;
                }
            }
        }
        if (chosen < 0) {
            int bestHeld = 1000;
            for (int step = 0; step < kRomBoards; ++step) {
                const int b = (romRrCursor_ + step) % kRomBoards;
                const int held = boardHeldCount_[static_cast<size_t>(b)] + boardSustainedCount_[static_cast<size_t>(b)];
                if (held < bestHeld) {
                    bestHeld = held;
                    chosen = b;
                }
            }
            romRrCursor_ = (chosen + 1) % kRomBoards;
        }
    }

    const size_t bi = static_cast<size_t>(chosen);
    auto& brd = *romBoards_[bi];
    if (chosen > 0 && !boardAwake_[bi]) {
        boardAwake_[bi] = true;
        bool didSync = false;
        if (boardToneDirty_[bi]) {
            auto tone = board_.readEditBufferTone();
            for (int p = 0; p < aj2::kToneParamCount; ++p) {
                if (romParamWaiting_[static_cast<size_t>(p)])
                    tone.params[static_cast<size_t>(p)] = romParamValue_[static_cast<size_t>(p)];
            }
            const auto apr = aj2::encodeApr(tone, brd.midiChannel(), true);
            brd.sendMidiMessage(apr.data(), apr.size());
            brd.setPortamentoTime(tone.portaTime);
            brd.setModSens(tone.modSens);
            boardToneDirty_[bi] = false;
            didSync = true;
        }
        if (boardCtrlDirty_[bi]) {
            const uint8_t ch = brd.midiChannel();
            const int pb14 = std::clamp(static_cast<int>(std::lround((pitchBend_ + 1.0f) * 8191.5f)), 0, 16383);
            const uint8_t mw = static_cast<uint8_t>(std::lround(modWheel_ * 127.0f));
            const uint8_t at = static_cast<uint8_t>(std::lround(aftertouch_ * 127.0f));
            const uint8_t portaVal = board_.leds().portamento ? 127 : 0;
            const uint8_t holdVal = holdPedal_ ? 127 : 0;
            brd.setHoldPedal(holdPedal_);
            const uint8_t syncBytes[17] = {
                static_cast<uint8_t>(0xE0 | ch), static_cast<uint8_t>(pb14 & 0x7F), static_cast<uint8_t>((pb14 >> 7) & 0x7F),
                static_cast<uint8_t>(0xB0 | ch), 1, mw,
                static_cast<uint8_t>(0xD0 | ch), at,
                static_cast<uint8_t>(0xB0 | ch), 7, midiVolCc_,
                static_cast<uint8_t>(0xB0 | ch), 65, portaVal,
                static_cast<uint8_t>(0xB0 | ch), 64, holdVal
            };
            brd.sendMidiMessage(syncBytes, sizeof(syncBytes));
            boardCtrlDirty_[bi] = false;
            didSync = true;
        }
        if (didSync) {
            int cyclesBudget = 120000;
            while (brd.midiInQueued() > 0 && cyclesBudget > 0) {
                brd.runCycles(512);
                cyclesBudget -= 512;
            }
            brd.runMs(4.5);
        }
    }

    if (romNoteBoard_[nIdx] < 0) {
        romNoteBoard_[nIdx] = static_cast<int8_t>(chosen);
        ++boardHeldCount_[bi];
    }
    const uint8_t bit = static_cast<uint8_t>(1u << chosen);
    if ((romNoteSustainedMask_[nIdx] & bit) != 0u) {
        romNoteSustainedMask_[nIdx] &= static_cast<uint8_t>(~bit);
        if (boardSustainedCount_[bi] > 0) --boardSustainedCount_[bi];
    }

    const uint8_t raw[3] = { static_cast<uint8_t>(0x90 | brd.midiChannel()),
                             static_cast<uint8_t>(note), static_cast<uint8_t>(vel) };
    brd.sendMidiMessage(raw, 3);
    if (chosen > 0) {
        boardKeepAwakeSamples_[bi] = std::max(boardKeepAwakeSamples_[bi], static_cast<int>(sampleRate_ * 0.12));
        boardTailSamples_[bi] = std::max(boardTailSamples_[bi], static_cast<int>(sampleRate_ * 0.025));
    }
}

void OpenAlphaJuno2Processor::sendNoteOffToRomLocked(int note) {
    const size_t nIdx = static_cast<size_t>(note);
    const int owner = romNoteBoard_[nIdx];
    if (owner >= 0 && owner < kRomBoards) {
        const size_t ob = static_cast<size_t>(owner);
        const uint8_t raw[3] = { static_cast<uint8_t>(0x80 | romBoards_[ob]->midiChannel()),
                                 static_cast<uint8_t>(note), 0 };
        romBoards_[ob]->sendMidiMessage(raw, 3);
        romNoteBoard_[nIdx] = -1;
        if (boardHeldCount_[ob] > 0) --boardHeldCount_[ob];
        if (holdPedal_) {
            const uint8_t bit = static_cast<uint8_t>(1u << owner);
            if ((romNoteSustainedMask_[nIdx] & bit) == 0u) {
                romNoteSustainedMask_[nIdx] |= bit;
                ++boardSustainedCount_[ob];
            }
        }
        if (owner > 0)
            boardKeepAwakeSamples_[ob] = std::max(boardKeepAwakeSamples_[ob], static_cast<int>(sampleRate_ * 0.05));
        return;
    }
    const uint8_t susMask = romNoteSustainedMask_[nIdx];
    for (int b = 0; b < kRomBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        if (b == 0 || ((susMask & static_cast<uint8_t>(1u << b)) != 0u && boardAwake_[bi])) {
            const uint8_t raw[3] = { static_cast<uint8_t>(0x80 | romBoards_[bi]->midiChannel()),
                                     static_cast<uint8_t>(note), 0 };
            romBoards_[bi]->sendMidiMessage(raw, 3);
        }
    }
}

void OpenAlphaJuno2Processor::applyToneToActiveEngineLocked(const aj2::Tone& tone) {
    syncLastToneUiLocked(tone);
    prevRomParams_ = tone.params;
    standalone_.setTone(tone);
    standalone_.resetToneModify();
    activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::None;
    if (board_.isRomLoaded()) {
        feedRomParamsLocked(kAllQueuedParams);
        const auto apr = aj2::encodeApr(tone, board_.midiChannel(), tone.hasExtPerf);
        board_.sendMidiMessage(apr.data(), apr.size());
        for (int b = 1; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            if (!boardAwake_[bi]) {
                boardToneDirty_[bi] = true;
                continue;
            }
            const auto bApr = aj2::encodeApr(tone, romBoards_[bi]->midiChannel(), tone.hasExtPerf);
            romBoards_[bi]->sendMidiMessage(bApr.data(), bApr.size());
        }
    }
    ++editGen_;
}

void OpenAlphaJuno2Processor::applyStandalonePanelButtonLocked(aj2::Button btn, bool down) {
    if (!down)
        return;
    using B = aj2::Button;
    auto loadStandaloneSlot = [&]() {
        const int slot = static_cast<int>(standaloneBank_ * 8 + standaloneNum_);
        standaloneEditingValue_ = false;
        activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::None;
        if (standaloneGroup_ == 0) {
            if (const auto* pre = findBundled(bundledBanks_, "preset"); pre != nullptr && slot < static_cast<int>(pre->tones.size())) {
                standalone_.setTone(pre->tones[static_cast<size_t>(slot)]);
                syncLastToneUiLocked(pre->tones[static_cast<size_t>(slot)]);
                standalone_.setDisplaySlot('P', slot);
                setActiveBankMetaLocked("preset", "Factory Preset (P11-P88)", slot);
                patchDirty_.store(false, std::memory_order_relaxed);
                ++editGen_;
            }
            return;
        }
        if (standaloneGroup_ == 1) {
            if (standaloneWriteArmed_) {
                standaloneWriteArmed_ = false;
                if (board_.memoryProtected()) {
                    standalone_.showTransientLcd("Memory Protected", 1.8);
                    return;
                }
                memoryTones_[static_cast<size_t>(slot)] = standalone_.tone();
                progNamesDirty_ = true;
                standalone_.setDisplaySlot('M', slot);
                standalone_.showTransientLcd("Write  Complete!", 1.4);
                patchDirty_.store(false, std::memory_order_relaxed);
                return;
            }
            standalone_.setTone(memoryTones_[static_cast<size_t>(slot)]);
            syncLastToneUiLocked(memoryTones_[static_cast<size_t>(slot)]);
            standalone_.setDisplaySlot('M', slot);
            setActiveBankMetaLocked("memory", "Memory (M11-M88)", slot);
            patchDirty_.store(false, std::memory_order_relaxed);
            ++editGen_;
            return;
        }
        if (!board_.cartridgeInserted()) {
            standalone_.showTransientLcd("Insert Cartridge", 1.8);
            return;
        }
        if (standaloneWriteArmed_) {
            standaloneWriteArmed_ = false;
            if (board_.cartridgeProtected()) {
                standalone_.showTransientLcd("Cart. Protected ", 1.8);
                return;
            }
            cartTones_[static_cast<size_t>(slot)] = standalone_.tone();
            progNamesDirty_ = true;
            standalone_.setDisplaySlot('C', slot);
            standalone_.showTransientLcd("Write  Complete!", 1.4);
            patchDirty_.store(false, std::memory_order_relaxed);
            return;
        }
        standalone_.setTone(cartTones_[static_cast<size_t>(slot)]);
        syncLastToneUiLocked(cartTones_[static_cast<size_t>(slot)]);
        standalone_.setDisplaySlot('C', slot);
        setActiveBankMetaLocked("cartridge", "M-64C Cartridge", slot);
        patchDirty_.store(false, std::memory_order_relaxed);
        ++editGen_;
    };

    if (btn == B::PresetGroup) { standaloneGroup_ = 0; loadStandaloneSlot(); return; }
    if (btn == B::MemoryGroup) { standaloneGroup_ = 1; loadStandaloneSlot(); return; }
    if (btn == B::CartridgeGroup) { standaloneGroup_ = 2; loadStandaloneSlot(); return; }
    const uint8_t code = static_cast<uint8_t>(btn);
    if (code <= 7) { standaloneBank_ = code; loadStandaloneSlot(); return; }
    if (code >= 8 && code <= 15) { standaloneNum_ = static_cast<uint8_t>(code - 8); loadStandaloneSlot(); return; }
    if (btn == B::OctDown) { standalone_.setOctaveDown(true); return; }
    if (btn == B::OctNormal) { standalone_.setOctaveDown(false); return; }
    if (btn == B::Portamento) { standalone_.setPortamentoOn(!standalone_.portamentoOn()); return; }
    if (btn == B::ChordMemory) { standalone_.setChordMemoryOn(!standalone_.chordMemoryOn()); return; }
    if (btn == B::KeyTranspose) {
        const int next = (standalone_.keyTranspose() == 0) ? 12 : 0;
        standalone_.setKeyTranspose(next);
        char buf[24];
        std::snprintf(buf, sizeof(buf), "Key Trans. = %+2d ", next);
        standalone_.showTransientLcd(buf, 1.4);
        return;
    }
    if (btn == B::Write) {
        standaloneWriteArmed_ = !standaloneWriteArmed_;
        standalone_.showTransientLcd(standaloneWriteArmed_ ? "Write: Pick Slot" : "Cancel..        ", 1.8);
        return;
    }
    if (btn == B::ParamSelect) {
        standaloneEditingValue_ = false;
        activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::None;
        const uint8_t sx = aj2::lcdIndexToSysex(static_cast<uint8_t>(standaloneLcdParam_));
        const auto& sp = aj2::kParamSpecs[sx];
        const int v = aj2::sysexToUiValue(sx, standalone_.paramSysex(sx));
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%s= %3s   ", sp.lcdLabel, aj2::formatParamValue(sx, v).c_str());
        standalone_.showTransientLcd(buf, 2.5);
        return;
    }
    if (btn == B::Value) {
        standaloneEditingValue_ = true;
        activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::None;
        const uint8_t sx = aj2::lcdIndexToSysex(static_cast<uint8_t>(standaloneLcdParam_));
        const auto& sp = aj2::kParamSpecs[sx];
        const int v = aj2::sysexToUiValue(sx, standalone_.paramSysex(sx));
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%s> %3s   ", sp.lcdLabel, aj2::formatParamValue(sx, v).c_str());
        standalone_.showTransientLcd(buf, 2.5);
        return;
    }
    if (btn == B::ModRate) { activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::ModRate; standalone_.showTransientLcd("MOD RATE  +00   ", 1.6); return; }
    if (btn == B::ModDepth) { activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::ModDepth; standalone_.showTransientLcd("MOD DPTH  +00   ", 1.6); return; }
    if (btn == B::Brilliance) { activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::Brilliance; standalone_.showTransientLcd("BRLLANCE  +00   ", 1.6); return; }
    if (btn == B::EnvTime) { activeToneMod_ = aj2::Aj2StandaloneEngine::ToneModify::EnvTime; standalone_.showTransientLcd("ENV TIME  +00   ", 1.6); return; }
    if (btn == B::TuneFunc) { standalone_.showTransientLcd("Tune    * 440 * ", 1.8); return; }
    if (btn == B::Midi) { standalone_.showTransientLcd("MIDI CH    =  1 ", 1.8); return; }
    if (btn == B::DataTransfer) { standalone_.showTransientLcd("Select Type.....", 1.8); return; }
    if (btn == B::Name) { standalone_.showTransientLcd("Name: " + standalone_.tone().name(), 1.8); }
}

void OpenAlphaJuno2Processor::syncApvtsToEngineLocked() {
    if (suppressApvtsPush_.load(std::memory_order_acquire))
        return;
    const float masterGain = std::clamp(MidiCcMapping::valueForEntry(ccMasterVol_), 0.0f, 1.5f);
    for (auto* brd : romBoards_)
        brd->setMasterVolume(std::min(1.0f, masterGain));
    standalone_.setMasterVolume(std::min(1.0f, masterGain));

    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
        const int uiVal = std::clamp(juce::roundToInt(MidiCcMapping::valueForEntry(ccTone_[static_cast<size_t>(i)])), 0, static_cast<int>(sp.uiMax));
        if (uiVal == lastToneUi_[static_cast<size_t>(i)])
            continue;
        lastToneUi_[static_cast<size_t>(i)] = uiVal;
        const uint8_t sxVal = aj2::uiToSysexValue(i, uiVal);
        patchDirty_.store(true, std::memory_order_relaxed);
        if (board_.isRomLoaded()) {
            queueRomParamLocked(static_cast<uint8_t>(i), sxVal);
            prevRomParams_[static_cast<size_t>(i)] = sxVal;
            continue;
        }
        standalone_.setParamSysex(static_cast<uint8_t>(i), sxVal);
    }

    const int pt = std::clamp(juce::roundToInt(MidiCcMapping::valueForEntry(ccPortaTime_)), 0, 127);
    if (pt != lastPortaTimeUi_) {
        lastPortaTimeUi_ = pt;
        standalone_.setPortamentoTime(static_cast<uint8_t>(pt));
        if (board_.isRomLoaded()) {
            for (auto* brd : romBoards_)
                brd->setPortamentoTime(static_cast<uint8_t>(pt));
            const uint8_t cc5[3] = { 0xB0, 5, static_cast<uint8_t>(pt) };
            sendRomCtrlMsgLocked(cc5, 3);
        }
    }
    const int ms = std::clamp(juce::roundToInt(MidiCcMapping::valueForEntry(ccModSens_)), 0, 127);
    if (ms != lastModSensUi_) {
        lastModSensUi_ = ms;
        standalone_.setModSens(static_cast<uint8_t>(ms));
        if (board_.isRomLoaded()) {
            for (auto* brd : romBoards_)
                brd->setModSens(static_cast<uint8_t>(ms));
        }
    }
    const bool po = MidiCcMapping::valueForEntry(ccPortaOn_) > 0.5f;
    if (po != lastPortaOnUi_) {
        lastPortaOnUi_ = po;
        standalone_.setPortamentoOn(po);
        if (board_.isRomLoaded()) {
            const uint8_t cc65[3] = { 0xB0, 65, static_cast<uint8_t>(po ? 127 : 0) };
            sendRomCtrlMsgLocked(cc65, 3);
        }
    }
    const float tune = std::clamp(MidiCcMapping::valueForEntry(ccMasterTune_), 430.0f, 454.0f);
    if (std::abs(tune - lastMasterTuneUi_) > 0.01f) {
        lastMasterTuneUi_ = tune;
        standalone_.setMasterTuneHz(static_cast<double>(tune));
        const double pitchScale = (12000000.0 / 134217728.0) * (static_cast<double>(tune) / 440.0);
        for (auto* brd : romBoards_)
            brd->analog().setDcoPitchScale(pitchScale);
    }
}

void OpenAlphaJuno2Processor::sendMidiToActiveEngineLocked(const juce::MidiMessage& msg, const suite::RtSettings& rt) {
    if (msg.isSysEx()) {
        const auto* raw = msg.getRawData();
        const size_t sz = static_cast<size_t>(msg.getRawDataSize());
        if (board_.isRomLoaded()) {
            feedRomParamsLocked(kAllQueuedParams);
            board_.sendMidiMessage(raw, sz);
            sendExtraRomToneMsgLocked(raw, sz);
            return;
        }
        // Zero-allocation RT-safe handling for Alpha Juno IPR (0x36) and APR (0x35) frames.
        if (sz >= 10u && raw[0] == 0xF0u && raw[1] == aj2::kSysexMfrId
            && raw[4] == aj2::kModelAlphaJuno && raw[5] == aj2::kFormatTone && raw[6] == aj2::kGroupTone) {
            if (raw[2] == aj2::kOpIpr) {
                for (size_t pos = 7u; pos + 2u < sz; pos += 2u) {
                    if (raw[pos] == 0xF7u) break;
                    const uint8_t p = raw[pos] & 0x7Fu;
                    const uint8_t v = raw[pos + 1u] & 0x7Fu;
                    if (p < aj2::kToneParamCount) {
                        const uint8_t qv = aj2::quantizeSysexValue(p, v);
                        standalone_.applyIpr(p, qv);
                        lastToneUi_[p] = aj2::sysexToUiValue(p, qv);
                    }
                }
                ++editGen_;
                return;
            }
            if (raw[2] == aj2::kOpApr && sz >= 44u && sz <= 56u) {
                aj2::Tone t;
                for (int i = 0; i < aj2::kToneParamCount; ++i)
                    t.params[static_cast<size_t>(i)] = aj2::quantizeSysexValue(i, raw[7u + static_cast<size_t>(i)] & 0x7Fu);
                if (sz >= 54u) {
                    for (int i = 0; i < 10; ++i)
                        t.nameIdx[static_cast<size_t>(i)] = raw[43u + static_cast<size_t>(i)] & 0x3Fu;
                }
                if (sz >= 56u) {
                    t.hasExtPerf = true;
                    t.modSens = raw[53u] & 0x7Fu;
                    t.portaTime = raw[54u] & 0x7Fu;
                }
                standalone_.setTone(t);
                syncLastToneUiLocked(t);
                ++editGen_;
                return;
            }
        }
        return;
    }

    if (rt.midiChannelFilter > 0 && msg.getChannel() > 0 && msg.getChannel() != rt.midiChannelFilter)
        return;

    if (msg.isController()) {
        const int cc = msg.getControllerNumber();
        const int val = msg.getControllerValue();
        if (cc == 120 || cc == 123) { sendPanicLocked(); return; }
        if (cc == 121) {
            // Reset All Controllers
            pitchBend_ = 0.0f;
            modWheel_ = 0.0f;
            aftertouch_ = 0.0f;
            holdPedal_ = false;
            midiCc_.clearPerformance();
            syncApvtsToEngineLocked();
            romNoteSustainedMask_.fill(0);
            boardSustainedCount_.fill(0);
            standalone_.setPitchBend(0.0f);
            standalone_.setModWheel(0.0f);
            standalone_.setAftertouch(0.0f);
            standalone_.setHoldPedal(false);
            for (int b = 0; b < kRomBoards; ++b) {
                const size_t bi = static_cast<size_t>(b);
                auto& brd = *romBoards_[bi];
                brd.setHoldPedal(false);
                if (!brd.isRomLoaded())
                    continue;
                if (b > 0 && !boardAwake_[bi]) {
                    boardCtrlDirty_[bi] = true;
                    continue;
                }
                // The firmware ignores CC 121, so send the resets that it handles.
                const uint8_t ch = brd.midiChannel();
                const uint8_t resets[11] = { static_cast<uint8_t>(0xB0 | ch), 64, 0, static_cast<uint8_t>(0xE0 | ch), 0, 64,
                                             static_cast<uint8_t>(0xB0 | ch), 1, 0, static_cast<uint8_t>(0xD0 | ch), 0 };
                brd.sendMidiMessage(resets, sizeof(resets));
                if (b > 0)
                    boardKeepAwakeSamples_[bi] = std::max(boardKeepAwakeSamples_[bi], static_cast<int>(sampleRate_ * 0.08));
            }
            return;
        }
        if (cc < 120 && midiCc_.applyCc(cc, val)) {
            syncApvtsToEngineLocked();
            return;
        }
        if (cc == 1) { modWheel_ = static_cast<float>(val) / 127.0f; standalone_.setModWheel(modWheel_); }
        if (cc == 5) { standalone_.setPortamentoTime(static_cast<uint8_t>(val)); }
        if (cc == 7) { midiVolCc_ = static_cast<uint8_t>(val & 0x7F); standalone_.setMidiVolume(midiVolCc_); }
        if (cc == 64) {
            const bool down = rt.sustainInverted ? (val < 64) : (val >= 64);
            holdPedal_ = down;
            for (auto* brd : romBoards_)
                brd->setHoldPedal(down);
            standalone_.setHoldPedal(down);
            // The firmware also holds on a MIDI CC 64, so it gets the inverted state, not the raw value.
            const uint8_t hold[3] = { msg.getRawData()[0], 64, static_cast<uint8_t>(down ? 127 : 0) };
            sendRomCtrlMsgLocked(hold, 3, true);
            if (!down) {
                romNoteSustainedMask_.fill(0);
                boardSustainedCount_.fill(0);
                for (int b = 1; b < kRomBoards; ++b) {
                    const size_t bi = static_cast<size_t>(b);
                    if (boardAwake_[bi])
                        boardKeepAwakeSamples_[bi] = std::max(boardKeepAwakeSamples_[bi], static_cast<int>(sampleRate_ * 0.08));
                }
            }
            return;
        }
        if (cc == 65) { standalone_.setPortamentoOn(val >= 64); }
        sendRomCtrlMsgLocked(msg.getRawData(), static_cast<size_t>(msg.getRawDataSize()), true);
        return;
    }

    if (msg.isPitchWheel()) {
        pitchBend_ = std::clamp((static_cast<float>(msg.getPitchWheelValue()) - 8192.0f) / 8192.0f, -1.0f, 1.0f);
        standalone_.setPitchBend(pitchBend_);
        sendRomCtrlMsgLocked(msg.getRawData(), static_cast<size_t>(msg.getRawDataSize()), true);
        return;
    }
    if (msg.isChannelPressure()) {
        aftertouch_ = static_cast<float>(msg.getChannelPressureValue()) / 127.0f;
        standalone_.setAftertouch(aftertouch_);
        sendRomCtrlMsgLocked(msg.getRawData(), static_cast<size_t>(msg.getRawDataSize()), true);
        return;
    }
    if (msg.isProgramChange()) {
        if (rt.ignoreProgramChange)
            return;
        const int prog = msg.getProgramChangeNumber() & 0x7F;
        if (board_.isRomLoaded()) {
            feedRomParamsLocked(kAllQueuedParams);
            board_.sendMidiMessage(msg.getRawData(), static_cast<size_t>(msg.getRawDataSize()));
            sendExtraRomToneMsgLocked(msg.getRawData(), static_cast<size_t>(msg.getRawDataSize()));
            return;
        }
        const int group = prog / 64;
        const int slot = prog % 64;
        standaloneGroup_ = static_cast<uint8_t>(group);
        standaloneBank_ = static_cast<uint8_t>(slot / 8);
        standaloneNum_ = static_cast<uint8_t>(slot % 8);
        applyStandalonePanelButtonLocked(group == 0 ? aj2::Button::PresetGroup : aj2::Button::MemoryGroup, true);
        return;
    }

    if (msg.isNoteOn()) {
        const int rawNote = msg.getNoteNumber();
        const int mapped = suite::applyScaleLock(rawNote, rt.scaleLockRoot, static_cast<suite::ScaleLockType>(rt.scaleLockType));
        mappedNoteForInput_[static_cast<size_t>(rawNote)] = static_cast<int8_t>(mapped);
        const int vel = std::clamp(static_cast<int>(msg.getVelocity()), 1, 127);
        activeNotes_[static_cast<size_t>(mapped)] = true;
        if (board_.isRomLoaded()) {
            sendNoteOnToRomLocked(mapped, vel);
            return;
        }
        standalone_.noteOn(mapped, vel);
        return;
    }
    if (msg.isNoteOff()) {
        const int rawNote = msg.getNoteNumber();
        const int mapped = (mappedNoteForInput_[static_cast<size_t>(rawNote)] >= 0)
            ? static_cast<int>(mappedNoteForInput_[static_cast<size_t>(rawNote)])
            : rawNote;
        mappedNoteForInput_[static_cast<size_t>(rawNote)] = -1;
        activeNotes_[static_cast<size_t>(mapped)] = false;
        if (board_.isRomLoaded()) {
            sendNoteOffToRomLocked(mapped);
            return;
        }
        standalone_.noteOff(mapped);
    }
}

void OpenAlphaJuno2Processor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing, bool forwardClock) {
    if (!forwardClock || !board_.isRomLoaded()) {
        hostWasPlaying_ = playing;
        return;
    }
    if (playing && !hostWasPlaying_) {
        board_.sendMidiByte(0xFA);
        midiClockPhase_ = 0.0;
    }
    if (!playing && hostWasPlaying_)
        board_.sendMidiByte(0xFC);
    hostWasPlaying_ = playing;
    if (!playing || bpm <= 1.0)
        return;
    const double pulsesPerSec = (bpm / 60.0) * 24.0;
    midiClockPhase_ += pulsesPerSec * (static_cast<double>(numSamples) / sampleRate_);
    while (midiClockPhase_ >= 1.0) {
        midiClockPhase_ -= 1.0;
        board_.sendMidiByte(0xF8);
    }
}

void OpenAlphaJuno2Processor::sendPanicLocked() {
    activeNotes_.fill(false);
    mappedNoteForInput_.fill(-1);
    romNoteBoard_.fill(-1);
    romNoteSustainedMask_.fill(0);
    boardHeldCount_.fill(0);
    boardSustainedCount_.fill(0);
    holdPedal_ = false;
    standalone_.allNotesOff();
    for (int b = 0; b < kRomBoards; ++b) {
        const size_t bi = static_cast<size_t>(b);
        auto& brd = *romBoards_[bi];
        brd.setHoldPedal(false);
        if (!brd.isRomLoaded())
            continue;
        if (b > 0 && !boardAwake_[bi]) {
            boardCtrlDirty_[bi] = true;
            continue;
        }
        const uint8_t ch = brd.midiChannel();
        // The firmware keeps notes held by a MIDI CC 64 through CC 123, so release the pedal first.
        const uint8_t msg[6] = { static_cast<uint8_t>(0xB0 | ch), 64, 0, static_cast<uint8_t>(0xB0 | ch), 123, 0 };
        brd.sendMidiMessage(msg, 6);
        if (b > 0)
            boardKeepAwakeSamples_[bi] = std::max(boardKeepAwakeSamples_[bi], static_cast<int>(sampleRate_ * 0.08));
    }
}

void OpenAlphaJuno2Processor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (bypassReleased_)
        return;
    // Hosts drop MIDI while bypassed, so a note-off sent then is lost.
    std::unique_lock<std::mutex> lock(boardMutex_, std::try_to_lock);
    if (!lock.owns_lock())
        return;
    pendingMidi_.clear();
    sendPanicLocked();
    bypassReleased_ = true;
}

void OpenAlphaJuno2Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    bypassReleased_ = false;
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();
    buffer.clear();

    const int numSamples = buffer.getNumSamples();
    std::unique_lock<std::mutex> lock(boardMutex_, std::defer_lock);
    if (numSamples > 0 && buffer.getNumChannels() > 0 && !lock.try_lock()) {
        int retry = 0;
        while (retry < 8) {
            int spin = 0;
            while (spin < 64) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                _mm_pause();
#elif defined(__aarch64__) || defined(_M_ARM64)
                __asm__ __volatile__("yield" ::: "memory");
#endif
                ++spin;
            }
            if (lock.try_lock())
                break;
            ++retry;
        }
    }
    if (numSamples <= 0 || buffer.getNumChannels() <= 0 || !lock.owns_lock()) {
        // Keep the events for the next rendered block, so a note-off is not lost.
        for (const auto metadata : midiMessages)
            pendingMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        midiMessages.clear();
        return;
    }

    const auto rt = rtSettings_.read();
    drainUiCommandsLocked();
    if (uiCmdDropped_.exchange(false, std::memory_order_acq_rel))
        sendPanicLocked();
    syncApvtsToEngineLocked();

    if (pendingTapBtn_ != aj2::Button::Count) {
        pendingTapSamples_ -= numSamples;
        if (pendingTapSamples_ <= 0) {
            board_.setButton(pendingTapBtn_, false);
            pendingTapBtn_ = aj2::Button::Count;
        }
    }

    double hostBpm = 120.0;
    bool hostPlaying = false;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (const auto bpm = pos->getBpm()) hostBpm = *bpm;
            hostPlaying = pos->getIsPlaying();
        }
    }
    emitMidiClockIfNeededLocked(numSamples, hostBpm, hostPlaying, rt.midiClockForward);

    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer(1) : outL;
    auto renderSlice = [&](int start, int count) {
        const bool useRom = board_.isRomLoaded();
        for (int i = 0; i < count; ++i) {
            float l = 0.0f, r = 0.0f;
            if (useRom) {
                // Less than one IPR message waits in the link, so a note waits behind one or two of them.
                if (romParamCount_ > 0) feedRomParamsLocked(kIprBytes);
                board_.renderSample(l, r);
                for (int b = 1; b < kRomBoards; ++b) {
                    if (!boardAwake_[static_cast<size_t>(b)])
                        continue;
                    float bl = 0.0f, br = 0.0f;
                    romBoards_[static_cast<size_t>(b)]->renderSample(bl, br);
                    l += bl;
                    r += br;
                }
                romMixScope_[static_cast<size_t>(romMixScopePos_)] = 0.5f * (l + r);
                romMixScopePos_ = (romMixScopePos_ + 1) & (aj2::Aj2Analog::kScopeSize - 1);
            }
            if (!useRom) standalone_.renderSample(l, r);
            outL[start + i] = l;
            if (outR != outL) outR[start + i] = r;
        }
    };

    for (const auto metadata : pendingMidi_)
        sendMidiToActiveEngineLocked(metadata.getMessage(), rt);
    pendingMidi_.clear();

    int cursor = 0;
    for (const auto metadata : midiMessages) {
        const int evPos = std::clamp(metadata.samplePosition, cursor, numSamples);
        if (evPos > cursor) {
            renderSlice(cursor, evPos - cursor);
            cursor = evPos;
        }
        sendMidiToActiveEngineLocked(metadata.getMessage(), rt);
    }
    if (cursor < numSamples)
        renderSlice(cursor, numSamples - cursor);

    midiMessages.clear();
    if (board_.isRomLoaded()) {
        uint8_t tx = 0;
        while (board_.popMidiTx(tx))
            midiOutFramer_.pushByteToMidiBuffer(tx, 0, midiMessages);
    }

    {
        suite::AnalogUnisonEnsemble::Params up;
        up.enabled = MidiCcMapping::valueForEntry(ccUnisonOn_) >= 0.5f;
        up.model = std::clamp(juce::roundToInt(MidiCcMapping::valueForEntry(ccUnisonModel_)), 0, 2);
        up.voices = std::clamp(juce::roundToInt(MidiCcMapping::valueForEntry(ccUnisonVoices_)), 2, 12);
        up.detuneCents = std::clamp(MidiCcMapping::valueForEntry(ccUnisonDetune_), 0.0f, 50.0f);
        up.spread = std::clamp(MidiCcMapping::valueForEntry(ccUnisonSpread_) * 0.01f, 0.0f, 1.0f);
        up.body = std::clamp(MidiCcMapping::valueForEntry(ccUnisonBody_) * 0.01f, 0.0f, 1.0f);
        up.vintage = std::clamp(MidiCcMapping::valueForEntry(ccUnisonVintage_) * 0.01f, 0.0f, 1.0f);
        unisonEnsemble_.process(outL, outR, numSamples, up);
    }

    // The engine takes master_volume up to 1.0. The limiter applies the rest with per-sample smoothing.
    safetyLimiter_.setMasterVolumeDb(20.0f * std::log10(std::max(1.0f, MidiCcMapping::valueForEntry(ccMasterVol_))));
    safetyLimiter_.process(outL, outR, numSamples);

    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(outL, outR, numSamples, sampleRate_);
    const float* tapPtrs[2] = { outL, outR };
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);

    if (board_.isRomLoaded()) {
        for (int b = 1; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            if (!boardAwake_[bi])
                continue;
            boardKeepAwakeSamples_[bi] = std::max(0, boardKeepAwakeSamples_[bi] - numSamples);
            bool anyVoiceActive = false;
            for (int v = 0; v < aj2::Aj2Analog::kVoices; ++v) {
                if (romBoards_[bi]->analog().voiceTelemetry(v).vcaCv > 1.0e-5f) {
                    anyVoiceActive = true;
                    break;
                }
            }
            const bool busy = (boardHeldCount_[bi] > 0)
                           || (boardSustainedCount_[bi] > 0)
                           || (boardKeepAwakeSamples_[bi] > 0)
                           || (romBoards_[bi]->midiInQueued() > 0)
                           || anyVoiceActive;
            if (busy) {
                boardTailSamples_[bi] = static_cast<int>(sampleRate_ * 0.025);
                continue;
            }
            boardTailSamples_[bi] = std::max(0, boardTailSamples_[bi] - numSamples);
            if (boardTailSamples_[bi] <= 0)
                boardAwake_[bi] = false;
        }
    }

    if (board_.isRomLoaded() && ++romSyncDecim_ >= 12) {
        romSyncDecim_ = 0;
        progNamesDirty_ = true;
        const auto cur = board_.readEditBufferTone();
        const uint8_t patchCode = board_.currentPatchCode();
        const bool isCart = board_.isCartridgeSelected();
        if (patchCode != prevRomPatchCode_ || isCart != prevRomCart_) {
            prevRomPatchCode_ = patchCode;
            prevRomCart_ = isCart;
            const int slot = static_cast<int>(patchCode & 0x3Fu);
            if ((patchCode & 0x40u) != 0u)
                setActiveBankMetaLocked("preset", "Factory Preset (P11-P88)", slot);
            else if (isCart)
                setActiveBankMetaLocked("cartridge", "M-64C Cartridge", slot);
            else
                setActiveBankMetaLocked("memory", "Memory (M11-M88)", slot);
            ++editGen_;
        }
        const bool curPorta = board_.leds().portamento;
        if (curPorta != prevRomPorta_) {
            prevRomPorta_ = curPorta;
            const uint8_t val = static_cast<uint8_t>(curPorta ? 127 : 0);
            for (int b = 1; b < kRomBoards; ++b) {
                const size_t bi = static_cast<size_t>(b);
                if (!boardAwake_[bi]) {
                    boardCtrlDirty_[bi] = true;
                    continue;
                }
                const uint8_t msg[3] = { static_cast<uint8_t>(0xB0 | romBoards_[bi]->midiChannel()), 65, val };
                romBoards_[bi]->sendMidiMessage(msg, 3);
            }
        }
        if (cur.params != prevRomParams_) {
            int diffCount = 0;
            for (int p = 0; p < aj2::kToneParamCount; ++p)
                diffCount += (cur.params[static_cast<size_t>(p)] != prevRomParams_[static_cast<size_t>(p)]) ? 1 : 0;
            for (int b = 1; b < kRomBoards; ++b) {
                const size_t bi = static_cast<size_t>(b);
                if (!boardAwake_[bi]) {
                    boardToneDirty_[bi] = true;
                    continue;
                }
                if (diffCount <= 3) {
                    for (int p = 0; p < aj2::kToneParamCount; ++p) {
                        if (cur.params[static_cast<size_t>(p)] == prevRomParams_[static_cast<size_t>(p)])
                            continue;
                        const auto ipr = aj2::encodeIpr(static_cast<uint8_t>(p), cur.params[static_cast<size_t>(p)], romBoards_[bi]->midiChannel());
                        romBoards_[bi]->sendMidiMessage(ipr.data(), ipr.size());
                    }
                    continue;
                }
                const auto apr = aj2::encodeApr(cur, romBoards_[bi]->midiChannel(), true);
                romBoards_[bi]->sendMidiMessage(apr.data(), apr.size());
            }
            prevRomParams_ = cur.params;
            syncLastToneUiLocked(cur);
            ++editGen_;
        }
    }
    if (toastBlocksRemaining_ > 0 && --toastBlocksRemaining_ == 0)
        statusToastBuf_[0] = '\0';

    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedSec = std::chrono::duration<double>(t1 - t0).count();
    const double blockSec = static_cast<double>(numSamples) / sampleRate_;
    lastCpuPct_ = static_cast<float>(std::clamp((elapsedSec / std::max(1e-6, blockSec)) * 100.0, 0.0, 100.0));
    refreshSnapshotLocked();
}

void OpenAlphaJuno2Processor::setToastLocked(const juce::String& msg, double seconds) {
    copyCStr(statusToastBuf_, msg.toRawUTF8());
    toastBlocksRemaining_ = std::max(1, static_cast<int>(seconds * sampleRate_ / 512.0));
}

void OpenAlphaJuno2Processor::refreshSnapshotLocked() {
    auto& s = snapPodBuf_.writeSlot();
    const bool useRom = board_.isRomLoaded();
    s.romLoaded = useRom;
    s.isOledMod = useRom && board_.romInfo().isOledMod;
    copyCStr(s.romSource, romSourceBuf_);
    if (useRom) {
        s.lcd = board_.lcd().snapshot();
        s.leds = board_.leds();
        const auto tone = board_.readEditBufferTone();
        s.toneSysex = tone.params;
        s.toneNameIdx = tone.nameIdx;
        s.activeGroup = board_.isPresetSelected() ? 0 : (board_.isCartridgeSelected() ? 2 : 1);
        s.activeSlot = board_.currentPatchCode() & 0x3F;
        s.midiChannel = board_.midiChannel();
        s.portaTime = tone.portaTime;
        s.modSens = tone.modSens;
        s.portaOn = s.leds.portamento;
        s.cpuCycles = board_.cpu().totalCycles();
        s.illegalCount = board_.cpu().illegalCount();
        copyCStr(s.activeProgramName, tone.name().c_str());
    }
    if (!useRom) {
        s.lcd = aj2::HD44780::fromString(standalone_.lcdString());
        s.leds = standalone_.leds();
        const auto& tone = standalone_.tone();
        s.toneSysex = tone.params;
        s.toneNameIdx = tone.nameIdx;
        s.activeGroup = standaloneGroup_;
        s.activeSlot = static_cast<uint8_t>(standaloneBank_ * 8 + standaloneNum_);
        s.midiChannel = 0;
        s.portaTime = standalone_.portaTime();
        s.modSens = standalone_.modSens();
        s.portaOn = standalone_.portamentoOn();
        s.cpuCycles = 0;
        s.illegalCount = 0;
        copyCStr(s.activeProgramName, tone.name().c_str());
    }
    s.currentProgram = static_cast<int>(s.activeGroup) * 64 + static_cast<int>(s.activeSlot);
    currentProgramAtomic_.store(s.currentProgram, std::memory_order_relaxed);
    if (progNamesDirty_) {
        progNamesDirty_ = false;
        auto& pn = progNamesBuf_.writeSlot();
        size_t slotIdx = 0;
        while (slotIdx < 64u) {
            aj2::Tone memTone = memoryTones_[slotIdx];
            aj2::Tone cartTone = cartTones_[slotIdx];
            if (useRom) {
                aj2::PackedTone31 rawMem{};
                aj2::PackedTone31 rawCart{};
                std::memcpy(rawMem.data(), board_.sram().data() + slotIdx * 31u, 31u);
                std::memcpy(rawCart.data(), board_.cartridge().data() + slotIdx * 31u, 31u);
                memTone = aj2::unpackTone31(rawMem);
                cartTone = aj2::unpackTone31(rawCart);
            }
            size_t ch = 0;
            while (ch < 10u) {
                pn.memory[slotIdx][ch] = aj2::indexToChar(memTone.nameIdx[ch]);
                pn.cart[slotIdx][ch] = aj2::indexToChar(cartTone.nameIdx[ch]);
                ++ch;
            }
            pn.memory[slotIdx][10] = '\0';
            pn.cart[slotIdx][10] = '\0';
            ++slotIdx;
        }
        progNamesBuf_.publish();
    }
    copyCStr(s.activeBankId, activeBankIdBuf_);
    copyCStr(s.activeBankName, activeBankNameBuf_);
    copyCStr(s.activePatchUri, activePatchUriBuf_);
    s.patchDirty = patchDirty_.load(std::memory_order_relaxed);
    s.activeNotes = activeNotes_;
    s.pitchBend = pitchBend_;
    s.modWheel = modWheel_;
    s.aftertouch = aftertouch_;
    s.holdPedal = holdPedal_;
    s.memProtect = board_.memoryProtected();
    s.cartInserted = board_.cartridgeInserted();
    s.cartProtect = board_.cartridgeProtected();
    const auto& analog = useRom ? board_.analog() : standalone_.analog();
    s.hpfStep = analog.hpfStep();
    s.chorusOn = analog.chorusEnabled();
    if (useRom) {
        for (int b = 0; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            for (int v = 0; v < aj2::Aj2Analog::kVoices; ++v)
                s.voices[bi * static_cast<size_t>(aj2::Aj2Analog::kVoices) + static_cast<size_t>(v)] = romBoards_[bi]->analog().voiceTelemetry(v);
        }
        constexpr int kScopeStride = 4;
        const int count = static_cast<int>(s.scope.size());
        const int span = std::min(aj2::Aj2Analog::kScopeSize, count * kScopeStride);
        const int start = (romMixScopePos_ - span + aj2::Aj2Analog::kScopeSize) % aj2::Aj2Analog::kScopeSize;
        for (int i = 0; i < count; ++i)
            s.scope[static_cast<size_t>(i)] = romMixScope_[static_cast<size_t>((start + i * kScopeStride) % aj2::Aj2Analog::kScopeSize)];
    }
    if (!useRom) {
        for (int i = 0; i < aj2::Aj2Analog::kMaxVoices; ++i)
            s.voices[static_cast<size_t>(i)] = analog.voiceTelemetry(i);
        // 4x stride over 1024-sample ring gives ~21 ms window (2-4 full cycles on the side-bay scope).
        analog.copyScopeSamplesStrided(s.scope.data(), static_cast<int>(s.scope.size()), 4);
    }
    s.peakL = demoFrozen_ ? 0.52f : safetyLimiter_.peakL();
    s.peakR = demoFrozen_ ? 0.48f : safetyLimiter_.peakR();
    s.limiterGrDb = safetyLimiter_.gainReductionDb();
    s.clipped = safetyLimiter_.clipped();
    s.cpuLoadPct = demoFrozen_ ? 1.8f : lastCpuPct_;
    copyCStr(s.statusToast, statusToastBuf_);
    s.editGen = editGen_;
    snapPodBuf_.publish();
}

Aj2UiSnapshotPod OpenAlphaJuno2Processor::getUiSnapshot() const noexcept {
    return snapPodBuf_.copyLatest();
}

void OpenAlphaJuno2Processor::syncApvtsFromSnapshotIfNeeded(const Aj2UiSnapshotPod& snap) {
    if (snap.editGen == lastSyncedEditGen_)
        return;
    lastSyncedEditGen_ = snap.editGen;
    suppressApvtsPush_.store(true, std::memory_order_release);
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
        const int uiVal = aj2::sysexToUiValue(i, snap.toneSysex[static_cast<size_t>(i)]);
        setParamPlainUnlocked(apvts, sp.id, static_cast<float>(uiVal));
    }
    setParamPlainUnlocked(apvts, "porta_time", static_cast<float>(snap.portaTime));
    setParamPlainUnlocked(apvts, "mod_sens", static_cast<float>(snap.modSens));
    setParamPlainUnlocked(apvts, "porta_on", snap.portaOn ? 1.0f : 0.0f);
    suppressApvtsPush_.store(false, std::memory_order_release);
}

bool OpenAlphaJuno2Processor::loadRomFromMemory(const uint8_t* data, size_t size, const juce::String& sourceLabel) {
    aj2::RomMatch match;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.loadRom(data, size, &match))
            return false;
        writeMemoryAndCartToBoardLocked();
        board_.reset(true);
        board_.runMs(2100.0);
        auto tapHw = [&](aj2::Button b) {
            board_.setButton(b, true);
            board_.runMs(25.0);
            board_.setButton(b, false);
            board_.runMs(20.0);
        };
        tapHw(aj2::Button::CartridgeGroup);
        tapHw(aj2::Button::Bank1);
        tapHw(aj2::Button::Num1);
        romParamCount_ = 0;
        romParamWaiting_.fill(false);
        romNoteBoard_.fill(-1);
        romNoteSustainedMask_.fill(0);
        boardHeldCount_.fill(0);
        boardSustainedCount_.fill(0);
        boardKeepAwakeSamples_.fill(0);
        boardTailSamples_.fill(0);
        romRrCursor_ = 0;
        romMixScope_.fill(0.0f);
        romMixScopePos_ = 0;
        const auto bootState = board_.saveState();
        const float masterGain = std::clamp(MidiCcMapping::valueForEntry(ccMasterVol_), 0.0f, 1.5f);
        const double pitchScale = (12000000.0 / 134217728.0) * (static_cast<double>(lastMasterTuneUi_) / 440.0);
        for (int b = 1; b < kRomBoards; ++b) {
            const size_t bi = static_cast<size_t>(b);
            romBoards_[bi]->loadRom(data, size);
            romBoards_[bi]->loadState(bootState.data(), bootState.size());
            romBoards_[bi]->setSampleRate(sampleRate_);
            romBoards_[bi]->setMasterVolume(std::min(1.0f, masterGain));
            romBoards_[bi]->analog().setDcoPitchScale(pitchScale);
            romBoards_[bi]->runMs(15.0);
            boardAwake_[bi] = false;
            boardToneDirty_[bi] = false;
            boardCtrlDirty_[bi] = false;
        }
        prevRomParams_ = board_.readEditBufferTone().params;
        prevRomPatchCode_ = board_.currentPatchCode();
        prevRomCart_ = board_.isCartridgeSelected();
        prevRomPorta_ = board_.leds().portamento;
        for (int i = 0; i < aj2::kToneParamCount; ++i)
            lastToneUi_[static_cast<size_t>(i)] = aj2::sysexToUiValue(i, prevRomParams_[static_cast<size_t>(i)]);
        setActiveBankMetaLocked("alan_m", "Alan M Bank A", 0);
        copyCStr(romSourceBuf_, sourceLabel.toRawUTF8());
        ++editGen_;
        progNamesDirty_ = true;
        setToastLocked("Loaded ROM: " + juce::String(match.version));
        refreshSnapshotLocked();
    }
    return true;
}

bool OpenAlphaJuno2Processor::tryLoadZipRom(const juce::File& zipFile) {
    if (!zipFile.existsAsFile() || zipFile.getSize() > kMaxImportBytes)
        return false;
    juce::ZipFile zf(zipFile);
    for (int i = 0; i < zf.getNumEntries(); ++i) {
        const auto* e = zf.getEntry(i);
        if (e == nullptr || e->uncompressedSize != static_cast<int64_t>(aj2::kRomSize))
            continue;
        std::unique_ptr<juce::InputStream> in(zf.createStreamForEntry(i));
        if (in == nullptr)
            continue;
        juce::MemoryBlock mb;
        in->readIntoMemoryBlock(mb, static_cast<std::ptrdiff_t>(aj2::kRomSize));
        if (mb.getSize() == aj2::kRomSize) {
            if (loadRomFromMemory(static_cast<const uint8_t*>(mb.getData()), mb.getSize(),
                                  zipFile.getFileName() + ":" + e->filename)) {
                loadedRomPath_ = zipFile.getFullPathName();
                return true;
            }
        }
    }
    return false;
}

bool OpenAlphaJuno2Processor::loadRomFromFile(const juce::File& file) {
    if (!file.existsAsFile() || file.getSize() > kMaxImportBytes)
        return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".zip")
        return tryLoadZipRom(file);
    if (file.getSize() != static_cast<int64_t>(aj2::kRomSize))
        return false;
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb))
        return false;
    if (!loadRomFromMemory(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), file.getFileName()))
        return false;
    loadedRomPath_ = file.getFullPathName();
    return true;
}

bool OpenAlphaJuno2Processor::tryLoadDirRom(const juce::File& dir) {
    if (!dir.isDirectory())
        return false;
    const auto files = dir.findChildFiles(juce::File::findFiles, false, "*.bin;*.rom;*.zip");
    for (const auto& f : files) {
        const auto lower = f.getFileName().toLowerCase();
        if (f.getFileExtension().equalsIgnoreCase(".zip") && !lower.contains("juno"))
            continue;
        if (loadRomFromFile(f))
            return true;
    }
    return false;
}

bool OpenAlphaJuno2Processor::autoDiscoverAndLoadRoms() {
    if (!autoDiscoverEnabled_)
        return false;
#ifdef OPENAM_AJ2_HAS_EMBEDDED_ROM
    if (Aj2EmbeddedRomData::namedResourceListSize > 0) {
        int sz = 0;
        const char* ptr = Aj2EmbeddedRomData::getNamedResource(Aj2EmbeddedRomData::namedResourceList[0], sz);
        if (ptr != nullptr && sz == static_cast<int>(aj2::kRomSize)) {
            if (loadRomFromMemory(reinterpret_cast<const uint8_t*>(ptr), static_cast<size_t>(sz), "Embedded EPROM"))
                return true;
        }
    }
#endif
    const auto docs = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto binDir = getPluginBinaryDir();
    const juce::File searchDirs[] = {
        docs.getChildFile("Alan Marcero/OpenAM-AlphaJuno2/ROMs"),
        docs.getChildFile("OpenAM-AlphaJuno2/ROMs"),
        docs.getChildFile("OpenAM-AlphaJuno2/roms"),
        home.getChildFile("Downloads"),
        binDir,
        binDir.getChildFile("ROMs"),
        cwd,
        cwd.getChildFile("roms")
    };
    for (const auto& d : searchDirs) {
        if (tryLoadDirRom(d))
            return true;
    }
    return false;
}

bool OpenAlphaJuno2Processor::importSysexBytes(const uint8_t* data, size_t len, const juce::String& label) {
    const auto parsed = aj2::parseSysexStream(data, len);
    if (parsed.tones.empty() && parsed.iprChanges.empty())
        return false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (parsed.tones.size() > 1u) {
            for (size_t i = 0; i < std::min<size_t>(64u, parsed.tones.size()); ++i)
                memoryTones_[i] = parsed.tones[i];
            progNamesDirty_ = true;
            writeMemoryAndCartToBoardLocked();
            applyToneToActiveEngineLocked(parsed.tones[0]);
            setActiveBankMetaLocked("memory", "Memory (M11-M88)", 0);
            setToastLocked("Imported " + juce::String(static_cast<int>(parsed.tones.size())) + " tones from " + label);
            refreshSnapshotLocked();
        }
        if (parsed.tones.size() == 1u) {
            applyToneToActiveEngineLocked(parsed.tones[0]);
            patchDirty_.store(true, std::memory_order_relaxed);
            setToastLocked("Loaded tone: " + juce::String(parsed.tones[0].name()));
            refreshSnapshotLocked();
        }
        if (parsed.tones.empty() && !parsed.iprChanges.empty()) {
            for (const auto& c : parsed.iprChanges)
                standalone_.applyIpr(c.param, c.value);
            if (board_.isRomLoaded()) {
                feedRomParamsLocked(kAllQueuedParams);
                board_.sendMidiMessage(data, len);
                sendExtraRomToneMsgLocked(data, len);
            }
            ++editGen_;
            refreshSnapshotLocked();
        }
    }
    if (parsed.tones.size() > 1u)
        rebuildPatchManagerBanks();
    return true;
}

bool OpenAlphaJuno2Processor::loadSysexFromFile(const juce::File& file) {
    if (!file.existsAsFile() || file.getSize() > kMaxImportBytes)
        return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".zip") {
        juce::ZipFile zf(file);
        for (int i = 0; i < zf.getNumEntries(); ++i) {
            const auto* e = zf.getEntry(i);
            if (e == nullptr || e->uncompressedSize <= 0 || e->uncompressedSize > kMaxImportBytes)
                continue;
            const auto fn = e->filename.toLowerCase();
            if (!fn.endsWith(".syx") && !fn.endsWith(".mid"))
                continue;
            std::unique_ptr<juce::InputStream> in(zf.createStreamForEntry(i));
            if (in == nullptr) continue;
            juce::MemoryBlock mb;
            in->readIntoMemoryBlock(mb, static_cast<std::ptrdiff_t>(e->uncompressedSize));
            if (fn.endsWith(".mid")) {
                const auto syx = aj2::extractSysexFromMidi(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                if (importSysexBytes(syx.data(), syx.size(), e->filename))
                    return true;
                continue;
            }
            if (importSysexBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), e->filename))
                return true;
        }
        return false;
    }
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb))
        return false;
    if (ext == ".mid") {
        const auto syx = aj2::extractSysexFromMidi(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
        return importSysexBytes(syx.data(), syx.size(), file.getFileName());
    }
    return importSysexBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize(), file.getFileName());
}

bool OpenAlphaJuno2Processor::exportCurrentToneSysex(const juce::File& file) {
    aj2::Tone t;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        t = board_.isRomLoaded() ? board_.readEditBufferTone() : standalone_.tone();
    }
    const auto apr = aj2::encodeApr(t, 0, false);
    return file.replaceWithData(apr.data(), apr.size());
}

bool OpenAlphaJuno2Processor::exportCurrentBankSysex(const juce::File& file) {
    std::vector<aj2::Tone> bank;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        readMemoryAndCartFromBoardLocked();
        bank.assign(memoryTones_.begin(), memoryTones_.end());
    }
    const auto bld = aj2::encodeBldBank(bank, 0);
    return file.replaceWithData(bld.data(), bld.size());
}

bool OpenAlphaJuno2Processor::exportNvramBackup(const juce::File& file) {
    std::vector<uint8_t> data;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        writeMemoryAndCartToBoardLocked();
        data = board_.saveNvramOnly();
    }
    return file.replaceWithData(data.data(), data.size());
}

bool OpenAlphaJuno2Processor::importNvramBackup(const juce::File& file) {
    if (!file.existsAsFile() || file.getSize() > 65536)
        return false;
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb))
        return false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (!board_.loadNvramOnly(static_cast<const uint8_t*>(mb.getData()), mb.getSize()))
            return false;
        readMemoryAndCartFromBoardLocked(true);
        writeMemoryAndCartToBoardLocked();
        for (int b = 1; b < kRomBoards; ++b)
            boardToneDirty_[static_cast<size_t>(b)] = true;
        setToastLocked("Restored SRAM + M-64C backup");
        refreshSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    return true;
}

void OpenAlphaJuno2Processor::writeMemoryAndCartToBoardLocked() {
    const std::vector<aj2::Tone> mem(memoryTones_.begin(), memoryTones_.end());
    const std::vector<aj2::Tone> cart(cartTones_.begin(), cartTones_.end());
    for (auto* brd : romBoards_) {
        brd->seedMemoryBank(mem);
        brd->seedCartridgeBank(cart);
    }
}

void OpenAlphaJuno2Processor::readMemoryAndCartFromBoardLocked(bool force) {
    if (!force && !board_.isRomLoaded())
        return;
    for (size_t i = 0; i < 64u; ++i) {
        aj2::PackedTone31 rMem{}, rCart{};
        std::memcpy(rMem.data(), board_.sram().data() + i * 31u, 31u);
        std::memcpy(rCart.data(), board_.cartridge().data() + i * 31u, 31u);
        memoryTones_[i] = aj2::unpackTone31(rMem);
        cartTones_[i] = aj2::unpackTone31(rCart);
    }
    progNamesDirty_ = true;
}

// Lock-free UI forwarding
void OpenAlphaJuno2Processor::pressButton(aj2::Button btn, bool down) { enqueueCmd({ UiCmd::Type::PressBtn, static_cast<int>(btn), down ? 1 : 0, 0.0f }); }
void OpenAlphaJuno2Processor::tapButton(aj2::Button btn) { enqueueCmd({ UiCmd::Type::TapBtn, static_cast<int>(btn), 0, 0.0f }); }
void OpenAlphaJuno2Processor::stepAlphaDial(int detents) { enqueueCmd({ UiCmd::Type::DialStep, detents, 0, 0.0f }); }
void OpenAlphaJuno2Processor::setPitchBend(float bipolar) { enqueueCmd({ UiCmd::Type::PitchBend, 0, 0, bipolar }); }
void OpenAlphaJuno2Processor::setModWheel(float norm01) { enqueueCmd({ UiCmd::Type::ModWheel, 0, 0, norm01 }); }
void OpenAlphaJuno2Processor::setAftertouch(float norm01) { enqueueCmd({ UiCmd::Type::Aftertouch, 0, 0, norm01 }); }
void OpenAlphaJuno2Processor::setHoldPedal(bool down) { enqueueCmd({ UiCmd::Type::HoldPedal, down ? 1 : 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::setPortamentoOn(bool on) { enqueueCmd({ UiCmd::Type::PortaOn, on ? 1 : 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::setMemoryProtect(bool protect) { enqueueCmd({ UiCmd::Type::MemProtect, protect ? 1 : 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::setCartridgeInserted(bool inserted) { enqueueCmd({ UiCmd::Type::CartIns, inserted ? 1 : 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::setCartridgeProtect(bool protect) { enqueueCmd({ UiCmd::Type::CartProt, protect ? 1 : 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::sendPg300Param(uint8_t sysexIdx, uint8_t sysexVal) { enqueueCmd({ UiCmd::Type::Pg300Param, sysexIdx, sysexVal, 0.0f }); }
void OpenAlphaJuno2Processor::sendPg300Manual() { enqueueCmd({ UiCmd::Type::Pg300Manual, 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::sendLocalKey(int midiNote, int velocity) { enqueueCmd({ UiCmd::Type::LocalKey, midiNote, velocity, 0.0f }); }
void OpenAlphaJuno2Processor::triggerAuditionChord(bool down) { enqueueCmd({ UiCmd::Type::Audition, down ? 1 : 0, 0, 0.0f }); }
void OpenAlphaJuno2Processor::allNotesOff() { enqueueCmd({ UiCmd::Type::Panic, 0, 0, 0.0f }); }

void OpenAlphaJuno2Processor::uiBeginParamGesture(const juce::String& id) {
    if (auto* p = apvts.getParameter(id))
        p->beginChangeGesture();
}

void OpenAlphaJuno2Processor::uiEndParamGesture(const juce::String& id) {
    if (auto* p = apvts.getParameter(id))
        p->endChangeGesture();
}

void OpenAlphaJuno2Processor::pushUndoCheckpoint(const char* label) {
    undo_.pushSnapshot(capturePatchStateBlock(), label != nullptr ? label : "edit");
    lastSession_.markDirty();
}

int OpenAlphaJuno2Processor::getCurrentProgram() {
    return currentProgramAtomic_.load(std::memory_order_relaxed);
}

void OpenAlphaJuno2Processor::setCurrentProgram(int index) {
    const int idx = std::clamp(index, 0, 191);
    const int group = idx / 64;
    const int slot = idx % 64;
    const juce::String bankId = (group == 0) ? "preset" : ((group == 1) ? "memory" : "cartridge");
    selectBankAndSlot(bankId, slot);
}

const juce::String OpenAlphaJuno2Processor::getProgramName(int index) {
    const int idx = std::clamp(index, 0, 191);
    const int group = idx / 64;
    const int slot = idx % 64;
    if (group == 0) {
        if (const auto* pre = findBundled(bundledBanks_, "preset"); pre != nullptr && slot < static_cast<int>(pre->tones.size()))
            return juce::String(aj2::formatSlotLabel('P', slot)) + " " + juce::String(pre->tones[static_cast<size_t>(slot)].name()).trim();
    }
    const size_t slotIdx = static_cast<size_t>(slot);
    std::array<char, 11> cachedName{};
    {
        std::lock_guard<std::mutex> lock(progNamesReadMutex_);
        const auto& names = progNamesBuf_.read();
        cachedName = (group == 1) ? names.memory[slotIdx] : names.cart[slotIdx];
    }
    cachedName[10] = '\0';
    const char bankChar = (group == 1) ? 'M' : 'C';
    return juce::String(aj2::formatSlotLabel(bankChar, slot)) + " " + juce::String(cachedName.data()).trim();
}

bool OpenAlphaJuno2Processor::selectBankAndSlot(const juce::String& bankId, int slotIdx) {
    aj2::Tone chosen;
    juce::String bName;
    char prefix = 'P';
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        if (bankId == "memory" && slotIdx >= 0 && slotIdx < 64) {
            chosen = memoryTones_[static_cast<size_t>(slotIdx)];
            bName = "Memory (M11-M88)";
            prefix = 'M';
            standaloneGroup_ = 1;
            found = true;
        }
        if (!found && bankId == "cartridge" && slotIdx >= 0 && slotIdx < 64) {
            chosen = cartTones_[static_cast<size_t>(slotIdx)];
            bName = "M-64C Cartridge";
            prefix = 'C';
            standaloneGroup_ = 2;
            found = true;
        }
        if (!found) {
            if (const auto* bb = findBundled(bundledBanks_, bankId); bb != nullptr && slotIdx >= 0 && slotIdx < static_cast<int>(bb->tones.size())) {
                chosen = bb->tones[static_cast<size_t>(slotIdx)];
                bName = bb->name;
                prefix = (bankId == "preset") ? 'P' : ((bankId == "alan_m") ? 'C' : 'U');
                standaloneGroup_ = (bankId == "alan_m") ? 2 : 0;
                found = true;
            }
        }
        if (!found)
            return false;
        standaloneBank_ = static_cast<uint8_t>((slotIdx / 8) & 7);
        standaloneNum_ = static_cast<uint8_t>(slotIdx & 7);
        standalone_.setDisplaySlot(prefix, slotIdx % 64);
        setActiveBankMetaLocked(bankId.toRawUTF8(), bName.toRawUTF8(), slotIdx);
        bool romTapCartForAlanM = false;
        if (board_.isRomLoaded() && bankId == "alan_m" && board_.cartridgeInserted() && slotIdx >= 0 && slotIdx < 64) {
            const auto expected = aj2::packTone31(chosen);
            romTapCartForAlanM = (std::memcmp(board_.cartridge().data() + static_cast<size_t>(slotIdx) * 31u,
                                              expected.data(), 31u) == 0);
        }
        const bool useRomButtons = board_.isRomLoaded()
            && (bankId == "preset" || bankId == "memory" || bankId == "cartridge" || romTapCartForAlanM);
        if (useRomButtons) {
            auto tapHw = [&](aj2::Button b) {
                board_.setButton(b, true);
                board_.runMs(25.0);
                board_.setButton(b, false);
                board_.runMs(20.0);
            };
            const aj2::Button grpBtn = (bankId == "preset") ? aj2::Button::PresetGroup
                : ((bankId == "memory") ? aj2::Button::MemoryGroup : aj2::Button::CartridgeGroup);
            tapHw(grpBtn);
            tapHw(static_cast<aj2::Button>(static_cast<int>(aj2::Button::Bank1) + static_cast<int>(standaloneBank_)));
            tapHw(static_cast<aj2::Button>(static_cast<int>(aj2::Button::Num1) + static_cast<int>(standaloneNum_)));
            const auto romTone = board_.readEditBufferTone();
            prevRomParams_ = romTone.params;
            prevRomPatchCode_ = board_.currentPatchCode();
            prevRomCart_ = board_.isCartridgeSelected();
            for (int b = 1; b < kRomBoards; ++b) {
                const size_t bi = static_cast<size_t>(b);
                if (!boardAwake_[bi]) {
                    boardToneDirty_[bi] = true;
                    continue;
                }
                const auto apr = aj2::encodeApr(romTone, romBoards_[bi]->midiChannel(), true);
                romBoards_[bi]->sendMidiMessage(apr.data(), apr.size());
                romBoards_[bi]->runMs(60.0);
            }
            syncLastToneUiLocked(romTone);
            standalone_.setTone(chosen);
            ++editGen_;
        }
        if (!useRomButtons) {
            applyToneToActiveEngineLocked(chosen);
            if (board_.isRomLoaded()) {
                board_.runMs(60.0);
                for (int b = 1; b < kRomBoards; ++b) {
                    if (boardAwake_[static_cast<size_t>(b)])
                        romBoards_[static_cast<size_t>(b)]->runMs(60.0);
                }
                prevRomPatchCode_ = board_.currentPatchCode();
                prevRomCart_ = board_.isCartridgeSelected();
            }
        }
        patchDirty_.store(false, std::memory_order_relaxed);
        refreshSnapshotLocked();
    }
    const auto snap = getUiSnapshot();
    syncApvtsFromSnapshotIfNeeded(snap);
    patchManager_.recordRecent(snap.activePatchUri);
    lastSavedBlock_ = capturePatchStateBlock();
    undo_.pushSnapshot(lastSavedBlock_, "program");
    lastSession_.markDirty();
    return true;
}

void OpenAlphaJuno2Processor::stepPatch(int delta) {
    const auto snap = getUiSnapshot();
    const juce::String curBank(snap.activeBankId);
    int curSlot = 0;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        curSlot = activeBankSlot_;
    }
    const auto& banks = patchManager_.banks();
    for (const auto& b : banks) {
        if (b.id != curBank || b.patches.empty())
            continue;
        const int n = static_cast<int>(b.patches.size());
        const int nxt = ((curSlot + delta) % n + n) % n;
        loadPatchRecord(b.patches[static_cast<size_t>(nxt)]);
        return;
    }
}

void OpenAlphaJuno2Processor::setDemoSnapshotState(bool frozen) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    demoFrozen_ = frozen;
    if (frozen) {
        statusToastBuf_[0] = '\0';
        toastBlocksRemaining_ = 0;
    }
    refreshSnapshotLocked();
}

void OpenAlphaJuno2Processor::setDemoActiveNotes(const std::vector<int>& notes) {
    std::lock_guard<std::mutex> lock(boardMutex_);
    activeNotes_.fill(false);
    for (int n : notes) {
        if (n >= 0 && n < 128)
            activeNotes_[static_cast<size_t>(n)] = true;
    }
    refreshSnapshotLocked();
}

suite::HardwareRomInfo OpenAlphaJuno2Processor::buildHardwareRomInfo() const {
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "Alpha Juno-2 16 KB EPROM (27C128): v2.5U (CRC32 13B9E68E), v2.4 (BFEDDA17), or v2.5 OLED mod (1BCA5BC6)";
    std::lock_guard<std::mutex> lock(boardMutex_);
    if (board_.isRomLoaded()) {
        const auto& m = board_.romInfo();
        info.loadedPath = loadedRomPath_.isNotEmpty() ? loadedRomPath_ : juce::String(romSourceBuf_);
        info.sha256 = m.sha256;
        info.crc32Hex = juce::String::formatted("%08X", m.crc32);
        info.firmwareRevision = m.version;
        info.dspTelemetry = juce::String::formatted("8032 @ 12 MHz | illegal=%llu | CPU %.1f%%",
                                                    static_cast<unsigned long long>(board_.cpu().illegalCount()), lastCpuPct_);
        return info;
    }
    info.firmwareRevision = "Zero-ROM Standalone Engine (no EPROM loaded)";
    info.dspTelemetry = juce::String::formatted("MB87123 + IR3R05 + Dual MN3009 | CPU %.1f%%", lastCpuPct_);
    return info;
}

void OpenAlphaJuno2Processor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    rtSettings_.publish(extSettings_.rt);
    const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
    safetyLimiter_.setMode(mode);
    safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
    setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    setParamPlainUnlocked(apvts, "master_tune", static_cast<float>(std::clamp(extSettings_.rt.masterTuneA4Hz, 430.0, 454.0)));
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        standalone_.setMasterTuneHz(extSettings_.rt.masterTuneA4Hz);
        refreshSnapshotLocked();
    }
    lastSession_.markDirty();
}

void OpenAlphaJuno2Processor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;
    int bankOrder = 0;
    auto addList = [&](const juce::String& id, const juce::String& name, suite::BankKind kind, bool ro,
                       char prefix, const std::vector<aj2::Tone>& tones) {
        suite::BankRecord br;
        br.id = id;
        br.name = name;
        br.kind = kind;
        br.readOnly = ro;
        br.originalIndex = bankOrder;
        for (size_t i = 0; i < tones.size(); ++i) {
            suite::PatchRecord rec;
            rec.uri = id + "::" + juce::String::formatted("%03d", static_cast<int>(i) + 1);
            rec.bankId = id;
            rec.bankIndex = bankOrder;
            rec.slotIndex = static_cast<int>(i);
            const auto rawNm = juce::String(tones[i].name()).trim();
            const auto cleanNm = rawNm.isEmpty() ? juce::String("INIT TONE") : rawNm;
            rec.name = (tones.size() == 64u)
                ? (juce::String(aj2::formatSlotLabel(prefix, static_cast<int>(i))) + " " + cleanNm)
                : (juce::String::formatted("%03d ", static_cast<int>(i) + 1) + cleanNm);
            rec.nativeCategory = inferCategory(cleanNm);
            rec.stdCategory = suite::mapNativeCategoryToStandard(rec.nativeCategory, cleanNm);
            rec.readOnly = ro;
            rec.contentHash = toneHash64(tones[i]);
            br.patches.push_back(std::move(rec));
        }
        ++bankOrder;
        banks.push_back(std::move(br));
    };

    if (const auto* am = findBundled(bundledBanks_, "alan_m"))
        addList("alan_m", am->name, suite::BankKind::Factory, true, 'C', am->tones);
    if (const auto* pre = findBundled(bundledBanks_, "preset"))
        addList("preset", pre->name, suite::BankKind::Factory, true, 'P', pre->tones);
    addList("memory", "Memory (M11-M88)", suite::BankKind::Factory, false, 'M',
            { memoryTones_.begin(), memoryTones_.end() });
    addList("cartridge", "M-64C Cartridge", suite::BankKind::Cartridge, false, 'C',
            { cartTones_.begin(), cartTones_.end() });
    for (const auto& bb : bundledBanks_) {
        if (bb.id == "alan_m" || bb.id == "preset" || bb.id == "memory")
            continue;
        addList(bb.id, bb.name, suite::BankKind::Factory, true, 'F', bb.tones);
    }

    const auto zipCache = patchManager_.zipCacheDirectory();
    auto addFilesBank = [&](const juce::String& id, const juce::String& name, const juce::File& folder,
                            const std::vector<juce::File>& files, bool readOnly) {
        suite::BankRecord br;
        br.id = id;
        br.name = name;
        br.kind = suite::BankKind::User;
        br.readOnly = readOnly;
        br.originalIndex = bankOrder;
        br.folderPath = folder;
        int slot = 0;
        for (const auto& f : files) {
            suite::PatchRecord rec;
            rec.uri = f.getFullPathName();
            rec.bankId = id;
            rec.bankIndex = bankOrder;
            rec.slotIndex = slot++;
            rec.name = f.getFileNameWithoutExtension();
            rec.stdCategory = "Init/Other";
            rec.readOnly = readOnly;
            rec.sourceFile = f;
            br.patches.push_back(std::move(rec));
        }
        ++bankOrder;
        banks.push_back(std::move(br));
    };
    auto addFolder = [&](const juce::String& id, const juce::String& name, const juce::File& folder,
                         bool readOnly = false, bool recursive = true) {
        const auto files = suite::PatchBankManager::collectPatchFiles(folder, ".syx;.mid", zipCache, recursive);
        addFilesBank(id, name, folder, files, readOnly);
    };

    if (userBanksRoot_.isDirectory()) {
        const auto defDir = userBanksRoot_.getChildFile("user_default");
        if (defDir.isDirectory())
            addFolder("user_default", "User Bank", defDir);
        const auto rootFiles = suite::PatchBankManager::collectPatchFiles(userBanksRoot_, ".syx;.mid", zipCache, false);
        if (!rootFiles.empty())
            addFilesBank("user_root", "UserBanks Root", userBanksRoot_, rootFiles, false);
        for (const auto& sub : userBanksRoot_.findChildFiles(juce::File::findDirectories, false)) {
            if (sub.getFileName() == "user_default") continue;
            addFolder(sub.getFileName(), sub.getFileName().replaceCharacter('_', ' '), sub);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled) continue;
        const juce::File target(src.path);
        if (!target.exists()) continue;
        addFolder("ext_" + src.id, target.getFileNameWithoutExtension(), target, true, true);
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAlphaJuno2Processor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.sourceFile.existsAsFile()) {
        if (!loadSysexFromFile(rec.sourceFile))
            return false;
        std::lock_guard<std::mutex> lock(boardMutex_);
        setActiveBankMetaLocked(rec.bankId.toRawUTF8(), rec.bankId.toRawUTF8(), rec.slotIndex, rec.uri.toRawUTF8());
        refreshSnapshotLocked();
        return true;
    }
    return selectBankAndSlot(rec.bankId, rec.slotIndex);
}

bool OpenAlphaJuno2Processor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& /*category*/,
                                                         const juce::String& bankId) {
    const auto safeName = juce::File::createLegalFileName(name.trim().isEmpty() ? "Untitled" : name.trim());
    const auto dir = userBanksRoot_.getChildFile(bankId.isEmpty() ? "user_default" : bankId);
    dir.createDirectory();
    aj2::Tone t;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        t = board_.isRomLoaded() ? board_.readEditBufferTone() : standalone_.tone();
        t.setName(safeName.toStdString());
    }
    const auto apr = aj2::encodeApr(t, 0, false);
    const auto out = dir.getChildFile(safeName + ".syx");
    if (!out.replaceWithData(apr.data(), apr.size()))
        return false;
    patchDirty_.store(false, std::memory_order_relaxed);
    rebuildPatchManagerBanks();
    return true;
}

void OpenAlphaJuno2Processor::revertToSavedPatch() {
    applyPatchStateBlock(lastSavedBlock_, false);
    patchDirty_.store(false, std::memory_order_relaxed);
}

void OpenAlphaJuno2Processor::initPatch() {
    aj2::Tone init;
    init.setName("Init Tone ");
    init.params[aj2::kDcoRange] = 1;
    init.params[aj2::kDcoSaw] = 1;
    init.params[aj2::kDcoPulse] = 0;
    init.params[aj2::kDcoSubLevel] = 0;
    init.params[aj2::kDcoNoiseLevel] = 0;
    init.params[aj2::kHpfFreq] = 1;
    init.params[aj2::kVcfFreq] = 108;
    init.params[aj2::kVcfRes] = 0;
    init.params[aj2::kVcfEnv] = 0;
    init.params[aj2::kVcaLevel] = 100;
    init.params[aj2::kVcaEnvMode] = 0;
    init.params[aj2::kChorusOn] = 0;
    init.params[aj2::kEnvT1] = 0;
    init.params[aj2::kEnvL1] = 127;
    init.params[aj2::kEnvT2] = 20;
    init.params[aj2::kEnvL2] = 110;
    init.params[aj2::kEnvT3] = 20;
    init.params[aj2::kEnvL3] = 100;
    init.params[aj2::kEnvT4] = 24;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        applyToneToActiveEngineLocked(init);
        patchDirty_.store(true, std::memory_order_relaxed);
        refreshSnapshotLocked();
    }
    syncApvtsFromSnapshotIfNeeded(getUiSnapshot());
    pushUndoCheckpoint("init");
}

void OpenAlphaJuno2Processor::mutateCurrentPatch(float amount) {
    juce::Random rng;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        aj2::Tone t = board_.isRomLoaded() ? board_.readEditBufferTone() : standalone_.tone();
        for (int i = 0; i < aj2::kToneParamCount; ++i) {
            const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
            if (midiCc_.isLocked(sp.id)) continue;
            const int cur = aj2::sysexToUiValue(i, t.params[static_cast<size_t>(i)]);
            const int delta = juce::roundToInt((rng.nextFloat() * 2.0f - 1.0f) * amount * static_cast<float>(sp.uiMax));
            t.params[static_cast<size_t>(i)] = aj2::uiToSysexValue(i, std::clamp(cur + delta, 0, static_cast<int>(sp.uiMax)));
        }
        applyToneToActiveEngineLocked(t);
        patchDirty_.store(true, std::memory_order_relaxed);
        refreshSnapshotLocked();
    }
    syncApvtsFromSnapshotIfNeeded(getUiSnapshot());
    pushUndoCheckpoint("mutate");
}

void OpenAlphaJuno2Processor::copyPatchToClipboard() {
    clipboardBlock_ = capturePatchStateBlock();
}

bool OpenAlphaJuno2Processor::pastePatchFromClipboard() {
    if (clipboardBlock_.getSize() == 0)
        return false;
    applyPatchStateBlock(clipboardBlock_, true);
    pushUndoCheckpoint("paste");
    return true;
}

bool OpenAlphaJuno2Processor::importPatchFile(const juce::File& file) {
    return loadSysexFromFile(file);
}

bool OpenAlphaJuno2Processor::exportPatchPackZip(const juce::File& destZip) {
    std::vector<aj2::Tone> bank;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        bank.assign(memoryTones_.begin(), memoryTones_.end());
    }
    const auto bld = aj2::encodeBldBank(bank, 0);
    juce::ZipFile::Builder builder;
    builder.addEntry(new juce::MemoryInputStream(bld.data(), bld.size(), true), 9, "aj2_memory_bank.syx", juce::Time::getCurrentTime());
    juce::FileOutputStream out(destZip);
    if (!out.openedOk())
        return false;
    out.setPosition(0);
    out.truncate();
    return builder.writeToStream(out, nullptr);
}

bool OpenAlphaJuno2Processor::createUserPatchBank(const juce::String& name) {
    const auto id = juce::File::createLegalFileName(name.trim()).replaceCharacter(' ', '_');
    if (id.isEmpty()) return false;
    userBanksRoot_.getChildFile(id).createDirectory();
    rebuildPatchManagerBanks();
    return true;
}

bool OpenAlphaJuno2Processor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto src = userBanksRoot_.getChildFile(bankId);
    const auto dst = userBanksRoot_.getChildFile(juce::File::createLegalFileName(newName.trim()).replaceCharacter(' ', '_'));
    if (!src.isDirectory() || dst.exists()) return false;
    const bool ok = src.moveFileTo(dst);
    rebuildPatchManagerBanks();
    return ok;
}

bool OpenAlphaJuno2Processor::duplicateUserPatchBank(const juce::String& bankId) {
    const auto src = userBanksRoot_.getChildFile(bankId);
    if (!src.isDirectory()) return false;
    const auto dst = userBanksRoot_.getChildFile(bankId + "_copy");
    const bool ok = src.copyDirectoryTo(dst);
    rebuildPatchManagerBanks();
    return ok;
}

bool OpenAlphaJuno2Processor::deleteUserPatchBank(const juce::String& bankId) {
    const auto src = userBanksRoot_.getChildFile(bankId);
    if (!src.isDirectory()) return false;
    const bool ok = src.deleteRecursively();
    rebuildPatchManagerBanks();
    return ok;
}

juce::MemoryBlock OpenAlphaJuno2Processor::capturePatchStateBlock() {
    aj2::Tone t;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        t = board_.isRomLoaded() ? board_.readEditBufferTone() : standalone_.tone();
    }
    const auto apr = aj2::encodeApr(t, 0, true);
    return juce::MemoryBlock(apr.data(), apr.size());
}

void OpenAlphaJuno2Processor::applyPatchStateBlock(const juce::MemoryBlock& mb, bool preserveLocked) {
    const auto parsed = aj2::parseSysexStream(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (parsed.tones.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        aj2::Tone next = parsed.tones[0];
        if (preserveLocked) {
            const aj2::Tone cur = board_.isRomLoaded() ? board_.readEditBufferTone() : standalone_.tone();
            for (int i = 0; i < aj2::kToneParamCount; ++i) {
                if (midiCc_.isLocked(aj2::kParamSpecs[static_cast<size_t>(i)].id))
                    next.params[static_cast<size_t>(i)] = cur.params[static_cast<size_t>(i)];
            }
        }
        applyToneToActiveEngineLocked(next);
        refreshSnapshotLocked();
    }
    syncApvtsFromSnapshotIfNeeded(getUiSnapshot());
}

bool OpenAlphaJuno2Processor::performUndo() {
    juce::MemoryBlock mb;
    if (!undo_.undo(mb))
        return false;
    applyPatchStateBlock(mb, false);
    return true;
}

bool OpenAlphaJuno2Processor::performRedo() {
    juce::MemoryBlock mb;
    if (!undo_.redo(mb))
        return false;
    applyPatchStateBlock(mb, false);
    return true;
}

bool OpenAlphaJuno2Processor::canUndo() const { return undo_.canUndo(); }
bool OpenAlphaJuno2Processor::canRedo() const { return undo_.canRedo(); }

void OpenAlphaJuno2Processor::selectAbSlot(int slot) {
    abSlots_.selectSlot(slot, [this]() { return capturePatchStateBlock(); },
                        [this](const juce::MemoryBlock& mb) { applyPatchStateBlock(mb, false); });
}

void OpenAlphaJuno2Processor::copyActiveAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchStateBlock(); });
}

juce::File OpenAlphaJuno2Processor::renderPreviewWav() {
    // Isolated offline engine instance: never mutates or locks live board_/standalone_ during rendering.
    const auto snap = getUiSnapshot();
    aj2::Tone tone;
    tone.params = snap.toneSysex;
    tone.nameIdx = snap.toneNameIdx;

    aj2::Aj2StandaloneEngine offline;
    constexpr double kSr = 48000.0;
    constexpr int kTotal = static_cast<int>(kSr * 2.0);
    constexpr int kRelease = static_cast<int>(kSr * 1.4);
    offline.setSampleRate(kSr);
    offline.setTone(tone);
    offline.setMasterVolume(0.85f);

    juce::AudioBuffer<float> buf(2, kTotal);
    offline.noteOn(48, 104);
    offline.noteOn(55, 100);
    offline.noteOn(60, 108);
    offline.noteOn(64, 104);
    for (int i = 0; i < kTotal; ++i) {
        if (i == kRelease) offline.allNotesOff();
        float l = 0.0f, r = 0.0f;
        offline.renderSample(l, r);
        buf.setSample(0, i, l);
        buf.setSample(1, i, r);
    }

    const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getChildFile("OpenAM-AlphaJuno2-preview.wav");
    tmp.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(tmp);
    if (auto* fs = dynamic_cast<juce::FileOutputStream*>(stream.get()); fs != nullptr && fs->openedOk()) {
        const auto opts = juce::AudioFormatWriterOptions()
                              .withSampleRate(kSr)
                              .withNumChannels(2)
                              .withBitsPerSample(16);
        if (auto writer = wav.createWriterFor(stream, opts))
            writer->writeFromAudioSampleBuffer(buf, 0, kTotal);
    }
    return tmp;
}

void OpenAlphaJuno2Processor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts.copyState();
    midiCc_.writeState(state);
    auto xml = std::make_unique<juce::XmlElement>("OpenAMAlphaJuno2");
    xml->setAttribute("version", 1);

    std::vector<uint8_t> nvram(8u + aj2::Aj2Board::kSramSize + aj2::Aj2Board::kCartSize);
    std::array<aj2::Tone, 64> memSnap{};
    std::array<aj2::Tone, 64> cartSnap{};
    char bankIdSnap[48]{};
    int bankSlotSnap = 0;
    bool romLoaded = false;
    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        copyCStr(bankIdSnap, activeBankIdBuf_);
        bankSlotSnap = activeBankSlot_;
        romLoaded = board_.isRomLoaded();
        board_.saveNvramToBuffer(nvram.data());
        if (!romLoaded) {
            memSnap = memoryTones_;
            cartSnap = cartTones_;
        }
    }
    if (!romLoaded) {
        size_t idx = 0;
        while (idx < 64u) {
            const auto recMem = aj2::packTone31(memSnap[idx]);
            const auto recCart = aj2::packTone31(cartSnap[idx]);
            std::memcpy(nvram.data() + 8u + idx * 31u, recMem.data(), 31u);
            std::memcpy(nvram.data() + 8u + aj2::Aj2Board::kSramSize + idx * 31u, recCart.data(), 31u);
            ++idx;
        }
    }

    xml->setAttribute("activeBankId", juce::String(bankIdSnap));
    xml->setAttribute("activeBankSlot", bankSlotSnap);
    xml->setAttribute("savedEditorW", savedEditorW_.load(std::memory_order_relaxed));
    xml->setAttribute("savedEditorH", savedEditorH_.load(std::memory_order_relaxed));
    if (auto apvtsXml = state.createXml())
        xml->addChildElement(apvtsXml.release());
    if (auto extXml = extSettings_.toXml())
        xml->addChildElement(extXml.release());
    xml->setAttribute("nvramB64", juce::Base64::toBase64(nvram.data(), nvram.size()));
    copyXmlToBinary(*xml, destData);
}

void OpenAlphaJuno2Processor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState())
        return;
    std::optional<suite::LastSessionState::ScopedSuppression> suppress(lastSession_.suppressMarkingDirty());
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (xml == nullptr || !xml->hasTagName("OpenAMAlphaJuno2"))
        return;

    savedEditorW_.store(xml->getIntAttribute("savedEditorW", 0), std::memory_order_relaxed);
    savedEditorH_.store(xml->getIntAttribute("savedEditorH", 0), std::memory_order_relaxed);
    const juce::String restoredBankId = xml->getStringAttribute("activeBankId", "preset");
    const int restoredSlot = std::max(0, xml->getIntAttribute("activeBankSlot", 0));

    if (auto* extXml = xml->getChildByName("OpenAMExtendedSettings")) {
        extSettings_.fromXml(extXml);
        rtSettings_.publish(extSettings_.rt);
        const auto mode = suite::SafetyLimiter::effectiveMode(extSettings_.rt.limiterMode, extSettings_.rt.zeroLatencyMode);
        safetyLimiter_.setMode(mode);
        safetyLimiter_.setCeilingDb(extSettings_.rt.limiterCeilingDb);
        setLatencySamples(suite::SafetyLimiter::latencyForMode(mode));
    }

    const auto b64 = xml->getStringAttribute("nvramB64");
    if (b64.isNotEmpty()) {
        juce::MemoryOutputStream mos;
        if (juce::Base64::convertFromBase64(mos, b64)) {
            std::lock_guard<std::mutex> lock(boardMutex_);
            if (board_.loadNvramOnly(static_cast<const uint8_t*>(mos.getData()), mos.getDataSize())) {
                readMemoryAndCartFromBoardLocked(true);
                writeMemoryAndCartToBoardLocked();
            }
        }
    }

    const auto* apvtsXml = xml->getChildByName(apvts.state.getType());
    if (apvtsXml != nullptr) {
        const auto tree = juce::ValueTree::fromXml(*apvtsXml);
        if (tree.isValid()) {
            apvts.replaceState(tree);
            // replaceState keeps a raw host value, such as 0.6, in a bool parameter.
            for (auto* p : getParameters())
                if (auto* b = dynamic_cast<juce::AudioParameterBool*>(p)) p->setValue(b->get() ? 1.0f : 0.0f);
            midiCc_.restoreState(tree);
        }
    }
    suite::resetMissingUnisonParams(apvts, apvtsXml);

    {
        std::lock_guard<std::mutex> lock(boardMutex_);
        char prefix = 'P';
        juce::String bName = "Factory Preset (P11-P88)";
        standaloneGroup_ = 0;
        aj2::Tone restoredTone = standalone_.tone();
        if (const auto* bb = findBundled(bundledBanks_, restoredBankId)) {
            prefix = (restoredBankId == "preset") ? 'P' : ((restoredBankId == "alan_m") ? 'C' : 'U');
            bName = bb->name;
            standaloneGroup_ = (restoredBankId == "alan_m") ? 2 : 0;
            if (restoredSlot < static_cast<int>(bb->tones.size()))
                restoredTone = bb->tones[static_cast<size_t>(restoredSlot)];
        }
        if (restoredBankId == "memory") {
            prefix = 'M';
            bName = "Memory (M11-M88)";
            standaloneGroup_ = 1;
            if (restoredSlot < 64)
                restoredTone = memoryTones_[static_cast<size_t>(restoredSlot)];
        }
        if (restoredBankId == "cartridge") {
            prefix = 'C';
            bName = "M-64C Cartridge";
            standaloneGroup_ = 2;
            if (restoredSlot < 64)
                restoredTone = cartTones_[static_cast<size_t>(restoredSlot)];
        }
        for (int i = 0; i < aj2::kToneParamCount; ++i) {
            const int uiVal = juce::roundToInt(midiCc_.valueFor(aj2::kParamSpecs[static_cast<size_t>(i)].id));
            restoredTone.params[static_cast<size_t>(i)] = aj2::uiToSysexValue(i, uiVal);
        }
        standaloneBank_ = static_cast<uint8_t>((restoredSlot / 8) & 7);
        standaloneNum_ = static_cast<uint8_t>(restoredSlot & 7);
        setActiveBankMetaLocked(restoredBankId.toRawUTF8(), bName.toRawUTF8(), restoredSlot);
        standalone_.setDisplaySlot(prefix, restoredSlot % 64);
        standalone_.setMasterTuneHz(extSettings_.rt.masterTuneA4Hz);
        applyToneToActiveEngineLocked(restoredTone);
        if (board_.isRomLoaded()) {
            board_.runMs(40.0);
            for (int b = 1; b < kRomBoards; ++b) {
                if (boardAwake_[static_cast<size_t>(b)])
                    romBoards_[static_cast<size_t>(b)]->runMs(40.0);
            }
            prevRomParams_ = board_.readEditBufferTone().params;
            prevRomPatchCode_ = board_.currentPatchCode();
            prevRomCart_ = board_.isCartridgeSelected();
            prevRomPorta_ = board_.leds().portamento;
        }
        syncApvtsToEngineLocked();
        patchDirty_.store(false, std::memory_order_relaxed);
        refreshSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    suppress.reset();
    lastSession_.onExternalStateRestored();
}

juce::AudioProcessorEditor* OpenAlphaJuno2Processor::createEditor() {
    return new OpenAlphaJuno2Editor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAlphaJuno2Processor();
}
