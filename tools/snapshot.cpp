// SPDX-License-Identifier: MPL-2.0
// Headless screenshot & comprehensive UI verification tool for OpenAM-AlphaJuno2.
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

int gFails = 0;

void check(bool cond, const std::string& msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg.c_str());
        ++gFails;
    }
}

struct GestureRecorder final : public juce::AudioProcessorParameter::Listener {
    std::map<juce::String, int> begins;
    std::map<juce::String, int> ends;
    std::map<int, juce::String> indexToId;

    void attach(juce::AudioProcessor& p) {
        const auto& params = p.getParameters();
        for (int i = 0; i < params.size(); ++i) {
            if (auto* rp = dynamic_cast<juce::RangedAudioParameter*>(params[i])) {
                indexToId[i] = rp->paramID;
                rp->addListener(this);
            }
        }
    }
    void detach(juce::AudioProcessor& p) {
        for (auto* param : p.getParameters())
            param->removeListener(this);
    }
    void parameterValueChanged(int, float) override {}
    void parameterGestureChanged(int idx, bool starting) override {
        const auto id = indexToId[idx];
        if (starting) ++begins[id];
        if (!starting) ++ends[id];
    }
};

juce::MouseEvent makeMouse(juce::Component& c, juce::Point<float> pos, juce::ModifierKeys mods, int clicks = 1) {
    auto& desktop = juce::Desktop::getInstance();
    auto src = desktop.getMainMouseSource();
    return juce::MouseEvent(src, pos, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), pos, juce::Time::getCurrentTime(), clicks, false);
}

juce::Image renderComponentSoftware(juce::Component& c, float scale = 1.0f, juce::Rectangle<int> crop = {}) {
    const auto full = c.getLocalBounds();
    const auto region = crop.isEmpty() ? full : crop.getIntersection(full);
    const int pw = std::max(1, static_cast<int>(std::lround(static_cast<float>(region.getWidth()) * scale)));
    const int ph = std::max(1, static_cast<int>(std::lround(static_cast<float>(region.getHeight()) * scale)));
    juce::Image img(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    juce::Graphics g(img);
    g.addTransform(juce::AffineTransform::scale(scale).translated(-static_cast<float>(region.getX()) * scale,
                                                                  -static_cast<float>(region.getY()) * scale));
    c.paintEntireComponent(g, true);
    return img;
}

bool writePng(const juce::Image& img, const juce::File& file) {
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out(file);
    if (!out.openedOk()) return false;
    juce::PNGImageFormat png;
    return png.writeImageToStream(img, out);
}

bool imagesIdentical(const juce::Image& a, const juce::Image& b) {
    if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight()) return false;
    const juce::Image::BitmapData ba(a, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData bb(b, juce::Image::BitmapData::readOnly);
    const size_t rowBytes = static_cast<size_t>(a.getWidth()) * static_cast<size_t>(ba.pixelStride);
    for (int y = 0; y < a.getHeight(); ++y) {
        if (std::memcmp(ba.getLinePointer(y), bb.getLinePointer(y), rowBytes) != 0)
            return false;
    }
    return true;
}

void runUiVerification(OpenAlphaJuno2Processor& proc, const juce::File& outDir, bool writeRenders) {
    // 1) Pure file-drop classifier
    const auto plan = classifyDroppedFiles({
        "Alpha_Juno-2_v2.5U_IC24.BIN",
        "alpha-juno-2_v2.5u_ic24.zip",
        "FACTORYB.SYX",
        "dump.mid",
        "collection.zip",
        "readme.txt"
    });
    check(plan.romFiles.size() == 2u, "classifyDroppedFiles routes BIN + Juno ROM zip to romFiles");
    check(plan.patchFiles.size() == 3u, "classifyDroppedFiles routes SYX + MID + pack zip to patchFiles");
    check(plan.ignoredCount == 1, "classifyDroppedFiles ignores unrelated files");

    // 1b) Default startup bank is Alan M Bank A; factory banks remain accessible via PatchBankManager
    {
        const auto bootSnap = proc.getUiSnapshot();
        check(std::string(bootSnap.activeBankId) == "alan_m", "Default startup bank is Alan M Bank A (alan_m)");
        check(bootSnap.activeSlot == 0, "Default startup slot is 0");
        const auto& pmBanks = proc.patchManager().banks();
        check(!pmBanks.empty() && pmBanks[0].id == "alan_m" && pmBanks[0].patches.size() == 64u,
              "PatchBankManager lists Alan M Bank A first with 64 patches");
        bool hasFactoryPreset = false;
        for (const auto& b : pmBanks) {
            if (b.id == "preset" && b.patches.size() == 64u)
                hasFactoryPreset = true;
        }
        check(hasFactoryPreset, "Factory Preset bank remains accessible in PatchBankManager");

        // Verify stepping Alan M Bank A updates active slot and state round-trip preserves bank/name cleanly.
        proc.stepPatch(1);
        const auto stepSnap = proc.getUiSnapshot();
        check(std::string(stepSnap.activeBankId) == "alan_m" && stepSnap.activeSlot == 1,
              "stepPatch(+1) advances Alan M Bank A to slot 1");
        juce::MemoryBlock stateMb;
        proc.getStateInformation(stateMb);
        proc.selectBankAndSlot("preset", 0);
        proc.setStateInformation(stateMb.getData(), static_cast<int>(stateMb.getSize()));
        const auto restoredSnap = proc.getUiSnapshot();
        check(std::string(restoredSnap.activeBankId) == "alan_m"
              && std::string(restoredSnap.activeProgramName) == std::string(stepSnap.activeProgramName)
              && !proc.isPatchDirty(),
              "setStateInformation restores Alan M Bank A bank/name cleanly without dirty flag");
        proc.selectBankAndSlot("alan_m", 0);
    }

    // 2) Create editor collapsed at exact 1x logical size
    auto ed = std::make_unique<OpenAlphaJuno2Editor>(proc);
    ed->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kCollapsedH);
    ed->refreshFromProcessorNow();

    check(!ed->isPg300Expanded(), "Editor opens with PG-300 collapsed by default");
    check(ed->pg300Panel().allParamControls().size() == 38u, "PG-300 deck has 36 tone + 2 perf sliders");
    if (auto* stage = ed->alphaDial().getParentComponent()) {
        check(stage->getBoundsInParent().getBottom() <= ed->getHeight() - OpenAlphaJuno2Editor::kFooterH,
              "Collapsed stage stays completely above bottom version footer");
    }

    // Verify true 267:238 PG-300 aspect ratio
    const auto pgB = ed->pg300Panel().pg300Bounds();
    const double pgRatio = static_cast<double>(pgB.getWidth()) / static_cast<double>(pgB.getHeight());
    check(std::abs(pgRatio - (267.0 / 238.0)) < 0.005, "PG-300 preserves exact 267:238 aspect ratio");

    // 3) Zero overlapping controls on panel and PG-300
    const auto& panelBtns = ed->panelButtons();
    check(panelBtns.size() == 35u, "Alpha Juno-2 faceplate has all 35 physical hardware buttons");
    for (size_t i = 0; i < panelBtns.size(); ++i) {
        for (size_t j = i + 1; j < panelBtns.size(); ++j)
            check(!panelBtns[i].rect.intersects(panelBtns[j].rect), "No overlapping front-panel buttons");
        check(!panelBtns[i].rect.intersects(ed->unisonStrip().getBounds().toFloat()),
              "Front-panel button does not overlap Unison strip");
    }
    check(!ed->unisonStrip().getBounds().intersects(ed->lcdDisplay().getBounds()), "Unison strip does not overlap LCD");
    check(!ed->unisonStrip().getBounds().intersects(ed->alphaDial().getBounds()), "Unison strip does not overlap Alpha Dial");
    check(!ed->unisonStrip().getBounds().intersects(ed->keyboardView().getBounds()), "Unison strip does not overlap Keyboard");

    // 3b) Unison defaults, Model/Body/Vintage menu, backward-compatible state recall, and stereo DSP check
    {
        auto& us = ed->unisonStrip();
        us.syncFromProcessor();
        check(!us.isUnisonEnabled() && us.unisonModel() == 1, "Unison defaults to OFF and Analog 60% (model=1)");
        juce::PopupMenu analogMenu;
        us.buildAnalogModeMenu(analogMenu);
        check(analogMenu.getNumItems() >= 5, "Analog mode right-click menu exposes Model, Body, and Vintage items");

        // Legacy XML recall without openam_unison_* params resets unison_on=false and model=1
        us.applyAnalogModeMenuResult(103); // model = 2
        if (auto* p = proc.apvts.getParameter(suite::kParamUnisonOn))
            p->setValueNotifyingHost(1.0f);
        juce::MemoryBlock fullState;
        proc.getStateInformation(fullState);
        if (auto xml = juce::AudioProcessor::getXmlFromBinary(fullState.getData(), static_cast<int>(fullState.getSize()))) {
            if (auto* apXml = xml->getChildByName(proc.apvts.state.getType())) {
                for (int k = apXml->getNumChildElements() - 1; k >= 0; --k) {
                    auto* ch = apXml->getChildElement(k);
                    if (ch->hasTagName("PARAM") && ch->getStringAttribute("id").startsWith("openam_unison_"))
                        apXml->removeChildElement(ch, true);
                }
            }
            juce::MemoryBlock legacyMb;
            juce::AudioProcessor::copyXmlToBinary(*xml, legacyMb);
            proc.setStateInformation(legacyMb.getData(), static_cast<int>(legacyMb.getSize()));
            us.syncFromProcessor();
            check(!us.isUnisonEnabled() && us.unisonModel() == 1,
                  "Legacy state without openam_unison_* recalls unison_on=false and model=1");
        }
    }
    const auto& pgCtrls = ed->pg300Panel().allParamControls();
    for (size_t i = 0; i < pgCtrls.size(); ++i) {
        for (size_t j = i + 1; j < pgCtrls.size(); ++j)
            check(!pgCtrls[i]->getBounds().intersects(pgCtrls[j]->getBounds()), "No overlapping PG-300 slider bounds");
        check(!pgCtrls[i]->getBounds().intersects(ed->pg300Panel().manualButtonBounds()), "No slider overlaps MANUAL button");
    }

    // 4) Context menu verification (Lock Param, MIDI Learn, conditional MIDI Unlearn, CC Assignment, Value)
    {
        auto readTopLabels = [&](juce::StringRef id) {
            juce::PopupMenu menu;
            std::vector<float> vals;
            proc.midiCc().buildContextMenu(menu, id, vals);
            std::vector<juce::String> labels;
            juce::PopupMenu::MenuItemIterator it(menu);
            while (it.next())
                labels.push_back(it.getItem().text);
            return labels;
        };
        proc.midiCc().cancelLearn();
        proc.midiCc().assignCc("p16_vcf_freq", -1);
        const auto labels = readTopLabels("p16_vcf_freq");
        proc.midiCc().assignCc("p16_vcf_freq", 74);
        const auto assigned = readTopLabels("p16_vcf_freq");
        proc.midiCc().assignCc("p16_vcf_freq", -1);
        check(labels.size() == 4u, "Unassigned context menu has 4 top-level items");
        if (labels.size() == 4u) {
            check(labels[0] == "Lock Param", "Menu item 1 is 'Lock Param'");
            check(labels[1] == "MIDI Learn", "Menu item 2 is 'MIDI Learn'");
            check(labels[2] == "CC Assignment", "Menu item 3 is 'CC Assignment'");
            check(labels[3] == "Value", "Menu item 4 is 'Value'");
        }
        check(assigned.size() == 5u && assigned[2] == "MIDI Unlearn (CC 74)",
              "Assigned context menu includes 'MIDI Unlearn (CC 74)'");
    }

    // 5) Real MouseEvent sweep across EVERY PG-300 control + VOLUME (1:1 GestureRecorder + right/Alt guard)
    ed->setPg300Expanded(true);
    ed->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kExpandedH);
    // Verify collapsed saved height was NOT overwritten by expanded height!
    check(proc.savedEditorHeight() == OpenAlphaJuno2Editor::kCollapsedH, "Expanded height is never saved as savedEditorH_");
    if (auto* stage = ed->alphaDial().getParentComponent()) {
        check(stage->getBoundsInParent().getBottom() <= ed->getHeight() - OpenAlphaJuno2Editor::kFooterH,
              "Expanded stage stays completely above bottom version footer");
    }

    GestureRecorder rec;
    rec.attach(proc);
    std::vector<aj2_ui::Aj2Control*> sweep = pgCtrls;
    sweep.push_back(ed->volumeSlider());
    for (auto* c : sweep) {
        const float before = c->normValue();
        const auto mid = c->getLocalBounds().toFloat().getCentre();
        // Right-click & Alt-click must NOT mutate value or start gesture!
        c->mouseDown(makeMouse(*c, mid, juce::ModifierKeys::rightButtonModifier));
        c->mouseUp(makeMouse(*c, mid, juce::ModifierKeys::noModifiers));
        juce::PopupMenu::dismissAllActiveMenus();
        c->mouseDown(makeMouse(*c, mid, juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier));
        c->mouseUp(makeMouse(*c, mid, juce::ModifierKeys::noModifiers));
        juce::PopupMenu::dismissAllActiveMenus();
        check(std::abs(c->normValue() - before) < 1e-5f, "Right/Alt-click does not mutate " + c->paramId().toStdString());

        // Real left-drag
        c->mouseDown(makeMouse(*c, mid, juce::ModifierKeys::leftButtonModifier));
        c->mouseDrag(makeMouse(*c, mid.translated(0.0f, -18.0f), juce::ModifierKeys::leftButtonModifier));
        c->mouseDrag(makeMouse(*c, mid.translated(0.0f, 12.0f), juce::ModifierKeys::leftButtonModifier));
        c->mouseUp(makeMouse(*c, mid.translated(0.0f, 12.0f), juce::ModifierKeys::noModifiers));
    }
    // Sweep front-panel Unison strip controls for 1:1 gesture pairing and right-click guard
    {
        auto& us = ed->unisonStrip();
        for (int idx = 0; idx < 3; ++idx) {
            const auto c = us.dialBounds(idx).getCentre();
            const float before = proc.apvts.getParameter(idx == 0 ? suite::kParamUnisonVoices
                                : (idx == 1 ? suite::kParamUnisonDetune : suite::kParamUnisonSpread))->getValue();
            us.mouseDown(makeMouse(us, c, juce::ModifierKeys::rightButtonModifier));
            us.mouseUp(makeMouse(us, c, juce::ModifierKeys::noModifiers));
            juce::PopupMenu::dismissAllActiveMenus();
            const float after = proc.apvts.getParameter(idx == 0 ? suite::kParamUnisonVoices
                                : (idx == 1 ? suite::kParamUnisonDetune : suite::kParamUnisonSpread))->getValue();
            check(std::abs(after - before) < 1e-5f, "Right-click does not mutate Unison slider " + std::to_string(idx));
            us.mouseDown(makeMouse(us, c, juce::ModifierKeys::leftButtonModifier));
            us.mouseDrag(makeMouse(us, c.translated(16.0f, 0.0f), juce::ModifierKeys::leftButtonModifier));
            us.mouseUp(makeMouse(us, c.translated(16.0f, 0.0f), juce::ModifierKeys::noModifiers));
            us.mouseDoubleClick(makeMouse(us, c, juce::ModifierKeys::leftButtonModifier, 2));
        }
        const auto ub = us.unisonButtonBounds().getCentre();
        us.mouseDown(makeMouse(us, ub, juce::ModifierKeys::leftButtonModifier));
        us.mouseUp(makeMouse(us, ub, juce::ModifierKeys::noModifiers));
        check(us.isUnisonEnabled(), "Unison toggle button enables unison");

        // Render stereo audio with Unison active and verify finite wide stereo output
        juce::AudioBuffer<float> ubuf(2, 256);
        juce::MidiBuffer umb;
        umb.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
        double sideEnergy = 0.0;
        bool allFinite = true;
        // With a ROM, the firmware reads the PG-300 messages that the sweep queued at 31.25 kbps before it reads this note.
        const int unisonBlocks = proc.getUiSnapshot().romLoaded ? 96 : 8;
        int firstSoundingBlock = -1;
        for (int b = 0; b < unisonBlocks; ++b) {
            if (b > 0) umb.clear();
            proc.processBlock(ubuf, umb);
            if (firstSoundingBlock < 0 && ubuf.getMagnitude(0, 256) > 0.0f) firstSoundingBlock = b;
            for (int s = 0; s < 256; ++s) {
                const float l = ubuf.getSample(0, s);
                const float r = ubuf.getSample(1, s);
                if (!std::isfinite(l) || !std::isfinite(r)) allFinite = false;
                sideEnergy += static_cast<double>(std::abs(l - r));
            }
        }
        umb.clear();
        umb.addEvent(juce::MidiMessage::noteOff(1, 60, uint8_t(0)), 0);
        proc.processBlock(ubuf, umb);
        std::printf("[INFO] Analog Unison: first sounding block %d of %d, |L-R| sum %.4f\n", firstSoundingBlock, unisonBlocks, sideEnergy);
        check(allFinite && sideEnergy > 0.05, "Analog Unison produces finite wide stereo output");

        // Toggle unison back to default OFF
        us.mouseDown(makeMouse(us, ub, juce::ModifierKeys::leftButtonModifier));
        us.mouseUp(makeMouse(us, ub, juce::ModifierKeys::noModifiers));
        check(!us.isUnisonEnabled(), "Unison toggle button returns unison to OFF");
    }
    rec.detach(proc);
    for (const auto& [id, cnt] : rec.begins)
        check(rec.ends[id] == cnt, "1:1 begin/endChangeGesture for " + id.toStdString());
    for (const auto& [id, cnt] : rec.ends)
        check(rec.begins[id] == cnt, "1:1 end/beginChangeGesture for " + id.toStdString());

    // 6) PopupMenu teardown safety (open menu while destroying temporary editor)
    {
        auto tmpEd = std::make_unique<OpenAlphaJuno2Editor>(proc);
        tmpEd->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kCollapsedH);
        tmpEd->volumeSlider()->mouseDown(makeMouse(*tmpEd->volumeSlider(), { 10.0f, 30.0f }, juce::ModifierKeys::rightButtonModifier));
        tmpEd.reset();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    }

    // 7) Open & close ExtendedSettingsDialog and PatchBrowserComponent (zero JUCE_LEAK_DETECTOR)
    ed->toggleSettingsOverlay(true);
    check(ed->isSettingsOverlayOpen(), "ExtendedSettingsDialog opens");
    ed->toggleSettingsOverlay(false);
    check(!ed->isSettingsOverlayOpen(), "ExtendedSettingsDialog closes cleanly");
    ed->toggleBrowserOverlay(true);
    check(ed->isBrowserOverlayOpen(), "PatchBrowserComponent opens");
    ed->toggleBrowserOverlay(false);
    check(!ed->isBrowserOverlayOpen(), "PatchBrowserComponent closes cleanly");

    // 7b) Extended Settings shows no control for a setting that the plugin never reads
    {
        ed->toggleSettingsOverlay(true);
        juce::StringArray texts;
        std::function<void(juce::Component&)> collect = [&](juce::Component& c) {
            if (auto* label = dynamic_cast<juce::Label*>(&c)) texts.add(label->getText());
            if (auto* button = dynamic_cast<juce::Button*>(&c)) texts.add(button->getButtonText());
            if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&c))
                for (int i = 0; i < tabs->getNumTabs(); ++i) collect(*tabs->getTabContentComponent(i));
            for (auto* child : c.getChildren()) collect(*child);
        };
        collect(*ed);
        ed->toggleSettingsOverlay(false);
        juce::StringArray shown;
        for (const auto* t : { "Turbo Serial Link (vs 31.25 kbps UART)", "Velocity Curve:", "Aftertouch Curve:" })
            if (texts.contains(t)) shown.add(t);
        std::printf("[INFO] Extended Settings unread controls shown: %d (%s)\n", shown.size(), shown.joinIntoString(", ").toRawUTF8());
        check(shown.isEmpty() && texts.contains("Scale Lock:") && texts.contains("Show Tooltips"),
              "Extended Settings hides unread controls and exposes Show Tooltips");
    }

    // 7c) SoftClip passes a -6 dBFS sine unchanged and holds +6 dBFS under the ceiling
    {
        suite::SafetyLimiter lim;
        lim.setMode(suite::SafetyLimiter::Mode::SoftClip);
        lim.setMasterVolumeDb(0.0f);
        lim.setCeilingDb(-0.3f);
        lim.prepare(48000.0);
        float quietErr = 0.0f;
        float loudPeak = 0.0f;
        for (float amp : { 0.5f, 2.0f }) {
            std::vector<float> l(4800), r(4800);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = amp * std::sin(juce::MathConstants<float>::twoPi * 1000.0f * float(i) / 48000.0f);
            const std::vector<float> in = l;
            lim.process(l.data(), r.data(), int(l.size()));
            for (size_t i = 0; i < l.size(); ++i) {
                quietErr = amp < 1.0f ? std::max(quietErr, std::abs(l[i] - in[i])) : quietErr;
                loudPeak = amp > 1.0f ? std::max(loudPeak, std::abs(l[i])) : loudPeak;
            }
        }
        std::printf("[INFO] SoftClip: -6 dBFS max error %.6f, +6 dBFS peak %.6f\n", quietErr, loudPeak);
        check(quietErr == 0.0f && loudPeak <= std::pow(10.0f, -0.3f / 20.0f),
              "SoftClip leaves a -6 dBFS sine unchanged and holds +6 dBFS at the ceiling");
    }

    // 7d) A state restore sets bool parameters that hold a raw host value to exactly on
    {
        std::vector<juce::AudioProcessorParameter*> bools;
        for (auto* p : proc.getParameters())
            if (dynamic_cast<juce::AudioParameterBool*>(p) != nullptr) bools.push_back(p);
        std::vector<float> before;
        for (auto* b : bools) {
            before.push_back(b->getValue());
            b->setValueNotifyingHost(1.0f);
        }
        juce::MemoryBlock saved;
        proc.getStateInformation(saved);
        for (auto* b : bools) b->setValueNotifyingHost(0.6f);
        proc.setStateInformation(saved.getData(), int(saved.getSize()));
        int stuck = 0;
        for (size_t i = 0; i < bools.size(); ++i) {
            stuck += bools[i]->getValue() != 1.0f ? 1 : 0;
            bools[i]->setValueNotifyingHost(before[i]);
        }
        std::printf("[INFO] bool parameters %d, stuck after restore %d\n", int(bools.size()), stuck);
        check(!bools.empty() && stuck == 0, "setStateInformation restores bool parameters that held a raw 0.6");
    }

    // 7e) Validators and test hosts stay out of the last-session file
    check(suite::LastSessionState::isPluginHelperProcessName("auvaltool")
              && suite::LastSessionState::isPluginHelperProcessName("pluginval")
              && suite::LastSessionState::isPluginHelperProcessName("vst3plugintesthost")
              && !suite::LastSessionState::isPluginHelperProcessName("reaper"),
          "LastSessionState stays off in auval, pluginval and the VST3 test host");

    // 7f) Crash recovery checks the settings file that the Standalone app writes
#if JUCE_MAC
    {
        const suite::LastSessionState sessionProbe{ proc, "OpenAM-AlphaJuno2" };
        check(sessionProbe.standaloneSettingsFile() == juce::File("~/Library/Application Support/OpenAM-AlphaJuno2.settings"),
              "LastSessionState checks the settings file that the Standalone app writes");
    }
#endif

    // 7g) The bender range parameter has a host name that says what it is
    {
        const auto name = proc.apvts.getParameter("p35_bender_range")->getName(64);
        std::printf("[INFO] p35_bender_range host name: %s\n", name.toRawUTF8());
        check(name == "BENDER RANGE", "p35_bender_range is named BENDER RANGE");
    }

    // 7h) The ANALOG menu reaches Lock Param, CC Assignment and Value for the unison parameters
    {
        std::function<suite::AnalogUnisonStrip*(juce::Component&)> findStrip = [&](juce::Component& c) -> suite::AnalogUnisonStrip* {
            if (auto* strip = dynamic_cast<suite::AnalogUnisonStrip*>(&c)) return strip;
            for (auto* child : c.getChildren())
                if (auto* found = findStrip(*child)) return found;
            return nullptr;
        };
        auto* strip = findStrip(*ed);
        juce::PopupMenu menu;
        if (strip != nullptr) strip->buildAnalogModeMenu(menu);
        bool hasItem = false;
        for (juce::PopupMenu::MenuItemIterator it(menu); it.next();)
            hasItem = hasItem || it.getItem().text == "Lock / CC / Value...";
        const int menusBefore = ed->openMenuCount();
        if (hasItem) strip->applyAnalogModeMenuResult(400);
        const int menusOpened = ed->openMenuCount() - menusBefore;
        juce::PopupMenu::dismissAllActiveMenus();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
        check(hasItem && menusOpened == 1, "ANALOG menu opens Lock Param, CC Assignment and Value");
    }

    // 7i) With a ROM, the bank selector names the group that plays
    if (proc.getUiSnapshot().romLoaded) {
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer none;
        for (const auto btn : { aj2::Button::CartridgeGroup, aj2::Button::PresetGroup, aj2::Button::Num1 }) {
            proc.tapButton(btn);
            for (int b = 0; b < 30; ++b) proc.processBlock(buf, none);
        }
        const auto snap = proc.getUiSnapshot();
        std::printf("[INFO] ROM group %d (0 preset), selector %s\n", int(snap.activeGroup), snap.activeBankName);
        check(snap.activeGroup == 0 && std::string(snap.activeBankName) == "Factory Preset (P11-P88)",
              "With a ROM, the bank selector names the preset group that plays");
    }

    // 7j) Standalone Rec WAV records every output frame, and the metronome clicks
    {
        auto& bridge = suite::StandaloneAudioBridge::instance();
        juce::AudioDeviceManager standaloneDevices;
        bridge.setDeviceManager(&standaloneDevices);
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer none;
        proc.processBlock(buf, none);
        const float offPeak = buf.getMagnitude(0, 256);
        bridge.setMetronomeEnabled(true);
        proc.processBlock(buf, none);
        const float clickPeak = buf.getMagnitude(0, 256);
        bridge.setMetronomeEnabled(false);
        const auto wavFile = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("aj2_rec_check.wav");
        const bool started = bridge.startRecordingWav(wavFile, 48000.0);
        for (int b = 0; b < 16; ++b) proc.processBlock(buf, none);
        bridge.stopRecordingWav();
        bridge.setDeviceManager(nullptr);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader;
        if (auto stream = wavFile.createInputStream())
            reader.reset(wav.createReaderFor(stream.release(), true));
        const juce::int64 frames = reader != nullptr ? reader->lengthInSamples : 0;
        std::printf("[INFO] Rec WAV frames %lld of %d, peak %.4f without and %.4f with the metronome\n",
                    (long long) frames, 16 * 256, double(offPeak), double(clickPeak));
        check(started && frames == 16 * 256, "Standalone Rec WAV records every output frame");
        check(clickPeak > offPeak + 0.05f, "Standalone metronome adds its click to the output");
        wavFile.deleteFile();
    }

    // 7k) With a ROM, queued PG-300 edits delay a note by at most two IPR messages, and the firmware keeps the last values
    if (proc.getUiSnapshot().romLoaded) {
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        const auto renderUntilSilent = [&] {
            for (int b = 0; b < 6000; ++b) {
                proc.processBlock(buf, midi);
                midi.clear();
                if (buf.getMagnitude(0, 256) < 1.0e-6f) return;
            }
        };
        // Samples from a note-on at sample 128 to its first sound
        const auto noteDelay = [&] {
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 128);
            int onset = -1;
            for (int b = 0; b < 100 && onset < 0; ++b) {
                proc.processBlock(buf, midi);
                midi.clear();
                for (int s = 0; s < 256 && onset < 0; ++s)
                    if (std::abs(buf.getSample(0, s)) + std::abs(buf.getSample(1, s)) > 1.0e-6f) onset = b * 256 + s - 128;
            }
            midi.addEvent(juce::MidiMessage::noteOff(1, 60, uint8_t(0)), 0);
            renderUntilSilent();
            return onset;
        };
        // Each edit sets the parameter and sends it to the firmware, as a PG-300 slider does.
        const auto edit = [&](int p, uint8_t sysexValue) {
            if (auto* prm = proc.apvts.getParameter(aj2::kParamSpecs[size_t(p)].id))
                prm->setValueNotifyingHost(prm->convertTo0to1(float(aj2::sysexToUiValue(p, sysexValue))));
            proc.sendPg300Param(uint8_t(p), sysexValue);
        };
        const auto burst = [&](const std::array<uint8_t, aj2::kToneParamCount>& first, const std::array<uint8_t, aj2::kToneParamCount>& last) {
            for (int p = 0; p < aj2::kToneParamCount; ++p) {
                edit(p, first[size_t(p)]);
                edit(p, last[size_t(p)]);
            }
        };
        const auto mismatches = [&](const std::array<uint8_t, aj2::kToneParamCount>& want) {
            for (int b = 0; b < 100; ++b) proc.processBlock(buf, midi);
            const auto have = proc.getUiSnapshot().toneSysex;
            int n = 0;
            for (int p = 0; p < aj2::kToneParamCount; ++p) n += have[size_t(p)] != want[size_t(p)] ? 1 : 0;
            return n;
        };
        renderUntilSilent();
        const int quietDelay = noteDelay();
        const auto start = proc.getUiSnapshot().toneSysex;
        std::array<uint8_t, aj2::kToneParamCount> nudged{};
        for (int p = 0; p < aj2::kToneParamCount; ++p) {
            const int ui = aj2::sysexToUiValue(p, start[size_t(p)]);
            nudged[size_t(p)] = aj2::uiToSysexValue(p, ui > 0 ? ui - 1 : std::min(ui + 1, int(aj2::kParamSpecs[size_t(p)].uiMax)));
        }
        burst(start, nudged);
        const int burstDelay = noteDelay();
        const int nudgedMismatches = mismatches(nudged);
        burst(nudged, start);
        const int restoredMismatches = mismatches(start);
        // Two IPR messages take 6.4 ms at 31.25 kbps; allow 4 ms more for the firmware's scan.
        const double extraMs = (burstDelay - quietDelay) * 1000.0 / 48000.0;
        std::printf("[INFO] Note delay %d samples with nothing queued, %d after %d PG-300 edits (%.1f ms more); last-value mismatches %d and %d\n",
                    quietDelay, burstDelay, 2 * aj2::kToneParamCount, extraMs, nudgedMismatches, restoredMismatches);
        check(quietDelay >= 0 && burstDelay >= 0 && extraMs <= 10.4, "With a ROM, queued PG-300 edits delay a note by at most two IPR messages");
        check(nudgedMismatches == 0 && restoredMismatches == 0, "With a ROM, the firmware ends on the last value of each queued PG-300 edit");
    }

    // 7l) The longest release, ENV T4 = 127, falls 60 dB below its note-off level within the reported tail
    {
        aj2::Aj2StandaloneEngine eng;
        const double sr = 24000.0;
        eng.setSampleRate(sr);
        // The chorus has no feedback; its BBD hiss would hide the -60 dB point, so it stays off here.
        const std::pair<int, int> toneUi[] = { { aj2::kDcoSaw, 1 }, { aj2::kChorusOn, 0 }, { aj2::kVcfFreq, 127 },
            { aj2::kVcfEnv, 0 }, { aj2::kVcfLfo, 0 }, { aj2::kVcfKeyFollow, 0 }, { aj2::kEnvKeyFollow, 0 }, { aj2::kEnvT1, 0 },
            { aj2::kEnvL1, 127 }, { aj2::kEnvT2, 0 }, { aj2::kEnvL2, 127 }, { aj2::kEnvT3, 0 }, { aj2::kEnvL3, 127 },
            { aj2::kEnvT4, 127 }, { aj2::kVcaEnvMode, 0 }, { aj2::kVcaLevel, 127 } };
        for (const auto& [param, ui] : toneUi) eng.setParamSysex(uint8_t(param), aj2::uiToSysexValue(param, ui));
        eng.noteOn(36, 127);
        const int window = 1024;
        const int noteOffWindow = int(2.0 * sr) / window;
        const int windows = int((2.0 + proc.getTailLengthSeconds() + 10.0) * sr) / window;
        float noteOffPeak = 0.0f;
        int lastAboveFloor = 0, lastAboveRelative = 0;
        for (int w = 0; w < windows; ++w) {
            if (w == noteOffWindow) eng.noteOff(36);
            float peak = 0.0f;
            for (int i = 0; i < window; ++i) {
                float l = 0.0f, r = 0.0f;
                eng.renderSample(l, r);
                peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
            }
            if (w == noteOffWindow - 1) noteOffPeak = peak;
            if (w >= noteOffWindow && peak >= 1.0e-3f) lastAboveFloor = w + 1;
            if (w >= noteOffWindow && peak >= noteOffPeak * 1.0e-3f) lastAboveRelative = w + 1;
        }
        const double ring = double(lastAboveFloor - noteOffWindow) * window / sr;
        std::printf("[INFO] T4 = 127 release from a %.4f peak: below -60 dBFS after %.1f s, 60 dB below the peak after %.1f s; tail %.0f s\n",
                    double(noteOffPeak), ring, double(lastAboveRelative - noteOffWindow) * window / sr, proc.getTailLengthSeconds());
        check(noteOffPeak > 0.0f && ring < proc.getTailLengthSeconds(), "The longest release falls below -60 dBFS within the reported tail");
    }

    // 7m) The editor owns one TooltipWindow when Show Tooltips is enabled, removes it when disabled,
    // and sets descriptive tooltips across VOLUME, membrane pads, alpha dial, bender, MOD SENS, and PORTA TIME (AJ2-c12).
    {
        auto countTipWins = [&]() {
            int n = 0;
            for (auto* child : ed->getChildren())
                n += dynamic_cast<juce::TooltipWindow*>(child) != nullptr ? 1 : 0;
            return n;
        };
        check(countTipWins() == 1, "The editor owns one TooltipWindow, so control tooltips can show");

        check(ed->volumeSlider() != nullptr && ed->volumeSlider()->getTooltip().isNotEmpty(),
              "AJ2-c12: VOLUME slider exposes a non-empty hover tooltip");
        check(ed->alphaDial().getTooltip().isNotEmpty(),
              "AJ2-c12: Alpha Dial exposes a non-empty hover tooltip");
        check(ed->wheelBay().getTooltip().isNotEmpty(),
              "AJ2-c12: Bender / Wheel bay exposes a non-empty hover tooltip");
        bool hasModSensTip = false, hasPortaTimeTip = false;
        for (auto* c : ed->pg300Panel().allParamControls()) {
            if (c->paramId() == "mod_sens" && c->getTooltip().isNotEmpty()) hasModSensTip = true;
            if (c->paramId() == "porta_time" && c->getTooltip().isNotEmpty()) hasPortaTimeTip = true;
        }
        check(hasModSensTip && hasPortaTimeTip,
              "AJ2-c12: MOD SENS and PORTA TIME expose non-empty hover tooltips");
        if (!ed->panelButtons().empty()) {
            juce::Component* stageComp = ed->alphaDial().getParentComponent();
            const auto padPt = ed->panelButtons().front().rect.getCentre();
            if (stageComp != nullptr)
                stageComp->mouseMove(makeMouse(*stageComp, padPt, juce::ModifierKeys::noModifiers));
            auto* tipClient = dynamic_cast<juce::TooltipClient*>(stageComp);
            check(tipClient != nullptr && tipClient->getTooltip().isNotEmpty(),
                  "AJ2-c12: Hovering a front-panel button sets a non-empty stage tooltip");
        }

        ed->toggleSettingsOverlay(true);
        // Simulate toggling Show Tooltips off and back on via ExtendedSettings
        for (auto* c1 : ed->getChildren()) {
            if (auto* dlg = dynamic_cast<suite::ExtendedSettingsDialog*>(c1)) {
                std::function<juce::ToggleButton*(juce::Component&)> findTipBtn = [&](juce::Component& comp) -> juce::ToggleButton* {
                    if (auto* tb = dynamic_cast<juce::ToggleButton*>(&comp); tb != nullptr && tb->getButtonText() == "Show Tooltips")
                        return tb;
                    if (auto* tabs = dynamic_cast<juce::TabbedComponent*>(&comp)) {
                        for (int ti = 0; ti < tabs->getNumTabs(); ++ti)
                            if (auto* found = findTipBtn(*tabs->getTabContentComponent(ti)))
                                return found;
                    }
                    for (auto* ch : comp.getChildren())
                        if (auto* found = findTipBtn(*ch))
                            return found;
                    return nullptr;
                };
                if (auto* tb = findTipBtn(*dlg)) {
                    tb->setToggleState(false, juce::sendNotificationSync);
                    check(countTipWins() == 0, "Disabling Show Tooltips removes TooltipWindow");
                    tb->setToggleState(true, juce::sendNotificationSync);
                    check(countTipWins() == 1, "Re-enabling Show Tooltips restores TooltipWindow");
                }
            }
        }
        ed->toggleSettingsOverlay(false);

        auto* mv = proc.apvts.getParameter("master_volume");
        auto* rng = proc.apvts.getParameter("p06_dco_range");
        check(mv != nullptr && std::abs(mv->convertFrom0to1(mv->getValueForText("100%")) - 1.0f) < 0.01f,
              "ATC1-c11: master_volume parses formatted percentage text");
        check(rng != nullptr && juce::roundToInt(rng->convertFrom0to1(rng->getValueForText("16'"))) == 2,
              "ATC1-c11: p06_dco_range parses formatted '16\\'' text");
    }

    // 8) ProcessBlock try_to_lock miss clears midiMessages
    {
        juce::AudioBuffer<float> buf(2, 128);
        juce::MidiBuffer mb;
        mb.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(100)), 0);
        {
            auto guard = proc.acquireBoardLockForTest();
            proc.processBlock(buf, mb);
        }
        check(mb.isEmpty(), "processBlock clears midiMessages when try_to_lock misses");
    }

    // 9) Isolated offline renderPreviewWav() while boardMutex_ is held!
    {
        juce::File wavFile;
        {
            auto guard = proc.acquireBoardLockForTest();
            wavFile = proc.renderPreviewWav();
        }
        check(wavFile.existsAsFile() && wavFile.getSize() > 10000, "renderPreviewWav renders offline without locking boardMutex_");
        wavFile.deleteFile();
    }

    // 10) Pitch/Mod wheels, useClassicBender toggle, and CC 121 reset
    auto& wb = ed->wheelBay();
    wb.setClassicBenderMode(false);
    const auto mc = wb.modWheelRect().getCentre();
    wb.mouseDown(makeMouse(wb, mc, juce::ModifierKeys::leftButtonModifier));
    wb.mouseDrag(makeMouse(wb, mc.translated(0.0f, -40.0f), juce::ModifierKeys::leftButtonModifier));
    wb.mouseUp(makeMouse(wb, mc.translated(0.0f, -40.0f), juce::ModifierKeys::noModifiers));
    check(wb.modValue() > 0.2f, "Mod wheel latches after drag");
    const auto pc = wb.pitchWheelRect().getCentre();
    wb.mouseDown(makeMouse(wb, pc, juce::ModifierKeys::leftButtonModifier));
    wb.mouseDrag(makeMouse(wb, pc.translated(0.0f, -30.0f), juce::ModifierKeys::leftButtonModifier));
    check(wb.pitchValue() > 0.1f, "Pitch wheel bends during drag");
    wb.mouseUp(makeMouse(wb, pc.translated(0.0f, -30.0f), juce::ModifierKeys::noModifiers));
    check(std::abs(wb.pitchValue()) < 1e-4f, "Pitch wheel springs back to center on release");
    {
        juce::AudioBuffer<float> buf(2, 64);
        juce::MidiBuffer mb;
        mb.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 0);
        proc.processBlock(buf, mb);
        check(proc.getUiSnapshot().modWheel < 1e-3f && std::abs(proc.getUiSnapshot().pitchBend) < 1e-3f,
              "CC 121 resets pitch bend and mod wheel");
    }
    wb.setClassicBenderMode(true);
    check(wb.isClassicBenderMode(), "useClassicBender switches to classic PB-14 lever");
    wb.setClassicBenderMode(false);

    // 11) 61-key keybed glissando off-keybed release & QWERTY modifier/focusLost/Esc guards
    auto& kb = ed->keyboardView();
    const auto c4 = kb.keyBoundsForNote(60).getCentre();
    kb.mouseDown(makeMouse(kb, c4, juce::ModifierKeys::leftButtonModifier));
    check(kb.heldMouseNote() == 60, "Keybed triggers C4 on click");
    kb.mouseUp(makeMouse(kb, c4, juce::ModifierKeys::rightButtonModifier));
    check(kb.heldMouseNote() == 60, "Wave 2: Secondary right-button mouseUp preserves active left-button keybed note");
    kb.mouseDrag(makeMouse(kb, { -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
    check(kb.heldMouseNote() == -1, "Keybed releases note on off-keybed drag");
    if (auto* volCtrl = ed->volumeSlider()) {
        if (auto* mvP = proc.apvts.getParameter("master_volume")) {
            mvP->setValueNotifyingHost(mvP->getDefaultValue());
            const float defRaw = mvP->convertFrom0to1(mvP->getDefaultValue());
            proc.midiCc().assignCc("master_volume", 89);
            proc.midiCc().applyCc(89, 127);
            const bool overrode = std::abs(proc.midiCc().valueFor("master_volume") - defRaw) > 0.1f;
            volCtrl->setNormValueFromHost(mvP->getDefaultValue());
            const auto vc = volCtrl->getLocalBounds().getCentre().toFloat();
            volCtrl->mouseDoubleClick(makeMouse(*volCtrl, vc, juce::ModifierKeys::leftButtonModifier));
            check(overrode && std::abs(proc.midiCc().valueFor("master_volume") - defRaw) < 0.01f,
                  "Wave 2: Double-click clears active MIDI CC override even when host param equals default");
            proc.midiCc().assignCc("master_volume", -1);
        }
    }
    ed->syncQwertyKeys([](int c) { return c == 'Q'; }, juce::ModifierKeys::commandModifier, true);
    {
        juce::AudioBuffer<float> buf(2, 64);
        juce::MidiBuffer mb;
        proc.processBlock(buf, mb);
        check(!proc.getUiSnapshot().activeNotes[60], "QWERTY ignores keys when Command modifier is held");
    }
    ed->syncQwertyKeys([](int c) { return c == 'Q'; }, juce::ModifierKeys::noModifiers, true);
    ed->focusLost(juce::Component::focusChangedDirectly);
    {
        juce::AudioBuffer<float> buf(2, 64);
        juce::MidiBuffer mb;
        proc.processBlock(buf, mb);
        check(!proc.getUiSnapshot().activeNotes[60], "focusLost releases held QWERTY notes");
    }

    // 11b) Interactive MIDI Learn: CC 120-123 guard, CC 64 capture in processBlock, DSP/UI & Unison sync, front-panel menus, banner & Esc priority
    {
        auto& cc = proc.midiCc();
        cc.cancelLearn();
        cc.assignCc("p16_vcf_freq", -1);
        cc.assignCc(suite::kParamUnisonOn, -1);
        ed->setPg300Expanded(true);
        const int baseChildren = ed->getNumChildComponents();

        cc.startLearn("p16_vcf_freq", &ed->pg300Panel());
        ed->refreshFromProcessorNow();
        const bool armedOk = cc.isLearning()
            && cc.isLearning("p16_vcf_freq")
            && cc.learningDisplayName().isNotEmpty()
            && ed->getNumChildComponents() == baseChildren + 1
            && ed->pg300Panel().hoverTitleText() == "MIDI LEARN";

        juce::AudioBuffer<float> buf(2, 64);
        for (int modeCc : { 120, 121, 123 }) {
            juce::MidiBuffer mb;
            mb.addEvent(juce::MidiMessage::controllerEvent(1, modeCc, 0), 0);
            buf.clear();
            proc.processBlock(buf, mb);
        }
        const bool modeCcIgnored = cc.isLearning("p16_vcf_freq") && cc.assignment("p16_vcf_freq") == -1;

        {
            juce::MidiBuffer mb;
            mb.addEvent(juce::MidiMessage::controllerEvent(1, 64, 100), 0);
            buf.clear();
            proc.processBlock(buf, mb);
        }
        const auto snapAfter = proc.getUiSnapshot();
        const bool capturedCc64 = !cc.isLearning()
            && cc.assignment("p16_vcf_freq") == 64
            && cc.hasMapping(64)
            && std::abs(cc.valueFor("p16_vcf_freq") - 100.0f) < 1.5f
            && snapAfter.toneSysex[aj2::kVcfFreq] == 100;
        const bool hostNotifiedOnce = cc.flushHostNotification() && !cc.flushHostNotification();

        cc.assignCc(suite::kParamUnisonOn, 20);
        {
            juce::MidiBuffer mb;
            mb.addEvent(juce::MidiMessage::controllerEvent(1, 20, 127), 0);
            buf.clear();
            proc.processBlock(buf, mb);
        }
        ed->refreshFromProcessorNow();
        const bool unisonUiSynced = ed->unisonStrip().isUnisonEnabled();
        cc.assignCc(suite::kParamUnisonOn, -1);
        cc.clearOverride(suite::kParamUnisonOn);

        // Front-panel right-click on PORTAMENTO and TUNE / FUNCTION opens param menus cleanly
        bool frontMenusOk = false;
        if (auto* stageComp = ed->alphaDial().getParentComponent()) {
            int opened = 0;
            for (const auto& b : ed->panelButtons()) {
                if (b.button != aj2::Button::Portamento && b.button != aj2::Button::TuneFunc)
                    continue;
                stageComp->mouseDown(makeMouse(*stageComp, b.rect.getCentre(), juce::ModifierKeys::rightButtonModifier));
                if (ed->openMenuCount() > 0) ++opened;
                juce::PopupMenu::dismissAllActiveMenus();
                for (int i = 0; i < 4; ++i)
                    juce::MessageManager::getInstance()->runDispatchLoopUntil(15);
            }
            frontMenusOk = (opened == 2);
        }

        cc.assignCc("p16_vcf_freq", -1);
        cc.clearOverride("p16_vcf_freq");
        const bool unlearned = cc.assignment("p16_vcf_freq") == -1 && !cc.hasMapping(64);
        cc.cancelLearn();

        ed->toggleBrowserOverlay(true);
        const int childrenWithOverlay = ed->getNumChildComponents();
        cc.startLearn("master_volume", &ed->pg300Panel());
        const bool bannerAttached = ed->getNumChildComponents() == childrenWithOverlay + 1;
        const bool escHandled = ed->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        const bool cancelledCleanly = !cc.isLearning()
            && ed->isBrowserOverlayOpen()
            && ed->getNumChildComponents() == childrenWithOverlay;
        ed->toggleBrowserOverlay(false);
        ed->refreshFromProcessorNow();
        check(armedOk && modeCcIgnored && capturedCc64 && hostNotifiedOnce && unisonUiSynced
                  && frontMenusOk && unlearned && bannerAttached && escHandled && cancelledCleanly,
              "Interactive MIDI Learn guards CC 120-123, captures CC 64 in processBlock, updates DSP/UI & Unison strip, exposes front-panel menus, notifies host, unlearns, and cancels banner on Esc");
    }

    // 12) Bit-identical PNG determinism & renders
    proc.selectBankAndSlot("preset", 0);
    proc.setDemoSnapshotState(true);
    proc.setDemoActiveNotes({});
    ed->setPg300Expanded(false);
    ed->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kCollapsedH);
    ed->refreshFromProcessorNow();
    const auto imgA = renderComponentSoftware(*ed, 1.0f);
    const auto imgB = renderComponentSoftware(*ed, 1.0f);
    check(imagesIdentical(imgA, imgB), "Collapsed 1x PNG render is bit-identical across runs");

    if (writeRenders && outDir != juce::File{}) {
        outDir.createDirectory();
        // Clean demo state: reset perf params & hover banner, warm up audio for rich scope trace & active voices.
        if (!proc.getUiSnapshot().romLoaded)
            proc.selectBankAndSlot("preset", 0);
        if (auto* p = proc.apvts.getParameter("master_volume")) p->setValueNotifyingHost(0.85f / 1.5f);
        if (auto* p = proc.apvts.getParameter("mod_sens")) p->setValueNotifyingHost(32.0f / 127.0f);
        if (auto* p = proc.apvts.getParameter("porta_time")) p->setValueNotifyingHost(20.0f / 127.0f);
        if (auto* p = proc.apvts.getParameter("porta_on")) p->setValueNotifyingHost(0.0f);
        ed->pg300Panel().setHoverReadout("P-11  POLYSYNTH1", "ACTIVE TONE",
                                         "Hover any slider for live value | Right-click or Alt-click: Lock Param / CC Assignment / Value");
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer mb;
        if (proc.getUiSnapshot().romLoaded) {
            for (int w = 0; w < 6; ++w) { mb.clear(); proc.processBlock(buf, mb); }
            proc.tapButton(aj2::Button::Num2);
            for (int w = 0; w < 18; ++w) { mb.clear(); proc.processBlock(buf, mb); }
            proc.tapButton(aj2::Button::PresetGroup);
            for (int w = 0; w < 18; ++w) { mb.clear(); proc.processBlock(buf, mb); }
            proc.tapButton(aj2::Button::Num1);
            for (int w = 0; w < 22; ++w) { mb.clear(); proc.processBlock(buf, mb); }
            ed->refreshFromProcessorNow();
        }
        mb.clear();
        mb.addEvent(juce::MidiMessage::noteOn(1, 48, uint8_t(98)), 0);
        mb.addEvent(juce::MidiMessage::noteOn(1, 55, uint8_t(94)), 0);
        mb.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(102)), 0);
        mb.addEvent(juce::MidiMessage::noteOn(1, 64, uint8_t(98)), 0);
        proc.processBlock(buf, mb);
        const int warmBlocks = proc.getUiSnapshot().romLoaded ? 24 : 10;
        for (int b = 0; b < warmBlocks; ++b) {
            mb.clear();
            proc.processBlock(buf, mb);
        }
        proc.setDemoSnapshotState(true);
        proc.setDemoActiveNotes({ 48, 55, 60, 64 });
        ed->refreshFromProcessorNow();

        const auto preview1x = renderComponentSoftware(*ed, 1.0f);
        writePng(preview1x, outDir.getChildFile("preview.png"));
        writePng(renderComponentSoftware(*ed, 0.75f), outDir.getChildFile("preview_075x.png"));
        writePng(renderComponentSoftware(*ed, 2.0f, { 0, 34, 190, 436 }), outDir.getChildFile("crop_2x_cheek.png"));
        writePng(renderComponentSoftware(*ed, 2.0f, { 180, 96, 320, 122 }), outDir.getChildFile("crop_2x_pads.png"));
        writePng(renderComponentSoftware(*ed, 2.0f, { 470, 40, 300, 190 }), outDir.getChildFile("crop_2x_lcd.png"));
        writePng(renderComponentSoftware(*ed, 2.0f, { 1040, 40, 360, 190 }), outDir.getChildFile("crop_2x_charts.png"));

        // Classic PB-14 bender render
        ed->setClassicBenderMode(true);
        writePng(renderComponentSoftware(*ed, 2.0f, { 0, 300, 190, 170 }), outDir.getChildFile("crop_2x_classic_bender.png"));
        ed->setClassicBenderMode(false);

        // Expanded PG-300 programmer render
        ed->setPg300Expanded(true);
        ed->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kExpandedH);
        ed->refreshFromProcessorNow();
        const auto expImg = renderComponentSoftware(*ed, 1.0f);
        const auto expImg2 = renderComponentSoftware(*ed, 1.0f);
        check(imagesIdentical(expImg, expImg2), "Expanded PG-300 1x PNG render is bit-identical across runs");
        writePng(expImg, outDir.getChildFile("editor_expanded.png"));
        writePng(renderComponentSoftware(*ed, 1.0f, { 0, OpenAlphaJuno2Editor::kSynthH, OpenAlphaJuno2Editor::kLogicalW,
                                                      OpenAlphaJuno2Editor::kExpandedH - OpenAlphaJuno2Editor::kSynthH }),
                 outDir.getChildFile("pg300-programmer.png"));
        writePng(renderComponentSoftware(*ed, 2.0f, { 20, OpenAlphaJuno2Editor::kSynthH + 8, 595, 530 }),
                 outDir.getChildFile("crop_2x_pg300.png"));

        // Clean up active chord
        proc.allNotesOff();
    }
    ed.reset();
}

using TimedMidi = std::vector<std::pair<int, juce::MidiMessage>>;

// Renders 2 s of empty blocks and returns the output peak of the last 0.1 s.
float tailPeak(OpenAlphaJuno2Processor& proc) {
    juce::AudioBuffer<float> buf(2, 480);
    juce::MidiBuffer mb;
    float peak = 0.0f;
    for (int blk = 0; blk < 200; ++blk) {
        mb.clear();
        proc.processBlock(buf, mb);
        if (blk >= 190)
            peak = std::max(peak, buf.getMagnitude(0, 480));
    }
    return peak;
}

// Sends events at absolute sample positions in blocks of blockSize, as a host does.
float playThenTail(OpenAlphaJuno2Processor& proc, const TimedMidi& events, int blockSize) {
    juce::AudioBuffer<float> buf(2, blockSize);
    juce::MidiBuffer mb;
    for (int pos = 0; pos <= events.back().first; pos += blockSize) {
        mb.clear();
        for (const auto& [at, msg] : events)
            if (at >= pos && at < pos + blockSize)
                mb.addEvent(msg, at - pos);
        proc.processBlock(buf, mb);
    }
    return tailPeak(proc);
}

// Every scenario releases all notes, so the output must be silent after the release time.
void runStuckNoteChecks(const juce::File& tmpRoot, const juce::File& romFile) {
    OpenAlphaJuno2Processor proc;
    proc.setAutoDiscoverEnabled(false);
    proc.setTestStorageRoot(tmpRoot);
    proc.prepareToPlay(48000.0, 512);
    if (romFile.existsAsFile())
        check(proc.loadRomFromFile(romFile), "Stuck-note checks load the ROM");
    // Use sustaining factory PolySynth1 so 2-second hold checks test steady sustained notes.
    check(proc.selectBankAndSlot("preset", 0), "Stuck-note checks select sustaining preset");
    const std::string mode = proc.getUiSnapshot().romLoaded ? " (ROM)" : " (no ROM)";

    const auto on = [](int note, int ch) { return juce::MidiMessage::noteOn(ch, note, uint8_t(100)); };
    const auto off = [](int note, int ch) { return juce::MidiMessage::noteOff(ch, note, uint8_t(64)); };
    const auto cc = [](int num, int val) { return juce::MidiMessage::controllerEvent(1, num, val); };
    TimedMidi chord, overPoly, gliss, pedalToggle;
    for (int n = 0; n < 10; ++n)
        chord.push_back({ 0, on(48 + n * 3, 1) });
    for (int n = 0; n < 10; ++n)
        chord.push_back({ 23999, off(48 + n * 3, 1) });
    for (int n = 0; n < 10; ++n)
        chord.push_back({ 30000, on(48 + n * 3, 1) });
    for (int n = 0; n < 10; ++n)
        chord.push_back({ 30001, off(48 + n * 3, 1) });
    for (int n = 0; n < 16; ++n)
        overPoly.push_back({ n, on(40 + n * 2, 1) });
    for (int n = 0; n < 16; ++n)
        overPoly.push_back({ 24000 + n, off(40 + n * 2, 1) });
    for (int n = 0; n < 48; ++n) {
        gliss.push_back({ n * 240, on(36 + n, 1) });
        gliss.push_back({ n * 240 + 300, off(36 + n, 1) });
    }
    std::stable_sort(gliss.begin(), gliss.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (int k = 0; k < 8; ++k) {
        pedalToggle.push_back({ k * 2400, cc(64, k % 2 == 0 ? 127 : 0) });
        pedalToggle.push_back({ k * 2400 + 10, on(60 + k, 1) });
        pedalToggle.push_back({ k * 2400 + 1200, off(60 + k, 1) });
    }
    pedalToggle.push_back({ 19200, cc(64, 0) });

    const std::vector<std::pair<std::string, TimedMidi>> scenarios = {
        { "note on/off with release velocity", { { 0, on(60, 1) }, { 24000, off(60, 1) } } },
        { "note-on velocity 0 as note-off", { { 0, on(60, 1) }, { 24000, juce::MidiMessage::noteOn(1, 60, uint8_t(0)) } } },
        { "same key twice, overlapping", { { 0, on(60, 1) }, { 4800, on(60, 1) }, { 9600, off(60, 1) }, { 14400, off(60, 1) } } },
        { "note-off and note-on at one sample, both orders",
          { { 0, on(60, 1) }, { 4800, off(60, 1) }, { 4800, on(60, 1) }, { 9600, on(62, 1) }, { 9600, off(62, 1) }, { 14400, off(60, 1) } } },
        { "note-off before its note-on", { { 0, off(60, 1) }, { 1, on(60, 1) }, { 9600, off(60, 1) } } },
        { "10-note chord across and inside blocks", chord },
        { "16 notes on 6 voices, then all off", overPoly },
        { "fast overlapping glissando", gliss },
        { "sustain down, note on/off, sustain up at 63", { { 0, cc(64, 127) }, { 10, on(60, 1) }, { 4800, off(60, 1) }, { 9600, cc(64, 63) } } },
        { "sustain toggled while playing", pedalToggle },
        { "CC 123 with notes held on two channels", { { 0, on(60, 1) }, { 0, on(64, 2) }, { 9600, cc(123, 0) } } },
        { "CC 123 while the sustain pedal is down", { { 0, cc(64, 127) }, { 10, on(60, 1) }, { 4800, off(60, 1) }, { 9600, cc(123, 0) } } },
        { "CC 121 while the sustain pedal is down", { { 0, cc(64, 127) }, { 10, on(60, 1) }, { 4800, off(60, 1) }, { 9600, cc(121, 0) } } },
    };
    float maxPeak = 0.0f;
    for (const auto& [name, events] : scenarios) {
        for (const int blockSize : { 1, 7, 64, 512, 4096 }) {
            const float peak = playThenTail(proc, events, blockSize);
            maxPeak = std::max(maxPeak, peak);
            check(peak < 1e-4f, "Silent after release: " + name + ", block " + std::to_string(blockSize) + mode
                                    + ", peak " + std::to_string(peak));
        }
    }
    std::printf("[INFO] Stuck-note checks%s: highest tail peak %.6f\n", mode.c_str(), maxPeak);

    // A host may place an event past the end of the block. It must be clamped, not dropped.
    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer mb;
    mb.addEvent(on(60, 1), 0);
    proc.processBlock(buf, mb);
    check(tailPeak(proc) > 1e-2f, "A held note still sounds after the tail" + mode);
    mb.clear();
    mb.addEvent(off(60, 1), 300);
    proc.processBlock(buf, mb);
    check(tailPeak(proc) < 1e-4f, "Note-off past the block end still releases the note" + mode);

    mb.clear();
    mb.addEvent(on(60, 1), 0);
    proc.processBlock(buf, mb);
    mb.clear();
    mb.addEvent(off(60, 1), 0);
    proc.processBlockBypassed(buf, mb);
    const float bypassPeak = tailPeak(proc);
    check(bypassPeak < 1e-4f, "A note-off sent while bypassed releases the note" + mode + ", peak " + std::to_string(bypassPeak));

    mb.clear();
    mb.addEvent(on(60, 1), 0);
    proc.processBlock(buf, mb);
    mb.clear();
    mb.addEvent(off(60, 1), 0);
    {
        auto guard = proc.acquireBoardLockForTest();
        proc.processBlock(buf, mb);
    }
    const float lockMissPeak = tailPeak(proc);
    check(lockMissPeak < 1e-4f, "A note-off in a block that misses the board lock releases the note" + mode + ", peak "
                                    + std::to_string(lockMissPeak));

    juce::AudioBuffer<float> emptyBuf(2, 0);
    mb.clear();
    mb.addEvent(on(60, 1), 0);
    proc.processBlock(buf, mb);
    mb.clear();
    mb.addEvent(off(60, 1), 0);
    proc.processBlock(emptyBuf, mb);
    const float emptyBlockPeak = tailPeak(proc);
    check(emptyBlockPeak < 1e-4f, "A note-off in a zero-sample block releases the note" + mode + ", peak "
                                      + std::to_string(emptyBlockPeak));

    mb.clear();
    mb.addEvent(on(60, 1), 0);
    {
        auto guard = proc.acquireBoardLockForTest();
        proc.processBlock(buf, mb);
    }
    mb.clear();
    mb.addEvent(off(60, 1), 0);
    proc.processBlockBypassed(buf, mb);
    check(tailPeak(proc) < 1e-4f, "A note-on kept from a lock miss does not sound after a bypass" + mode);

    auto settings = proc.getExtendedSettings();
    settings.rt.sustainInverted = true;
    proc.applyExtendedSettings(settings);
    const float invertedPeak = playThenTail(
        proc, { { 0, cc(64, 0) }, { 10, on(60, 1) }, { 4800, off(60, 1) }, { 9600, cc(64, 127) }, { 12000, on(62, 1) }, { 14400, off(62, 1) } },
        512);
    check(invertedPeak < 1e-4f, "An inverted sustain pedal releases the note" + mode + ", peak " + std::to_string(invertedPeak));
    settings.rt.sustainInverted = false;
    proc.applyExtendedSettings(settings);

    proc.sendLocalKey(60, 100);
    for (int i = 0; i < 300; ++i)
        proc.setModWheel(0.0f);
    proc.sendLocalKey(60, 0);
    const float uiFullPeak = tailPeak(proc);
    check(uiFullPeak < 1e-4f, "A note-off dropped by a full UI command ring still releases the note" + mode + ", peak "
                                  + std::to_string(uiFullPeak));

    const auto heldNoteHz = [&proc] {
        float hz = 0.0f;
        for (const auto& v : proc.getUiSnapshot().voices)
            hz = v.active ? v.freqHz : hz;
        return hz;
    };
    mb.clear();
    mb.addEvent(on(69, 1), 0);
    proc.processBlock(buf, mb);
    tailPeak(proc);
    const float centeredHz = heldNoteHz();
    mb.clear();
    mb.addEvent(juce::MidiMessage::pitchWheel(1, 16383), 0);
    mb.addEvent(cc(121, 0), 1);
    proc.processBlock(buf, mb);
    tailPeak(proc);
    const float resetHz = heldNoteHz();
    check(std::abs(resetHz - centeredHz) < 0.5f, "CC 121 centers the pitch bend" + mode + ": " + std::to_string(centeredHz)
                                                     + " Hz before the bend, " + std::to_string(resetHz) + " Hz after CC 121");
    mb.clear();
    mb.addEvent(off(69, 1), 0);
    proc.processBlock(buf, mb);
    check(tailPeak(proc) < 1e-4f, "The note after the CC 121 check releases" + mode);

    // 24 simultaneous notes across standalone (24 voices) or 4 stacked ROM boards (4x6 voices)
    {
        mb.clear();
        for (int n = 0; n < 24; ++n)
            mb.addEvent(on(36 + n, 1), n);
        float polyPeak = 0.0f;
        bool polyFinite = true;
        for (int blk = 0; blk < 40; ++blk) {
            proc.processBlock(buf, mb);
            mb.clear();
            for (int ch = 0; ch < 2; ++ch) {
                for (int s = 0; s < 256; ++s) {
                    const float v = buf.getSample(ch, s);
                    if (!std::isfinite(v)) polyFinite = false;
                    polyPeak = std::max(polyPeak, std::abs(v));
                }
            }
        }
        int activeVoices = 0;
        for (const auto& vt : proc.getUiSnapshot().voices)
            activeVoices += vt.active ? 1 : 0;
        std::printf("[INFO] 24-voice check%s: active=%d peak=%.4f finite=%d\n",
                    mode.c_str(), activeVoices, polyPeak, polyFinite ? 1 : 0);
        check(activeVoices == 24, "24 simultaneous notes stay active without stealing" + mode);
        check(polyFinite && polyPeak > 0.05f && polyPeak <= 1.0f, "24 simultaneous notes produce finite non-silent audio" + mode);
        mb.clear();
        for (int n = 0; n < 24; ++n)
            mb.addEvent(off(36 + n, 1), n);
        proc.processBlock(buf, mb);
        const float polyTail = tailPeak(proc);
        check(polyTail < 1e-4f, "All 24 notes release cleanly to silence" + mode + ", tail " + std::to_string(polyTail));
    }
}

} // namespace

int main(int argc, char** argv) {
    bool noRom = false;
    bool testUi = false;
    juce::File romFile;
    juce::File outDir;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--norom") { noRom = true; continue; }
        if (arg == "--test-ui") { testUi = true; continue; }
        if (arg == "--demo") { continue; }
        if (arg == "--rom" && i + 1 < argc) {
            const juce::String p(argv[++i]);
            romFile = juce::File::isAbsolutePath(p) ? juce::File(p) : juce::File::getCurrentWorkingDirectory().getChildFile(p);
            continue;
        }
        if (arg == "--out" && i + 1 < argc) {
            const juce::String p(argv[++i]);
            outDir = juce::File::isAbsolutePath(p) ? juce::File(p) : juce::File::getCurrentWorkingDirectory().getChildFile(p);
            continue;
        }
    }

    if (noRom) {
#if defined(_WIN32)
        _putenv_s("OPENAM_AJ2_NOROM", "1");
#endif
#if !defined(_WIN32)
        setenv("OPENAM_AJ2_NOROM", "1", 1);
#endif
    }

    juce::ScopedJuceInitialiser_GUI juceInit;
    const auto tmpRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("openam_aj2_shot_" + juce::String(juce::Time::currentTimeMillis()));
    tmpRoot.createDirectory();

    {
        OpenAlphaJuno2Processor proc;
        proc.setAutoDiscoverEnabled(!noRom);
        proc.setTestStorageRoot(tmpRoot);
        proc.prepareToPlay(48000.0, 256);

        if (!noRom && romFile.existsAsFile()) {
            const bool ok = proc.loadRomFromFile(romFile);
            check(ok, "Load ROM via --rom: " + romFile.getFullPathName().toStdString());
        }

        if (testUi || outDir != juce::File{})
            runUiVerification(proc, outDir, outDir != juce::File{});
    }

    if (testUi) {
        // master_volume above 1.0 must ramp in per sample, not step at a block boundary.
        OpenAlphaJuno2Processor ref, boosted;
        for (auto* p : { &ref, &boosted }) {
            p->setAutoDiscoverEnabled(false);
            p->setTestStorageRoot(tmpRoot);
            p->prepareToPlay(48000.0, 256);
            p->selectBankAndSlot("preset", 0);
            p->apvts.getParameter("master_volume")->setValueNotifyingHost(1.0f / 1.5f);
        }
        juce::AudioBuffer<float> bufRef(2, 256), bufBoosted(2, 256);
        juce::MidiBuffer mb;
        float firstRatio = 0.0f;
        double sumRef = 0.0, sumBoosted = 0.0;
        for (int blk = 0; blk < 40; ++blk) {
            if (blk == 20)
                boosted.apvts.getParameter("master_volume")->setValueNotifyingHost(1.0f);
            for (auto [p, buf] : { std::pair{ &ref, &bufRef }, std::pair{ &boosted, &bufBoosted } }) {
                mb.clear();
                if (blk == 0)
                    mb.addEvent(juce::MidiMessage::noteOn(1, 60, uint8_t(40)), 0);
                buf->clear();
                p->processBlock(*buf, mb);
            }
            for (int i = 0; i < 256; ++i) {
                const float r = bufRef.getSample(0, i);
                const float b = bufBoosted.getSample(0, i);
                if (blk == 20 && i < 8 && std::abs(r) > 1e-3f)
                    firstRatio = std::max(firstRatio, b / r);
                if (blk == 39 && std::abs(r) > 1e-3f && std::abs(r) < 0.05f) {
                    sumRef += std::abs(r);
                    sumBoosted += std::abs(b);
                }
            }
        }
        const double lateRatio = sumBoosted / std::max(1e-9, sumRef);
        std::printf("[INFO] master_volume 1.0 -> 1.5: gain %.3f in the first 8 samples, %.3f after 400 ms\n", firstRatio, lateRatio);
        check(firstRatio > 0.99f && firstRatio < 1.05f, "master_volume above 1.0 ramps in with no step at the block boundary");
        check(std::abs(lateRatio - 1.5) < 0.01, "master_volume 1.5 gives 1.5x gain after the ramp");
        runStuckNoteChecks(tmpRoot, noRom ? juce::File{} : romFile);
    }

    tmpRoot.deleteRecursively();
    if (gFails > 0) {
        std::fprintf(stderr, "OpenAlphaJuno2Shot finished with %d failure(s).\n", gFails);
        return 1;
    }
    std::printf("OpenAlphaJuno2Shot: all checks passed.\n");
    return 0;
}
