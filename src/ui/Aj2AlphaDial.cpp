// SPDX-License-Identifier: MPL-2.0
#include "ui/Aj2AlphaDial.h"
#include "ui/Aj2Look.h"
#include <algorithm>
#include <cmath>

namespace aj2_ui {

Aj2AlphaDial::Aj2AlphaDial() {
    setTitle("Alpha Dial");
    setTooltip("Alpha Dial — Drag vertically or scroll wheel to step parameters and values (Shift for fine steps)");
    setRepaintsOnMouseActivity(false);
}

void Aj2AlphaDial::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat().reduced(2.0f);
    const float sz = std::min(b.getWidth(), b.getHeight());
    const juce::Rectangle<float> well(b.getCentreX() - sz * 0.5f, b.getCentreY() - sz * 0.5f, sz, sz);

    // Circular recessed bezel socket in the matte charcoal ABS left cheek.
    g.setColour(juce::Colour(0x36ffffff));
    g.drawEllipse(well.expanded(0.8f), 1.0f);
    juce::ColourGradient wellGrad(juce::Colour(0xff060607), well.getX(), well.getY(),
                                  juce::Colour(0xff1e2024), well.getRight(), well.getBottom(), false);
    g.setGradientFill(wellGrad);
    g.fillEllipse(well);

    // Cast shadow from gloss-black wheel into the recessed well.
    const auto disc = well.reduced(4.5f);
    g.setColour(juce::Colour(0xb0000000));
    g.fillEllipse(disc.translated(2.2f, 3.0f));

    // Gloss-black molded RABD104 Alpha Dial skirt & top disc.
    juce::ColourGradient skirt(juce::Colour(0xff3c3e44), disc.getX(), disc.getY(),
                               juce::Colour(0xff09090b), disc.getRight(), disc.getBottom(), false);
    g.setGradientFill(skirt);
    g.fillEllipse(disc);

    const auto top = disc.reduced(3.2f);
    juce::ColourGradient cap(juce::Colour(hovered_ || dragging_ ? 0xff2c2e33 : 0xff24262a),
                             top.getX() + top.getWidth() * 0.25f, top.getY() + top.getHeight() * 0.20f,
                             juce::Colour(0xff0b0c0e),
                             top.getRight(), top.getBottom(), true);
    cap.addColour(0.55, juce::Colour(0xff131417));
    g.setGradientFill(cap);
    g.fillEllipse(top);

    // Soft directional glossy top-left bevel sheen (no hard line edge).
    juce::ColourGradient bevelSheen(juce::Colour(0x36ffffff), top.getX() + 6.0f, top.getY() + 4.0f,
                                    juce::Colour(0x00ffffff), top.getCentreX() + 14.0f, top.getCentreY() + 12.0f, false);
    g.setGradientFill(bevelSheen);
    g.drawEllipse(top.reduced(0.8f), 2.4f);
    juce::ColourGradient topGloss(juce::Colour(0x16ffffff), top.getX() + top.getWidth() * 0.2f, top.getY(),
                                  juce::Colour(0x00ffffff), top.getX() + top.getWidth() * 0.65f, top.getY() + top.getHeight() * 0.55f, false);
    g.setGradientFill(topGloss);
    g.fillEllipse(top);

    // Concave finger dimple rotating with angleRad_.
    const float orbitR = top.getWidth() * 0.30f;
    const float dimpleR = top.getWidth() * 0.145f;
    const float dx = top.getCentreX() + std::cos(angleRad_) * orbitR;
    const float dy = top.getCentreY() + std::sin(angleRad_) * orbitR;
    const juce::Rectangle<float> dr(dx - dimpleR, dy - dimpleR, dimpleR * 2.0f, dimpleR * 2.0f);

    // Inverted lighting inside concave dish: dark top-left, lit bottom-right.
    juce::ColourGradient dimp(juce::Colour(0xff050506), dr.getX(), dr.getY(),
                              juce::Colour(0xff383a40), dr.getRight(), dr.getBottom(), false);
    dimp.addColour(0.65, juce::Colour(0xff121316));
    g.setGradientFill(dimp);
    g.fillEllipse(dr);
    g.setColour(juce::Colour(0x48ffffff));
    juce::Path dArc;
    dArc.addCentredArc(dx, dy, dimpleR - 0.8f, dimpleR - 0.8f, 0.0f, 0.45f, 2.25f, true);
    g.strokePath(dArc, juce::PathStrokeType(1.1f));

    // Subtle crisp hover ring
    if (hovered_ || dragging_) {
        g.setColour(Palette::kRuleCyan.withAlpha(0.55f));
        g.drawEllipse(disc, 1.0f);
    }
}

void Aj2AlphaDial::mouseDown(const juce::MouseEvent& e) {
    if (isMenuTrigger(e) || !e.mods.isLeftButtonDown())
        return;
    dragging_ = true;
    dragLastY_ = e.position.y;
    dragAccumPx_ = 0.0f;
    repaint();
}

void Aj2AlphaDial::mouseDrag(const juce::MouseEvent& e) {
    if (!dragging_) return;
    const float dy = dragLastY_ - e.position.y;
    dragLastY_ = e.position.y;
    const float stepPx = e.mods.isShiftDown() ? 14.0f : 6.0f;
    dragAccumPx_ += dy;
    int steps = 0;
    while (dragAccumPx_ >= stepPx) { dragAccumPx_ -= stepPx; ++steps; }
    while (dragAccumPx_ <= -stepPx) { dragAccumPx_ += stepPx; --steps; }
    if (steps != 0) {
        angleRad_ += static_cast<float>(steps) * 0.22f;
        if (onStep) onStep(steps);
        repaint();
    }
}

void Aj2AlphaDial::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) return;
    if (!dragging_) return;
    dragging_ = false;
    repaint();
}

void Aj2AlphaDial::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) {
    if (!scrollEnabled_ || wheel.deltaY == 0.0f)
        return;
    const int dir = (wheel.deltaY > 0.0f) ? 1 : -1;
    angleRad_ += static_cast<float>(dir) * 0.22f;
    if (onStep) onStep(dir);
    repaint();
}

} // namespace aj2_ui
