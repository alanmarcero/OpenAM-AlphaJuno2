// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "ui/Aj2Look.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>

namespace aj2_ui {

// Authentic 61-key (C2..C7, MIDI 36..96) velocity + aftertouch keybed adapted from OpenAM-JX8P.
class KeyboardView final : public juce::Component {
public:
    static constexpr int kFirstNote = 36;
    static constexpr int kLastNote = 96;
    static constexpr int kWhiteKeys = 36;

    explicit KeyboardView(const Aj2Look& look);
    ~KeyboardView() override;

    std::function<void(int midiNote, int velocity)> onNoteEvent;
    std::function<void(float norm01)> onAftertouchDrag;

    void setActiveNotes(const std::array<bool, 128>& notes);
    void releaseMouseNote();
    int heldMouseNote() const noexcept { return mouseNote_; }

    juce::Rectangle<float> keyBoundsForNote(int midiNote) const noexcept;
    int hitTestNote(juce::Point<float> p) const noexcept;
    int velocityForPoint(int midiNote, juce::Point<float> p) const noexcept;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    static bool isBlackNote(int midiNote) noexcept;
    static int whiteIndexBefore(int midiNote) noexcept;

    const Aj2Look& look_;
    std::array<bool, 128> activeNotes_{};
    int mouseNote_ = -1;
    float pressStartY_ = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeyboardView)
};

} // namespace aj2_ui
