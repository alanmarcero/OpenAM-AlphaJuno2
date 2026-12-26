// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "ui/Aj2Look.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace aj2_ui {

// Lower-left performance bay beside C2 supporting BOTH:
//  - Default (useClassicBender == false): Alpha Juno-2 styled twin vertical ribbed PITCH
//    (spring-return vermilion bar) and MOD (latching CC 1 sky-cyan bar) wheels.
//  - Classic (useClassicBender == true): Authentic 1985 Alpha Juno-2 horizontal-slot
//    PB-14 2-axis Pitch Bender / Modulation lever.
class PerformanceWheelBay final : public juce::Component,
                                  public juce::SettableTooltipClient {
public:
    explicit PerformanceWheelBay(const Aj2Look& look);
    ~PerformanceWheelBay() override;

    std::function<void(float bipolar)> onPitchChanged;
    std::function<void(float norm01)> onModWheelChanged;

    void setClassicBenderMode(bool classic);
    bool isClassicBenderMode() const noexcept { return classicBender_; }
    void setScrollWheelEnabled(bool enabled) noexcept { scrollEnabled_ = enabled; }
    void setFromHost(float pitchBipolar, float modNorm01);
    void releasePitchSpring();

    float pitchValue() const noexcept { return pitchVal_; }
    float modValue() const noexcept { return modVal_; }

    juce::Rectangle<float> pitchWheelRect() const noexcept;
    juce::Rectangle<float> modWheelRect() const noexcept;
    juce::Rectangle<float> classicSlotRect() const noexcept;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void focusLost(FocusChangeType cause) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    enum class DragTarget : uint8_t { None = 0, PitchWheel, ModWheel, ClassicBender };

    void paintWheel(juce::Graphics& g, juce::Rectangle<float> r, float pos01,
                    bool isPitch, bool hovered, bool dragging) const;
    void paintClassicBender(juce::Graphics& g, juce::Rectangle<float> slot) const;
    void setPitchInternal(float bipolar);
    void setModInternal(float norm01);

    const Aj2Look& look_;
    bool classicBender_ = false;
    bool scrollEnabled_ = true;
    float pitchVal_ = 0.0f;
    float modVal_ = 0.0f;
    float classicModY_ = 0.0f;
    DragTarget dragTarget_ = DragTarget::None;
    float dragLastX_ = 0.0f;
    float dragLastY_ = 0.0f;
    float dragAccumVal_ = 0.0f;
    int hoverZone_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PerformanceWheelBay)
};

} // namespace aj2_ui
