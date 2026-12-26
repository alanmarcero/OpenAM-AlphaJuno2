// SPDX-License-Identifier: MPL-2.0
#include "ui/Aj2LcdDisplay.h"
#include "ui/Aj2Look.h"
#include <algorithm>
#include <array>

namespace aj2_ui {

Aj2LcdDisplay::Aj2LcdDisplay() {
    setOpaque(true);
    setTitle("16x1 Alpha Juno-2 LCD Display");
    snap_ = aj2::HD44780::fromString("P-11  PolySynth1");
    setTooltip("16x1 Backlit LCD Display: P-11  PolySynth1");
}

void Aj2LcdDisplay::setSnapshot(const aj2::HD44780::Snapshot& snap, bool blinkPhase) {
    if (snap_ == snap && blinkPhase_ == blinkPhase)
        return;
    snap_ = snap;
    blinkPhase_ = blinkPhase;
    juce::String txt;
    for (int i = 0; i < 16; ++i) {
        const uint8_t ch = snap_.line[static_cast<size_t>(i)];
        txt += juce::String::charToString(static_cast<juce::juce_wchar>((ch >= 32 && ch < 127) ? ch : ' '));
    }
    setTooltip("16x1 Backlit LCD Display: " + txt.trimEnd());
    repaint();
}

void Aj2LcdDisplay::paint(juce::Graphics& g) {
    const auto b = getLocalBounds().toFloat();

    // Recessed window shadow frame inside the pale silver-grey LCD bezel.
    g.setColour(juce::Colour(0xff253236));
    g.fillRect(b);

    const auto glass = b.reduced(1.5f, 1.5f);
    // Factory-fresh pale cyan-aqua ZnS:Cu EL backlight (ALWAYS ON in ROM & zero-ROM modes).
    juce::ColourGradient el(Palette::kLcdElCenter, glass.getCentreX(), glass.getCentreY() - 1.0f,
                            Palette::kLcdElEdge, glass.getX(), glass.getBottom(), true);
    el.addColour(0.65, Palette::kLcdElCenter.interpolatedWith(Palette::kLcdElEdge, 0.35f));
    g.setGradientFill(el);
    g.fillRect(glass);

    // Subtle inner recess shadow cast onto the EL glass by the silver bezel overhang.
    juce::ColourGradient topSh(juce::Colour(0x4610282e), glass.getX(), glass.getY(),
                               juce::Colour(0x0010282e), glass.getX(), glass.getY() + 4.5f, false);
    g.setGradientFill(topSh);
    g.fillRect(glass.getX(), glass.getY(), glass.getWidth(), 4.5f);
    juce::ColourGradient leftSh(juce::Colour(0x3410282e), glass.getX(), glass.getY(),
                                juce::Colour(0x0010282e), glass.getX() + 4.0f, glass.getY(), false);
    g.setGradientFill(leftSh);
    g.fillRect(glass.getX(), glass.getY(), 4.0f, glass.getHeight());

    // Crisp 16 x (5x8) positive-mode dot-matrix glyphs (incl. CGRAM).
    const float padX = 5.0f;
    const float padY = 4.5f;
    const float cellW = (glass.getWidth() - padX * 2.0f) / 16.0f;
    const float cellH = glass.getHeight() - padY * 2.0f;
    const float pitchX = cellW / 6.0f;
    const float pitchY = cellH / 8.0f;
    const float dotW = std::max(0.8f, pitchX * 0.80f);
    const float dotH = std::max(0.8f, pitchY * 0.80f);

    for (int col = 0; col < 16; ++col) {
        const float cx = glass.getX() + padX + static_cast<float>(col) * cellW;
        const float cy = glass.getY() + padY;
        const auto glyph = snap_.displayOn
            ? aj2::HD44780::getGlyph(snap_.line[static_cast<size_t>(col)], snap_.cgram)
            : std::array<uint8_t, 8>{};
        const bool isCursor = snap_.displayOn && (col == snap_.cursorCol);
        const bool invertAll = isCursor && snap_.blinkOn && blinkPhase_;

        for (int row = 0; row < 8; ++row) {
            const uint8_t bits = glyph[static_cast<size_t>(row)];
            const float dy = cy + static_cast<float>(row) * pitchY;
            for (int bit = 0; bit < 5; ++bit) {
                bool on = ((bits >> (4 - bit)) & 1u) != 0u;
                if (isCursor && snap_.cursorOn && row == 7) on = true;
                if (invertAll) on = !on;
                const float dx = cx + static_cast<float>(bit) * pitchX;
                g.setColour(on ? Palette::kLcdDotOn : Palette::kLcdDotGhost);
                g.fillRect(dx, dy, dotW, dotH);
            }
        }
    }

    // Subtle crisp glass specular reflection along upper edge.
    juce::ColourGradient gloss(juce::Colour(0x28ffffff), glass.getX(), glass.getY(),
                               juce::Colour(0x00ffffff), glass.getX(), glass.getY() + glass.getHeight() * 0.42f, false);
    g.setGradientFill(gloss);
    g.fillRect(glass.getX(), glass.getY(), glass.getWidth(), glass.getHeight() * 0.42f);
}

} // namespace aj2_ui
