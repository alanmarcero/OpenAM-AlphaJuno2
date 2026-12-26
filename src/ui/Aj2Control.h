// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "ui/Aj2Look.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>

namespace aj2_ui {

// Unified hardware slide-potentiometer widget (22485103 red-dot cap) used for both
// the Alpha Juno-2 left-cheek VOLUME slider and all 36 PG-300 tone sliders (25 full-travel
// 100KB + 11 shorter stepped 50KB). Guarantees 1:1 beginChangeGesture/endChangeGesture
// pairing, Shift-fine drag without jump, boundary-safe scroll wheel, and non-mutating
// Right-click / Alt-click context menus.
class Aj2Control final : public juce::Component,
                         public juce::SettableTooltipClient {
public:
    enum class Kind : uint8_t {
        FullSlider = 0,     // 100KB full-travel slide pot (or cheek VOLUME)
        SteppedSlider = 1,  // 50KB shorter stepped slide pot (4 or 6 positions)
        TwoPosSlider = 2    // 50KB shortest 2-position slide pot (CHORUS ON/OFF)
    };

    Aj2Control(const Aj2Look& look,
               juce::String paramId,
               juce::String label,
               Kind kind,
               float defaultNorm01,
               int numSteps = 0)
        : look_(look),
          paramId_(std::move(paramId)),
          label_(std::move(label)),
          kind_(kind),
          defaultNorm_(std::clamp(defaultNorm01, 0.0f, 1.0f)),
          normVal_(defaultNorm_),
          numSteps_(numSteps) {
        setRepaintsOnMouseActivity(false);
        setTitle(label_);
        setTooltip(label_ + " — Double-click to reset; right-click or Alt-click for Lock / CC / Value");
    }

    ~Aj2Control() override {
        cancelActiveGesture();
    }

    std::function<void(const juce::String& paramId)> onBeginGesture;
    std::function<void(const juce::String& paramId)> onEndGesture;
    std::function<void(const juce::String& paramId, float norm01)> onValueChanged;
    std::function<void(const juce::String& paramId, juce::Component& anchor, const juce::MouseEvent& e)> onContextMenu;
    std::function<void(const juce::String& paramId, const juce::String& label, bool entered)> onHoverChanged;

    const juce::String& paramId() const noexcept { return paramId_; }
    const juce::String& label() const noexcept { return label_; }
    Kind kind() const noexcept { return kind_; }
    int numSteps() const noexcept { return numSteps_; }
    float normValue() const noexcept { return normVal_; }
    bool isDragging() const noexcept { return dragging_; }

    void setScrollWheelEnabled(bool enabled) noexcept { scrollEnabled_ = enabled; }
    void setDotLeft(bool left) noexcept { dotLeft_ = left; }
    void setTickCount(int count) noexcept { tickCount_ = count; }
    void setSlotInsets(float topPad, float botPad, float slotW) noexcept {
        slotTopPad_ = topPad;
        slotBotPad_ = botPad;
        slotW_ = slotW;
    }

    void setNormValueFromHost(float norm01) {
        if (dragging_) return;
        const float clamped = std::clamp(norm01, 0.0f, 1.0f);
        if (std::abs(clamped - normVal_) < 1e-4f) return;
        normVal_ = clamped;
        repaint();
    }

    void cancelActiveGesture() {
        dragging_ = false;
        if (!gestureActive_) return;
        gestureActive_ = false;
        if (onEndGesture) onEndGesture(paramId_);
    }

    void visibilityChanged() override {
        if (!isVisible()) cancelActiveGesture();
    }

    juce::Rectangle<float> slotRect() const noexcept {
        const auto b = getLocalBounds().toFloat();
        const float availH = std::max(16.0f, b.getHeight() - slotTopPad_ - slotBotPad_);
        const float ratio = (kind_ == Kind::TwoPosSlider) ? 0.42f : ((kind_ == Kind::SteppedSlider) ? 0.78f : 1.0f);
        const float sh = std::max(16.0f, availH * ratio);
        const float sy = (kind_ == Kind::TwoPosSlider)
            ? (b.getBottom() - slotBotPad_ - sh)
            : (b.getY() + slotTopPad_ + (availH - sh) * 0.5f);
        return { b.getCentreX() - slotW_ * 0.5f, sy, slotW_, sh };
    }

    void paint(juce::Graphics& g) override {
        Aj2Look::drawRedDotSlider(g, slotRect(), normVal_, dotLeft_, true, tickCount_, hovered_ || dragging_);
    }

    void mouseEnter(const juce::MouseEvent&) override {
        if (hovered_) return;
        hovered_ = true;
        if (onHoverChanged) onHoverChanged(paramId_, label_, true);
        repaint();
    }

    void mouseExit(const juce::MouseEvent&) override {
        if (!hovered_) return;
        hovered_ = false;
        if (onHoverChanged) onHoverChanged(paramId_, label_, false);
        repaint();
    }

    void mouseDown(const juce::MouseEvent& e) override {
        // Guarded BEFORE any mutation: right-click or Alt-click opens the strict 3-item menu.
        if (isMenuTrigger(e)) {
            if (onContextMenu) onContextMenu(paramId_, *this, e);
            return;
        }
        if (!e.mods.isLeftButtonDown()) return;
        dragging_ = true;
        dragLastY_ = e.position.y;
        dragAccumNorm_ = normVal_;
        beginGestureIfNeeded();
        if (kind_ != Kind::FullSlider && numSteps_ >= 2)
            commitNorm(stepNormForY(e.position.y));
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (!dragging_) return;
        if (kind_ != Kind::FullSlider && numSteps_ >= 2) {
            commitNorm(stepNormForY(e.position.y));
            return;
        }
        const float dy = dragLastY_ - e.position.y;
        dragLastY_ = e.position.y;
        const float trackH = std::max(32.0f, slotRect().getHeight());
        const float fineMul = e.mods.isShiftDown() ? 0.22f : 1.0f;
        dragAccumNorm_ = std::clamp(dragAccumNorm_ + (dy / trackH) * fineMul, 0.0f, 1.0f);
        commitNorm(dragAccumNorm_);
    }

    void mouseUp(const juce::MouseEvent& e) override {
        if (e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown()) return;
        if (!dragging_ && !gestureActive_) return;
        dragging_ = false;
        endGestureIfNeeded();
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (isMenuTrigger(e)) return;
        beginGestureIfNeeded();
        normVal_ = std::clamp(defaultNorm_, 0.0f, 1.0f);
        if (onValueChanged) onValueChanged(paramId_, normVal_);
        endGestureIfNeeded();
        repaint();
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (!scrollEnabled_ || wheel.deltaY == 0.0f) return;
        const float dir = (wheel.deltaY > 0.0f) ? 1.0f : -1.0f;
        float next = normVal_;
        if (numSteps_ >= 2) {
            const int cur = std::clamp(static_cast<int>(std::lround(normVal_ * static_cast<float>(numSteps_ - 1))), 0, numSteps_ - 1);
            const int nxt = std::clamp(cur + (dir > 0.0f ? 1 : -1), 0, numSteps_ - 1);
            next = static_cast<float>(nxt) / static_cast<float>(numSteps_ - 1);
        }
        if (numSteps_ < 2) {
            const float delta = e.mods.isShiftDown() ? (1.0f / 127.0f) : 0.04f;
            next = std::clamp(normVal_ + dir * delta, 0.0f, 1.0f);
        }
        if (std::abs(next - normVal_) < 1e-5f) return;
        beginGestureIfNeeded();
        commitNorm(next);
        endGestureIfNeeded();
    }

private:
    float stepNormForY(float y) const noexcept {
        const auto sr = slotRect();
        const int steps = std::max(2, numSteps_);
        const float frac = std::clamp((sr.getBottom() - y) / std::max(1.0f, sr.getHeight()), 0.0f, 1.0f);
        const int step = std::clamp(static_cast<int>(std::lround(frac * static_cast<float>(steps - 1))), 0, steps - 1);
        return static_cast<float>(step) / static_cast<float>(steps - 1);
    }

    void beginGestureIfNeeded() {
        if (gestureActive_) return;
        gestureActive_ = true;
        if (onBeginGesture) onBeginGesture(paramId_);
    }

    void endGestureIfNeeded() {
        if (!gestureActive_) return;
        gestureActive_ = false;
        if (onEndGesture) onEndGesture(paramId_);
    }

    void commitNorm(float next) {
        const float clamped = std::clamp(next, 0.0f, 1.0f);
        if (std::abs(clamped - normVal_) < 1e-5f) return;
        normVal_ = clamped;
        if (onValueChanged) onValueChanged(paramId_, normVal_);
        repaint();
    }

    [[maybe_unused]] const Aj2Look& look_;
    juce::String paramId_;
    juce::String label_;
    Kind kind_;
    float defaultNorm_ = 0.5f;
    float normVal_ = 0.5f;
    int numSteps_ = 0;
    bool scrollEnabled_ = true;
    bool dotLeft_ = false;
    int tickCount_ = 11;
    float slotTopPad_ = 11.0f;
    float slotBotPad_ = 11.0f;
    float slotW_ = 4.0f;
    bool hovered_ = false;
    bool dragging_ = false;
    bool gestureActive_ = false;
    float dragLastY_ = 0.0f;
    float dragAccumNorm_ = 0.5f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Aj2Control)
};

} // namespace aj2_ui
