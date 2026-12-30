// SPDX-License-Identifier: MPL-2.0
#include "ui/BenderPaddle.h"
#include <algorithm>
#include <cmath>

namespace aj2_ui {

PerformanceWheelBay::PerformanceWheelBay(const Aj2Look& look) : look_(look) {
    setWantsKeyboardFocus(true);
    setTitle("Pitch and Modulation Bay");
    setTooltip("Pitch Bend & Modulation Wheels — Drag Pitch (spring-return) or Mod (CC 1; double-click Mod to reset)");
}

PerformanceWheelBay::~PerformanceWheelBay() {
    if (dragTarget_ == DragTarget::PitchWheel || dragTarget_ == DragTarget::ClassicBender || std::abs(pitchVal_) > 1e-4f)
        releasePitchSpring();
}

void PerformanceWheelBay::setClassicBenderMode(bool classic) {
    if (classicBender_ == classic) return;
    releasePitchSpring();
    classicBender_ = classic;
    setTooltip(classicBender_
                   ? "PB-14 Bender / Modulation Lever — Drag left/right for Pitch Bend, push up for LFO Modulation (spring-return)"
                   : "Pitch Bend & Modulation Wheels — Drag Pitch (spring-return) or Mod (CC 1; double-click Mod to reset)");
    repaint();
}

void PerformanceWheelBay::setFromHost(float pitchBipolar, float modNorm01) {
    bool changed = false;
    if (dragTarget_ != DragTarget::PitchWheel && dragTarget_ != DragTarget::ClassicBender) {
        const float p = std::clamp(pitchBipolar, -1.0f, 1.0f);
        if (std::abs(p - pitchVal_) > 0.002f) { pitchVal_ = p; changed = true; }
    }
    if (dragTarget_ != DragTarget::ModWheel && dragTarget_ != DragTarget::ClassicBender) {
        const float m = std::clamp(modNorm01, 0.0f, 1.0f);
        if (std::abs(m - modVal_) > 0.002f) { modVal_ = m; changed = true; }
    }
    if (changed) repaint();
}

void PerformanceWheelBay::releasePitchSpring() {
    const bool hadPitch = std::abs(pitchVal_) > 1e-5f || dragTarget_ == DragTarget::PitchWheel;
    const bool hadClassic = dragTarget_ == DragTarget::ClassicBender || classicModY_ > 1e-4f;
    dragTarget_ = DragTarget::None;
    if (hadPitch) setPitchInternal(0.0f);
    if (hadClassic) {
        classicModY_ = 0.0f;
        setModInternal(0.0f);
    }
    repaint();
}

juce::Rectangle<float> PerformanceWheelBay::pitchWheelRect() const noexcept {
    const auto b = getLocalBounds().toFloat();
    return { b.getX() + 14.0f, b.getY() + 10.0f, 44.0f, std::max(72.0f, b.getHeight() - 32.0f) };
}

juce::Rectangle<float> PerformanceWheelBay::modWheelRect() const noexcept {
    const auto b = getLocalBounds().toFloat();
    return { b.getRight() - 58.0f, b.getY() + 10.0f, 44.0f, std::max(72.0f, b.getHeight() - 32.0f) };
}

juce::Rectangle<float> PerformanceWheelBay::classicSlotRect() const noexcept {
    const auto b = getLocalBounds().toFloat();
    const float w = std::min(108.0f, b.getWidth() - 18.0f);
    const float h = 28.0f;
    return { b.getCentreX() - w * 0.5f, b.getCentreY() - h * 0.5f + 8.0f, w, h };
}

void PerformanceWheelBay::setPitchInternal(float bipolar) {
    const float next = std::clamp(bipolar, -1.0f, 1.0f);
    if (std::abs(next - pitchVal_) < 1e-5f) return;
    pitchVal_ = next;
    if (onPitchChanged) onPitchChanged(pitchVal_);
    repaint();
}

void PerformanceWheelBay::setModInternal(float norm01) {
    const float next = std::clamp(norm01, 0.0f, 1.0f);
    if (std::abs(next - modVal_) < 1e-5f) return;
    modVal_ = next;
    if (onModWheelChanged) onModWheelChanged(modVal_);
    repaint();
}

void PerformanceWheelBay::paintWheel(juce::Graphics& g, juce::Rectangle<float> r, float pos01,
                                     bool isPitch, bool hovered, bool dragging) const {
    const auto well = r.reduced(8.0f, 2.0f);
    for (int i = 0; i <= 10; ++i) {
        const float ty = well.getBottom() - (static_cast<float>(i) / 10.0f) * well.getHeight();
        const bool major = (i == 0 || i == 5 || i == 10);
        const float tlen = major ? 4.8f : 2.6f;
        g.setColour(Palette::kSilverInk.withAlpha(major ? 0.78f : 0.40f));
        g.fillRect(well.getX() - 2.2f - tlen, ty - 0.45f, tlen, major ? 1.0f : 0.75f);
        g.fillRect(well.getRight() + 2.2f, ty - 0.45f, tlen, major ? 1.0f : 0.75f);
    }

    g.setColour(juce::Colour(0x36ffffff));
    g.drawRoundedRectangle(well.expanded(1.0f), 3.6f, 0.9f);
    g.setColour(Palette::kSlotDark);
    g.fillRoundedRectangle(well, 3.0f);

    const auto drum = well.reduced(2.8f, 3.6f);
    juce::ColourGradient cyl(juce::Colour(0xff111215), drum.getX(), drum.getY(),
                             juce::Colour(0xff0d0e11), drum.getX(), drum.getBottom(), false);
    cyl.addColour(0.28, juce::Colour(0xff34373e));
    cyl.addColour(0.50, juce::Colour(0xff27292f));
    cyl.addColour(0.76, juce::Colour(0xff17181c));
    g.setGradientFill(cyl);
    g.fillRoundedRectangle(drum, 2.4f);

    const float angleOffset = (pos01 - 0.5f) * 1.15f;
    {
        juce::Graphics::ScopedSaveState ss(g);
        g.reduceClipRegion(drum.toNearestInt());
        for (int i = -10; i <= 10; ++i) {
            const float theta = static_cast<float>(i) * 0.15f - angleOffset;
            if (theta < -1.42f || theta > 1.42f) continue;
            const float ry = drum.getY() + (0.5f + 0.48f * std::sin(theta)) * drum.getHeight();
            const float cosT = std::max(0.12f, std::cos(theta));
            g.setColour(juce::Colour(0xff08090b).withAlpha(0.78f * cosT));
            g.fillRect(drum.getX() + 1.0f, ry, drum.getWidth() - 2.0f, 1.4f * cosT + 0.4f);
            g.setColour(juce::Colour(0x2cffffff).withAlpha(0.32f * cosT));
            g.fillRect(drum.getX() + 1.0f, ry - 0.9f, drum.getWidth() - 2.0f, 0.7f);
        }

        const float barY = drum.getBottom() - 7.0f - pos01 * (drum.getHeight() - 14.0f);
        const juce::Rectangle<float> bar(drum.getX() + 2.0f, barY - 2.2f, drum.getWidth() - 4.0f, 4.4f);
        const juce::Colour barCol = isPitch ? Palette::kPadRed : Palette::kPadCyan;
        g.setColour(juce::Colour(0x90000000));
        g.fillRoundedRectangle(bar.translated(0.0f, 1.5f), 1.2f);
        g.setColour(barCol);
        g.fillRoundedRectangle(bar, 1.2f);
        g.setColour(juce::Colours::white.withAlpha(0.50f));
        g.fillRect(bar.getX() + 1.2f, bar.getY() + 0.6f, bar.getWidth() - 2.4f, 0.9f);

        juce::ColourGradient topCurl(juce::Colour(0xb0000000), drum.getX(), drum.getY(),
                                     juce::Colour(0x00000000), drum.getX(), drum.getY() + 15.0f, false);
        g.setGradientFill(topCurl);
        g.fillRect(drum.getX(), drum.getY(), drum.getWidth(), 15.0f);
        juce::ColourGradient botCurl(juce::Colour(0x00000000), drum.getX(), drum.getBottom() - 15.0f,
                                     juce::Colour(0xb8000000), drum.getX(), drum.getBottom(), false);
        g.setGradientFill(botCurl);
        g.fillRect(drum.getX(), drum.getBottom() - 15.0f, drum.getWidth(), 15.0f);
    }

    const bool lit = hovered || dragging;
    g.setColour(lit ? Palette::kRuleCyan.withAlpha(0.68f) : juce::Colour(0x38000000));
    g.drawRoundedRectangle(drum, 2.4f, lit ? 1.1f : 0.8f);

    g.setColour(Palette::kSilverInk.withAlpha(0.92f));
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.06f));
    g.drawText(isPitch ? "PITCH" : "MOD", r.getX() - 4.0f, r.getBottom() + 4.0f,
               r.getWidth() + 8.0f, 13.0f, juce::Justification::centred, false);
}

void PerformanceWheelBay::paintClassicBender(juce::Graphics& g, juce::Rectangle<float> slot) const {
    // Authentic 1985 Alpha Juno-2 horizontal-slot PB-14 2-axis lever (matches overlay_aj2_left.png).
    g.setColour(Palette::kSilverInk.withAlpha(0.92f));
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.06f));
    g.drawText("MODULATION", slot.getX(), slot.getY() - 23.0f, slot.getWidth(), 12.0f, juce::Justification::centred, false);
    juce::Path tri;
    tri.addTriangle(slot.getCentreX(), slot.getY() - 10.5f,
                    slot.getCentreX() - 3.6f, slot.getY() - 4.5f,
                    slot.getCentreX() + 3.6f, slot.getY() - 4.5f);
    g.fillPath(tri);

    // Recessed matte-black horizontal cavity bezel
    g.setColour(juce::Colour(0x38ffffff));
    g.drawRoundedRectangle(slot.expanded(1.4f), 2.8f, 0.9f);
    juce::ColourGradient cav(juce::Colour(0xff050506), slot.getX(), slot.getY(),
                             juce::Colour(0xff141518), slot.getX(), slot.getBottom(), false);
    g.setGradientFill(cav);
    g.fillRoundedRectangle(slot, 2.2f);

    // Contoured matte-black PB-14 paddle sliding left/right for pitch and pushing up for modulation.
    const float dx = pitchVal_ * (slot.getWidth() * 0.24f);
    const float dy = -classicModY_ * 5.0f;
    const float padW = slot.getWidth() * 0.56f;
    const float padH = slot.getHeight() - 8.0f;
    const juce::Rectangle<float> paddle(slot.getCentreX() - padW * 0.5f + dx,
                                        slot.getCentreY() - padH * 0.5f + dy, padW, padH);
    g.setColour(juce::Colour(0xa0000000));
    g.fillRoundedRectangle(paddle.translated(1.5f, 3.0f), 2.4f);
    juce::ColourGradient pg(juce::Colour(0xff3c3e44), paddle.getX(), paddle.getY(),
                            juce::Colour(0xff18191d), paddle.getX(), paddle.getBottom(), false);
    pg.addColour(0.45, juce::Colour(0xff2a2c31));
    g.setGradientFill(pg);
    g.fillRoundedRectangle(paddle, 2.4f);
    g.setColour(juce::Colour(0x46ffffff));
    g.fillRect(paddle.getX() + 3.0f, paddle.getY() + 1.2f, paddle.getWidth() - 6.0f, 1.1f);

    // Center molded vertical finger fin
    const juce::Rectangle<float> fin(paddle.getCentreX() - 4.0f, paddle.getY() - 2.0f, 8.0f, paddle.getHeight() + 4.0f);
    juce::ColourGradient fg(juce::Colour(0xff4a4c53), fin.getX(), fin.getY(),
                            juce::Colour(0xff1b1c20), fin.getRight(), fin.getBottom(), false);
    g.setGradientFill(fg);
    g.fillRoundedRectangle(fin, 2.0f);
    if (classicModY_ > 0.1f) {
        g.setColour(Palette::kRuleCyan.withAlpha(0.75f * classicModY_));
        g.fillRect(fin.getCentreX() - 0.8f, fin.getY() + 2.0f, 1.6f, fin.getHeight() - 4.0f);
    }

    g.setColour(Palette::kSilverInk.withAlpha(0.92f));
    g.setFont(look_.condensedBold(9.5f).withExtraKerningFactor(0.06f));
    g.drawText("PITCH BENDER", slot.getX(), slot.getBottom() + 7.0f, slot.getWidth(), 13.0f, juce::Justification::centred, false);
}

void PerformanceWheelBay::paint(juce::Graphics& g) {
    if (classicBender_) {
        paintClassicBender(g, classicSlotRect());
        return;
    }
    paintWheel(g, pitchWheelRect(), (pitchVal_ + 1.0f) * 0.5f, true, hoverZone_ == 1, dragTarget_ == DragTarget::PitchWheel);
    paintWheel(g, modWheelRect(), modVal_, false, hoverZone_ == 2, dragTarget_ == DragTarget::ModWheel);
}

void PerformanceWheelBay::mouseDown(const juce::MouseEvent& e) {
    if (isMenuTrigger(e)) return;
    if (isShowing()) grabKeyboardFocus();
    dragLastX_ = e.position.x;
    dragLastY_ = e.position.y;
    if (classicBender_) {
        if (!classicSlotRect().expanded(10.0f).contains(e.position)) return;
        dragTarget_ = DragTarget::ClassicBender;
        dragAccumVal_ = pitchVal_;
        repaint();
        return;
    }
    if (pitchWheelRect().expanded(6.0f).contains(e.position)) {
        dragTarget_ = DragTarget::PitchWheel;
        dragAccumVal_ = pitchVal_;
        repaint();
        return;
    }
    if (modWheelRect().expanded(6.0f).contains(e.position)) {
        dragTarget_ = DragTarget::ModWheel;
        dragAccumVal_ = modVal_;
        repaint();
    }
}

void PerformanceWheelBay::mouseDrag(const juce::MouseEvent& e) {
    if (dragTarget_ == DragTarget::None) return;
    const float dx = e.position.x - dragLastX_;
    const float dy = dragLastY_ - e.position.y;
    dragLastX_ = e.position.x;
    dragLastY_ = e.position.y;
    const float fine = e.mods.isShiftDown() ? 0.22f : 1.0f;
    if (dragTarget_ == DragTarget::PitchWheel) {
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * 0.016f * fine, -1.0f, 1.0f);
        setPitchInternal(dragAccumVal_);
        return;
    }
    if (dragTarget_ == DragTarget::ModWheel) {
        dragAccumVal_ = std::clamp(dragAccumVal_ + dy * 0.010f * fine, 0.0f, 1.0f);
        setModInternal(dragAccumVal_);
        return;
    }
    if (dragTarget_ == DragTarget::ClassicBender) {
        dragAccumVal_ = std::clamp(dragAccumVal_ + dx * 0.020f * fine, -1.0f, 1.0f);
        setPitchInternal(dragAccumVal_);
        classicModY_ = std::clamp(classicModY_ + dy * 0.018f * fine, 0.0f, 1.0f);
        setModInternal(classicModY_);
    }
}

void PerformanceWheelBay::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) return;
    if (dragTarget_ == DragTarget::PitchWheel || dragTarget_ == DragTarget::ClassicBender) {
        releasePitchSpring();
        return;
    }
    dragTarget_ = DragTarget::None;
    repaint();
}

void PerformanceWheelBay::mouseDoubleClick(const juce::MouseEvent& e) {
    if (isMenuTrigger(e)) return;
    if (!classicBender_ && modWheelRect().expanded(6.0f).contains(e.position)) {
        setModInternal(0.0f);
        return;
    }
    releasePitchSpring();
}

void PerformanceWheelBay::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!scrollEnabled_ || wheel.deltaY == 0.0f || classicBender_) return;
    if (!modWheelRect().expanded(8.0f).contains(e.position)) return;
    const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
    setModInternal(modVal_ + ((wheel.deltaY > 0.0f) ? step : -step));
}

void PerformanceWheelBay::mouseMove(const juce::MouseEvent& e) {
    int next = 0;
    if (classicBender_ && classicSlotRect().expanded(6.0f).contains(e.position)) next = 3;
    if (!classicBender_ && pitchWheelRect().contains(e.position)) next = 1;
    if (!classicBender_ && modWheelRect().contains(e.position)) next = 2;
    if (hoverZone_ != next) {
        hoverZone_ = next;
        if (next == 1)
            setTooltip("Pitch Bend Wheel — Drag vertically (spring-return to center; Shift for fine bend)");
        else if (next == 2)
            setTooltip("Modulation Wheel (CC 1, " + juce::String(juce::roundToInt(modVal_ * 100.0f))
                       + "%) — Drag or scroll wheel; double-click to reset to 0%");
        else if (next == 3)
            setTooltip("PB-14 Bender / Modulation Lever — Drag left/right for Pitch Bend, push up for LFO Modulation (spring-return)");
        else
            setTooltip(classicBender_
                           ? "PB-14 Bender / Modulation Lever — Drag left/right for Pitch Bend, push up for LFO Modulation (spring-return)"
                           : "Pitch Bend & Modulation Wheels — Drag Pitch (spring-return) or Mod (CC 1; double-click Mod to reset)");
        repaint();
    }
}

void PerformanceWheelBay::mouseExit(const juce::MouseEvent&) {
    if (hoverZone_ != 0) { hoverZone_ = 0; repaint(); }
}

void PerformanceWheelBay::focusLost(FocusChangeType) {
    if (dragTarget_ == DragTarget::PitchWheel || dragTarget_ == DragTarget::ClassicBender || std::abs(pitchVal_) > 1e-4f)
        releasePitchSpring();
}

bool PerformanceWheelBay::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress::escapeKey) {
        releasePitchSpring();
        return false;
    }
    return false;
}

} // namespace aj2_ui
