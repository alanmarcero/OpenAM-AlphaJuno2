// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

namespace aj2_ui {

// Cached CPU dual-Kawase additive bloom (offsets 1, 2, 4, 8) on a low-resolution
// emissive-only mask (LCD EL backlight and active hardware LEDs only).
// All BitmapData-accessed images use juce::SoftwareImageType() for Windows Direct2D safety.
class DualKawaseBloom {
public:
    DualKawaseBloom() = default;

    void ensureSize(int halfW, int halfH);

    // Clears the emissive mask (RGB=0, A=255 opaque black for fast additive compositing).
    void clearEmissive();

    // Stamps a soft glowing rectangle or ellipse into the emissive buffer (coordinates in mask pixels).
    void addEmissiveRect(juce::Rectangle<float> r, juce::Colour col, float intensity, float cornerRadius = 2.0f);
    void addEmissiveEllipse(juce::Rectangle<float> r, juce::Colour col, float intensity);

    // Executes dual-Kawase downsample + upsample passes (offsets 1, 2, 4, 8).
    void blur();

    // Composites base + bloom * gain additively into outDst (all SoftwareImageType ARGB).
    void compositeAdditive(const juce::Image& base, juce::Image& outDst, float gain = 1.0f) const;

    int width() const noexcept { return w_; }
    int height() const noexcept { return h_; }

private:
    struct Buf {
        int w = 0;
        int h = 0;
        std::vector<float> rgb; // interleaved r, g, b in 0..4 linear-ish range
        void resize(int nw, int nh);
        void clear();
    };

    static void downsampleKawase(const Buf& src, Buf& dst, float offset);
    static void upsampleKawase(const Buf& src, Buf& dst, float offset);
    static void sampleBilinear(const Buf& b, float u, float v, float& r, float& g, float& bl) noexcept;

    int w_ = 0;
    int h_ = 0;
    Buf mip0_;
    Buf mip1_;
    Buf mip2_;
    Buf mip3_;
    Buf mip4_;
    Buf up3_;
    Buf up2_;
    Buf up1_;
    Buf up0_;
};

} // namespace aj2_ui
