// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <cstdint>

namespace aj2_ui {

// Unified 11 o'clock studio light direction shared across all surfaces, shadows, and bevels.
inline constexpr float kLightX = -0.354f;
inline constexpr float kLightY = -0.612f;
inline constexpr float kLightZ = 0.707f;

inline bool isMenuTrigger(const juce::MouseEvent& e) noexcept {
    return e.mods.isPopupMenu() || e.mods.isAltDown();
}

// Calibrated 1985 Roland Alpha Juno-2 (JU-2) & PG-300 palette (sampled from factory photos).
namespace Palette {
    inline const juce::Colour kTopBarBg       { 0xff141416 };
    inline const juce::Colour kTopBarBorder   { 0xff2e2c29 };
    inline const juce::Colour kTopBarSurface  { 0xff202023 };
    inline const juce::Colour kTopBarHover    { 0xff2a2b30 };
    inline const juce::Colour kTopBarInk      { 0xffeae8e4 };
    inline const juce::Colour kTopBarMuted    { 0xff98948e };

    // Satin warm gunmetal charcoal bezel (upper & lower stepped metallic strip)
    inline const juce::Colour kBezelHi        { 0xff625d55 };
    inline const juce::Colour kBezelFace      { 0xff46423c };
    inline const juce::Colour kBezelMid       { 0xff3b3833 };
    inline const juce::Colour kBezelLow       { 0xff2d2b27 };
    inline const juce::Colour kSeamDark       { 0xff151412 };

    // Matte dark charcoal ABS end cheeks
    inline const juce::Colour kCheekHi        { 0xff38393e };
    inline const juce::Colour kCheekMid       { 0xff2b2c30 };
    inline const juce::Colour kCheekLow       { 0xff202124 };

    // Recessed control film strip (FILM SHEET A & B)
    inline const juce::Colour kFilmTop        { 0xff272623 };
    inline const juce::Colour kFilmMid        { 0xff21201d };
    inline const juce::Colour kFilmBot        { 0xff1b1a18 };

    // Flat membrane pads & accent silkscreen (slightly deeper cool grey for crisp 0.75x legibility)
    inline const juce::Colour kPadGrey        { 0xff7b8188 };
    inline const juce::Colour kPadGreyHi      { 0xff92989f };
    inline const juce::Colour kPadCyan        { 0xff3aaee6 };
    inline const juce::Colour kPadRed         { 0xffdc4834 };
    inline const juce::Colour kRuleRed        { 0xffd84733 };
    inline const juce::Colour kRuleCyan       { 0xff49a9d8 };
    inline const juce::Colour kSilverInk      { 0xffe3e1dc };
    inline const juce::Colour kBrandInk       { 0xffc8c5bf };
    inline const juce::Colour kMutedInk       { 0xffa9a6a0 };
    inline const juce::Colour kChartInk       { 0xffb7b5b0 };

    // Cheek pushbuttons
    inline const juce::Colour kCheekBtnTop    { 0xff2d2e33 };
    inline const juce::Colour kCheekBtnBot    { 0xff1d1e22 };

    // LM16155B LCD assembly (factory-fresh pale cyan-aqua ZnS:Cu EL backlight)
    inline const juce::Colour kLcdHousing     { 0xff0f1012 };
    inline const juce::Colour kLcdBezelHi     { 0xffb2b5b8 };
    inline const juce::Colour kLcdBezelLo     { 0xff92969a };
    inline const juce::Colour kLcdElCenter    { 0xffb4e8eb };
    inline const juce::Colour kLcdElEdge      { 0xff82ccd2 };
    inline const juce::Colour kLcdElHalo      { 0xff48c4d4 };
    inline const juce::Colour kLcdDotOn       { 0xff10262b };
    inline const juce::Colour kLcdDotGhost    { 0x1610262b };

    // Hardware red rectangular LEDs (GL-1HD102 / GL-9H12)
    inline const juce::Colour kLedOff         { 0xff3a1012 };
    inline const juce::Colour kLedCore        { 0xffffe2e2 };
    inline const juce::Colour kLedRed         { 0xffff2c2c };
    inline const juce::Colour kLedHalo        { 0xffe01c1c };

    // Roland PG-300 satin warm medium-charcoal shell (matches pg300_rvb.jpg)
    inline const juce::Colour kPgShellHi      { 0xff6e6e68 };
    inline const juce::Colour kPgShellMid     { 0xff5c5c56 };
    inline const juce::Colour kPgShellLo      { 0xff494944 };
    inline const juce::Colour kPgRule         { 0xffdcdad4 };
    inline const juce::Colour kPgInk          { 0xffeceae5 };

    // Sliders (22485103 red-dot cap) & wheels
    inline const juce::Colour kSlotDark       { 0xff09090b };
    inline const juce::Colour kCapTop         { 0xff3d3f44 };
    inline const juce::Colour kCapBot         { 0xff212226 };
    inline const juce::Colour kCapRedDot      { 0xffe64430 };
    inline const juce::Colour kBlackFelt      { 0xff0a0a0c };

    // Expanded studio deck backdrop & side bay
    inline const juce::Colour kDeckBg         { 0xff141517 };
    inline const juce::Colour kBayBg          { 0xff1b1c20 };
    inline const juce::Colour kBayCard        { 0xff222429 };
    inline const juce::Colour kBayBorder      { 0xff343740 };
} // namespace Palette

class Aj2Look : public juce::LookAndFeel_V4 {
public:
    Aj2Look();
    ~Aj2Look() override;

    // Embedded SIL OFL 1.1 static font helpers (ref-counted store, zero leaks).
    juce::Font condensedBold(float heightPx) const;
    juce::Font semiCondensedBold(float heightPx) const;
    juce::Font displayBold(float heightPx) const;
    juce::Font displaySemiBold(float heightPx) const;
    juce::Font displayMedium(float heightPx) const;
    juce::Font monoMedium(float heightPx) const;

    // Deterministic SoftwareImageType micro-grain tiles for brushed metal and matte ABS.
    const juce::Image& brushedGrainTile() const;
    const juce::Image& absGrainTile() const;

    // One-time anisotropic GGX studio-lit chassis bake (SoftwareImageType for D2D safety).
    juce::Image bakeChassisBase(int logicalW, int logicalH, double scaleFactor, bool expanded) const;

    // One-time studio-lit PG-300 satin shell bake (SoftwareImageType).
    juce::Image bakePg300Shell(int logicalW, int logicalH, double scaleFactor) const;

    // Vector emblems & silkscreen charts (drawn crisp after bloom at device resolution).
    void drawRolandWordmark(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour col) const;
    void drawAlphaJuno2Wordmark(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour col) const;
    void drawPg300Wordmark(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour col) const;
    void drawReferenceCharts(juce::Graphics& g, juce::Rectangle<float> tuneMidiRect,
                             juce::Rectangle<float> waveRect, juce::Rectangle<float> envRect) const;

    // Hardware waveform & envelope pictograms (shared by faceplate chart & PG-300).
    static void drawPulseGlyph(juce::Graphics& g, juce::Rectangle<float> r, int idx, juce::Colour col);
    static void drawSawGlyph(juce::Graphics& g, juce::Rectangle<float> r, int idx, juce::Colour col);
    static void drawSubGlyph(juce::Graphics& g, juce::Rectangle<float> r, int idx, juce::Colour col);
    static void drawEnvModeGlyph(juce::Graphics& g, juce::Rectangle<float> r, int mode, bool isVca, juce::Colour col);

    // Hardware control drawing primitives.
    static void drawRedSlitLed(juce::Graphics& g, juce::Rectangle<float> r, bool lit);
    static void drawRedRoundLed(juce::Graphics& g, juce::Rectangle<float> r, bool lit);
    static void drawRedDotSliderCap(juce::Graphics& g, juce::Rectangle<float> cap, bool dotLeft, bool highlighted);
    static void drawRedDotSlider(juce::Graphics& g, juce::Rectangle<float> slot, float norm01,
                                 bool dotLeft, bool ticksLeft, int tickCount, bool highlighted);
    void drawMembranePad(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour fill,
                         const juce::String& line1, const juce::String& line2,
                         bool leftAlignedDigit, bool pressed, bool hovered, bool activeHint) const;
    void drawCheekButton(juce::Graphics& g, juce::Rectangle<float> r,
                         const juce::String& line1, const juce::String& line2,
                         bool pressed, bool hovered) const;

    // Crisp flat LookAndFeel_V4 overrides for the unified top bar and PopupMenu.
    void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;
    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    void drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                      int buttonX, int buttonY, int buttonW, int buttonH,
                      juce::ComboBox& box) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;

private:
    struct Store;
    static Store& ensureStore();
    static Store* store_;
    static std::atomic<int> refCount_;
};

} // namespace aj2_ui
