// SPDX-License-Identifier: MPL-2.0
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

DroppedFilePlan classifyDroppedFiles(const juce::StringArray& paths) {
    DroppedFilePlan plan;
    for (const auto& p : paths) {
        const juce::File f = juce::File::isAbsolutePath(p)
            ? juce::File(p)
            : juce::File::getCurrentWorkingDirectory().getChildFile(p);
        const auto ext = f.getFileExtension().toLowerCase();
        if (ext == ".bin" || ext == ".rom") {
            plan.romFiles.push_back(f);
            continue;
        }
        if (ext == ".syx" || ext == ".mid") {
            plan.patchFiles.push_back(f);
            continue;
        }
        if (ext == ".zip") {
            const auto lower = f.getFileName().toLowerCase();
            if (lower.contains("juno") && (lower.contains("v2") || lower.contains("rom") || lower.contains("ic24") || lower.contains("oled"))) {
                plan.romFiles.push_back(f);
                continue;
            }
            plan.patchFiles.push_back(f);
            continue;
        }
        ++plan.ignoredCount;
    }
    return plan;
}

void OpenAlphaJuno2Editor::SafeTopButton::paintButton(juce::Graphics& g, bool highlighted, bool down) {
    if (chevron == Chevron::Left || chevron == Chevron::Right) {
        getLookAndFeel().drawButtonBackground(g, *this, findColour(buttonColourId), highlighted, down);
        const auto c = getLocalBounds().toFloat().getCentre();
        const float dir = (chevron == Chevron::Right) ? 1.0f : -1.0f;
        juce::Path tri;
        tri.addTriangle(c.x - dir * 2.8f, c.y - 3.8f, c.x - dir * 2.8f, c.y + 3.8f, c.x + dir * 3.2f, c.y);
        g.setColour(findColour(textColourOffId));
        g.fillPath(tri);
        return;
    }
    juce::TextButton::paintButton(g, highlighted, down);
    if (chevron == Chevron::Down || chevron == Chevron::Up) {
        const float ax = static_cast<float>(getWidth()) - 10.0f;
        const float ay = static_cast<float>(getHeight()) * 0.5f;
        juce::Path tri;
        if (chevron == Chevron::Down)
            tri.addTriangle(ax - 3.0f, ay - 2.0f, ax + 3.0f, ay - 2.0f, ax, ay + 2.4f);
        if (chevron == Chevron::Up)
            tri.addTriangle(ax - 3.0f, ay + 2.2f, ax + 3.0f, ay + 2.2f, ax, ay - 2.2f);
        g.setColour(findColour(textColourOffId));
        g.fillPath(tri);
    }
}

namespace {

// 25-key 1:1 QWERTY mapping (Z..M lower octave C3..B3, Q..I upper octave C4..E5).
struct QwertyKey { int keyCode; int midiNote; };
constexpr std::array<QwertyKey, 25> kQwertyMap {{
    { 'Z', 48 }, { 'S', 49 }, { 'X', 50 }, { 'D', 51 }, { 'C', 52 }, { 'V', 53 }, { 'G', 54 },
    { 'B', 55 }, { 'H', 56 }, { 'N', 57 }, { 'J', 58 }, { 'M', 59 },
    { 'Q', 60 }, { '2', 61 }, { 'W', 62 }, { '3', 63 }, { 'E', 64 }, { 'R', 65 }, { '5', 66 },
    { 'T', 67 }, { '6', 68 }, { 'Y', 69 }, { '7', 70 }, { 'U', 71 }, { 'I', 72 }
}};

void drawRuledHeading(juce::Graphics& g, float x0, float x1, float y, const juce::String& label,
                      juce::Colour ruleCol, juce::Colour textCol, const juce::Font& font) {
    g.setFont(font);
    const float tw = juce::GlyphArrangement::getStringWidth(font, label) + 8.0f;
    const float cx = (x0 + x1) * 0.5f;
    g.setColour(ruleCol);
    if (cx - tw * 0.5f > x0)
        g.drawLine(x0, y, cx - tw * 0.5f, y, 1.0f);
    if (cx + tw * 0.5f < x1)
        g.drawLine(cx + tw * 0.5f, y, x1, y, 1.0f);
    g.setColour(textCol);
    g.drawText(label, cx - tw * 0.5f, y - 5.5f, tw, 11.0f, juce::Justification::centred, false);
}

juce::String tooltipForHardwareButton(aj2::Button b) {
    using B = aj2::Button;
    const uint8_t code = static_cast<uint8_t>(b);
    if (code < 8)
        return "Bank " + juce::String(static_cast<int>(code) + 1) + " — Select tone bank 1..8 within active group";
    if (code < 16) {
        const int num = static_cast<int>(code - 8) + 1;
        static constexpr const char* kSub[8] = {
            " (Data Transfer: Dump Bulk)",
            " (Data Transfer: Load Bulk)",
            " (Data Transfer: Save Cartridge)",
            " (Data Transfer: Load Cartridge)",
            "", "", "", ""
        };
        return "Tone Number " + juce::String(num) + kSub[num - 1] + " — Select tone 1..8 within current bank";
    }
    switch (b) {
        case B::OctDown:        return "Octave Transpose Down (-1 Octave)";
        case B::OctNormal:      return "Octave Transpose Normal";
        case B::Portamento:     return "Portamento On / Off";
        case B::ChordMemory:    return "Chord Memory On / Off";
        case B::TuneFunc:       return "Tune / Function Menu (Master Tune, Mod Sens, Portamento, Preset Bend, Pedal Sw)";
        case B::Midi:           return "MIDI Configuration Menu (Channel, Omni, Local, Controllers, Exclusive)";
        case B::KeyTranspose:   return "Key Transpose — Hold and press a key (or tap to toggle)";
        case B::DataTransfer:   return "Data Transfer Mode — Use Number 1..4 for Bulk SysEx or M-64C Cartridge transfer";
        case B::ParamSelect:    return "Parameter Select — Step through all 36 tone parameters with the Alpha Dial";
        case B::Value:          return "Value Edit — Adjust the selected parameter with the Alpha Dial";
        case B::Name:           return "Tone Name Edit — Edit the 10-character tone name";
        case B::Write:          return "Write Tone — Store edited tone into Memory (M11-M88) or M-64C Cartridge";
        case B::ModRate:        return "Tone Modify: Modulation Rate";
        case B::ModDepth:       return "Tone Modify: Modulation Depth";
        case B::Brilliance:     return "Tone Modify: Filter Brilliance";
        case B::EnvTime:        return "Tone Modify: Envelope Time";
        case B::PresetGroup:    return "Preset Group (P-11 .. P-88 Factory Tones)";
        case B::MemoryGroup:    return "Memory Group (M-11 .. M-88 Programmable Tones)";
        case B::CartridgeGroup: return "Cartridge Group (C-11 .. C-88 M-64C Tones)";
        case B::Count:          break;
    }
    return {};
}

} // namespace

OpenAlphaJuno2Editor::OpenAlphaJuno2Editor(OpenAlphaJuno2Processor& processor)
    : AudioProcessorEditor(&processor), proc_(processor), unisonStrip_(processor.apvts) {
    setLookAndFeel(&look_);
    stage_.setLookAndFeel(&look_);
    setWantsKeyboardFocus(true);
    setOpaque(true);
    addAndMakeVisible(stage_);

    // Unified 34 px top studio utility bar controls
    bankBox_.setWantsKeyboardFocus(false);
    bankBox_.setTitle("Preset Bank Selector");
    bankBox_.setTooltip("Select Active Tone Bank");
    bankBox_.onChange = [this]() {
        const int id = bankBox_.getSelectedId();
        if (id <= 0) return;
        const auto& banks = proc_.patchManager().banks();
        if (id - 1 < static_cast<int>(banks.size()))
            proc_.selectBankAndSlot(banks[static_cast<size_t>(id - 1)].id, 0);
    };
    stage_.addAndMakeVisible(bankBox_);

    auto wireTop = [this](SafeTopButton& b, const juce::String& tip, std::function<void()> fn) {
        b.setWantsKeyboardFocus(false);
        b.setTooltip(tip);
        b.onClick = std::move(fn);
        stage_.addAndMakeVisible(b);
    };
    prevPatchBtn_.chevron = SafeTopButton::Chevron::Left;
    nextPatchBtn_.chevron = SafeTopButton::Chevron::Right;
    prevPatchBtn_.setRepeatSpeed(320, 80);
    nextPatchBtn_.setRepeatSpeed(320, 80);
    patchBannerBtn_.chevron = SafeTopButton::Chevron::Down;
    pg300ToggleBtn_.chevron = SafeTopButton::Chevron::Down;
    wireTop(prevPatchBtn_, "Previous patch", [this]() { proc_.stepPatch(-1); });
    wireTop(patchBannerBtn_, "Open Patch & Bank Browser", [this]() { toggleBrowserOverlay(!isBrowserOverlayOpen()); });
    patchBannerBtn_.onWheel = [this](const juce::MouseWheelDetails& w) { proc_.stepPatch(w.deltaY > 0.0f ? -1 : 1); };
    wireTop(nextPatchBtn_, "Next patch", [this]() { proc_.stepPatch(1); });
    wireTop(loadRomBtn_, "Load Alpha Juno-2 16 KB EPROM (.bin/.rom/.zip)", [this]() { openRomChooser(); });
    wireTop(importSyxBtn_, "Import Alpha Juno / MKS-50 SysEx (.syx/.mid/.zip)", [this]() { openSysexImportChooser(); });
    wireTop(saveSyxBtn_, "Export current tone as Alpha Juno APR SysEx (.syx)", [this]() { openSysexExportChooser(); });
    wireTop(abABtn_, "Compare slot A", [this]() { proc_.selectAbSlot(0); });
    wireTop(abBBtn_, "Compare slot B", [this]() { proc_.selectAbSlot(1); });
    wireTop(abCopyBtn_, "Copy active slot to other A/B slot", [this]() { proc_.copyActiveAbSlot(); });
    wireTop(undoBtn_, "Undo (Cmd/Ctrl+Z)", [this]() { proc_.performUndo(); });
    wireTop(redoBtn_, "Redo (Cmd/Ctrl+Shift+Z)", [this]() { proc_.performRedo(); });
    wireTop(pg300ToggleBtn_, "Show/hide integrated PG-300 programmer", [this]() { setPg300Expanded(!pg300Expanded_); });
    wireTop(settingsBtn_, "Open Extended Settings", [this]() { toggleSettingsOverlay(!isSettingsOverlayOpen()); });
    wireTop(panicBtn_, "MIDI Panic / All Notes Off (Esc)", [this]() { releaseAllPerformanceInputs(); proc_.allNotesOff(); });
    panicBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff4c201b));

    // Hardware left-cheek widgets
    dial_.onStep = [this](int detents) { proc_.stepAlphaDial(detents); };
    stage_.addAndMakeVisible(dial_);

    ownedVolSlider_ = std::make_unique<aj2_ui::Aj2Control>(look_, "master_volume", "VOLUME",
                                                           aj2_ui::Aj2Control::Kind::FullSlider, 0.85f / 1.5f, 0);
    volSlider_ = ownedVolSlider_.get();
    volSlider_->setTooltip("Master Output Volume (0%..150%) — Double-click to reset to 85%; right-click or Alt-click for Lock / CC / Value");
    volSlider_->setDotLeft(true);
    volSlider_->setTickCount(11);
    volSlider_->setSlotInsets(10.0f, 10.0f, 4.4f);
    volSlider_->onBeginGesture = [this](const juce::String& id) { proc_.uiBeginParamGesture(id); };
    volSlider_->onEndGesture = [this](const juce::String& id) { proc_.uiEndParamGesture(id); };
    volSlider_->onValueChanged = [this](const juce::String& id, float norm) {
        if (auto* p = proc_.apvts.getParameter(id))
            p->setValueNotifyingHost(norm);
    };
    volSlider_->onContextMenu = [this](const juce::String& id, juce::Component& anchor, const juce::MouseEvent&) {
        showParamMenu({ id }, anchor);
    };
    stage_.addAndMakeVisible(volSlider_);

    const auto initExt = proc_.getExtendedSettings();
    if (initExt.tooltipsEnabled)
        tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 500);
    wheelBay_.setClassicBenderMode(initExt.useClassicBender);
    dial_.setScrollWheelEnabled(initExt.scrollWheelEnabled);
    volSlider_->setScrollWheelEnabled(initExt.scrollWheelEnabled);
    wheelBay_.setScrollWheelEnabled(initExt.scrollWheelEnabled);
    pg300_.setScrollWheelEnabled(initExt.scrollWheelEnabled);
    unisonStrip_.setScrollWheelEnabled(initExt.scrollWheelEnabled);
    wheelBay_.onPitchChanged = [this](float b) { proc_.setPitchBend(b); };
    wheelBay_.onModWheelChanged = [this](float m) { proc_.setModWheel(m); };
    stage_.addAndMakeVisible(wheelBay_);

    // Front-panel Analog Unison strip on the upper gunmetal bezel (between mounting holes)
    {
        suite::AnalogUnisonStrip::Theme ut;
        ut.layout = suite::AnalogUnisonStrip::LayoutKind::WideStrip;
        ut.controlKind = suite::AnalogUnisonStrip::ControlKind::HorizontalFader;
        ut.wellTop = aj2_ui::Palette::kFilmTop;
        ut.wellBot = aj2_ui::Palette::kFilmBot;
        ut.wellBorder = juce::Colour(0x42d6d4ce);
        ut.ruleCol = aj2_ui::Palette::kRuleRed;
        ut.headerInk = aj2_ui::Palette::kSilverInk;
        ut.labelInk = aj2_ui::Palette::kSilverInk.withAlpha(0.90f);
        ut.valueInk = aj2_ui::Palette::kLcdElCenter;
        ut.btnOffTop = aj2_ui::Palette::kPadGrey;
        ut.btnOffBot = aj2_ui::Palette::kPadGrey.darker(0.18f);
        ut.btnOnTop = aj2_ui::Palette::kPadRed;
        ut.btnOnBot = aj2_ui::Palette::kPadRed.darker(0.20f);
        ut.analogOnTop = aj2_ui::Palette::kPadCyan;
        ut.analogOnBot = aj2_ui::Palette::kPadCyan.darker(0.22f);
        ut.trackFill = aj2_ui::Palette::kRuleCyan;
        ut.capTop = aj2_ui::Palette::kCapTop;
        ut.capBot = aj2_ui::Palette::kCapBot;
        ut.capAccent = aj2_ui::Palette::kCapRedDot;
        unisonStrip_.setTheme(ut);
        unisonStrip_.fontProvider = [this](float h, bool mono) {
            return mono ? look_.monoMedium(h) : look_.condensedBold(h).withExtraKerningFactor(0.04f);
        };
        unisonStrip_.ccAssignmentProvider = [this](const juce::String& id) {
            return proc_.midiCc().assignment(id);
        };
        unisonStrip_.valueProvider = [this](const juce::String& id) {
            return proc_.midiCc().valueFor(id);
        };
        unisonStrip_.onParamContextMenu = [this](const juce::String& id, juce::Component& anchor, const juce::MouseEvent&) {
            showParamMenu({ id }, anchor);
        };
        unisonStrip_.onParamGroupMenu = [this](const std::vector<juce::String>& ids) { showParamMenu(ids, unisonStrip_); };
        unisonStrip_.onUndoCheckpoint = [this](const char* lbl) { proc_.pushUndoCheckpoint(lbl); };
        stage_.addAndMakeVisible(unisonStrip_);
    }

    // 16x1 LCD & 61-key keybed
    stage_.addAndMakeVisible(lcd_);
    keyboard_.onNoteEvent = [this](int note, int vel) { proc_.sendLocalKey(note, vel); };
    keyboard_.onAftertouchDrag = [this](float at) { proc_.setAftertouch(at); };
    stage_.addAndMakeVisible(keyboard_);

    // Collapsible PG-300 deck (collapsed by default)
    pg300_.onParamContextMenu = [this](const juce::String& id, juce::Component& anchor, const juce::MouseEvent&) {
        showParamMenu({ id }, anchor);
    };
    pg300_.setVisible(false);
    stage_.addAndMakeVisible(pg300_);

    buildHardwareButtonGeometry();
    populateBankSelector();
    layoutStageChildren();

    pg300Expanded_ = proc_.isPg300Expanded();
    pg300_.setVisible(pg300Expanded_);
    pg300ToggleBtn_.chevron = pg300Expanded_ ? SafeTopButton::Chevron::Up : SafeTopButton::Chevron::Down;
    pg300ToggleBtn_.setColour(juce::TextButton::buttonColourId,
                              pg300Expanded_ ? juce::Colour(0xff1e4e60) : aj2_ui::Palette::kTopBarSurface);
    const int targetLogicalH = pg300Expanded_ ? kExpandedH : kCollapsedH;
    int initW = proc_.savedEditorWidth();
    if (initW < 640 || initW > 2400)
        initW = computeFittedWidth(kCollapsedH);
    const int initH = static_cast<int>(std::lround(static_cast<double>(initW) * static_cast<double>(targetLogicalH) / static_cast<double>(kLogicalW)));

    setResizable(true, true);
    getConstrainer()->setFixedAspectRatio(static_cast<double>(kLogicalW) / static_cast<double>(targetLogicalH));
    setResizeLimits(720, static_cast<int>(std::lround(720.0 * targetLogicalH / kLogicalW)),
                    2400, static_cast<int>(std::lround(2400.0 * targetLogicalH / kLogicalW)));
    setSize(initW, initH);

    refreshFromProcessorNow();
    startTimerHz(30);
}

OpenAlphaJuno2Editor::~OpenAlphaJuno2Editor() {
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    fileChooser_.reset();
    if (auditionActive_) {
        auditionActive_ = false;
        proc_.triggerAuditionChord(false);
    }
    releaseAllPerformanceInputs();
    if (volSlider_ != nullptr) volSlider_->cancelActiveGesture();
    unisonStrip_.cancelActiveGesture();
    pg300_.cancelAllGestures();
    settingsDialog_.reset();
    patchBrowser_.reset();
    stage_.setLookAndFeel(nullptr);
    setLookAndFeel(nullptr);
}

int OpenAlphaJuno2Editor::computeFittedWidth(int targetLogicalH) const {
    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        const auto area = disp->userArea;
        const double maxW = static_cast<double>(area.getWidth()) * 0.92;
        const double maxH = static_cast<double>(area.getHeight()) * 0.88;
        const double scale = std::min({ 1.0, maxW / static_cast<double>(kLogicalW), maxH / static_cast<double>(targetLogicalH) });
        return std::clamp(static_cast<int>(std::lround(static_cast<double>(kLogicalW) * scale)), 720, kLogicalW);
    }
    return kLogicalW;
}

void OpenAlphaJuno2Editor::buildHardwareButtonGeometry() {
    buttons_.clear();
    using B = aj2::Button;
    using namespace aj2_ui::Palette;

    // 4 left-cheek rectangular pushbuttons (2x2) + 4 red slit LEDs above each.
    buttons_.push_back({ B::OctDown,     { 78.0f, 224.0f, 35.0f, 23.0f }, kCheekBtnTop, "DOWN", "", true, false, false });
    buttons_.push_back({ B::OctNormal,   { 119.0f, 224.0f, 35.0f, 23.0f }, kCheekBtnTop, "NORMAL", "", true, false, false });
    buttons_.push_back({ B::Portamento,  { 78.0f, 274.0f, 35.0f, 23.0f }, kCheekBtnTop, "PORTA-", "MENTO", true, false, false });
    buttons_.push_back({ B::ChordMemory, { 119.0f, 274.0f, 35.0f, 23.0f }, kCheekBtnTop, "CHORD", "MEMORY", true, false, false });

    ledRects_[0] = { 89.5f, 211.0f, 12.0f, 4.5f };  // OCT DOWN
    ledRects_[1] = { 130.5f, 211.0f, 12.0f, 4.5f }; // OCT NORMAL
    ledRects_[2] = { 89.5f, 261.0f, 12.0f, 4.5f };  // PORTAMENTO
    ledRects_[3] = { 130.5f, 261.0f, 12.0f, 4.5f }; // CHORD MEMORY

    // FILM SHEET A (12 flat membrane pads, x = 192..479).
    constexpr float kPw = 41.0f;
    constexpr float kPh = 19.0f;
    constexpr float kY1 = 129.0f;
    constexpr float kY2 = 171.0f;
    buttons_.push_back({ B::TuneFunc,     { 192.0f, kY1, kPw, kPh }, kPadGrey, "TUNE /", "FUNCTION", false, false, false });
    buttons_.push_back({ B::Midi,         { 238.0f, kY1, kPw, kPh }, kPadGrey, "MIDI", "", false, false, false });
    buttons_.push_back({ B::KeyTranspose, { 192.0f, kY2, kPw, kPh }, kPadGrey, "KEY", "TRANSPOSE", false, false, false });
    buttons_.push_back({ B::DataTransfer, { 238.0f, kY2, kPw, kPh }, kPadCyan, "DATA", "TRANSFER", false, false, false });
    ledRects_[4] = { 206.5f, 159.0f, 12.0f, 4.0f }; // KEY TRANSPOSE

    buttons_.push_back({ B::ParamSelect,  { 300.0f, kY1, kPw, kPh }, kPadGrey, "PARAMETER", "SELECT", false, false, false });
    buttons_.push_back({ B::Value,        { 346.0f, kY1, kPw, kPh }, kPadGrey, "VALUE", "", false, false, false });
    buttons_.push_back({ B::Name,         { 392.0f, kY1, kPw, kPh }, kPadGrey, "NAME", "", false, false, false });
    buttons_.push_back({ B::Write,        { 438.0f, kY1, kPw, kPh }, kPadRed,  "WRITE", "", false, false, false });

    buttons_.push_back({ B::ModRate,      { 300.0f, kY2, kPw, kPh }, kPadGrey, "MOD RATE", "", false, false, false });
    buttons_.push_back({ B::ModDepth,     { 346.0f, kY2, kPw, kPh }, kPadGrey, "MOD DEPTH", "", false, false, false });
    buttons_.push_back({ B::Brilliance,   { 392.0f, kY2, kPw, kPh }, kPadGrey, "BRILLIANCE", "", false, false, false });
    buttons_.push_back({ B::EnvTime,      { 438.0f, kY2, kPw, kPh }, kPadGrey, "ENV TIME", "", false, false, false });

    // FILM SHEET B: GROUP (3 tall vertical pads, no LEDs).
    buttons_.push_back({ B::PresetGroup,    { 743.0f, 143.0f, 12.0f, 45.0f }, kPadGrey, "", "", false, true, false });
    buttons_.push_back({ B::MemoryGroup,    { 771.0f, 143.0f, 12.0f, 45.0f }, kPadGrey, "", "", false, true, false });
    buttons_.push_back({ B::CartridgeGroup, { 799.0f, 143.0f, 12.0f, 45.0f }, kPadGrey, "", "", false, true, false });

    // BANK 1..8 and NUMBER 1..8 (8 horizontal pads each, left-aligned digits).
    static constexpr const char* kDigits[8] = { "1", "2", "3", "4", "5", "6", "7", "8" };
    constexpr float kBx0 = 830.0f;
    constexpr float kBw = 24.0f;
    constexpr float kBh = 16.0f;
    constexpr float kBstep = 27.2f;
    for (int i = 0; i < 8; ++i) {
        const float bx = kBx0 + static_cast<float>(i) * kBstep;
        buttons_.push_back({ static_cast<B>(i),     { bx, 129.0f, kBw, kBh }, kPadGrey, kDigits[i], "", false, false, true });
        buttons_.push_back({ static_cast<B>(8 + i), { bx, 171.0f, kBw, kBh }, kPadGrey, kDigits[i], "", false, false, true });
    }
}

void OpenAlphaJuno2Editor::layoutStageChildren() {
    // Unified 34 px top bar
    int x = 10;
    const int y = 5;
    const int h = 24;
    auto place = [&](juce::Component& c, int w, int gap = 3) {
        c.setBounds(x, y, w, h);
        x += w + gap;
    };
    place(bankBox_, 208, 6);
    place(prevPatchBtn_, 24, 2);
    place(patchBannerBtn_, 286, 2);
    place(nextPatchBtn_, 24, 14);
    place(loadRomBtn_, 74, 4);
    place(importSyxBtn_, 58, 4);
    place(saveSyxBtn_, 48, 12);
    place(abABtn_, 24, 2);
    place(abBBtn_, 24, 2);
    place(abCopyBtn_, 42, 10);
    place(undoBtn_, 44, 3);
    place(redoBtn_, 44, 12);

    // Right-aligned utilities & telemetry
    int rx = kLogicalW - 10;
    statusPillRect_ = { rx - 116, y, 116, h };
    rx -= 122;
    topMeterRect_ = { rx - 94, y, 94, h };
    rx -= 104;
    panicBtn_.setBounds(rx - 52, y, 52, h);
    rx -= 56;
    settingsBtn_.setBounds(rx - 68, y, 68, h);
    rx -= 72;
    pg300ToggleBtn_.setBounds(rx - 78, y, 78, h);

    // Faceplate widgets
    dial_.setBounds(34, 62, 104, 104);
    volSlider_->setBounds(26, 204, 28, 98);
    wheelBay_.setBounds(14, 330, 144, 126);
    lcd_.setBounds(lcdGlassRect_.toNearestInt());
    unisonStrip_.setBounds(514, 39, 546, 52);
    keyboard_.setBounds(172, 244, kLogicalW - 172 - 52, 224);
    pg300_.setBounds(0, kSynthH, kLogicalW, kExpandedStageH - kSynthH);
}

void OpenAlphaJuno2Editor::resized() {
    const auto content = getLocalBounds().withTrimmedBottom(kFooterH);
    const int stageLogicalH = pg300Expanded_ ? kExpandedStageH : kSynthH;
    const float sx = static_cast<float>(content.getWidth()) / static_cast<float>(kLogicalW);
    const float sy = static_cast<float>(content.getHeight()) / static_cast<float>(stageLogicalH);
    const float scale = std::max(0.25f, std::min(sx, sy));
    const float ox = std::max(0.0f, (static_cast<float>(content.getWidth()) - static_cast<float>(kLogicalW) * scale) * 0.5f);
    const float oy = std::max(0.0f, (static_cast<float>(content.getHeight()) - static_cast<float>(stageLogicalH) * scale) * 0.5f);
    stage_.setTransform({});
    stage_.setBounds(0, 0, kLogicalW, stageLogicalH);
    stage_.setTransform(juce::AffineTransform::scale(scale).translated(ox, oy));

    // Persist ONLY collapsed size (never save expanded PG-300 height!).
    if (!pg300Expanded_ && getWidth() >= 640)
        proc_.setSavedCollapsedEditorSize(getWidth(), getHeight());

    if (patchBrowser_ != nullptr && patchBrowser_->isVisible())
        patchBrowser_->setBounds(content.reduced(24, 36).withHeight(std::max(320, content.getHeight() - 56)));
    if (settingsDialog_ != nullptr && settingsDialog_->isVisible())
        settingsDialog_->setBounds(content.reduced(40, 36).withHeight(std::max(340, content.getHeight() - 56)));
}

void OpenAlphaJuno2Editor::setPg300Expanded(bool expanded) {
    if (pg300Expanded_ == expanded) return;
    pg300Expanded_ = expanded;
    proc_.setPg300Expanded(expanded);
    pg300_.setVisible(expanded);
    pg300ToggleBtn_.chevron = expanded ? SafeTopButton::Chevron::Up : SafeTopButton::Chevron::Down;
    pg300ToggleBtn_.setColour(juce::TextButton::buttonColourId,
                              expanded ? juce::Colour(0xff1e4e60) : aj2_ui::Palette::kTopBarSurface);

    const int logicalH = expanded ? kExpandedH : kCollapsedH;
    const int curW = std::max(720, getWidth());
    const int maxW = computeFittedWidth(logicalH);
    const int nextW = std::min(curW, maxW);
    const int nextH = static_cast<int>(std::lround(static_cast<double>(nextW) * static_cast<double>(logicalH) / static_cast<double>(kLogicalW)));
    getConstrainer()->setFixedAspectRatio(static_cast<double>(kLogicalW) / static_cast<double>(logicalH));
    setResizeLimits(720, static_cast<int>(std::lround(720.0 * logicalH / kLogicalW)),
                    2400, static_cast<int>(std::lround(2400.0 * logicalH / kLogicalW)));
    setSize(nextW, nextH);
    bloomValid_ = false;
    stage_.repaint();
}

void OpenAlphaJuno2Editor::setClassicBenderMode(bool classic) {
    wheelBay_.setClassicBenderMode(classic);
}

void OpenAlphaJuno2Editor::rebuildStaticBgIfNeeded(double scaleFactor) {
    const double sf = std::clamp(scaleFactor, 1.0, 4.0);
    if (staticBg_.isValid() && std::abs(sf - staticBgScale_) < 0.01 && staticBgExpanded_ == pg300Expanded_)
        return;
    staticBgScale_ = sf;
    staticBgExpanded_ = pg300Expanded_;
    const int lh = pg300Expanded_ ? kExpandedStageH : kSynthH;
    staticBg_ = look_.bakeChassisBase(kLogicalW, lh, sf, pg300Expanded_);
    litBackdrop_ = juce::Image(juce::Image::ARGB, staticBg_.getWidth(), staticBg_.getHeight(), true, juce::SoftwareImageType());
    bloomValid_ = false;
}

void OpenAlphaJuno2Editor::rebuildLitBackdropIfNeeded(const aj2::PanelLeds& leds) {
    if (bloomValid_ && leds == lastBloomLeds_)
        return;
    lastBloomLeds_ = leds;
    bloomValid_ = true;

    const int bw = staticBg_.getWidth();
    const int bh = staticBg_.getHeight();
    if (bw <= 0 || bh <= 0) return;

    // Only compute bloom across the upper 470 logical px synth chassis for speed & crispness.
    const int maskW = std::max(64, kLogicalW / 2);
    const int maskH = std::max(64, kSynthH / 2);
    bloom_.ensureSize(maskW, maskH);
    bloom_.clearEmissive();

    // LCD EL backlight is ALWAYS emissive in both ROM and zero-ROM standalone modes!
    const float sx = static_cast<float>(maskW) / static_cast<float>(kLogicalW);
    const float sy = static_cast<float>(maskH) / static_cast<float>(kSynthH);
    const juce::Rectangle<float> lcdEm(lcdGlassRect_.getX() * sx, lcdGlassRect_.getY() * sy,
                                       lcdGlassRect_.getWidth() * sx, lcdGlassRect_.getHeight() * sy);
    bloom_.addEmissiveRect(lcdEm.expanded(0.8f, 0.6f), aj2_ui::Palette::kLcdElHalo, 0.42f, 2.0f);

    const bool lit[5] = { leds.octDown, leds.octNormal, leds.portamento, leds.chordMemory, leds.keyTranspose };
    for (int i = 0; i < 5; ++i) {
        if (!lit[i]) continue;
        const auto& lr = ledRects_[static_cast<size_t>(i)];
        bloom_.addEmissiveRect({ lr.getX() * sx - 0.5f, lr.getY() * sy - 0.5f, lr.getWidth() * sx + 1.0f, lr.getHeight() * sy + 1.0f },
                               aj2_ui::Palette::kLedHalo, 1.65f, 1.0f);
    }
    bloom_.blur();

    // Copy base (plus deck if expanded) and additively composite bloom into the synth region.
    {
        juce::Graphics g(litBackdrop_);
        g.drawImageAt(staticBg_, 0, 0);
    }
    const int synthPxH = std::min(bh, static_cast<int>(std::ceil(static_cast<double>(kSynthH) * staticBgScale_)));
    auto baseClip = staticBg_.getClippedImage({ 0, 0, bw, synthPxH });
    auto dstClip = litBackdrop_.getClippedImage({ 0, 0, bw, synthPxH });
    bloom_.compositeAdditive(baseClip, dstClip, 0.66f);
}

void OpenAlphaJuno2Editor::paintTopBar(juce::Graphics& g) const {
    using namespace aj2_ui::Palette;
    g.setColour(kTopBarBg);
    g.fillRect(0, 0, kLogicalW, kTopBarH);
    g.setColour(kTopBarBorder);
    g.fillRect(0, kTopBarH - 1, kLogicalW, 1);

    // Compact stereo meter
    if (!topMeterRect_.isEmpty()) {
        const auto mr = topMeterRect_.toFloat();
        g.setColour(kTopBarSurface);
        g.fillRoundedRectangle(mr, 3.0f);
        g.setColour(kTopBarBorder);
        g.drawRoundedRectangle(mr, 3.0f, 1.0f);
        const float bw = mr.getWidth() - 12.0f;
        const auto drawBar = [&](float by, float pk) {
            g.setColour(juce::Colour(0xff0b0c0e));
            g.fillRect(mr.getX() + 6.0f, by, bw, 4.5f);
            const float n = std::clamp(pk, 0.0f, 1.0f);
            const juce::Colour c = (pk >= 0.99f) ? kPadRed : ((pk >= 0.78f) ? juce::Colour(0xfff2b441) : kPadCyan);
            g.setColour(c);
            g.fillRect(mr.getX() + 6.0f, by, bw * n, 4.5f);
        };
        drawBar(mr.getY() + 6.0f, lastSnap_.peakL);
        drawBar(mr.getY() + 13.0f, lastSnap_.peakR);
    }

    // Engine / ROM status pill
    if (!statusPillRect_.isEmpty()) {
        const auto sr = statusPillRect_.toFloat();
        g.setColour(lastSnap_.romLoaded ? juce::Colour(0xff142c22) : juce::Colour(0xff15242c));
        g.fillRoundedRectangle(sr, 3.0f);
        g.setColour(lastSnap_.romLoaded ? juce::Colour(0xff38b878) : kRuleCyan.withAlpha(0.7f));
        g.drawRoundedRectangle(sr, 3.0f, 0.9f);
        int voices = 0;
        for (const auto& v : lastSnap_.voices) {
            if (v.active) ++voices;
        }
        const juce::String txt = (lastSnap_.romLoaded ? "8032 ROM" : "NO-ROM") + juce::String("  V:") + juce::String(voices);
        g.setColour(kTopBarInk);
        g.setFont(look_.condensedBold(10.0f).withExtraKerningFactor(0.05f));
        g.drawText(txt, sr, juce::Justification::centred, false);
    }
}

void OpenAlphaJuno2Editor::paintFaceplateSilkscreen(juce::Graphics& g) const {
    using namespace aj2_ui::Palette;

    // Upper gunmetal bezel wordmarks (drawn crisp AFTER bloom at full device resolution).
    look_.drawBrandWordmark(g, { 242.0f, 52.0f, 152.0f, 32.0f }, kBrandInk);
    look_.drawAlphaJuno2Wordmark(g, { 1114.0f, 49.0f, 218.0f, 34.0f }, kBrandInk);

    // Left-cheek silkscreen labels (single VOLUME slider, vector alpha + "-DIAL", OCT TRANSPOSE).
    g.setColour(kSilverInk.withAlpha(0.92f));
    {
        const float ax = 72.5f;
        const float ay = 175.6f;
        juce::Path ap;
        ap.addEllipse(ax, ay - 2.3f, 3.6f, 4.6f);
        ap.startNewSubPath(ax + 3.0f, ay - 2.1f);
        ap.quadraticTo(ax + 4.0f, ay + 1.6f, ax + 5.2f, ay + 2.1f);
        ap.startNewSubPath(ax + 2.8f, ay + 2.0f);
        ap.quadraticTo(ax + 4.0f, ay - 1.2f, ax + 4.9f, ay - 2.1f);
        g.strokePath(ap, juce::PathStrokeType(1.05f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setFont(look_.semiCondensedBold(9.5f).withExtraKerningFactor(0.05f));
    g.drawText("-DIAL", juce::Rectangle<float>{ 78.5f, 169.0f, 36.0f, 13.0f }, juce::Justification::centredLeft, false);
    g.setFont(look_.condensedBold(9.2f).withExtraKerningFactor(0.05f));
    g.drawText("OCT TRANSPOSE", 74.0f, 194.0f, 84.0f, 12.0f, juce::Justification::centred, false);
    g.drawText("VOLUME", 10.0f, 303.0f, 58.0f, 12.0f, juce::Justification::centred, false);
    g.setFont(look_.condensedBold(6.8f));
    g.drawText("MAX", 11.0f, 204.0f, 18.0f, 9.0f, juce::Justification::centredRight, false);
    g.drawText("MIN", 11.0f, 290.0f, 18.0f, 9.0f, juce::Justification::centredRight, false);

    // FILM SHEET A ruled headings
    const auto hdrFont = look_.condensedBold(8.2f).withExtraKerningFactor(0.06f);
    drawRuledHeading(g, 300.0f, 479.0f, 119.5f, "EDIT", kSilverInk.withAlpha(0.82f), kSilverInk, hdrFont);
    drawRuledHeading(g, 300.0f, 479.0f, 161.5f, "TONE MODIFY", kSilverInk.withAlpha(0.82f), kSilverInk, hdrFont);

    // LCD housing header
    g.setColour(kSilverInk.withAlpha(0.92f));
    g.setFont(look_.condensedBold(7.8f).withExtraKerningFactor(0.04f));
    g.drawText("PROGRAMMABLE POLYPHONIC SYNTHESIZER JU-2", 506.0f, 128.0f, 208.0f, 12.0f, juce::Justification::centred, false);

    // FILM SHEET B ruled headings (vermilion-red rules over GROUP, BANK, NUMBER).
    drawRuledHeading(g, 738.0f, 816.0f, 119.5f, "GROUP", kRuleRed, kRuleRed, hdrFont);
    g.setColour(kSilverInk.withAlpha(0.92f));
    g.setFont(look_.condensedBold(7.0f));
    g.drawText("PRESET", 731.0f, 128.5f, 36.0f, 11.0f, juce::Justification::centred, false);
    g.drawText("MEMORY", 759.0f, 128.5f, 36.0f, 11.0f, juce::Justification::centred, false);
    g.drawText("CARTRIDGE", 784.0f, 128.5f, 42.0f, 11.0f, juce::Justification::centred, false);

    drawRuledHeading(g, 830.0f, 1044.4f, 119.5f, "BANK", kRuleRed, kRuleRed, hdrFont);
    drawRuledHeading(g, 830.0f, 1044.4f, 161.5f, "NUMBER", kRuleRed, kRuleRed, hdrFont);

    // Cyan sub-labels below NUMBER 1..4 (DUMP/LOAD BULK, SAVE/LOAD CARTRIDGE).
    g.setColour(kSilverInk.withAlpha(0.88f));
    g.setFont(look_.condensedBold(6.8f));
    g.drawText("DUMP", juce::Rectangle<float>{ 829.0f, 188.5f, 26.0f, 9.0f }, juce::Justification::centred, false);
    g.drawText("LOAD", juce::Rectangle<float>{ 856.2f, 188.5f, 26.0f, 9.0f }, juce::Justification::centred, false);
    g.drawText("SAVE", juce::Rectangle<float>{ 883.4f, 188.5f, 26.0f, 9.0f }, juce::Justification::centred, false);
    g.drawText("LOAD", juce::Rectangle<float>{ 910.6f, 188.5f, 26.0f, 9.0f }, juce::Justification::centred, false);
    const auto subFont = look_.condensedBold(6.9f).withExtraKerningFactor(0.05f);
    drawRuledHeading(g, 830.0f, 881.2f, 200.5f, "BULK", kRuleCyan, kRuleCyan, subFont);
    drawRuledHeading(g, 884.4f, 935.6f, 200.5f, "CARTRIDGE", kRuleCyan, kRuleCyan, subFont);

    // Three right-side reference charts (TUNE/FUNCTION & MIDI, WAVEFORM, ENV).
    look_.drawReferenceCharts(g,
                              { 1062.0f, 114.0f, 144.0f, 88.0f },
                              { 1211.0f, 114.0f, 74.0f, 88.0f },
                              { 1290.0f, 114.0f, 84.0f, 88.0f });
}

void OpenAlphaJuno2Editor::paintHardwareButtonsAndLeds(juce::Graphics& g) const {
    const int curBank = lastSnap_.activeSlot / 8;
    const int curNum = lastSnap_.activeSlot % 8;
    for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
        const auto& b = buttons_[static_cast<size_t>(i)];
        const bool pressed = (i == pressedBtnIdx_);
        const bool hovered = (i == hoveredBtnIdx_);
        if (b.isCheekBtn) {
            look_.drawCheekButton(g, b.rect, b.line1, b.line2, pressed, hovered);
            continue;
        }
        bool activeHint = false;
        const uint8_t code = static_cast<uint8_t>(b.button);
        if (b.button == aj2::Button::PresetGroup && lastSnap_.activeGroup == 0) activeHint = true;
        if (b.button == aj2::Button::MemoryGroup && lastSnap_.activeGroup == 1) activeHint = true;
        if (b.button == aj2::Button::CartridgeGroup && lastSnap_.activeGroup == 2) activeHint = true;
        if (code < 8 && static_cast<int>(code) == curBank) activeHint = true;
        if (code >= 8 && code < 16 && static_cast<int>(code - 8) == curNum) activeHint = true;
        look_.drawMembranePad(g, b.rect, b.fill, b.line1, b.line2, b.leftDigit, pressed, hovered, activeHint);
    }

    const bool lit[5] = {
        lastSnap_.leds.octDown, lastSnap_.leds.octNormal,
        lastSnap_.leds.portamento, lastSnap_.leds.chordMemory, lastSnap_.leds.keyTranspose
    };
    for (int i = 0; i < 5; ++i)
        aj2_ui::Aj2Look::drawRedSlitLed(g, ledRects_[static_cast<size_t>(i)], lit[i]);
}

void OpenAlphaJuno2Editor::paintStage(juce::Graphics& g) {
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    const double sf = g.getInternalContext().getPhysicalPixelScaleFactor();
    rebuildStaticBgIfNeeded(sf);
    rebuildLitBackdropIfNeeded(lastSnap_.leds);
    if (litBackdrop_.isValid())
        g.drawImage(litBackdrop_, stage_.getLocalBounds().toFloat());
    paintTopBar(g);
    paintFaceplateSilkscreen(g);
    paintHardwareButtonsAndLeds(g);

    if (lastSnap_.statusToast[0] != '\0') {
        const juce::Rectangle<float> tr(500.0f, 220.0f, 440.0f, 21.0f);
        g.setColour(juce::Colour(0xdc12181c));
        g.fillRoundedRectangle(tr, 4.0f);
        g.setColour(aj2_ui::Palette::kRuleCyan);
        g.drawRoundedRectangle(tr, 4.0f, 1.0f);
        g.setColour(aj2_ui::Palette::kLcdElCenter);
        g.setFont(look_.semiCondensedBold(11.5f));
        g.drawText(lastSnap_.statusToast, tr, juce::Justification::centred, true);
    }
}

void OpenAlphaJuno2Editor::paint(juce::Graphics& g) {
    using namespace aj2_ui::Palette;
    g.fillAll(kTopBarBg);

    const auto footer = getLocalBounds().removeFromBottom(kFooterH);
    g.setColour(kTopBarBorder);
    g.fillRect(footer.getX(), footer.getY(), footer.getWidth(), 1);
    g.setColour(kTopBarMuted);
    g.setFont(look_.monoMedium(10.5f));
    g.drawText("v" JucePlugin_VersionString,
               footer.reduced(8, 1).withTrimmedRight(18),
               juce::Justification::centredRight, false);
}

void OpenAlphaJuno2Editor::paintOverChildren(juce::Graphics& g) {
    if (!dragHover_) return;
    const auto b = getLocalBounds().toFloat().reduced(8.0f);
    g.setColour(juce::Colour(0xba0b161c));
    g.fillRoundedRectangle(b, 8.0f);
    g.setColour(aj2_ui::Palette::kRuleCyan);
    g.drawRoundedRectangle(b, 8.0f, 2.5f);
    g.setColour(aj2_ui::Palette::kLcdElCenter);
    g.setFont(look_.displayBold(22.0f));
    g.drawText("DROP ALPHA JUNO-2 EPROM (.BIN/.ROM/.ZIP) OR SYSEX (.SYX/.MID)",
               b, juce::Justification::centred, true);
}

void OpenAlphaJuno2Editor::stageMouseDown(const juce::MouseEvent& e) {
    if (aj2_ui::isMenuTrigger(e)) {
        for (const auto& btn : buttons_) {
            if (!btn.rect.expanded(2.0f).contains(e.position))
                continue;
            const auto area = stage_.localAreaToGlobal(btn.rect.toNearestInt());
            if (btn.button == aj2::Button::Portamento) {
                showParamMenu({ "porta_on" }, stage_, area);
                return;
            }
            if (btn.button == aj2::Button::TuneFunc) {
                showParamMenu({ "master_tune" }, stage_, area);
                return;
            }
            return;
        }
        return;
    }
    if (!e.mods.isLeftButtonDown())
        return;
    for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
        if (buttons_[static_cast<size_t>(i)].rect.expanded(2.0f).contains(e.position)) {
            pressedBtnIdx_ = i;
            proc_.pressButton(buttons_[static_cast<size_t>(i)].button, true);
            stage_.repaint();
            return;
        }
    }
}

void OpenAlphaJuno2Editor::stageMouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) return;
    if (pressedBtnIdx_ < 0) return;
    const int idx = pressedBtnIdx_;
    pressedBtnIdx_ = -1;
    proc_.pressButton(buttons_[static_cast<size_t>(idx)].button, false);
    stage_.repaint();
}

void OpenAlphaJuno2Editor::stageMouseMove(const juce::MouseEvent& e) {
    int hit = -1;
    for (int i = 0; i < static_cast<int>(buttons_.size()); ++i) {
        if (buttons_[static_cast<size_t>(i)].rect.expanded(2.0f).contains(e.position)) {
            hit = i;
            break;
        }
    }
    juce::String tip;
    if (hit >= 0) {
        tip = tooltipForHardwareButton(buttons_[static_cast<size_t>(hit)].button);
    } else if (topMeterRect_.toFloat().contains(e.position)) {
        tip = "Stereo Output Level Meter (L / R)";
    } else if (statusPillRect_.toFloat().contains(e.position)) {
        tip = lastSnap_.romLoaded ? "Engine Status: 8032 Hardware ROM Active" : "Engine Status: Zero-ROM Standalone Analog Engine";
    }
    if (stage_.getTooltip() != tip)
        stage_.setTooltip(tip);
    if (hit != hoveredBtnIdx_) {
        hoveredBtnIdx_ = hit;
        stage_.repaint();
    }
}

void OpenAlphaJuno2Editor::stageMouseExit(const juce::MouseEvent&) {
    stage_.setTooltip({});
    if (hoveredBtnIdx_ >= 0) {
        hoveredBtnIdx_ = -1;
        stage_.repaint();
    }
}

void OpenAlphaJuno2Editor::timerCallback() {
    ++blinkTick_;
    refreshFromProcessorNow();
}

void OpenAlphaJuno2Editor::refreshFromProcessorNow() {
    const auto snap = proc_.getUiSnapshot();
    proc_.syncApvtsFromSnapshotIfNeeded(snap);
    syncUiFromSnapshot(snap);
}

void OpenAlphaJuno2Editor::syncUiFromSnapshot(const Aj2UiSnapshotPod& snap) {
    const bool ledsChanged = !(snap.leds == lastSnap_.leds);
    const bool slotChanged = (snap.activeGroup != lastSnap_.activeGroup || snap.activeSlot != lastSnap_.activeSlot);
    const bool bankChanged = std::strcmp(snap.activeBankId, lastSnap_.activeBankId) != 0;
    const bool toastChanged = std::strcmp(snap.statusToast, lastSnap_.statusToast) != 0;
    lastSnap_ = snap;

    if (bankChanged) {
        const auto& banks = proc_.patchManager().banks();
        for (size_t i = 0; i < banks.size(); ++i) {
            if (banks[i].id == snap.activeBankId) {
                bankBox_.setSelectedId(static_cast<int>(i) + 1, juce::dontSendNotification);
                break;
            }
        }
    }

    lcd_.setSnapshot(snap.lcd, (blinkTick_ & 16u) != 0u);
    keyboard_.setActiveNotes(snap.activeNotes);
    wheelBay_.setFromHost(snap.pitchBend, snap.modWheel);
    if (volSlider_ != nullptr) {
        const float mv = proc_.midiCc().valueFor("master_volume");
        volSlider_->setNormValueFromHost(std::clamp(mv / 1.5f, 0.0f, 1.0f));
        const int cc = proc_.midiCc().assignment("master_volume");
        const juce::String ccTag = (cc >= 0) ? (" [CC " + juce::String(cc) + "]") : juce::String{};
        volSlider_->setTooltip("Master Output Volume: " + juce::String(juce::roundToInt(mv * 100.0f)) + "%" + ccTag
                               + " — Double-click to reset to 85%; right-click or Alt-click for Lock / CC / Value");
    }
    unisonStrip_.syncFromProcessor();
    if (pg300Expanded_)
        pg300_.syncFromSnapshot(snap);

    const char prefix = (snap.activeGroup == 0) ? 'P' : ((snap.activeGroup == 1) ? 'M' : 'C');
    const juce::String banner = (snap.patchDirty ? "* " : "")
        + juce::String(aj2::formatSlotLabel(prefix, snap.activeSlot)) + "  "
        + juce::String(snap.activeProgramName).trim();
    if (patchBannerBtn_.getButtonText() != banner)
        patchBannerBtn_.setButtonText(banner);

    const int ab = proc_.abActiveSlot();
    abABtn_.setColour(juce::TextButton::buttonColourId, ab == 0 ? juce::Colour(0xff1e4e60) : aj2_ui::Palette::kTopBarSurface);
    abBBtn_.setColour(juce::TextButton::buttonColourId, ab == 1 ? juce::Colour(0xff1e4e60) : aj2_ui::Palette::kTopBarSurface);
    abCopyBtn_.setButtonText(ab == 0 ? "A>B" : "B>A");
    undoBtn_.setEnabled(proc_.canUndo());
    redoBtn_.setEnabled(proc_.canRedo());
    loadRomBtn_.setColour(juce::TextButton::buttonColourId,
                          snap.romLoaded ? aj2_ui::Palette::kTopBarSurface : juce::Colour(0xff19313c));

    if (patchBrowser_ != nullptr && patchBrowser_->isVisible())
        patchBrowser_->setCurrentPatchUri(snap.activePatchUri, snap.patchDirty);

    if (ledsChanged || slotChanged || toastChanged) {
        stage_.repaint();
        return;
    }
    stage_.repaint(topMeterRect_.getUnion(statusPillRect_));
}

void OpenAlphaJuno2Editor::populateBankSelector() {
    bankBox_.clear(juce::dontSendNotification);
    const auto& banks = proc_.patchManager().banks();
    int id = 1;
    int selectedId = 1;
    for (const auto& b : banks) {
        bankBox_.addItem(b.name, id);
        if (b.id == lastSnap_.activeBankId) selectedId = id;
        ++id;
    }
    if (bankBox_.getNumItems() > 0)
        bankBox_.setSelectedId(selectedId, juce::dontSendNotification);
}

juce::Rectangle<int> OpenAlphaJuno2Editor::logicalToScreenRect(juce::Component& target) const {
    return target.getScreenBounds();
}

void OpenAlphaJuno2Editor::showParamMenu(std::vector<juce::String> paramIds, juce::Component& anchor,
                                         juce::Rectangle<int> screenTarget) {
    const auto targetRect = screenTarget.isEmpty() ? logicalToScreenRect(anchor) : screenTarget;
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    proc_.midiCc().showMenu(std::move(paramIds), anchor, &look_, targetRect,
        [safe](bool isOpen) {
            if (safe == nullptr) return;
            safe->openMenuCount_ = std::max(0, safe->openMenuCount_ + (isOpen ? 1 : -1));
        },
        [safe](const juce::String&) {
            if (safe == nullptr) return;
            safe->proc_.pushUndoCheckpoint("menu");
        });
}

void OpenAlphaJuno2Editor::releaseAllPerformanceInputs() {
    for (int n = 0; n < 128; ++n) {
        if (qwertyHeldNotes_[static_cast<size_t>(n)]) {
            qwertyHeldNotes_[static_cast<size_t>(n)] = false;
            proc_.sendLocalKey(n, 0);
        }
    }
    keyboard_.releaseMouseNote();
    wheelBay_.releasePitchSpring();
    if (pressedBtnIdx_ >= 0) {
        proc_.pressButton(buttons_[static_cast<size_t>(pressedBtnIdx_)].button, false);
        pressedBtnIdx_ = -1;
    }
}

void OpenAlphaJuno2Editor::focusLost(FocusChangeType) {
    releaseAllPerformanceInputs();
}

void OpenAlphaJuno2Editor::syncQwertyKeys(const std::function<bool(int)>& isKeyDownFn,
                                          juce::ModifierKeys mods,
                                          bool forceEnable) {
    const bool enabled = forceEnable || proc_.getExtendedSettings().qwertyCaptureEnabled
        || proc_.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    const bool editorFocused = juce::Component::getCurrentlyModalComponent() != nullptr
        || dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr
        || isBrowserOverlayOpen() || isSettingsOverlayOpen();
    const bool blocked = !enabled || editorFocused || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();

    if (blocked) {
        for (int n = 0; n < 128; ++n) {
            if (qwertyHeldNotes_[static_cast<size_t>(n)]) {
                qwertyHeldNotes_[static_cast<size_t>(n)] = false;
                proc_.sendLocalKey(n, 0);
            }
        }
        return;
    }
    for (const auto& k : kQwertyMap) {
        const bool down = isKeyDownFn && isKeyDownFn(k.keyCode);
        bool& held = qwertyHeldNotes_[static_cast<size_t>(k.midiNote)];
        if (down && !held) { held = true; proc_.sendLocalKey(k.midiNote, 108); }
        if (!down && held) { held = false; proc_.sendLocalKey(k.midiNote, 0); }
    }
}

bool OpenAlphaJuno2Editor::keyPressed(const juce::KeyPress& key) {
    if (juce::Component::getCurrentlyModalComponent() != nullptr) return false;
    if (key == juce::KeyPress::escapeKey) {
        if (proc_.midiCc().isLearning()) {
            proc_.midiCc().cancelLearn();
            refreshFromProcessorNow();
            return true;
        }
        ++auditionGen_;
        if (auditionActive_) {
            auditionActive_ = false;
            proc_.triggerAuditionChord(false);
        }
        releaseAllPerformanceInputs();
        if (isSettingsOverlayOpen()) { toggleSettingsOverlay(false); return true; }
        if (isBrowserOverlayOpen()) { toggleBrowserOverlay(false); return true; }
        proc_.allNotesOff();
        return true;
    }
    const bool textFocused = dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr;
    if (key.getModifiers().isCommandDown() && !textFocused
        && !isBrowserOverlayOpen() && !isSettingsOverlayOpen()
        && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
        if (key.getModifiers().isShiftDown()) { proc_.performRedo(); return true; }
        proc_.performUndo();
        return true;
    }
    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown())
        return false;
    return false;
}

bool OpenAlphaJuno2Editor::keyStateChanged(bool) {
    syncQwertyKeys([](int code) { return juce::KeyPress::isKeyCurrentlyDown(code); },
                   juce::ModifierKeys::getCurrentModifiers(), false);
    return false;
}

bool OpenAlphaJuno2Editor::isInterestedInFileDrag(const juce::StringArray& files) {
    const auto plan = classifyDroppedFiles(files);
    return !plan.romFiles.empty() || !plan.patchFiles.empty();
}

void OpenAlphaJuno2Editor::fileDragEnter(const juce::StringArray&, int, int) {
    dragHover_ = true;
    repaint();
}

void OpenAlphaJuno2Editor::fileDragExit(const juce::StringArray&) {
    dragHover_ = false;
    repaint();
}

void OpenAlphaJuno2Editor::filesDropped(const juce::StringArray& files, int, int) {
    dragHover_ = false;
    const auto plan = classifyDroppedFiles(files);
    for (const auto& f : plan.romFiles)
        proc_.loadRomFromFile(f);
    for (const auto& f : plan.patchFiles) {
        if (!proc_.loadSysexFromFile(f) && f.getFileExtension().equalsIgnoreCase(".zip"))
            proc_.loadRomFromFile(f);
    }
    populateBankSelector();
    refreshFromProcessorNow();
    repaint();
}

void OpenAlphaJuno2Editor::toggleBrowserOverlay(bool show) {
    if (!show) {
        ++auditionGen_;
        if (auditionActive_) {
            auditionActive_ = false;
            proc_.triggerAuditionChord(false);
        }
        releaseAllPerformanceInputs();
        if (patchBrowser_ != nullptr) patchBrowser_->setVisible(false);
        repaint();
        return;
    }
    toggleSettingsOverlay(false);
    if (patchBrowser_ == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord& r) { proc_.loadPatchRecord(r); populateBankSelector(); refreshFromProcessorNow(); };
        cb.onAutoAudition = [this]() {
            const uint64_t gen = ++auditionGen_;
            if (auditionActive_)
                proc_.triggerAuditionChord(false);
            proc_.triggerAuditionChord(true);
            auditionActive_ = true;
            juce::Timer::callAfterDelay(280, [safe = juce::Component::SafePointer<OpenAlphaJuno2Editor>(this), gen]() {
                if (safe == nullptr || safe->auditionGen_ != gen)
                    return;
                safe->auditionActive_ = false;
                safe->proc_.triggerAuditionChord(false);
            });
        };
        cb.onSavePatch = [this](const juce::String& n, const juce::String& c) { proc_.saveCurrentPatchToUserBank(n, c); populateBankSelector(); };
        cb.onSavePatchAs = cb.onSavePatch;
        cb.onRevertPatch = [this]() { proc_.revertToSavedPatch(); refreshFromProcessorNow(); };
        cb.onInitPatch = [this]() { proc_.initPatch(); refreshFromProcessorNow(); };
        cb.onMutatePatch = [this](float a) { proc_.mutateCurrentPatch(a); refreshFromProcessorNow(); };
        cb.onCopyPatch = [this]() { proc_.copyPatchToClipboard(); };
        cb.onPastePatch = [this]() { proc_.pastePatchFromClipboard(); refreshFromProcessorNow(); };
        cb.onImportFiles = [this]() { openSysexImportChooser(); };
        cb.onExportSyx = [this]() { openSysexExportChooser(); };
        cb.onExportZip = [this]() { openPatchZipExportChooser(); };
        cb.onCreateUserBank = [this](const juce::String& n) { proc_.createUserPatchBank(n); populateBankSelector(); };
        cb.onRenameUserBank = [this](const juce::String& id, const juce::String& n) { proc_.renameUserPatchBank(id, n); populateBankSelector(); };
        cb.onDuplicateUserBank = [this](const juce::String& id) { proc_.duplicateUserPatchBank(id); populateBankSelector(); };
        cb.onDeleteUserBank = [this](const juce::String& id) { proc_.deleteUserPatchBank(id); populateBankSelector(); };
        cb.onRescan = [this]() { proc_.rebuildPatchManagerBanks(); populateBankSelector(); };
        cb.onStopAudition = [this]() {
            ++auditionGen_;
            if (auditionActive_) {
                auditionActive_ = false;
                proc_.triggerAuditionChord(false);
            }
            releaseAllPerformanceInputs();
        };
        cb.onClose = [this]() { toggleBrowserOverlay(false); };
        patchBrowser_ = std::make_unique<suite::PatchBrowserComponent>(proc_.patchManager(), std::move(cb));
        patchBrowser_->setLookAndFeel(&look_);
        patchBrowser_->setTheme(suite::ToolbarTheme::forTheme(suite::UiTheme::DarkGraphite, aj2_ui::Palette::kRuleCyan));
        addChildComponent(*patchBrowser_);
    }
    patchBrowser_->reload();
    patchBrowser_->setCurrentPatchUri(lastSnap_.activePatchUri, lastSnap_.patchDirty);
    patchBrowser_->setVisible(true);
    patchBrowser_->toFront(true);
    resized();
}

void OpenAlphaJuno2Editor::toggleSettingsOverlay(bool show) {
    if (!show) {
        settingsDialog_.reset();
        return;
    }
    toggleBrowserOverlay(false);
    auto hwInfo = proc_.buildHardwareRomInfo();
    hwInfo.onBrowseRom = [this]() { openRomChooser(); };
    hwInfo.onBackupNvram = [this]() { openNvramBackupChooser(); };
    hwInfo.onRestoreNvram = [this]() { openNvramRestoreChooser(); };
    suite::ExtendedSettingsDialog::Callbacks cb;
    cb.onSettingsChanged = [this](const suite::ExtendedSettings& next) {
        proc_.applyExtendedSettings(next);
        setClassicBenderMode(next.useClassicBender);
        dial_.setScrollWheelEnabled(next.scrollWheelEnabled);
        volSlider_->setScrollWheelEnabled(next.scrollWheelEnabled);
        wheelBay_.setScrollWheelEnabled(next.scrollWheelEnabled);
        pg300_.setScrollWheelEnabled(next.scrollWheelEnabled);
        unisonStrip_.setScrollWheelEnabled(next.scrollWheelEnabled);
        if (next.tooltipsEnabled && tooltipWindow_ == nullptr)
            tooltipWindow_ = std::make_unique<juce::TooltipWindow>(this, 500);
        if (!next.tooltipsEnabled)
            tooltipWindow_.reset();
    };
    cb.onSaveDefaults = [this]() { proc_.getExtendedSettings().saveDefaults("OpenAM-AlphaJuno2"); };
    cb.onSaveCcProfile = [this](const juce::File& f) { proc_.midiCc().saveProfile(f); };
    cb.onLoadCcProfile = [this](const juce::File& f) {
        if (proc_.midiCc().loadProfile(f) && settingsDialog_ != nullptr)
            settingsDialog_->refreshCcSummary();
    };
    cb.onClose = [this]() {
        juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
        juce::MessageManager::callAsync([safe]() {
            if (safe != nullptr) safe->settingsDialog_.reset();
        });
    };
    settingsDialog_ = std::make_unique<suite::ExtendedSettingsDialog>(
        proc_.getExtendedSettings(), &proc_.midiCc(), hwInfo, std::move(cb), "OpenAM-AlphaJuno2");
    settingsDialog_->setLookAndFeel(&look_);
    settingsDialog_->setTheme(suite::ToolbarTheme::forTheme(suite::UiTheme::DarkGraphite, aj2_ui::Palette::kRuleCyan));
    addAndMakeVisible(*settingsDialog_);
    settingsDialog_->toFront(true);
    resized();
}

void OpenAlphaJuno2Editor::openRomChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Select Alpha Juno-2 EPROM (.bin/.rom/.zip)", juce::File{}, "*.bin;*.rom;*.zip");
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr) return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                safe->proc_.loadRomFromFile(f);
                safe->refreshFromProcessorNow();
            }
        });
}

void OpenAlphaJuno2Editor::openSysexImportChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Import Alpha Juno / MKS-50 SysEx", juce::File{}, "*.syx;*.mid;*.zip");
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr) return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                safe->proc_.loadSysexFromFile(f);
                safe->populateBankSelector();
                safe->refreshFromProcessorNow();
            }
        });
}

void OpenAlphaJuno2Editor::openSysexExportChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Export Current Tone (.syx)", juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile("aj2_tone.syx"), "*.syx");
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr) return;
            const auto f = fc.getResult();
            if (f != juce::File{}) safe->proc_.exportCurrentToneSysex(f);
        });
}

void OpenAlphaJuno2Editor::openNvramBackupChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Backup SRAM + M-64C NVRAM", juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile("aj2_nvram.bin"), "*.bin");
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr) return;
            const auto f = fc.getResult();
            if (f != juce::File{}) safe->proc_.exportNvramBackup(f);
        });
}

void OpenAlphaJuno2Editor::openNvramRestoreChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Restore SRAM + M-64C NVRAM", juce::File{}, "*.bin");
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr) return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                safe->proc_.importNvramBackup(f);
                safe->populateBankSelector();
                safe->refreshFromProcessorNow();
            }
        });
}

void OpenAlphaJuno2Editor::openPatchZipExportChooser() {
    fileChooser_ = std::make_unique<juce::FileChooser>("Export Memory Bank Pack (.zip)", juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile("aj2_bank.zip"), "*.zip");
    juce::Component::SafePointer<OpenAlphaJuno2Editor> safe(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safe](const juce::FileChooser& fc) {
            if (safe == nullptr) return;
            const auto f = fc.getResult();
            if (f != juce::File{}) safe->proc_.exportPatchPackZip(f);
        });
}
