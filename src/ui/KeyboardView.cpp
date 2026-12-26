// SPDX-License-Identifier: MPL-2.0
#include "ui/KeyboardView.h"
#include <algorithm>
#include <cmath>

namespace aj2_ui {
namespace {
constexpr float kBlackShift[12] = {
    0.0f, -0.07f, 0.0f, +0.07f, 0.0f, 0.0f, -0.09f, 0.0f, 0.0f, +0.09f, 0.0f, 0.0f
};
} // namespace

KeyboardView::KeyboardView(const Aj2Look& look) : look_(look) {
    setOpaque(true);
    setTitle("61-Key Velocity Keybed (C2-C7)");
}

KeyboardView::~KeyboardView() {
    releaseMouseNote();
}

bool KeyboardView::isBlackNote(int midiNote) noexcept {
    const int pc = ((midiNote % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

int KeyboardView::whiteIndexBefore(int midiNote) noexcept {
    int count = 0;
    for (int n = kFirstNote; n < midiNote; ++n) {
        if (!isBlackNote(n)) ++count;
    }
    return count;
}

void KeyboardView::setActiveNotes(const std::array<bool, 128>& notes) {
    if (activeNotes_ == notes) return;
    activeNotes_ = notes;
    repaint();
}

void KeyboardView::releaseMouseNote() {
    if (mouseNote_ < 0) return;
    const int oldNote = mouseNote_;
    mouseNote_ = -1;
    activeNotes_[static_cast<size_t>(oldNote)] = false;
    if (onNoteEvent) onNoteEvent(oldNote, 0);
    repaint();
}

juce::Rectangle<float> KeyboardView::keyBoundsForNote(int midiNote) const noexcept {
    if (midiNote < kFirstNote || midiNote > kLastNote) return {};
    const auto b = getLocalBounds().toFloat();
    constexpr float kFeltH = 7.0f;
    const float keyTop = b.getY() + kFeltH;
    const float keyH = std::max(40.0f, b.getHeight() - kFeltH - 3.0f);
    const float ww = b.getWidth() / static_cast<float>(kWhiteKeys);

    if (!isBlackNote(midiNote)) {
        const int wi = whiteIndexBefore(midiNote);
        return { b.getX() + static_cast<float>(wi) * ww, keyTop, ww, keyH };
    }
    const int wi = whiteIndexBefore(midiNote);
    const float bw = ww * 0.62f;
    const float bh = keyH * 0.625f;
    const float bx = b.getX() + static_cast<float>(wi) * ww - bw * 0.5f + kBlackShift[midiNote % 12] * ww;
    return { bx, keyTop, bw, bh };
}

int KeyboardView::hitTestNote(juce::Point<float> p) const noexcept {
    if (!getLocalBounds().toFloat().contains(p)) return -1;
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlackNote(n) && keyBoundsForNote(n).contains(p)) return n;
    }
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (!isBlackNote(n) && keyBoundsForNote(n).contains(p)) return n;
    }
    return -1;
}

int KeyboardView::velocityForPoint(int midiNote, juce::Point<float> p) const noexcept {
    const auto kr = keyBoundsForNote(midiNote);
    if (kr.getHeight() <= 1.0f) return 100;
    const float frac = std::clamp((p.y - kr.getY()) / kr.getHeight(), 0.0f, 1.0f);
    return std::clamp(static_cast<int>(std::lround(44.0f + frac * 83.0f)), 44, 127);
}

void KeyboardView::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();
    g.fillAll(juce::Colour(0xff090a0c));

    constexpr float kFeltH = 7.0f;
    g.setColour(Palette::kBlackFelt);
    g.fillRect(b.getX(), b.getY(), b.getWidth(), kFeltH);
    juce::ColourGradient feltSh(juce::Colour(0xa0000000), b.getX(), b.getY(),
                                juce::Colour(0x00000000), b.getX(), b.getY() + kFeltH, false);
    g.setGradientFill(feltSh);
    g.fillRect(b.getX(), b.getY(), b.getWidth(), kFeltH);

    // 1) Factory-fresh sculpted ivory-white keys (brighter clean 1985 ABS, not yellowed).
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (isBlackNote(n)) continue;
        const auto kr = keyBoundsForNote(n);
        const bool down = activeNotes_[static_cast<size_t>(n)] || (n == mouseNote_);
        const auto body = kr.reduced(0.6f, 0.0f).withTrimmedBottom(down ? 1.0f : 3.0f);

        juce::ColourGradient ivory(
            down ? juce::Colour(0xffd7d8d6) : juce::Colour(0xfff5f5f2),
            body.getX(), body.getY(),
            down ? juce::Colour(0xffc7c9c6) : juce::Colour(0xffe8e8e3),
            body.getX(), body.getBottom(), false);
        ivory.addColour(0.10, down ? juce::Colour(0xffd2d3d1) : juce::Colour(0xfffafaf8));
        g.setGradientFill(ivory);
        g.fillRoundedRectangle(body, 2.0f);

        juce::ColourGradient topSh(juce::Colour(down ? 0x62000000 : 0x44000000), body.getX(), body.getY(),
                                   juce::Colour(0x00000000), body.getX(), body.getY() + 14.0f, false);
        g.setGradientFill(topSh);
        g.fillRect(body.getX(), body.getY(), body.getWidth(), 14.0f);

        g.setColour(down ? juce::Colour(0xff898b88) : juce::Colour(0xffb4b4af));
        g.fillRect(body.getX() + 0.5f, body.getBottom() - 2.8f, body.getWidth() - 1.0f, 2.8f);

        if (down) {
            g.setColour(Palette::kPadCyan.withAlpha(0.90f));
            g.fillRoundedRectangle(body.getX() + 3.0f, body.getBottom() - 8.2f, body.getWidth() - 6.0f, 3.4f, 1.4f);
        }
        if (n % 12 == 0) {
            g.setColour(juce::Colour(0x52343638));
            g.setFont(look_.monoMedium(8.2f));
            g.drawText("C" + juce::String((n / 12) - 1), body.getX(), body.getBottom() - 20.0f,
                       body.getWidth(), 11.0f, juce::Justification::centred, false);
        }
        g.setColour(juce::Colour(0xff232426));
        g.drawRect(body, 0.7f);
    }

    // 2) Glossy beveled ebony black keys with 11 o'clock cast shadows.
    for (int n = kFirstNote; n <= kLastNote; ++n) {
        if (!isBlackNote(n)) continue;
        const auto kr = keyBoundsForNote(n);
        const bool down = activeNotes_[static_cast<size_t>(n)] || (n == mouseNote_);

        g.setColour(juce::Colour(down ? 0x38000000 : 0x5c000000));
        g.fillRoundedRectangle(kr.translated(2.2f, 3.2f), 2.2f);
        g.setColour(juce::Colour(0xff0a0b0d));
        g.fillRoundedRectangle(kr, 2.2f);

        const auto topFace = kr.reduced(1.9f, 1.4f).withTrimmedBottom(down ? 4.2f : 8.5f);
        juce::ColourGradient ebony(
            down ? juce::Colour(0xff222429) : juce::Colour(0xff373a42),
            topFace.getX(), topFace.getY(),
            down ? juce::Colour(0xff121417) : juce::Colour(0xff17191d),
            topFace.getRight(), topFace.getBottom(), false);
        g.setGradientFill(ebony);
        g.fillRoundedRectangle(topFace, 1.5f);

        g.setColour(juce::Colour(down ? 0x16ffffff : 0x38ffffff));
        g.fillRect(topFace.getX() + 1.0f, topFace.getY() + 1.0f, topFace.getWidth() * 0.42f, 1.1f);
        g.fillRect(topFace.getX() + 0.8f, topFace.getY() + 1.0f, 1.0f, topFace.getHeight() * 0.78f);

        const juce::Rectangle<float> nose(topFace.getX(), topFace.getBottom(),
                                          topFace.getWidth(), kr.getBottom() - topFace.getBottom() - 1.4f);
        juce::ColourGradient noseGrad(juce::Colour(0xff15171b), nose.getX(), nose.getY(),
                                      juce::Colour(0xff2e3138), nose.getX(), nose.getBottom(), false);
        g.setGradientFill(noseGrad);
        g.fillRoundedRectangle(nose, 1.1f);

        if (down) {
            g.setColour(Palette::kPadCyan.withAlpha(0.92f));
            g.fillRoundedRectangle(topFace.getX() + 2.0f, topFace.getBottom() - 4.8f,
                                   topFace.getWidth() - 4.0f, 2.8f, 1.1f);
        }
    }
}

void KeyboardView::mouseDown(const juce::MouseEvent& e) {
    if (isMenuTrigger(e)) return;
    const int n = hitTestNote(e.position);
    if (n < 0) return;
    pressStartY_ = e.position.y;
    mouseNote_ = n;
    activeNotes_[static_cast<size_t>(n)] = true;
    if (onNoteEvent) onNoteEvent(n, velocityForPoint(n, e.position));
    repaint();
}

void KeyboardView::mouseDrag(const juce::MouseEvent& e) {
    if (isMenuTrigger(e)) return;
    const int n = hitTestNote(e.position);
    if (n < 0) {
        releaseMouseNote();
        return;
    }
    if (n != mouseNote_) {
        if (mouseNote_ >= 0) {
            const int prev = mouseNote_;
            activeNotes_[static_cast<size_t>(prev)] = false;
            if (onNoteEvent) onNoteEvent(prev, 0);
        }
        mouseNote_ = n;
        pressStartY_ = e.position.y;
        activeNotes_[static_cast<size_t>(n)] = true;
        if (onNoteEvent) onNoteEvent(n, velocityForPoint(n, e.position));
        repaint();
        return;
    }
    if (onAftertouchDrag && std::abs(e.position.y - pressStartY_) > 8.0f) {
        onAftertouchDrag(std::clamp((e.position.y - pressStartY_) / 70.0f, 0.0f, 1.0f));
    }
}

void KeyboardView::mouseUp(const juce::MouseEvent& e) {
    if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) return;
    releaseMouseNote();
}

} // namespace aj2_ui
