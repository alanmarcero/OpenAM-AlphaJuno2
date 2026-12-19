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
        "Roland_Alpha_Juno-2_v2.5U_IC24.BIN",
        "roland_alpha-juno-2_v2.5u_ic24.zip",
        "FACTORYB.SYX",
        "dump.mid",
        "collection.zip",
        "readme.txt"
    });
    check(plan.romFiles.size() == 2u, "classifyDroppedFiles routes BIN + Juno ROM zip to romFiles");
    check(plan.patchFiles.size() == 3u, "classifyDroppedFiles routes SYX + MID + pack zip to patchFiles");
    check(plan.ignoredCount == 1, "classifyDroppedFiles ignores unrelated files");

    // 2) Create editor collapsed at exact 1x logical size
    auto ed = std::make_unique<OpenAlphaJuno2Editor>(proc);
    ed->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kCollapsedH);
    ed->refreshFromProcessorNow();

    check(!ed->isPg300Expanded(), "Editor opens with PG-300 collapsed by default");
    check(ed->pg300Panel().allParamControls().size() == 38u, "PG-300 deck has 36 tone + 2 perf sliders");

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
    }
    const auto& pgCtrls = ed->pg300Panel().allParamControls();
    for (size_t i = 0; i < pgCtrls.size(); ++i) {
        for (size_t j = i + 1; j < pgCtrls.size(); ++j)
            check(!pgCtrls[i]->getBounds().intersects(pgCtrls[j]->getBounds()), "No overlapping PG-300 slider bounds");
        check(!pgCtrls[i]->getBounds().intersects(ed->pg300Panel().manualButtonBounds()), "No slider overlaps MANUAL button");
    }

    // 4) Strict 3-item context menu verification ("Lock Param", "CC Assignment", "Value" ONLY)
    {
        juce::PopupMenu menu;
        std::vector<float> vals;
        proc.midiCc().buildContextMenu(menu, "p16_vcf_freq", vals);
        std::vector<juce::String> labels;
        juce::PopupMenu::MenuItemIterator it(menu);
        while (it.next())
            labels.push_back(it.getItem().text);
        check(labels.size() == 3u, "Context menu has strictly 3 top-level items");
        if (labels.size() == 3u) {
            check(labels[0] == "Lock Param", "Menu item 1 is 'Lock Param'");
            check(labels[1] == "CC Assignment", "Menu item 2 is 'CC Assignment'");
            check(labels[2] == "Value", "Menu item 3 is 'Value'");
        }
    }

    // 5) Real MouseEvent sweep across EVERY PG-300 control + VOLUME (1:1 GestureRecorder + right/Alt guard)
    ed->setPg300Expanded(true);
    ed->setSize(OpenAlphaJuno2Editor::kLogicalW, OpenAlphaJuno2Editor::kExpandedH);
    // Verify collapsed saved height was NOT overwritten by expanded height!
    check(proc.savedEditorHeight() == OpenAlphaJuno2Editor::kCollapsedH, "Expanded height is never saved as savedEditorH_");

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
    kb.mouseDrag(makeMouse(kb, { -20.0f, -20.0f }, juce::ModifierKeys::leftButtonModifier));
    check(kb.heldMouseNote() == -1, "Keybed releases note on off-keybed drag");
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
        writePng(renderComponentSoftware(*ed, 1.0f, { 0, OpenAlphaJuno2Editor::kCollapsedH, OpenAlphaJuno2Editor::kLogicalW,
                                                      OpenAlphaJuno2Editor::kExpandedH - OpenAlphaJuno2Editor::kCollapsedH }),
                 outDir.getChildFile("pg300-programmer.png"));
        writePng(renderComponentSoftware(*ed, 2.0f, { 20, OpenAlphaJuno2Editor::kCollapsedH + 8, 595, 530 }),
                 outDir.getChildFile("crop_2x_pg300.png"));

        // Clean up active chord
        proc.allNotesOff();
    }
    ed.reset();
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
    }

    tmpRoot.deleteRecursively();
    if (gFails > 0) {
        std::fprintf(stderr, "OpenAlphaJuno2Shot finished with %d failure(s).\n", gFails);
        return 1;
    }
    std::printf("OpenAlphaJuno2Shot: all checks passed.\n");
    return 0;
}
