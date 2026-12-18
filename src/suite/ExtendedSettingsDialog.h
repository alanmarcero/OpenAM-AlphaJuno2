/* SPDX-License-Identifier: MPL-2.0 */
#pragma once

#include "ExtendedSettings.h"
#include "MidiCcMapping.h"
#include "StandaloneAudioBridge.h"
#include "SuiteToolbar.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace suite
{

struct HardwareRomInfo
{
    bool isHardwareEmulator = false;
    juce::String expectedFiles;
    juce::String loadedPath;
    juce::String sha256;
    juce::String crc32Hex;
    juce::String firmwareRevision;
    juce::String dspTelemetry;
    std::function<void()> onBrowseRom;
    std::function<void()> onBackupNvram;
    std::function<void()> onRestoreNvram;
};

// Owning tab page so JUCE_LEAK_DETECTOR never flags child widgets when the dialog closes.
class OwningTabPage final : public juce::Component
{
public:
    template <typename T, typename... Args>
    T *make(Args &&...args)
    {
        auto *c = new T(std::forward<Args>(args)...);
        owned_.add(c);
        addAndMakeVisible(c);
        return c;
    }

private:
    juce::OwnedArray<juce::Component> owned_;
};

// Focused Extended Settings dialog where every visible control is genuinely wired
// and every heap-allocated child component is cleanly owned by its OwningTabPage.
class ExtendedSettingsDialog final : public juce::Component
{
public:
    struct Callbacks
    {
        std::function<void(const ExtendedSettings &)> onSettingsChanged;
        std::function<void()> onSaveDefaults;
        std::function<void(const juce::File &)> onSaveCcProfile;
        std::function<void(const juce::File &)> onLoadCcProfile;
        std::function<void()> onClose;
    };

    ExtendedSettingsDialog(ExtendedSettings initial,
                           MidiCcMapping *midiCc,
                           const HardwareRomInfo &hwInfo,
                           Callbacks cb,
                           const juce::String &pluginName = "OpenAM-JX8P")
        : settings_(std::move(initial)),
          midiCc_(midiCc),
          hwInfo_(hwInfo),
          cb_(std::move(cb)),
          pluginName_(pluginName)
    {
        setTitle("Extended Settings");
        setDescription("Audio, MIDI, Tuning, Interface, Controller Style, and Hardware ROM Settings");

        closeBtn_.setButtonText("Close");
        closeBtn_.onClick = [this]() {
            setVisible(false);
            if (cb_.onClose)
                cb_.onClose();
        };
        addAndMakeVisible(closeBtn_);

        tabs_.setTabBarDepth(28);
        tabs_.addTab("Audio & Safety", juce::Colour(0xff23201e), buildAudioTab(), true);
        tabs_.addTab("MIDI & Scale", juce::Colour(0xff23201e), buildMidiTab(), true);
        tabs_.addTab("Interface & ROM", juce::Colour(0xff23201e), buildInterfaceTab(), true);
        tabs_.addTab("Guide", juce::Colour(0xff23201e), buildGuideTab(), true);
        addAndMakeVisible(tabs_);
    }

    ~ExtendedSettingsDialog() override
    {
        fileChooser_.reset();
    }

    void setTheme(const ToolbarTheme &t)
    {
        theme_ = t;
        repaint();
    }

    void paint(juce::Graphics &g) override
    {
        g.fillAll(theme_.bg.withAlpha(0.98f));
        g.setColour(theme_.border);
        g.drawRect(getLocalBounds().toFloat(), 1.5f);
        g.setColour(theme_.ink);
        g.setFont(juce::FontOptions(14.0f, juce::Font::bold));
        g.drawText(pluginName_.toUpperCase() + " - EXTENDED SETTINGS", 12, 8, 380, 24, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced(10);
        auto top = r.removeFromTop(28);
        closeBtn_.setBounds(top.removeFromRight(68));
        r.removeFromTop(6);
        tabs_.setBounds(r);
    }

private:
    void emitChange()
    {
        if (cb_.onSettingsChanged)
            cb_.onSettingsChanged(settings_);
    }

    juce::Component *buildAudioTab()
    {
        auto *page = new OwningTabPage();
        int y = 12;

        auto addToggle = [&](const juce::String &label, bool val, std::function<void(bool)> fn) {
            auto *tb = page->make<juce::ToggleButton>(label);
            tb->setToggleState(val, juce::dontSendNotification);
            tb->onClick = [tb, cbFn = std::move(fn)]() { cbFn(tb->getToggleState()); };
            tb->setBounds(12, y, 320, 22);
            y += 28;
        };

        auto addCombo = [&](const juce::String &label, const juce::StringArray &items, int curIdx, std::function<void(int)> fn) {
            auto *lbl = page->make<juce::Label>(juce::String(), label);
            lbl->setBounds(12, y, 152, 22);
            auto *cb = page->make<juce::ComboBox>();
            for (int i = 0; i < items.size(); ++i)
                cb->addItem(items[i], i + 1);
            cb->setSelectedId(curIdx + 1, juce::dontSendNotification);
            cb->onChange = [cb, cbFn = std::move(fn)]() { cbFn(cb->getSelectedId() - 1); };
            cb->setBounds(168, y, 168, 22);
            y += 30;
        };

        auto addSlider = [&](const juce::String &label, double lo, double hi, double step, double val, std::function<void(double)> fn) {
            auto *lbl = page->make<juce::Label>(juce::String(), label);
            lbl->setBounds(12, y, 152, 22);
            auto *s = page->make<juce::Slider>(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
            s->setRange(lo, hi, step);
            s->setValue(val, juce::dontSendNotification);
            s->setBounds(168, y, 168, 22);
            s->onValueChange = [s, cbFn = std::move(fn)]() { cbFn(s->getValue()); };
            y += 30;
        };

        addCombo("Safety Limiter:", {"Off", "Soft Clip (0 smp)", "Brickwall (0 smp)", "Lookahead (64 smp)"},
                 settings_.rt.limiterMode, [this](int idx) { settings_.rt.limiterMode = idx; emitChange(); });
        addSlider("Limiter Ceiling (dB):", -6.0, 0.0, 0.1, settings_.rt.limiterCeilingDb,
                  [this](double v) { settings_.rt.limiterCeilingDb = static_cast<float>(v); emitChange(); });
        addToggle("Turbo Serial Link (vs 31.25 kbps UART)", settings_.rt.turboMidi, [this](bool v) {
            settings_.rt.turboMidi = v;
            emitChange();
        });
        addSlider("Master Tune A4 (Hz):", 436.0, 448.0, 0.1, settings_.rt.masterTuneA4Hz,
                  [this](double v) { settings_.rt.masterTuneA4Hz = v; emitChange(); });

        auto &bridge = StandaloneAudioBridge::instance();
        const int rightX = 356;
        if (auto *dm = bridge.getDeviceManager()) {
            auto *hdr = page->make<juce::Label>(juce::String(), "Standalone Audio / MIDI Device (RT Latency: "
                                                + juce::String(bridge.currentRoundTripLatencyMs(), 1) + " ms)");
            hdr->setBounds(rightX, 8, 360, 22);

            static constexpr int kBufs[5] = {32, 64, 128, 256, 512};
            for (int i = 0; i < 5; ++i) {
                auto *b = page->make<juce::TextButton>(juce::String(kBufs[i]));
                b->setBounds(rightX + i * 50, 34, 46, 22);
                b->onClick = [sz = kBufs[i], hdr]() {
                    const auto err = StandaloneAudioBridge::instance().setBufferSizeSafe(sz);
                    hdr->setText(err.isEmpty()
                                     ? ("Standalone Audio (RT Latency: "
                                        + juce::String(StandaloneAudioBridge::instance().currentRoundTripLatencyMs(), 1) + " ms)")
                                     : ("Rolled back: " + err),
                                 juce::dontSendNotification);
                };
            }

            auto *testBtn = page->make<juce::TextButton>("Test Output");
            testBtn->setBounds(rightX + 256, 34, 96, 22);
            testBtn->onClick = []() { StandaloneAudioBridge::instance().triggerTestOutput(); };

            auto *asioBtn = page->make<juce::TextButton>("Open ASIO Panel");
            asioBtn->setBounds(rightX, 62, 130, 22);
            asioBtn->setEnabled(bridge.hasAsioControlPanel());
            asioBtn->onClick = []() { StandaloneAudioBridge::instance().openAsioControlPanel(); };

            auto *metroBtn = page->make<juce::ToggleButton>("Metronome");
            metroBtn->setToggleState(bridge.isMetronomeEnabled(), juce::dontSendNotification);
            metroBtn->setBounds(rightX + 138, 62, 95, 22);
            metroBtn->onClick = [metroBtn]() {
                StandaloneAudioBridge::instance().setMetronomeEnabled(metroBtn->getToggleState());
            };

            auto *recBtn = page->make<juce::TextButton>(bridge.isRecordingWav() ? "Stop WAV Rec" : "Rec WAV");
            recBtn->setBounds(rightX + 238, 62, 114, 22);
            recBtn->onClick = [recBtn, pname = pluginName_]() {
                auto &br = StandaloneAudioBridge::instance();
                if (br.isRecordingWav()) {
                    br.stopRecordingWav();
                    recBtn->setButtonText("Rec WAV");
                    return;
                }
                const auto out = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                                     .getChildFile(pname)
                                     .getChildFile("Recordings")
                                     .getChildFile(pname + "_" + juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S") + ".wav");
                double sr = 48000.0;
                if (auto *dev = br.getDeviceManager()->getCurrentAudioDevice())
                    sr = dev->getCurrentSampleRate();
                if (br.startRecordingWav(out, sr, 2))
                    recBtn->setButtonText("Stop WAV Rec");
            };

            auto *selector = page->make<juce::AudioDeviceSelectorComponent>(*dm, 0, 2, 1, 2, true, true, true, false);
            selector->setBounds(rightX, 90, 360, 250);
            return page;
        }

        auto *info = page->make<juce::Label>(
            juce::String(),
            "Audio device and buffer size are managed by your host DAW.\n"
            "Run the Standalone app for direct CoreAudio / ASIO / WASAPI / JACK setup.");
        info->setBounds(rightX, 14, 340, 80);
        return page;
    }

    juce::Component *buildMidiTab()
    {
        auto *page = new OwningTabPage();
        int y = 12;

        auto *pcIgn = page->make<juce::ToggleButton>("Ignore Incoming MIDI Program Changes");
        pcIgn->setToggleState(settings_.rt.ignoreProgramChange, juce::dontSendNotification);
        pcIgn->setBounds(12, y, 310, 22);
        pcIgn->onClick = [this, pcIgn]() { settings_.rt.ignoreProgramChange = pcIgn->getToggleState(); emitChange(); };
        y += 26;

        auto *clkFwd = page->make<juce::ToggleButton>("Forward DAW MIDI Clock (0xF8/FA/FC; default OFF)");
        clkFwd->setToggleState(settings_.rt.midiClockForward, juce::dontSendNotification);
        clkFwd->setBounds(12, y, 330, 22);
        clkFwd->onClick = [this, clkFwd]() { settings_.rt.midiClockForward = clkFwd->getToggleState(); emitChange(); };
        y += 26;

        auto *susInv = page->make<juce::ToggleButton>("Invert Sustain Pedal Polarity (CC 64)");
        susInv->setToggleState(settings_.rt.sustainInverted, juce::dontSendNotification);
        susInv->setBounds(12, y, 300, 22);
        susInv->onClick = [this, susInv]() { settings_.rt.sustainInverted = susInv->getToggleState(); emitChange(); };
        y += 28;

        auto *chLbl = page->make<juce::Label>(juce::String(), "MIDI Input Channel:");
        chLbl->setBounds(12, y, 140, 22);
        auto *chBox = page->make<juce::ComboBox>();
        chBox->addItem("Omni (All 1-16)", 1);
        for (int ch = 1; ch <= 16; ++ch)
            chBox->addItem("Channel " + juce::String(ch), ch + 1);
        chBox->setSelectedId(settings_.rt.midiChannelFilter + 1, juce::dontSendNotification);
        chBox->setBounds(156, y, 160, 22);
        chBox->onChange = [this, chBox]() { settings_.rt.midiChannelFilter = chBox->getSelectedId() - 1; emitChange(); };
        y += 28;

        auto addSlider = [&](const juce::String &lblTxt, double lo, double hi, double step, double val, std::function<void(double)> fn) {
            auto *l = page->make<juce::Label>(juce::String(), lblTxt);
            l->setBounds(12, y, 140, 22);
            auto *s = page->make<juce::Slider>(juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
            s->setRange(lo, hi, step);
            s->setValue(val, juce::dontSendNotification);
            s->setBounds(156, y, 180, 22);
            s->onValueChange = [s, cbFn = std::move(fn)]() { cbFn(s->getValue()); };
            y += 28;
        };

        addSlider("Velocity Curve:", -1.0, 1.0, 0.05, settings_.rt.velocityCurve,
                  [this](double v) { settings_.rt.velocityCurve = static_cast<float>(v); emitChange(); });
        addSlider("Aftertouch Curve:", -1.0, 1.0, 0.05, settings_.rt.aftertouchCurve,
                  [this](double v) { settings_.rt.aftertouchCurve = static_cast<float>(v); emitChange(); });

        auto *scaleLbl = page->make<juce::Label>(juce::String(), "Scale Lock:");
        scaleLbl->setBounds(12, y, 140, 22);
        auto *scaleBox = page->make<juce::ComboBox>();
        const juce::StringArray scales = {
            "Off", "Major", "Minor", "Dorian", "Phrygian", "Lydian",
            "Mixolydian", "Pentatonic", "Minor Pent", "Harmonic Min", "Whole Tone", "Blues"
        };
        for (int i = 0; i < scales.size(); ++i)
            scaleBox->addItem(scales[i], i + 1);
        scaleBox->setSelectedId(settings_.rt.scaleLockType + 1, juce::dontSendNotification);
        scaleBox->setBounds(156, y, 160, 22);
        scaleBox->onChange = [this, scaleBox]() { settings_.rt.scaleLockType = scaleBox->getSelectedId() - 1; emitChange(); };
        y += 28;

        auto *rootLbl = page->make<juce::Label>(juce::String(), "Scale Root:");
        rootLbl->setBounds(12, y, 140, 22);
        auto *rootBox = page->make<juce::ComboBox>();
        const juce::StringArray roots = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        for (int i = 0; i < roots.size(); ++i)
            rootBox->addItem(roots[i], i + 1);
        rootBox->setSelectedId(settings_.rt.scaleLockRoot + 1, juce::dontSendNotification);
        rootBox->setBounds(156, y, 160, 22);
        rootBox->onChange = [this, rootBox]() { settings_.rt.scaleLockRoot = rootBox->getSelectedId() - 1; emitChange(); };

        // Right column: CC profiles + active mapping readout
        const int rx = 365;
        auto *ccHdr = page->make<juce::Label>(juce::String(), "MIDI CC Profiles & Active Mappings");
        ccHdr->setBounds(rx, 12, 320, 22);

        auto *saveProf = page->make<juce::TextButton>("Save CC Profile");
        saveProf->setBounds(rx, 42, 130, 24);
        saveProf->onClick = [this]() {
            if (!cb_.onSaveCcProfile)
                return;
            fileChooser_ = std::make_unique<juce::FileChooser>("Save CC Controller Profile",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.oamcc");
            juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser &fc) {
                    if (safe == nullptr) return;
                    const auto f = fc.getResult();
                    if (f != juce::File() && safe->cb_.onSaveCcProfile)
                        safe->cb_.onSaveCcProfile(f);
                });
        };

        auto *loadProf = page->make<juce::TextButton>("Load CC Profile");
        loadProf->setBounds(rx + 140, 42, 130, 24);
        loadProf->onClick = [this]() {
            if (!cb_.onLoadCcProfile)
                return;
            fileChooser_ = std::make_unique<juce::FileChooser>("Load CC Controller Profile",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.oamcc");
            juce::Component::SafePointer<ExtendedSettingsDialog> safe(this);
            fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safe](const juce::FileChooser &fc) {
                    if (safe == nullptr) return;
                    const auto f = fc.getResult();
                    if (f.existsAsFile() && safe->cb_.onLoadCcProfile)
                        safe->cb_.onLoadCcProfile(f);
                });
        };

        if (midiCc_ != nullptr) {
            const auto maps = midiCc_->allMappings(true);
            juce::String summary = "Active CC Mappings (" + juce::String(static_cast<int>(maps.size())) + "):\n";
            for (size_t i = 0; i < std::min<size_t>(maps.size(), 10); ++i)
                summary += maps[i].paramName + " = CC " + juce::String(maps[i].cc) + "\n";
            auto *ccLbl = page->make<juce::Label>(juce::String(), summary);
            ccLbl->setBounds(rx, 76, 330, 180);
            ccLbl->setJustificationType(juce::Justification::topLeft);
        }
        return page;
    }

    juce::Component *buildInterfaceTab()
    {
        auto *page = new OwningTabPage();
        int y = 12;

        auto addToggle = [&](const juce::String &txt, bool val, std::function<void(bool)> fn) {
            auto *tb = page->make<juce::ToggleButton>(txt);
            tb->setToggleState(val, juce::dontSendNotification);
            tb->setBounds(12, y, 330, 22);
            tb->onClick = [tb, cbFn = std::move(fn)]() { cbFn(tb->getToggleState()); };
            y += 28;
        };

        auto *ctlLbl = page->make<juce::Label>(juce::String(), "Pitch/Mod Controller:");
        ctlLbl->setBounds(12, y, 148, 22);
        auto *ctlBox = page->make<juce::ComboBox>();
        ctlBox->addItem("JX-8P Pitch & Mod Wheels", 1);
        ctlBox->addItem("Classic Roland Bender / LFO", 2);
        ctlBox->setSelectedId(settings_.useClassicBender ? 2 : 1, juce::dontSendNotification);
        ctlBox->setBounds(164, y, 180, 22);
        ctlBox->onChange = [this, ctlBox]() {
            settings_.useClassicBender = (ctlBox->getSelectedId() == 2);
            emitChange();
        };
        y += 32;

        addToggle("Capture QWERTY Keyboard (off by default in DAW)", settings_.qwertyCaptureEnabled,
                  [this](bool v) { settings_.qwertyCaptureEnabled = v; emitChange(); });
        addToggle("Enable Mouse Scroll-Wheel on Controls", settings_.scrollWheelEnabled,
                  [this](bool v) { settings_.scrollWheelEnabled = v; emitChange(); });
        addToggle("Show Tooltips", settings_.tooltipsEnabled,
                  [this](bool v) { settings_.tooltipsEnabled = v; emitChange(); });

        auto *saveDefBtn = page->make<juce::TextButton>("Save as Default Preferences");
        saveDefBtn->setBounds(12, y + 8, 220, 26);
        saveDefBtn->onClick = [this]() { if (cb_.onSaveDefaults) cb_.onSaveDefaults(); };

        if (hwInfo_.isHardwareEmulator) {
            const int rx = 365;
            auto *romHdr = page->make<juce::Label>(juce::String(), "Hardware ROM / Firmware / NVRAM Manager");
            romHdr->setBounds(rx, 10, 340, 22);

            const juce::String details =
                "Expected: " + hwInfo_.expectedFiles + "\n"
                "Loaded: " + (hwInfo_.loadedPath.isEmpty() ? juce::String("(Standalone Silicon Mode)") : hwInfo_.loadedPath) + "\n"
                "Firmware: " + hwInfo_.firmwareRevision + "\n"
                "CRC32: " + hwInfo_.crc32Hex + "\n"
                "SHA-256: " + hwInfo_.sha256 + "\n"
                "Telemetry: " + hwInfo_.dspTelemetry;
            auto *romLbl = page->make<juce::Label>(juce::String(), details);
            romLbl->setBounds(rx, 36, 345, 148);
            romLbl->setJustificationType(juce::Justification::topLeft);

            auto *brBtn = page->make<juce::TextButton>("Load ROM...");
            brBtn->setBounds(rx, 192, 105, 24);
            brBtn->onClick = [this]() { if (hwInfo_.onBrowseRom) hwInfo_.onBrowseRom(); };

            auto *bkBtn = page->make<juce::TextButton>("Backup NVRAM");
            bkBtn->setBounds(rx + 112, 192, 112, 24);
            bkBtn->onClick = [this]() { if (hwInfo_.onBackupNvram) hwInfo_.onBackupNvram(); };

            auto *rsBtn = page->make<juce::TextButton>("Restore NVRAM");
            rsBtn->setBounds(rx + 230, 192, 112, 24);
            rsBtn->onClick = [this]() { if (hwInfo_.onRestoreNvram) hwInfo_.onRestoreNvram(); };
        }
        return page;
    }

    juce::Component *buildGuideTab()
    {
        auto *page = new OwningTabPage();
        auto *te = page->make<juce::TextEditor>();
        te->setMultiLine(true);
        te->setReadOnly(true);
        te->setText(
            "QUICK-START & SHORTCUTS GUIDE\n\n"
            "- Double-click any slider, rotary knob, or wheel to reset to its default position.\n"
            "- Hold Shift while dragging for fine high-precision adjustment.\n"
            "- Right-click or Alt-click any parameter control for the unified 3-item menu: Lock Param, CC Assignment, and Value.\n"
            "- Click PG-800 in the top bar to expand or collapse the authentic 46-control Roland PG-800 programmer deck.\n"
            "- Click any entry in the right-hand 59-entry EDIT MAP to jump directly to that parameter.\n"
            "- Switch between the JX-8P Pitch/Mod wheels and the classic Roland Bender / LFO lever in Interface & ROM.\n"
            "- Cmd/Ctrl+Z and Cmd/Ctrl+Shift+Z undo and redo parameter edits.\n"
            "- Drag and drop .syx, .mid, .zip, or your own v2.1 EPROM files (jx8p21a.rom + jx8-21b.rom) directly onto the window.\n"
            "- Esc or PANIC immediately silences all sounding notes.\n"
            "- QWERTY capture is OFF by default in DAW plugins so host shortcuts are never stolen.\n",
            false);
        te->setBounds(10, 10, 680, 320);
        return page;
    }

    ExtendedSettings settings_;
    MidiCcMapping *midiCc_ = nullptr;
    HardwareRomInfo hwInfo_;
    Callbacks cb_;
    juce::String pluginName_;
    ToolbarTheme theme_;

    juce::TextButton closeBtn_;
    juce::TabbedComponent tabs_{juce::TabbedButtonBar::TabsAtTop};
    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ExtendedSettingsDialog)
};

} // namespace suite
