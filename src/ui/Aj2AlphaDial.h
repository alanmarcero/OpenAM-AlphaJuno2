// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace aj2_ui {

// Iconic recessed gloss-black Alpha Dial (RABD104, 22485102) with rotating finger dimple.
// Supports smooth vertical/circular drag and scroll-wheel detent stepping.
class Aj2AlphaDial final : public juce::Component,
                           public juce::SettableTooltipClient {
public:
    Aj2AlphaDial();

    std::function<void(int detents)> onStep; // +CW, -CCW

    void setScrollWheelEnabled(bool enabled) noexcept { scrollEnabled_ = enabled; }
    float angleRadians() const noexcept { return angleRad_; }

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hovered_ = false; repaint(); }

private:
    float angleRad_ = 2.35f; // ~7:30 resting dimple angle matching factory photo
    float dragLastY_ = 0.0f;
    float dragAccumPx_ = 0.0f;
    bool dragging_ = false;
    bool hovered_ = false;
    bool scrollEnabled_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Aj2AlphaDial)
};

} // namespace aj2_ui
