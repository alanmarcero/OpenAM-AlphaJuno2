// SPDX-License-Identifier: MPL-2.0
#include "ui/Pg300Panel.h"
#include <algorithm>
#include <cmath>

namespace aj2_ui {

namespace {
// On the real PG-300 (pg300_rvb.jpg), RANGE (4' top..32' bot) and ENV MODE (NORM/ENV top..DYN bot)
// map value 0 to the top of the slide pot and value 3 to the bottom.
bool isInvertedPg300Slider(int sysexIdx) noexcept {
    return sysexIdx == aj2::kDcoRange || sysexIdx == aj2::kDcoEnvMode
        || sysexIdx == aj2::kVcfEnvMode || sysexIdx == aj2::kVcaEnvMode;
}
} // namespace

Pg300Panel::Pg300Panel(OpenAlphaJuno2Processor& proc, const Aj2Look& look)
    : proc_(proc), look_(look) {
    setOpaque(false);
    setTitle("PG-300 Programmer and Studio Telemetry Deck");

    // 36 PG-300 slide potentiometers (25 full-travel 100KB + 11 shorter stepped 50KB).
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
        Aj2Control::Kind kind = Aj2Control::Kind::FullSlider;
        int steps = 0;
        if (i == aj2::kChorusOn) {
            kind = Aj2Control::Kind::TwoPosSlider;
            steps = 2;
        }
        if (sp.isStepped50k && i != aj2::kChorusOn) {
            kind = Aj2Control::Kind::SteppedSlider;
            steps = static_cast<int>(sp.uiMax) + 1;
        }
        const float rawNorm = (sp.uiMax > 0) ? (static_cast<float>(sp.defaultUi) / static_cast<float>(sp.uiMax)) : 0.0f;
        const float defNorm = isInvertedPg300Slider(i) ? (1.0f - rawNorm) : rawNorm;
        auto* ctrl = new Aj2Control(look_, sp.id, sp.shortLabel, kind, defNorm, steps);
        ctrl->setDotLeft(false);
        ctrl->setSlotInsets(10.0f, 10.0f, 3.8f);
        ctrl->setTickCount(steps >= 2 ? steps : 11);
        ownedControls_.add(ctrl);
        toneControls_[static_cast<size_t>(i)] = ctrl;
        allControls_.push_back(ctrl);
        wireToneControl(ctrl, i);
        addAndMakeVisible(ctrl);
    }

    // Authentic single MANUAL tact pushbutton (SKHHAD039A) on bottom-right of PG-300.
    manualBtn_.setTitle("PG-300 Manual");
    manualBtn_.setTooltip("Send current PG-300 slider snapshot (APR SysEx) to the synthesizer");
    manualBtn_.onCustomPaint = [this](juce::Graphics& g, juce::Rectangle<float> r, bool over, bool down) {
        look_.drawCheekButton(g, r.reduced(1.5f), "", "", down, over);
    };
    manualBtn_.onClick = [this]() { proc_.sendPg300Manual(); };
    addAndMakeVisible(manualBtn_);

    // Studio Side Bay controls (real JU-2 rear-panel switches & performance controls).
    auto styleBayBtn = [this](SafeHwButton& b, const juce::String& tip) {
        b.setTooltip(tip);
        b.setWantsKeyboardFocus(false);
        b.setColour(juce::TextButton::buttonColourId, Palette::kBayCard);
        b.setColour(juce::TextButton::textColourOffId, Palette::kTopBarInk);
        addAndMakeVisible(b);
    };
    styleBayBtn(auditionBtn_, "Play a C-major audition chord (C3-G3-C4-E4)");
    auditionBtn_.onStateChange = [this]() {
        const bool down = auditionBtn_.isDown();
        if (down == auditionHeld_) return;
        auditionHeld_ = down;
        proc_.triggerAuditionChord(down);
    };
    styleBayBtn(cartInsBtn_, "Insert or eject the virtual M-64C 2 KB cartridge (rear panel)");
    cartInsBtn_.onClick = [this]() { proc_.setCartridgeInserted(!lastSnap_.cartInserted); };
    styleBayBtn(cartProtBtn_, "Toggle M-64C cartridge write-protect switch");
    cartProtBtn_.onClick = [this]() { proc_.setCartridgeProtect(!lastSnap_.cartProtect); };
    styleBayBtn(memProtBtn_, "Toggle JU-2 rear-panel MEMORY PROTECT switch");
    memProtBtn_.onClick = [this]() { proc_.setMemoryProtect(!lastSnap_.memProtect); };
    styleBayBtn(portaBtn_, "Toggle portamento on/off");
    portaBtn_.onClick = [this]() {
        if (auto* p = proc_.apvts.getParameter("porta_on")) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(lastSnap_.portaOn ? 0.0f : 1.0f);
            p->endChangeGesture();
        }
        proc_.setPortamentoOn(!lastSnap_.portaOn);
    };
    portaBtn_.onMenu = [this](const juce::MouseEvent& e) {
        if (onParamContextMenu) onParamContextMenu("porta_on", portaBtn_, e);
    };
    styleBayBtn(initBtn_, "Initialize edit buffer to a clean sawtooth tone");
    initBtn_.onClick = [this]() { proc_.initPatch(); };

    modSensCtrl_ = new Aj2Control(look_, "mod_sens", "MOD SENS", Aj2Control::Kind::FullSlider, 32.0f / 127.0f, 0);
    modSensCtrl_->setTooltip("Modulation Sensitivity (0..127) — Controls LFO vibrato depth from Modulation; double-click to reset; right-click or Alt-click for Lock / CC / Value");
    modSensCtrl_->setSlotInsets(8.0f, 8.0f, 3.8f);
    modSensCtrl_->setTickCount(9);
    ownedControls_.add(modSensCtrl_);
    allControls_.push_back(modSensCtrl_);
    wirePerfControl(modSensCtrl_, "mod_sens", 127);
    addAndMakeVisible(modSensCtrl_);

    portaTimeCtrl_ = new Aj2Control(look_, "porta_time", "PORTA TIME", Aj2Control::Kind::FullSlider, 20.0f / 127.0f, 0);
    portaTimeCtrl_->setTooltip("Portamento Time (0..127) — Pitch glide rate when Portamento is active; double-click to reset; right-click or Alt-click for Lock / CC / Value");
    portaTimeCtrl_->setSlotInsets(8.0f, 8.0f, 3.8f);
    portaTimeCtrl_->setTickCount(9);
    ownedControls_.add(portaTimeCtrl_);
    allControls_.push_back(portaTimeCtrl_);
    wirePerfControl(portaTimeCtrl_, "porta_time", 127);
    addAndMakeVisible(portaTimeCtrl_);

    // Define exact 3-row PG-300 slot coordinates (verified against pg300_rvb.jpg).
    const float ox = static_cast<float>(pgRect_.getX());
    const float oy = static_cast<float>(pgRect_.getY());
    auto setSlot = [&](int sx, float cxRel, float yTopRel, float yBotRel,
                       const char* l1, const char* l2 = "", bool show0510 = false) {
        slots_[static_cast<size_t>(sx)] = { sx, ox + cxRel, oy + yTopRel, oy + yBotRel, l1, l2, show0510 };
    };

    // Row 1 (LFO + DCO upper): box y = 46..188, sliders y = 80..170
    setSlot(aj2::kLfoRate,    46.0f, 80.0f, 170.0f, "RATE", "", true);
    setSlot(aj2::kLfoDelay,   75.0f, 80.0f, 170.0f, "DELAY");

    setSlot(aj2::kDcoRange,  116.0f, 80.0f, 170.0f, "RANGE");
    setSlot(aj2::kDcoLfo,    149.0f, 80.0f, 170.0f, "LFO", "", true);
    setSlot(aj2::kDcoEnv,    178.0f, 80.0f, 170.0f, "ENV");
    setSlot(aj2::kDcoEnvMode,221.0f, 80.0f, 170.0f, "ENV", "MODE");
    setSlot(aj2::kDcoAfter,  256.0f, 80.0f, 170.0f, "AFTER", "", true);

    // Row 2 (DCO lower + VCF): box y = 188..340, sliders y = 226..318
    setSlot(aj2::kDcoPulse,      44.0f, 226.0f, 318.0f, "PULSE");
    setSlot(aj2::kDcoSaw,        79.0f, 226.0f, 318.0f, "SAW-", "TOOTH");
    setSlot(aj2::kDcoSub,       114.0f, 226.0f, 318.0f, "SUB");
    setSlot(aj2::kDcoSubLevel,  156.0f, 226.0f, 318.0f, "SUB", "LEVEL");
    setSlot(aj2::kDcoNoiseLevel,187.0f, 226.0f, 318.0f, "NOISE", "LEVEL");
    setSlot(aj2::kDcoPw,        221.0f, 226.0f, 318.0f, "PW/", "PWM", true);
    setSlot(aj2::kDcoPwmRate,   254.0f, 226.0f, 318.0f, "PWM", "RATE");

    setSlot(aj2::kHpfFreq,      303.0f, 226.0f, 318.0f, "HPF");
    setSlot(aj2::kVcfFreq,      336.0f, 226.0f, 318.0f, "FREQ", "", true);
    setSlot(aj2::kVcfRes,       364.0f, 226.0f, 318.0f, "RES");
    setSlot(aj2::kVcfLfo,       392.0f, 226.0f, 318.0f, "LFO");
    setSlot(aj2::kVcfEnv,       420.0f, 226.0f, 318.0f, "ENV");
    setSlot(aj2::kVcfEnvMode,   461.0f, 226.0f, 318.0f, "ENV", "MODE");
    setSlot(aj2::kVcfKeyFollow, 498.0f, 226.0f, 318.0f, "KEY", "FOLLOW", true);
    setSlot(aj2::kVcfAfter,     532.0f, 226.0f, 318.0f, "AFTER");

    // Row 3 (VCA + CHORUS + ENV + BENDER RANGE): box y = 340..492, sliders y = 380..470
    setSlot(aj2::kVcaLevel,    47.0f, 380.0f, 470.0f, "LEVEL", "", true);
    setSlot(aj2::kVcaEnvMode,  84.0f, 380.0f, 470.0f, "ENV", "MODE");
    setSlot(aj2::kVcaAfter,   116.0f, 380.0f, 470.0f, "AFTER", "", true);

    setSlot(aj2::kChorusOn,   165.0f, 380.0f, 470.0f, "");
    setSlot(aj2::kChorusRate, 192.0f, 380.0f, 470.0f, "RATE", "", true);

    setSlot(aj2::kEnvT1,       233.0f, 380.0f, 470.0f, "T1", "", true);
    setSlot(aj2::kEnvL1,       260.0f, 380.0f, 470.0f, "L1");
    setSlot(aj2::kEnvT2,       287.0f, 380.0f, 470.0f, "T2");
    setSlot(aj2::kEnvL2,       314.0f, 380.0f, 470.0f, "L2");
    setSlot(aj2::kEnvT3,       341.0f, 380.0f, 470.0f, "T3");
    setSlot(aj2::kEnvL3,       368.0f, 380.0f, 470.0f, "L3");
    setSlot(aj2::kEnvT4,       395.0f, 380.0f, 470.0f, "T4");
    setSlot(aj2::kEnvKeyFollow,423.0f, 380.0f, 470.0f, "KEY", "FOLLOW");

    setSlot(aj2::kBenderRange, 469.0f, 380.0f, 470.0f, "BENDER", "RANGE", true);

    // Only draw 11-step numeric ladder ticks on the anchor slider of each group or stepped pots.
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
        if (!sp.isStepped50k)
            toneControls_[static_cast<size_t>(i)]->setTickCount(slots_[static_cast<size_t>(i)].show0510 ? 11 : 0);
    }
}

Pg300Panel::~Pg300Panel() {
    cancelAllGestures();
}

void Pg300Panel::wireToneControl(Aj2Control* ctrl, int sysexIdx) {
    const auto& sp = aj2::kParamSpecs[static_cast<size_t>(sysexIdx)];
    ctrl->onBeginGesture = [this](const juce::String& id) { proc_.uiBeginParamGesture(id); };
    ctrl->onEndGesture = [this](const juce::String& id) {
        proc_.uiEndParamGesture(id);
        proc_.pushUndoCheckpoint("pg300");
    };
    ctrl->onValueChanged = [this, sysexIdx, uiMax = static_cast<int>(sp.uiMax)](const juce::String& id, float norm) {
        const float effNorm = isInvertedPg300Slider(sysexIdx) ? (1.0f - norm) : norm;
        const int uiVal = std::clamp(static_cast<int>(std::lround(effNorm * static_cast<float>(uiMax))), 0, uiMax);
        if (auto* p = proc_.apvts.getParameter(id))
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(uiVal)));
        proc_.sendPg300Param(static_cast<uint8_t>(sysexIdx), aj2::uiToSysexValue(sysexIdx, uiVal));
        const auto& spec = aj2::kParamSpecs[static_cast<size_t>(sysexIdx)];
        setHoverReadout(juce::String(spec.section) + " " + spec.shortLabel,
                        aj2::formatParamValue(sysexIdx, uiVal),
                        juce::String::formatted("SysEx p%02d | LCD #%02d", sysexIdx, aj2::sysexIndexToLcd(static_cast<uint8_t>(sysexIdx))));
    };
    ctrl->onContextMenu = [this](const juce::String& id, juce::Component& anchor, const juce::MouseEvent& e) {
        if (onParamContextMenu) onParamContextMenu(id, anchor, e);
    };
    ctrl->onHoverChanged = [this, sysexIdx](const juce::String& id, const juce::String& label, bool entered) {
        if (!entered) {
            if (onParamHover) onParamHover(id, label, {}, false);
            return;
        }
        const int uiVal = aj2::sysexToUiValue(sysexIdx, lastSnap_.toneSysex[static_cast<size_t>(sysexIdx)]);
        const juce::String valTxt(aj2::formatParamValue(sysexIdx, uiVal));
        const auto& spec = aj2::kParamSpecs[static_cast<size_t>(sysexIdx)];
        if (!proc_.midiCc().isLearning()) {
            setHoverReadout(juce::String(spec.section) + " " + spec.shortLabel, valTxt,
                            juce::String::formatted("SysEx p%02d | LCD #%02d | Right-click for Lock / MIDI Learn / CC / Value",
                                                    sysexIdx, aj2::sysexIndexToLcd(static_cast<uint8_t>(sysexIdx))));
        }
        if (onParamHover) onParamHover(id, label, valTxt, true);
    };
}

void Pg300Panel::wirePerfControl(Aj2Control* ctrl, const juce::String& id, int maxVal) {
    ctrl->onBeginGesture = [this](const juce::String& pid) { proc_.uiBeginParamGesture(pid); };
    ctrl->onEndGesture = [this](const juce::String& pid) { proc_.uiEndParamGesture(pid); };
    ctrl->onValueChanged = [this, id, maxVal](const juce::String&, float norm) {
        const int v = std::clamp(static_cast<int>(std::lround(norm * static_cast<float>(maxVal))), 0, maxVal);
        if (auto* p = proc_.apvts.getParameter(id))
            p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(v)));
        setHoverReadout(id.toUpperCase().replaceCharacter('_', ' '), juce::String(v), "Performance parameter");
    };
    ctrl->onContextMenu = [this](const juce::String& pid, juce::Component& anchor, const juce::MouseEvent& e) {
        if (onParamContextMenu) onParamContextMenu(pid, anchor, e);
    };
    ctrl->onHoverChanged = [this, id](const juce::String& pid, const juce::String& label, bool entered) {
        if (!entered) {
            if (onParamHover) onParamHover(pid, label, {}, false);
            return;
        }
        const int v = (id == "mod_sens") ? int(lastSnap_.modSens) : int(lastSnap_.portaTime);
        const juce::String valTxt(v);
        if (!proc_.midiCc().isLearning()) {
            setHoverReadout(id.toUpperCase().replaceCharacter('_', ' '), valTxt,
                            "Performance parameter | Right-click for Lock / MIDI Learn / CC / Value");
        }
        if (onParamHover) onParamHover(pid, label, valTxt, true);
    };
}

void Pg300Panel::syncFromSnapshot(const Aj2UiSnapshotPod& snap) {
    bool bayDirty = (snap.cartInserted != lastSnap_.cartInserted)
                 || (snap.cartProtect != lastSnap_.cartProtect)
                 || (snap.memProtect != lastSnap_.memProtect)
                 || (snap.portaOn != lastSnap_.portaOn)
                 || (snap.hpfStep != lastSnap_.hpfStep)
                 || (snap.chorusOn != lastSnap_.chorusOn)
                 || (std::abs(snap.peakL - lastSnap_.peakL) > 0.002f)
                 || (std::abs(snap.peakR - lastSnap_.peakR) > 0.002f)
                 || (std::memcmp(snap.toneSysex.data(), lastSnap_.toneSysex.data(), snap.toneSysex.size()) != 0);
    if (!bayDirty) {
        for (size_t v = 0; v < snap.voices.size(); ++v) {
            if (snap.voices[v].active != lastSnap_.voices[v].active
                || std::abs(snap.voices[v].vcaCv - lastSnap_.voices[v].vcaCv) > 0.01f
                || snap.voices[v].active) {
                bayDirty = true;
                break;
            }
        }
    }
    lastSnap_ = snap;
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& sp = aj2::kParamSpecs[static_cast<size_t>(i)];
        const int uiVal = aj2::sysexToUiValue(i, snap.toneSysex[static_cast<size_t>(i)]);
        const float rawNorm = (sp.uiMax > 0) ? (static_cast<float>(uiVal) / static_cast<float>(sp.uiMax)) : 0.0f;
        const float norm = isInvertedPg300Slider(i) ? (1.0f - rawNorm) : rawNorm;
        toneControls_[static_cast<size_t>(i)]->setNormValueFromHost(norm);
        const int cc = proc_.midiCc().assignment(sp.id);
        const juce::String ccTag = (cc >= 0) ? (" [CC " + juce::String(cc) + "]") : juce::String{};
        toneControls_[static_cast<size_t>(i)]->setTooltip(
            juce::String(sp.section) + " " + sp.shortLabel + ": " + aj2::formatParamValue(i, uiVal) + ccTag
            + " — Double-click to reset; right-click or Alt-click for Lock / CC / Value");
    }
    if (modSensCtrl_ != nullptr) {
        modSensCtrl_->setNormValueFromHost(static_cast<float>(snap.modSens) / 127.0f);
        const int cc = proc_.midiCc().assignment("mod_sens");
        const juce::String ccTag = (cc >= 0) ? (" [CC " + juce::String(cc) + "]") : juce::String{};
        modSensCtrl_->setTooltip("Modulation Sensitivity: " + juce::String(snap.modSens) + ccTag
                                 + " — Controls LFO vibrato depth from Modulation; double-click to reset; right-click or Alt-click for Lock / CC / Value");
    }
    if (portaTimeCtrl_ != nullptr) {
        portaTimeCtrl_->setNormValueFromHost(static_cast<float>(snap.portaTime) / 127.0f);
        const int cc = proc_.midiCc().assignment("porta_time");
        const juce::String ccTag = (cc >= 0) ? (" [CC " + juce::String(cc) + "]") : juce::String{};
        portaTimeCtrl_->setTooltip("Portamento Time: " + juce::String(snap.portaTime) + ccTag
                                   + " — Pitch glide rate when Portamento is active; double-click to reset; right-click or Alt-click for Lock / CC / Value");
    }

    if (bayDirty) {
        cartInsBtn_.setButtonText(snap.cartInserted ? "M-64C: INSERTED" : "M-64C: EJECTED");
        cartProtBtn_.setButtonText(snap.cartProtect ? "CART PROT: ON" : "CART PROT: OFF");
        memProtBtn_.setButtonText(snap.memProtect ? "MEM PROT: ON" : "MEM PROT: OFF");
        portaBtn_.setButtonText(snap.portaOn ? "PORTA: ON" : "PORTA: OFF");
        cartInsBtn_.setColour(juce::TextButton::buttonColourId, snap.cartInserted ? juce::Colour(0xff1e4554) : Palette::kBayCard);
        cartProtBtn_.setColour(juce::TextButton::buttonColourId, snap.cartProtect ? juce::Colour(0xff5a2620) : Palette::kBayCard);
        memProtBtn_.setColour(juce::TextButton::buttonColourId, snap.memProtect ? juce::Colour(0xff5a2620) : Palette::kBayCard);
        portaBtn_.setColour(juce::TextButton::buttonColourId, snap.portaOn ? juce::Colour(0xff1e4554) : Palette::kBayCard);
        repaint(bayRect_);
    }

    const bool isLearning = proc_.midiCc().isLearning();
    if (isLearning) {
        auto display = proc_.midiCc().learningDisplayName();
        if (display.isEmpty()) display = "Parameter";
        wasLearningReadout_ = true;
        setHoverReadout("MIDI LEARN", display, "Move any MIDI CC to bind (Esc or click banner to cancel)");
    }
    if (!isLearning && wasLearningReadout_) {
        wasLearningReadout_ = false;
        setHoverReadout("PG-300 PROGRAMMER", "READY",
                        "Hover any slider for live value | Right-click or Alt-click: Lock / MIDI Learn / CC / Value");
    }
}

void Pg300Panel::setScrollWheelEnabled(bool enabled) {
    for (auto* c : allControls_)
        c->setScrollWheelEnabled(enabled);
}

void Pg300Panel::cancelAllGestures() {
    for (auto* c : allControls_)
        c->cancelActiveGesture();
}

void Pg300Panel::setHoverReadout(const juce::String& title, const juce::String& value, const juce::String& meta) {
    if (hoverTitle_ == title && hoverValue_ == value && hoverMeta_ == meta)
        return;
    hoverTitle_ = title;
    hoverValue_ = value;
    hoverMeta_ = meta;
    repaint(bayRect_.getX(), bayRect_.getY(), bayRect_.getWidth(), 68);
}

void Pg300Panel::resized() {
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& s = slots_[static_cast<size_t>(i)];
        constexpr int kCtrlW = 22;
        toneControls_[static_cast<size_t>(i)]->setBounds(
            static_cast<int>(std::lround(s.cx)) - kCtrlW / 2,
            static_cast<int>(std::lround(s.topY)),
            kCtrlW,
            static_cast<int>(std::lround(s.botY - s.topY)));
    }
    const int ox = pgRect_.getX();
    const int oy = pgRect_.getY();
    manualBtn_.setBounds(ox + 508, oy + 408, 42, 28);

    // Rear-panel / performance utilities inside lower-right card of Studio Side Bay.
    const int ux = bayRect_.getX() + 412;
    const int uy = bayRect_.getY() + 318;
    const int bw = 152;
    const int bh = 28;
    cartInsBtn_.setBounds(ux, uy, bw, bh);
    cartProtBtn_.setBounds(ux + bw + 8, uy, bw, bh);
    memProtBtn_.setBounds(ux, uy + 36, bw, bh);
    portaBtn_.setBounds(ux + bw + 8, uy + 36, bw, bh);
    auditionBtn_.setBounds(ux, uy + 74, bw, 30);
    initBtn_.setBounds(ux + bw + 8, uy + 74, bw, 30);
    modSensCtrl_->setBounds(ux + 62, uy + 110, 28, 46);
    portaTimeCtrl_->setBounds(ux + 218, uy + 110, 28, 46);
}

void Pg300Panel::rebuildShellCacheIfNeeded(double scaleFactor) {
    const double sf = std::clamp(scaleFactor, 1.0, 4.0);
    if (shellCache_.isValid() && std::abs(sf - shellCacheScale_) < 0.01)
        return;
    shellCache_ = look_.bakePg300Shell(kPgW, kPgH, sf);
    shellCacheScale_ = sf;
}

void Pg300Panel::paintStepScale(juce::Graphics& g, const SliderSlot& s, const Aj2Control* ctrl) const {
    if (ctrl == nullptr) return;
    const auto localSlot = ctrl->slotRect();
    const float sx = static_cast<float>(ctrl->getX()) + localSlot.getX();
    const float syBot = static_cast<float>(ctrl->getY()) + localSlot.getBottom();
    const float sh = localSlot.getHeight();
    const int idx = s.sysexIdx;
    const juce::Colour ink = Palette::kPgInk.withAlpha(0.92f);

    if (s.show0510) {
        g.setColour(ink);
        g.setFont(look_.condensedBold(7.4f));
        const char* topTxt = (idx == aj2::kBenderRange) ? "12" : "10";
        const char* midTxt = (idx == aj2::kBenderRange) ? "6" : "5";
        g.drawText(topTxt, sx - 20.5f, syBot - sh - 4.5f, 11.5f, 9.0f, juce::Justification::centredRight, false);
        g.drawText(midTxt, sx - 20.5f, syBot - sh * 0.5f - 4.5f, 11.5f, 9.0f, juce::Justification::centredRight, false);
        g.drawText("0", sx - 20.5f, syBot - 4.5f, 11.5f, 9.0f, juce::Justification::centredRight, false);
        return;
    }
    if (idx == aj2::kDcoRange) {
        static constexpr const char* kR[4] = { "32'", "16'", "8'", "4'" };
        g.setColour(ink);
        g.setFont(look_.condensedBold(7.2f));
        for (int i = 0; i < 4; ++i) {
            const float ty = syBot - (static_cast<float>(i) / 3.0f) * sh;
            g.drawText(kR[i], sx - 23.0f, ty - 4.5f, 15.0f, 9.0f, juce::Justification::centredRight, false);
        }
        return;
    }
    if (idx == aj2::kDcoSubLevel || idx == aj2::kDcoNoiseLevel || idx == aj2::kHpfFreq) {
        g.setColour(ink);
        g.setFont(look_.condensedBold(7.2f));
        for (int i = 0; i < 4; ++i) {
            const float ty = syBot - (static_cast<float>(i) / 3.0f) * sh;
            g.drawText(juce::String(i), sx - 19.5f, ty - 4.5f, 11.5f, 9.0f, juce::Justification::centredRight, false);
        }
        return;
    }
    if (idx == aj2::kChorusOn) {
        g.setColour(ink);
        g.setFont(look_.condensedBold(7.1f));
        g.drawText("ON", sx - 25.5f, syBot - sh - 4.5f, 15.5f, 9.0f, juce::Justification::centredRight, false);
        g.drawText("OFF", sx - 25.5f, syBot - 4.5f, 15.5f, 9.0f, juce::Justification::centredRight, false);
        return;
    }
    if (idx == aj2::kDcoPulse) {
        g.setFont(look_.condensedBold(6.8f));
        for (int i = 0; i < 4; ++i) {
            const float ty = syBot - (static_cast<float>(i) / 3.0f) * sh;
            if (i == 0) {
                g.setColour(ink);
                g.drawText("OFF", sx - 23.0f, ty - 4.0f, 15.0f, 8.0f, juce::Justification::centredRight, false);
                continue;
            }
            Aj2Look::drawPulseGlyph(g, { sx - 19.5f, ty - 3.5f, 11.0f, 7.0f }, i, ink);
        }
        return;
    }
    if (idx == aj2::kDcoSaw) {
        g.setFont(look_.condensedBold(6.6f));
        for (int i = 0; i < 6; ++i) {
            const float ty = syBot - (static_cast<float>(i) / 5.0f) * sh;
            if (i == 0) {
                g.setColour(ink);
                g.drawText("OFF", sx - 23.0f, ty - 4.0f, 15.0f, 8.0f, juce::Justification::centredRight, false);
                continue;
            }
            Aj2Look::drawSawGlyph(g, { sx - 19.5f, ty - 3.2f, 11.0f, 6.4f }, i, ink);
        }
        return;
    }
    if (idx == aj2::kDcoSub) {
        for (int i = 0; i < 6; ++i) {
            const float ty = syBot - (static_cast<float>(i) / 5.0f) * sh;
            Aj2Look::drawSubGlyph(g, { sx - 19.5f, ty - 3.2f, 11.0f, 6.4f }, i, ink);
        }
        return;
    }
    if (idx == aj2::kDcoEnvMode || idx == aj2::kVcfEnvMode || idx == aj2::kVcaEnvMode) {
        const bool isVca = (idx == aj2::kVcaEnvMode);
        for (int i = 0; i < 4; ++i) {
            const float ty = syBot - (static_cast<float>(i) / 3.0f) * sh;
            // Inverted visual mapping: i=3 (top) = mode 0 (NORM/ENV), i=0 (bottom) = mode 3 (DYN).
            if (idx == aj2::kVcfEnvMode && i == 0) {
                // VCF mode 3 uses key velocity only, so the PG-300 marks it "dyn".
                g.setColour(ink);
                g.setFont(look_.condensedBold(6.8f));
                g.drawText("dyn", sx - 23.0f, ty - 4.0f, 15.0f, 8.0f, juce::Justification::centredRight, false);
                continue;
            }
            Aj2Look::drawEnvModeGlyph(g, { sx - 21.5f, ty - 3.5f, 12.0f, 7.0f }, 3 - i, isVca, ink);
        }
        // Subtle hairline bracket around bottom 2 icons (DYNAMICS modes), label below full cap travel.
        const float yDynTop = syBot - (1.0f / 3.0f) * sh - 4.5f;
        const float yDynBot = syBot + 4.5f;
        g.setColour(ink.withAlpha(0.82f));
        g.drawLine(sx - 23.5f, yDynTop, sx - 23.5f, yDynBot, 0.75f);
        g.drawLine(sx - 23.5f, yDynTop, sx - 21.5f, yDynTop, 0.75f);
        g.drawLine(sx - 23.5f, yDynBot, sx - 21.5f, yDynBot, 0.75f);
        g.setFont(look_.condensedBold(6.4f));
        g.drawText("DYNAMICS", sx - 29.0f, syBot + 10.5f, 38.0f, 8.0f, juce::Justification::centred, false);
    }
}

void Pg300Panel::paintPg300Silkscreen(juce::Graphics& g) const {
    const float ox = static_cast<float>(pgRect_.getX());
    const float oy = static_cast<float>(pgRect_.getY());
    const juce::Colour rule = Palette::kPgRule.withAlpha(0.88f);
    const juce::Colour ink = Palette::kPgInk;

    // Exact 1 px white-bordered module grid matching pg300_rvb.jpg (no flat patch over textured shell).
    g.setColour(rule);
    g.drawRect(ox + 16.0f, oy + 46.0f, 76.0f, 142.0f, 1.0f);    // LFO
    // L-shaped DCO box (upper + lower with shared open interior across x = 92..276 at y = 188)
    g.drawLine(ox + 92.0f, oy + 46.0f, ox + 276.0f, oy + 46.0f, 1.0f);
    g.drawLine(ox + 276.0f, oy + 46.0f, ox + 276.0f, oy + 340.0f, 1.0f);
    g.drawLine(ox + 16.0f, oy + 340.0f, ox + 276.0f, oy + 340.0f, 1.0f);
    g.drawLine(ox + 16.0f, oy + 188.0f, ox + 16.0f, oy + 340.0f, 1.0f);
    g.drawRect(ox + 276.0f, oy + 188.0f, 286.0f, 152.0f, 1.0f); // VCF
    g.drawRect(ox + 16.0f, oy + 340.0f, 120.0f, 152.0f, 1.0f);  // VCA
    g.drawRect(ox + 136.0f, oy + 340.0f, 70.0f, 152.0f, 1.0f);  // CHORUS
    g.drawRect(ox + 206.0f, oy + 340.0f, 236.0f, 152.0f, 1.0f); // ENV
    g.drawRect(ox + 442.0f, oy + 340.0f, 48.0f, 152.0f, 1.0f);  // BENDER RANGE

    // Section headers
    g.setColour(ink);
    g.setFont(look_.semiCondensedBold(10.0f).withExtraKerningFactor(0.06f));
    g.drawText("LFO", ox + 16.0f, oy + 50.0f, 76.0f, 13.0f, juce::Justification::centred, false);
    g.drawText("DCO", ox + 92.0f, oy + 50.0f, 184.0f, 13.0f, juce::Justification::centred, false);
    g.drawText("VCF", ox + 276.0f, oy + 193.0f, 286.0f, 13.0f, juce::Justification::centred, false);
    g.drawText("VCA", ox + 16.0f, oy + 345.0f, 122.0f, 13.0f, juce::Justification::centred, false);
    g.drawText("CHORUS", ox + 138.0f, oy + 345.0f, 68.0f, 13.0f, juce::Justification::centred, false);
    g.drawText("ENV", ox + 206.0f, oy + 345.0f, 236.0f, 13.0f, juce::Justification::centred, false);

    // Open upper-right corner: strictly left-aligned PG-300 lockup + red POWER LED.
    look_.drawPg300Wordmark(g, { ox + 324.0f, oy + 88.0f, 198.0f, 58.0f }, ink);
    g.setColour(ink);
    g.setFont(look_.condensedBold(7.8f).withExtraKerningFactor(0.06f));
    g.drawText("POWER", ox + 500.0f, oy + 42.0f, 44.0f, 10.0f, juce::Justification::centred, false);
    Aj2Look::drawRedRoundLed(g, { ox + 518.5f, oy + 55.0f, 7.0f, 7.0f }, true);

    // Per-slider top labels & left-side step/waveform scales (reset font per iteration!).
    const auto topLblFont = look_.condensedBold(7.4f).withExtraKerningFactor(0.02f);
    for (int i = 0; i < aj2::kToneParamCount; ++i) {
        const auto& s = slots_[static_cast<size_t>(i)];
        g.setColour(ink);
        g.setFont(topLblFont);
        const bool two = (s.topLabel2 != nullptr && s.topLabel2[0] != '\0');
        if (!two) {
            g.drawText(s.topLabel1, juce::Rectangle<float>{ s.cx - 18.0f, s.topY - 12.0f, 36.0f, 10.0f },
                       juce::Justification::centred, false);
        }
        if (two) {
            g.drawText(s.topLabel1, juce::Rectangle<float>{ s.cx - 18.0f, s.topY - 19.0f, 36.0f, 9.0f },
                       juce::Justification::centred, false);
            g.drawText(s.topLabel2, juce::Rectangle<float>{ s.cx - 18.0f, s.topY - 10.5f, 36.0f, 9.0f },
                       juce::Justification::centred, false);
        }
        paintStepScale(g, s, toneControls_[static_cast<size_t>(i)]);
    }

    // MANUAL button label (molded beveled SKHHAD039A tact cap painted by manualBtn_; no WRITE button).
    g.setColour(ink);
    g.setFont(look_.condensedBold(7.8f).withExtraKerningFactor(0.05f));
    g.drawText("MANUAL", ox + 500.0f, oy + 394.0f, 58.0f, 11.0f, juce::Justification::centred, false);
}

void Pg300Panel::paintEnvGraph(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(Palette::kBayCard);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(Palette::kBayBorder);
    g.drawRoundedRectangle(r, 4.0f, 1.0f);

    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.08f));
    g.drawText("7-STAGE ENVELOPE (T1-T4 / L1-L3)", r.getX() + 10.0f, r.getY() + 6.0f, 220.0f, 13.0f, juce::Justification::centredLeft, false);

    const float t1 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvT1]) / 127.0f;
    const float l1 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvL1]) / 127.0f;
    const float t2 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvT2]) / 127.0f;
    const float l2 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvL2]) / 127.0f;
    const float t3 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvT3]) / 127.0f;
    const float l3 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvL3]) / 127.0f;
    const float t4 = static_cast<float>(lastSnap_.toneSysex[aj2::kEnvT4]) / 127.0f;

    const auto plot = r.reduced(14.0f, 24.0f).withTrimmedTop(2.0f).withTrimmedBottom(6.0f);
    g.setColour(juce::Colour(0xff14161a));
    g.fillRoundedRectangle(plot, 3.0f);
    g.setColour(Palette::kBayBorder.withAlpha(0.55f));
    for (int i = 1; i <= 3; ++i) {
        const float gy = plot.getY() + plot.getHeight() * (static_cast<float>(i) / 4.0f);
        g.drawLine(plot.getX(), gy, plot.getRight(), gy, 0.6f);
    }

    const float seg = plot.getWidth() / 5.0f;
    const float x0 = plot.getX();
    const float x1 = x0 + (0.12f + t1 * 0.88f) * seg;
    const float x2 = x1 + (0.12f + t2 * 0.88f) * seg;
    const float x3 = x2 + (0.12f + t3 * 0.88f) * seg;
    const float x4 = x3 + seg * 0.72f;
    const float x5 = std::min(plot.getRight(), x4 + (0.12f + t4 * 0.88f) * seg);
    const auto yOf = [&](float lv) { return plot.getBottom() - lv * (plot.getHeight() - 8.0f) - 4.0f; };

    juce::Path p;
    p.startNewSubPath(x0, yOf(0.0f));
    p.lineTo(x1, yOf(l1));
    p.lineTo(x2, yOf(l2));
    p.lineTo(x3, yOf(l3));
    p.lineTo(x4, yOf(l3));
    p.quadraticTo(x4 + (x5 - x4) * 0.25f, yOf(l3 * 0.15f), x5, yOf(0.0f));

    juce::Path fill(p);
    fill.lineTo(x5, plot.getBottom());
    fill.lineTo(x0, plot.getBottom());
    fill.closeSubPath();
    juce::ColourGradient fg(Palette::kRuleRed.withAlpha(0.30f), plot.getX(), plot.getY(),
                            Palette::kRuleRed.withAlpha(0.02f), plot.getX(), plot.getBottom(), false);
    g.setGradientFill(fg);
    g.fillPath(fill);

    g.setColour(Palette::kRuleRed);
    g.strokePath(p, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    for (auto pt : { juce::Point<float>(x1, yOf(l1)), juce::Point<float>(x2, yOf(l2)), juce::Point<float>(x3, yOf(l3)) }) {
        g.setColour(Palette::kLcdElCenter);
        g.fillEllipse(pt.x - 3.0f, pt.y - 3.0f, 6.0f, 6.0f);
    }

    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.monoMedium(9.0f));
    const juce::String summary = juce::String::formatted("T:%03d/%03d/%03d/%03d  L:%03d/%03d/%03d",
        lastSnap_.toneSysex[aj2::kEnvT1], lastSnap_.toneSysex[aj2::kEnvT2],
        lastSnap_.toneSysex[aj2::kEnvT3], lastSnap_.toneSysex[aj2::kEnvT4],
        lastSnap_.toneSysex[aj2::kEnvL1], lastSnap_.toneSysex[aj2::kEnvL2], lastSnap_.toneSysex[aj2::kEnvL3]);
    g.drawText(summary, plot.getX(), plot.getBottom() + 4.0f, plot.getWidth(), 12.0f, juce::Justification::centred, false);
}

void Pg300Panel::paintScope(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(Palette::kBayCard);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(Palette::kBayBorder);
    g.drawRoundedRectangle(r, 4.0f, 1.0f);

    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.08f));
    g.drawText("ANALOG OUTPUT SCOPE", r.getX() + 10.0f, r.getY() + 6.0f, 180.0f, 13.0f, juce::Justification::centredLeft, false);

    const auto plot = r.reduced(14.0f, 24.0f).withTrimmedTop(2.0f).withTrimmedBottom(6.0f);
    g.setColour(juce::Colour(0xff101518));
    g.fillRoundedRectangle(plot, 3.0f);
    g.setColour(Palette::kLcdElHalo.withAlpha(0.16f));
    g.drawLine(plot.getX(), plot.getCentreY(), plot.getRight(), plot.getCentreY(), 0.7f);

    // Rising-edge zero-crossing trigger for a stable oscilloscope trace.
    const int n = static_cast<int>(lastSnap_.scope.size());
    int trig = 0;
    for (int i = 1; i < n / 2; ++i) {
        if (lastSnap_.scope[static_cast<size_t>(i - 1)] <= 0.0f && lastSnap_.scope[static_cast<size_t>(i)] > 0.0f) {
            trig = i;
            break;
        }
    }
    const int drawN = n - trig;
    juce::Path trace;
    for (int i = 0; i < drawN; ++i) {
        const float px = plot.getX() + (static_cast<float>(i) / static_cast<float>(std::max(1, drawN - 1))) * plot.getWidth();
        const float s = std::clamp(lastSnap_.scope[static_cast<size_t>(trig + i)] * 2.2f, -1.0f, 1.0f);
        const float py = plot.getCentreY() - s * (plot.getHeight() * 0.44f);
        if (i == 0) trace.startNewSubPath(px, py);
        if (i > 0) trace.lineTo(px, py);
    }
    g.setColour(Palette::kLcdElHalo.withAlpha(0.28f));
    g.strokePath(trace, juce::PathStrokeType(3.2f));
    g.setColour(Palette::kLcdElCenter);
    g.strokePath(trace, juce::PathStrokeType(1.4f));

    static constexpr const char* kHpf[4] = { "BASS+", "FLAT", "236Hz", "754Hz" };
    const juce::String status = "HPF: " + juce::String(kHpf[lastSnap_.hpfStep & 3])
        + "   CHORUS: " + juce::String(lastSnap_.chorusOn ? "ON" : "OFF")
        + "   RATE: " + juce::String(static_cast<int>(lastSnap_.toneSysex[aj2::kChorusRate]));
    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.monoMedium(9.0f));
    g.drawText(status, plot.getX(), plot.getBottom() + 4.0f, plot.getWidth(), 12.0f, juce::Justification::centred, false);
}

void Pg300Panel::paintVoiceMeters(juce::Graphics& g, juce::Rectangle<float> r) const {
    g.setColour(Palette::kBayCard);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(Palette::kBayBorder);
    g.drawRoundedRectangle(r, 4.0f, 1.0f);

    int activeCount = 0;
    std::array<int, 6> displayIdx{};
    int shown = 0;
    for (int v = 0; v < static_cast<int>(lastSnap_.voices.size()); ++v) {
        if (!lastSnap_.voices[static_cast<size_t>(v)].active)
            continue;
        ++activeCount;
        if (shown < 6)
            displayIdx[static_cast<size_t>(shown++)] = v;
    }
    for (int v = 0; v < static_cast<int>(lastSnap_.voices.size()) && shown < 6; ++v) {
        if (lastSnap_.voices[static_cast<size_t>(v)].active)
            continue;
        displayIdx[static_cast<size_t>(shown++)] = v;
    }
    std::sort(displayIdx.begin(), displayIdx.end());

    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.08f));
    g.drawText("24-VOICE SILICON TELEMETRY (MB87123 / IR3R05)", r.getX() + 10.0f, r.getY() + 6.0f, 290.0f, 13.0f,
               juce::Justification::centredLeft, false);
    g.setColour(activeCount > 0 ? Palette::kLcdElCenter : Palette::kTopBarMuted.withAlpha(0.7f));
    g.setFont(look_.monoMedium(9.5f));
    g.drawText(juce::String::formatted("%d/24", activeCount), r.getRight() - 56.0f, r.getY() + 6.0f, 46.0f, 13.0f,
               juce::Justification::centredRight, false);

    const float rowH = (r.getHeight() - 34.0f) / 6.0f;
    for (int row = 0; row < 6; ++row) {
        const int vIdx = displayIdx[static_cast<size_t>(row)];
        const auto& vt = lastSnap_.voices[static_cast<size_t>(vIdx)];
        const float y = r.getY() + 26.0f + static_cast<float>(row) * rowH;
        g.setColour(vt.active ? Palette::kLcdElCenter : Palette::kTopBarMuted.withAlpha(0.6f));
        g.setFont(look_.monoMedium(10.0f));
        const juce::String lbl = juce::String::formatted("V%-2d %6.1f Hz", vIdx + 1, vt.freqHz);
        g.drawText(lbl, r.getX() + 12.0f, y, 108.0f, rowH - 2.0f, juce::Justification::centredLeft, false);

        const float bx = r.getX() + 124.0f;
        const float bw = (r.getWidth() - 140.0f) * 0.48f;
        const float bh = 6.5f;
        const float by = y + (rowH - bh) * 0.5f;
        g.setColour(juce::Colour(0xff121417));
        g.fillRoundedRectangle(bx, by, bw, bh, 2.0f);
        g.setColour(vt.active ? Palette::kRuleCyan : Palette::kRuleCyan.withAlpha(0.24f));
        g.fillRoundedRectangle(bx, by, bw * std::clamp(vt.vcfCv, 0.0f, 1.0f), bh, 2.0f);

        const float bx2 = bx + bw + 8.0f;
        g.setColour(juce::Colour(0xff121417));
        g.fillRoundedRectangle(bx2, by, bw, bh, 2.0f);
        g.setColour(Palette::kRuleRed);
        g.fillRoundedRectangle(bx2, by, bw * std::clamp(vt.vcaCv, 0.0f, 1.0f), bh, 2.0f);
    }
    g.setColour(Palette::kTopBarMuted.withAlpha(0.75f));
    g.setFont(look_.condensedBold(8.0f));
    g.drawText("VCF CV", r.getX() + 124.0f, r.getBottom() - 12.0f, 80.0f, 10.0f, juce::Justification::centredLeft, false);
    g.drawText("VCA CV", r.getX() + 124.0f + (r.getWidth() - 140.0f) * 0.48f + 8.0f, r.getBottom() - 12.0f, 80.0f, 10.0f,
               juce::Justification::centredLeft, false);
}

void Pg300Panel::paintStudioSideBay(juce::Graphics& g) const {
    const auto b = bayRect_.toFloat();
    g.setColour(Palette::kBayBg);
    g.fillRoundedRectangle(b, 5.0f);
    g.setColour(Palette::kBayBorder);
    g.drawRoundedRectangle(b, 5.0f, 1.0f);

    // Top live hover readout strip
    const juce::Rectangle<float> hdr(b.getX() + 14.0f, b.getY() + 12.0f, b.getWidth() - 28.0f, 48.0f);
    g.setColour(juce::Colour(0xff121519));
    g.fillRoundedRectangle(hdr, 4.0f);
    g.setColour(Palette::kBayBorder);
    g.drawRoundedRectangle(hdr, 4.0f, 1.0f);

    g.setColour(wasLearningReadout_ ? juce::Colour(0xffffb347) : Palette::kLcdElCenter);
    g.setFont(look_.semiCondensedBold(14.0f).withExtraKerningFactor(0.05f));
    g.drawText(hoverTitle_, hdr.getX() + 12.0f, hdr.getY() + 6.0f, 240.0f, 18.0f, juce::Justification::centredLeft, true);
    g.setColour(Palette::kTopBarInk);
    g.setFont(look_.monoMedium(13.5f));
    g.drawText(hoverValue_, hdr.getX() + 260.0f, hdr.getY() + 6.0f, 140.0f, 18.0f, juce::Justification::centredLeft, true);
    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.condensedBold(10.0f));
    g.drawText(hoverMeta_, hdr.getX() + 12.0f, hdr.getY() + 27.0f, hdr.getWidth() - 180.0f, 14.0f, juce::Justification::centredLeft, true);

    const juce::String modeTxt = lastSnap_.romLoaded ? "8032 HARDWARE ROM" : "ZERO-ROM ENGINE";
    g.setColour(lastSnap_.romLoaded ? juce::Colour(0xff44d482) : Palette::kRuleCyan);
    g.setFont(look_.condensedBold(10.5f).withExtraKerningFactor(0.06f));
    g.drawText(modeTxt, hdr.getRight() - 154.0f, hdr.getY() + 8.0f, 142.0f, 16.0f, juce::Justification::centredRight, false);
    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.monoMedium(9.5f));
    g.drawText(juce::String::formatted("MIDI CH %d | CPU %.1f%%", lastSnap_.midiChannel + 1, lastSnap_.cpuLoadPct),
               hdr.getRight() - 154.0f, hdr.getY() + 26.0f, 142.0f, 14.0f, juce::Justification::centredRight, false);

    // Upper row: 7-stage ENV graph + Oscilloscope
    paintEnvGraph(g, { b.getX() + 14.0f, b.getY() + 72.0f, 380.0f, 206.0f });
    paintScope(g, { b.getX() + 406.0f, b.getY() + 72.0f, 357.0f, 206.0f });

    // Lower-left: 6-voice silicon telemetry
    paintVoiceMeters(g, { b.getX() + 14.0f, b.getY() + 290.0f, 380.0f, 212.0f });

    // Lower-right: Rear-panel & performance controls card
    const juce::Rectangle<float> util(b.getX() + 406.0f, b.getY() + 290.0f, 357.0f, 212.0f);
    g.setColour(Palette::kBayCard);
    g.fillRoundedRectangle(util, 4.0f);
    g.setColour(Palette::kBayBorder);
    g.drawRoundedRectangle(util, 4.0f, 1.0f);
    g.setColour(Palette::kTopBarMuted);
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.08f));
    g.drawText("REAR PANEL (M-64C / PROTECT) & PERFORMANCE", util.getX() + 10.0f, util.getY() + 6.0f, 330.0f, 13.0f,
               juce::Justification::centredLeft, false);

    g.setFont(look_.condensedBold(9.5f));
    g.setColour(Palette::kTopBarInk);
    g.drawText(juce::String::formatted("MOD SENS: %d", lastSnap_.modSens),
               juce::Rectangle<float>{ util.getX() + 18.0f, util.getBottom() - 20.0f, 128.0f, 14.0f },
               juce::Justification::centred, false);
    g.drawText(juce::String::formatted("PORTA TIME: %d", lastSnap_.portaTime),
               juce::Rectangle<float>{ util.getX() + 174.0f, util.getBottom() - 20.0f, 128.0f, 14.0f },
               juce::Justification::centred, false);
}

void Pg300Panel::paint(juce::Graphics& g) {
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    const double sf = g.getInternalContext().getPhysicalPixelScaleFactor();
    rebuildShellCacheIfNeeded(sf);

    // Drop shadow grounding the PG-300 unit on the studio deck.
    g.setColour(juce::Colour(0xb0000000));
    g.fillRoundedRectangle(pgRect_.toFloat().translated(4.0f, 6.0f), 5.0f);
    if (shellCache_.isValid()) {
        g.setColour(juce::Colours::white);
        g.drawImage(shellCache_, pgRect_.toFloat());
    }

    paintPg300Silkscreen(g);
    paintStudioSideBay(g);
}

} // namespace aj2_ui
