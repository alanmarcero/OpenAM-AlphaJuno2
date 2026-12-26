// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "hw/HD44780.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace aj2_ui {

// 16x1 positive-mode LM16155B LCD with factory-fresh pale cyan-aqua ZnS:Cu EL backlight.
// Drawn crisp at device resolution AFTER the dual-Kawase emissive halo.
// Backlight stays ON in both ROM and zero-ROM standalone modes.
class Aj2LcdDisplay final : public juce::Component,
                            public juce::SettableTooltipClient {
public:
    Aj2LcdDisplay();

    void setSnapshot(const aj2::HD44780::Snapshot& snap, bool blinkPhase);
    const aj2::HD44780::Snapshot& snapshot() const noexcept { return snap_; }

    void paint(juce::Graphics& g) override;

private:
    aj2::HD44780::Snapshot snap_{};
    bool blinkPhase_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Aj2LcdDisplay)
};

} // namespace aj2_ui
