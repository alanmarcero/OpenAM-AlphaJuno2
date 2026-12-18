// SPDX-License-Identifier: MPL-2.0
#include "ui/Aj2Look.h"
#include "Aj2FontData.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace aj2_ui {

struct Aj2Look::Store {
    juce::Typeface::Ptr archivoCondensedBold;
    juce::Typeface::Ptr archivoSemiCondensedBold;
    juce::Typeface::Ptr jostBold;
    juce::Typeface::Ptr jostSemiBold;
    juce::Typeface::Ptr jostMedium;
    juce::Typeface::Ptr jetBrainsMonoMedium;
    juce::Image brushedGrain;
    juce::Image absGrain;

    Store() {
        archivoCondensedBold = juce::Typeface::createSystemTypefaceFor(
            Aj2FontData::ArchivoCondensedBold_ttf, Aj2FontData::ArchivoCondensedBold_ttfSize);
        archivoSemiCondensedBold = juce::Typeface::createSystemTypefaceFor(
            Aj2FontData::ArchivoSemiCondensedBold_ttf, Aj2FontData::ArchivoSemiCondensedBold_ttfSize);
        jostBold = juce::Typeface::createSystemTypefaceFor(
            Aj2FontData::JostBold_ttf, Aj2FontData::JostBold_ttfSize);
        jostSemiBold = juce::Typeface::createSystemTypefaceFor(
            Aj2FontData::JostSemiBold_ttf, Aj2FontData::JostSemiBold_ttfSize);
        jostMedium = juce::Typeface::createSystemTypefaceFor(
            Aj2FontData::JostMedium_ttf, Aj2FontData::JostMedium_ttfSize);
        jetBrainsMonoMedium = juce::Typeface::createSystemTypefaceFor(
            Aj2FontData::JetBrainsMonoMedium_ttf, Aj2FontData::JetBrainsMonoMedium_ttfSize);

        // Deterministic seamless brushed anodized satin metal grain tile (1280x128, SoftwareImageType).
        brushedGrain = juce::Image(juce::Image::ARGB, 1280, 128, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd(brushedGrain, juce::Image::BitmapData::writeOnly);
            uint32_t rng = 0x19850212u;
            auto rnd = [&]() noexcept -> float {
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                return static_cast<float>(rng & 1023u) / 1023.0f - 0.5f;
            };
            for (int y = 0; y < 128; ++y) {
                const float streak = rnd() * 0.78f;
                const float phase = rnd() * 6.28318f;
                for (int x = 0; x < 1280; ++x) {
                    const float theta = static_cast<float>(x) * (6.28318f / 1280.0f) + phase;
                    const float wave = std::sin(theta) * 0.10f + std::sin(theta * 3.0f + phase) * 0.05f;
                    const float micro = rnd() * 0.10f;
                    const float v = std::clamp(streak + wave + micro, -0.5f, 0.5f);
                    const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(std::abs(v) * 20.0f), 0, 14));
                    const uint8_t hi = (v >= 0.0f) ? 246 : 12;
                    bd.setPixelColour(x, y, juce::Colour::fromRGBA(hi, static_cast<uint8_t>(v >= 0.0f ? 242 : 11),
                                                                   static_cast<uint8_t>(v >= 0.0f ? 234 : 10), a));
                }
            }
        }

        // Deterministic fine matte textured ABS stipple tile for end cheeks (SoftwareImageType).
        absGrain = juce::Image(juce::Image::ARGB, 128, 128, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd(absGrain, juce::Image::BitmapData::writeOnly);
            uint32_t rng = 0x85A17002u;
            auto rnd = [&]() noexcept -> float {
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                return static_cast<float>(rng & 1023u) / 1023.0f - 0.5f;
            };
            for (int y = 0; y < 128; ++y) {
                for (int x = 0; x < 128; ++x) {
                    const float v = rnd();
                    const uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(std::abs(v) * 26.0f), 0, 18));
                    const uint8_t lum = (v >= 0.0f) ? 240 : 10;
                    bd.setPixelColour(x, y, juce::Colour::fromRGBA(lum, lum, static_cast<uint8_t>(v >= 0.0f ? 244 : 12), a));
                }
            }
        }
    }
};

Aj2Look::Store* Aj2Look::store_ = nullptr;
std::atomic<int> Aj2Look::refCount_{ 0 };

namespace {

std::mutex gStoreMutex;

// Anisotropic GGX / Ward specular lobe along horizontal brush axis for 11 o'clock studio key light.
float ggxAnisoSpec(float nx, float ny, float ax, float ay) noexcept {
    // Halfway vector between V=(0,0,1) and L=(-0.354,-0.612,0.707)
    constexpr float kHx = -0.191f;
    constexpr float kHy = -0.331f;
    constexpr float kHz = 0.924f;
    const float nz = std::sqrt(std::max(0.01f, 1.0f - nx * nx - ny * ny));
    const float ndoth = std::max(0.0f, nx * kHx + ny * kHy + nz * kHz);
    const float tx = (kHx * nz - kHz * nx) / ax;
    const float ty = (kHy * nz - kHz * ny) / ay;
    const float denom = tx * tx + ty * ty + ndoth * ndoth;
    const float d = 1.0f / std::max(0.02f, 3.14159f * ax * ay * denom * denom);
    return std::clamp(d * 0.09f, 0.0f, 0.55f);
}

void drawStudioHole(juce::Graphics& g, float cx, float cy, float r) {
    // Countersunk recessed black mounting/stand socket with directional 11 o'clock chamfer.
    juce::ColourGradient bevel(juce::Colour(0x90000000), cx - r, cy - r,
                               juce::Colour(0x46fff6e8), cx + r, cy + r, false);
    g.setGradientFill(bevel);
    g.fillEllipse(cx - r - 1.0f, cy - r - 1.0f, (r + 1.0f) * 2.0f, (r + 1.0f) * 2.0f);
    juce::ColourGradient outer(juce::Colour(0xff141312), cx - r, cy - r,
                               juce::Colour(0xff34312d), cx + r, cy + r, false);
    g.setGradientFill(outer);
    g.fillEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f);
    const float ir = r * 0.66f;
    juce::ColourGradient inner(juce::Colour(0xff040405), cx - ir * 0.5f, cy - ir * 0.5f,
                               juce::Colour(0xff161719), cx + ir, cy + ir, false);
    g.setGradientFill(inner);
    g.fillEllipse(cx - ir, cy - ir, ir * 2.0f, ir * 2.0f);
}

} // namespace

Aj2Look::Store& Aj2Look::ensureStore() {
    std::lock_guard<std::mutex> lock(gStoreMutex);
    if (store_ == nullptr) store_ = new Store();
    return *store_;
}

Aj2Look::Aj2Look() {
    refCount_.fetch_add(1, std::memory_order_acq_rel);
    (void)ensureStore();

    setColour(juce::ResizableWindow::backgroundColourId, Palette::kTopBarBg);
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff1c1c1f));
    setColour(juce::PopupMenu::textColourId, Palette::kTopBarInk);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xff1f4959));
    setColour(juce::PopupMenu::highlightedTextColourId, Palette::kLcdElCenter);
    setColour(juce::ComboBox::backgroundColourId, Palette::kTopBarSurface);
    setColour(juce::ComboBox::textColourId, Palette::kTopBarInk);
    setColour(juce::ComboBox::outlineColourId, Palette::kTopBarBorder);
    setColour(juce::TextButton::buttonColourId, Palette::kTopBarSurface);
    setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff1f4f61));
    setColour(juce::TextButton::textColourOffId, Palette::kTopBarInk);
    setColour(juce::TextButton::textColourOnId, Palette::kLcdElCenter);
    setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff16171a));
    setColour(juce::TextEditor::textColourId, Palette::kTopBarInk);
    setColour(juce::TextEditor::outlineColourId, Palette::kTopBarBorder);
    setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff16171a));
    setColour(juce::ListBox::textColourId, Palette::kTopBarInk);
    setColour(juce::Label::textColourId, Palette::kTopBarInk);
    setColour(juce::ToggleButton::textColourId, Palette::kTopBarInk);
}

Aj2Look::~Aj2Look() {
    if (refCount_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        std::lock_guard<std::mutex> lock(gStoreMutex);
        if (refCount_.load(std::memory_order_acquire) == 0 && store_ != nullptr) {
            delete store_;
            store_ = nullptr;
        }
    }
}

juce::Font Aj2Look::condensedBold(float h) const {
    return juce::Font(juce::FontOptions(ensureStore().archivoCondensedBold).withHeight(h));
}
juce::Font Aj2Look::semiCondensedBold(float h) const {
    return juce::Font(juce::FontOptions(ensureStore().archivoSemiCondensedBold).withHeight(h));
}
juce::Font Aj2Look::displayBold(float h) const {
    return juce::Font(juce::FontOptions(ensureStore().jostBold).withHeight(h));
}
juce::Font Aj2Look::displaySemiBold(float h) const {
    return juce::Font(juce::FontOptions(ensureStore().jostSemiBold).withHeight(h));
}
juce::Font Aj2Look::displayMedium(float h) const {
    return juce::Font(juce::FontOptions(ensureStore().jostMedium).withHeight(h));
}
juce::Font Aj2Look::monoMedium(float h) const {
    return juce::Font(juce::FontOptions(ensureStore().jetBrainsMonoMedium).withHeight(h));
}

const juce::Image& Aj2Look::brushedGrainTile() const { return ensureStore().brushedGrain; }
const juce::Image& Aj2Look::absGrainTile() const { return ensureStore().absGrain; }

juce::Image Aj2Look::bakeChassisBase(int logicalW, int logicalH, double scaleFactor, bool expanded) const {
    const double sf = std::clamp(scaleFactor, 1.0, 4.0);
    const int pw = std::max(1, static_cast<int>(std::ceil(static_cast<double>(logicalW) * sf)));
    const int ph = std::max(1, static_cast<int>(std::ceil(static_cast<double>(logicalH) * sf)));
    juce::Image img(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    juce::Graphics g(img);
    g.addTransform(juce::AffineTransform::scale(static_cast<float>(sf)));

    const float W = static_cast<float>(logicalW);
    const float H = static_cast<float>(logicalH);
    constexpr float kTopY = 34.0f;
    constexpr float kSynthBot = 470.0f;
    constexpr float kLeftW = 172.0f;
    constexpr float kRightW = 52.0f;
    constexpr float kCenterX = kLeftW;
    const float kCenterW = W - kLeftW - kRightW;

    // Top bar backing (also overdrawn cleanly by paintTopBar, kept opaque here).
    g.setColour(Palette::kTopBarBg);
    g.fillRect(0.0f, 0.0f, W, kTopY);

    // 1) Upper warm satin gunmetal bezel (y = 34..96) with anisotropic GGX studio highlight.
    const juce::Rectangle<float> upperBezel(kCenterX, kTopY, kCenterW, 62.0f);
    juce::ColourGradient bezelGrad(Palette::kBezelHi, upperBezel.getX(), upperBezel.getY(),
                                   Palette::kBezelMid, upperBezel.getRight() * 0.72f, upperBezel.getBottom(), false);
    bezelGrad.addColour(0.18, Palette::kBezelFace.brighter(0.06f));
    bezelGrad.addColour(0.55, Palette::kBezelFace);
    bezelGrad.addColour(0.92, Palette::kBezelLow);
    g.setGradientFill(bezelGrad);
    g.fillRect(upperBezel);

    // Smooth continuous horizontal-anisotropic GGX sheen band across the upper bezel (zero stepping).
    juce::ColourGradient ggxGrad(juce::Colour(0x00fff6e8), kCenterX, kTopY,
                                 juce::Colour(0x00fff6e8), kCenterX + kCenterW, kTopY, false);
    for (int i = 1; i < 16; ++i) {
        const float u = static_cast<float>(i) / 16.0f;
        const float nx = (u - 0.34f) * 0.55f;
        const float spec = ggxAnisoSpec(nx, -0.18f, 0.52f, 0.24f);
        ggxGrad.addColour(u, juce::Colour::fromRGBA(255, 246, 232, static_cast<uint8_t>(std::clamp(spec * 44.0f, 0.0f, 26.0f))));
    }
    g.setGradientFill(ggxGrad);
    g.fillRect(upperBezel);
    g.setTiledImageFill(brushedGrainTile(), 0, 0, 0.85f);
    g.fillRect(upperBezel);

    // Chamfered top catch-light & recessed bottom transition step into film strip.
    g.setColour(juce::Colour(0x4afff8ec));
    g.fillRect(kCenterX, kTopY, kCenterW, 1.5f);
    g.setColour(Palette::kSeamDark);
    g.fillRect(kCenterX, kTopY + 60.0f, kCenterW, 2.0f);
    g.setColour(juce::Colour(0x32ffffff));
    g.fillRect(kCenterX, kTopY + 58.5f, kCenterW, 1.0f);

    // Two tiny recessed mounting/stand holes (matches factory photos above WRITE and left of aJUNO-2).
    drawStudioHole(g, 488.0f, kTopY + 14.0f, 7.2f);
    drawStudioHole(g, 1086.0f, kTopY + 14.0f, 7.2f);

    // 2) Recessed dark charcoal control film strip (y = 96..218).
    const juce::Rectangle<float> filmRect(kCenterX, 96.0f, kCenterW, 122.0f);
    juce::ColourGradient filmGrad(Palette::kFilmTop, filmRect.getX(), filmRect.getY(),
                                  Palette::kFilmBot, filmRect.getX(), filmRect.getBottom(), false);
    filmGrad.addColour(0.45, Palette::kFilmMid);
    g.setGradientFill(filmGrad);
    g.fillRect(filmRect);
    g.setTiledImageFill(absGrainTile(), 0, 0, 0.45f);
    g.fillRect(filmRect);

    // Deep inset bevel shadow around recessed film fascia (11 o'clock key light).
    juce::ColourGradient filmTopSh(juce::Colour(0xa8000000), kCenterX, 96.0f,
                                   juce::Colour(0x00000000), kCenterX, 108.0f, false);
    g.setGradientFill(filmTopSh);
    g.fillRect(kCenterX, 96.0f, kCenterW, 12.0f);
    g.setColour(juce::Colour(0x52ffffff));
    g.fillRect(kCenterX, 217.0f, kCenterW, 1.0f);
    g.setColour(juce::Colour(0x28d6d4ce));
    g.drawRect(filmRect.reduced(1.5f, 2.0f), 0.75f);

    // 3) Lower gunmetal overhang lip (y = 218..244) sloping gently toward the keybed.
    const juce::Rectangle<float> lowerLip(kCenterX, 218.0f, kCenterW, 26.0f);
    juce::ColourGradient lipGrad(Palette::kBezelHi.darker(0.10f), lowerLip.getX(), lowerLip.getY(),
                                 Palette::kBezelLow, lowerLip.getX(), lowerLip.getBottom(), false);
    lipGrad.addColour(0.25, Palette::kBezelFace);
    g.setGradientFill(lipGrad);
    g.fillRect(lowerLip);
    g.setTiledImageFill(brushedGrainTile(), 17, 43, 0.75f);
    g.fillRect(lowerLip);
    g.setColour(juce::Colour(0x3afff4e2));
    g.fillRect(kCenterX, 218.0f, kCenterW, 1.3f);
    g.setColour(Palette::kSeamDark);
    g.fillRect(kCenterX, 242.5f, kCenterW, 2.0f);

    // 4) Flush glossy black acrylic LCD housing (x = 502..718, y = 97..217).
    const juce::Rectangle<float> lcdHousing(502.0f, 97.0f, 216.0f, 120.0f);
    juce::ColourGradient housingGrad(juce::Colour(0xff141518), lcdHousing.getX(), lcdHousing.getY(),
                                     juce::Colour(0xff090a0b), lcdHousing.getRight(), lcdHousing.getBottom(), false);
    g.setGradientFill(housingGrad);
    g.fillRect(lcdHousing);
    // Subtle vertical glossy-acrylic seam rules framing the LCD plate.
    g.setColour(juce::Colour(0x40b8bcc2));
    g.fillRect(lcdHousing.getX(), lcdHousing.getY(), 1.0f, lcdHousing.getHeight());
    g.fillRect(lcdHousing.getRight() - 1.0f, lcdHousing.getY(), 1.0f, lcdHousing.getHeight());
    // Soft diagonal glass sheen across the gloss black acrylic cover.
    juce::Path sheen;
    sheen.startNewSubPath(lcdHousing.getX(), lcdHousing.getY());
    sheen.lineTo(lcdHousing.getX() + 92.0f, lcdHousing.getY());
    sheen.lineTo(lcdHousing.getX() + 36.0f, lcdHousing.getBottom());
    sheen.lineTo(lcdHousing.getX(), lcdHousing.getBottom());
    sheen.closeSubPath();
    juce::ColourGradient sheenGrad(juce::Colour(0x16ffffff), lcdHousing.getX(), lcdHousing.getY(),
                                   juce::Colour(0x00ffffff), lcdHousing.getX() + 78.0f, lcdHousing.getY() + 95.0f, false);
    g.setGradientFill(sheenGrad);
    g.fillPath(sheen);

    // Wide pale silver-grey LCD inner bezel framing the 16x1 window (matches overlay_aj2_center.png).
    const juce::Rectangle<float> lcdBezel(520.0f, 144.0f, 180.0f, 40.0f);
    g.setColour(juce::Colour(0x90000000));
    g.fillRect(lcdBezel.expanded(1.5f));
    juce::ColourGradient lbGrad(Palette::kLcdBezelHi, lcdBezel.getX(), lcdBezel.getY(),
                                Palette::kLcdBezelLo, lcdBezel.getRight(), lcdBezel.getBottom(), false);
    g.setGradientFill(lbGrad);
    g.fillRect(lcdBezel);
    g.setColour(juce::Colour(0x66ffffff));
    g.drawRect(lcdBezel, 0.8f);

    // 5) Left & right matte dark charcoal ABS end cheeks (textured, softly beveled).
    auto drawCheek = [&](juce::Rectangle<float> cr, bool isLeft) {
        juce::ColourGradient cg(Palette::kCheekHi, cr.getX(), cr.getY(),
                                Palette::kCheekLow, cr.getRight(), cr.getBottom(), false);
        cg.addColour(0.42, Palette::kCheekMid);
        g.setGradientFill(cg);
        g.fillRect(cr);
        g.setTiledImageFill(absGrainTile(), isLeft ? 0 : 37, 11, 0.85f);
        g.fillRect(cr);
        // Outer and inner vertical bevel seams.
        g.setColour(juce::Colour(0x36ffffff));
        g.fillRect(cr.getX(), cr.getY(), cr.getWidth(), 1.4f);
        if (isLeft) {
            g.setColour(juce::Colour(0x28ffffff));
            g.fillRect(cr.getX(), cr.getY(), 2.0f, cr.getHeight());
            g.setColour(juce::Colour(0x88000000));
            g.fillRect(cr.getRight() - 2.0f, cr.getY(), 2.0f, cr.getHeight());
            g.setColour(juce::Colour(0x22ffffff));
            g.fillRect(cr.getRight() - 3.0f, cr.getY(), 1.0f, cr.getHeight());
        }
        if (!isLeft) {
            g.setColour(juce::Colour(0x88000000));
            g.fillRect(cr.getX(), cr.getY(), 2.0f, cr.getHeight());
            g.setColour(juce::Colour(0x24ffffff));
            g.fillRect(cr.getX() + 2.0f, cr.getY(), 1.0f, cr.getHeight());
            g.setColour(juce::Colour(0x90000000));
            g.fillRect(cr.getRight() - 2.0f, cr.getY(), 2.0f, cr.getHeight());
        }
        // Subtle recessed step line at bottom edge of cheek.
        g.setColour(juce::Colour(0xa0000000));
        g.fillRect(cr.getX(), cr.getBottom() - 2.0f, cr.getWidth(), 2.0f);
    };
    drawCheek({ 0.0f, kTopY, kLeftW, kSynthBot - kTopY }, true);
    drawCheek({ W - kRightW, kTopY, kRightW, kSynthBot - kTopY }, false);

    // Subtle cast shadow from left cheek onto the adjacent bezel/film strip (11 o'clock light).
    juce::ColourGradient cheekSh(juce::Colour(0x52000000), kLeftW, kTopY,
                                 juce::Colour(0x00000000), kLeftW + 10.0f, kTopY, false);
    g.setGradientFill(cheekSh);
    g.fillRect(kLeftW, kTopY, 10.0f, 210.0f);

    // Keybed cavity backdrop (y = 244..470).
    g.setColour(juce::Colour(0xff0b0c0e));
    g.fillRect(kCenterX, 244.0f, kCenterW, kSynthBot - 244.0f);

    // 6) Expanded studio deck backdrop (y = 470..H).
    if (expanded && H > kSynthBot + 1.0f) {
        const juce::Rectangle<float> deck(0.0f, kSynthBot, W, H - kSynthBot);
        juce::ColourGradient dg(juce::Colour(0xff17181b), 0.0f, kSynthBot,
                                juce::Colour(0xff0f1012), 0.0f, H, false);
        g.setGradientFill(dg);
        g.fillRect(deck);
        // Deep cast shadow beneath the Alpha Juno-2 chassis onto the studio deck.
        juce::ColourGradient deckSh(juce::Colour(0xc8000000), 0.0f, kSynthBot,
                                    juce::Colour(0x00000000), 0.0f, kSynthBot + 22.0f, false);
        g.setGradientFill(deckSh);
        g.fillRect(0.0f, kSynthBot, W, 22.0f);
    }

    return img;
}

juce::Image Aj2Look::bakePg300Shell(int logicalW, int logicalH, double scaleFactor) const {
    const double sf = std::clamp(scaleFactor, 1.0, 4.0);
    const int pw = std::max(1, static_cast<int>(std::ceil(static_cast<double>(logicalW) * sf)));
    const int ph = std::max(1, static_cast<int>(std::ceil(static_cast<double>(logicalH) * sf)));
    juce::Image img(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
    juce::Graphics g(img);
    g.addTransform(juce::AffineTransform::scale(static_cast<float>(sf)));

    const juce::Rectangle<float> r(0.0f, 0.0f, static_cast<float>(logicalW), static_cast<float>(logicalH));
    // Screwless satin warm medium-charcoal PG-300 top shell (matches pg300_rvb.jpg).
    juce::ColourGradient grad(Palette::kPgShellHi, r.getX(), r.getY(),
                              Palette::kPgShellLo, r.getRight(), r.getBottom(), false);
    grad.addColour(0.45, Palette::kPgShellMid);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(r, 4.0f);

    // Subtle soft GGX studio sweep from 11 o'clock.
    juce::ColourGradient sheen(juce::Colour(0x1efff9ef), r.getX() + 40.0f, r.getY() + 20.0f,
                               juce::Colour(0x00000000), r.getRight() * 0.78f, r.getBottom() * 0.75f, true);
    g.setGradientFill(sheen);
    g.fillRoundedRectangle(r, 4.0f);

    g.setTiledImageFill(absGrainTile(), 5, 19, 0.72f);
    g.fillRoundedRectangle(r, 4.0f);

    // Crisp chamfered outer rim bevel.
    g.setColour(juce::Colour(0x4afff8ec));
    g.drawRoundedRectangle(r.reduced(0.8f), 3.6f, 1.2f);
    g.setColour(juce::Colour(0xa0000000));
    g.drawRoundedRectangle(r.reduced(0.2f), 4.0f, 1.0f);
    return img;
}

void Aj2Look::drawRolandWordmark(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour col) const {
    g.setColour(col);
#ifdef OPENAM_AJ2_TRADEMARK_FREE
    g.setFont(displayBold(area.getHeight() * 0.78f).withExtraKerningFactor(0.04f));
    g.drawText("OpenAM-AlphaJuno2", area.expanded(70.0f, 0.0f), juce::Justification::centredLeft, false);
#endif
#ifndef OPENAM_AJ2_TRADEMARK_FREE
    // Iconic Roland double-R ribbon emblem (matches overlay_aj2_left.png).
    const float h = area.getHeight() * 0.70f;
    const float y = area.getCentreY() - h * 0.5f + 1.0f;
    const float emW = h * 1.46f;
    const float ex = area.getX();
    const float sw = std::max(1.25f, h * 0.105f);
    juce::Path outerR;
    outerR.startNewSubPath(ex, y + h);
    outerR.lineTo(ex, y);
    outerR.lineTo(ex + emW * 0.78f, y);
    outerR.quadraticTo(ex + emW, y, ex + emW, y + h * 0.27f);
    outerR.quadraticTo(ex + emW, y + h * 0.54f, ex + emW * 0.78f, y + h * 0.54f);
    outerR.lineTo(ex + emW * 0.20f, y + h * 0.54f);
    outerR.lineTo(ex + emW * 0.20f, y + h);
    outerR.lineTo(ex + emW * 0.94f, y + h);
    outerR.startNewSubPath(ex + emW * 0.20f, y + h * 0.76f);
    outerR.lineTo(ex + emW * 0.94f, y + h * 0.76f);
    outerR.startNewSubPath(ex, y + h);
    outerR.lineTo(ex + emW * 0.20f, y + h);
    g.strokePath(outerR, juce::PathStrokeType(sw, juce::PathStrokeType::mitered, juce::PathStrokeType::square));
    juce::Path innerR;
    innerR.addRoundedRectangle(ex + emW * 0.17f, y + h * 0.18f, emW * 0.65f, h * 0.19f, h * 0.08f);
    g.strokePath(innerR, juce::PathStrokeType(sw * 0.85f));

    const float textX = ex + emW + 4.5f;
    g.setFont(displayBold(area.getHeight() * 0.96f).withHorizontalScale(1.18f).withExtraKerningFactor(0.01f));
    g.drawText("Roland", juce::Rectangle<float>(textX, area.getY() - 1.0f, area.getRight() - textX + 40.0f, area.getHeight()),
               juce::Justification::centredLeft, false);
#endif
}

void Aj2Look::drawAlphaJuno2Wordmark(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour col) const {
    const float h = area.getHeight();
    const float y = area.getY();
    const float ax = area.getX();
    const float aw = h * 1.68f;

    // Horizontally-striped slanted geometric Alpha glyph (matches aj2_006.jpg silhouette).
    {
        juce::Graphics::ScopedSaveState ss(g);
        const float cy = y + h * 0.54f;
        const float rx = aw * 0.29f;
        const float ry = h * 0.29f;
        juce::Path loop;
        loop.addEllipse(ax + 1.0f, cy - ry, rx * 2.0f, ry * 2.0f);
        loop.applyTransform(juce::AffineTransform::shear(-0.28f, 0.0f).translated(cy * 0.28f, 0.0f));
        juce::Path arms;
        arms.startNewSubPath(ax + aw * 0.44f, cy - ry * 0.98f);
        arms.lineTo(ax + aw - 2.0f, cy + ry * 1.02f);
        arms.startNewSubPath(ax + aw * 0.44f, cy + ry * 1.02f);
        arms.lineTo(ax + aw + 1.0f, cy - ry * 0.98f);
        juce::PathStrokeType st(h * 0.20f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt);
        juce::Path strokedArms;
        st.createStrokedPath(strokedArms, arms);
        juce::Path combined;
        st.createStrokedPath(combined, loop);
        combined.addPath(strokedArms);

        juce::Path stripes;
        const int numStripes = 7;
        const float topY = y + h * 0.14f;
        const float bandH = (h * 0.76f) / static_cast<float>(numStripes);
        for (int i = 0; i < numStripes; ++i)
            stripes.addRectangle(ax - 8.0f, topY + static_cast<float>(i) * bandH, aw + 20.0f, bandH * 0.60f);
        g.reduceClipRegion(stripes);
        g.setColour(col);
        g.fillPath(combined);
    }

    // Wide geometric "JUNO-2" aligned crisply on the alpha baseline (matching aj2_006.jpg).
    const float jx = ax + aw + 5.0f;
    g.setColour(col);
    g.setFont(displayBold(h * 0.96f).withHorizontalScale(1.42f).withExtraKerningFactor(0.03f));
#ifdef OPENAM_AJ2_TRADEMARK_FREE
    g.drawText("AJ-2", juce::Rectangle<float>(jx, y - 1.5f, area.getRight() - jx + 36.0f, h),
               juce::Justification::centredLeft, false);
#endif
#ifndef OPENAM_AJ2_TRADEMARK_FREE
    g.drawText("JUNO-2", juce::Rectangle<float>(jx, y - 1.5f, area.getRight() - jx + 36.0f, h),
               juce::Justification::centredLeft, false);
#endif
}

void Aj2Look::drawPg300Wordmark(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour col) const {
    // Strictly left-aligned Roland / PG-300 / SYNTHESIZER PROGRAMMER lockup (matches pg300_rvb.jpg).
    const float lx = area.getX();
    const auto topRow = juce::Rectangle<float>(lx, area.getY(), area.getWidth(), area.getHeight() * 0.34f);
#ifdef OPENAM_AJ2_TRADEMARK_FREE
    g.setColour(col);
    g.setFont(displayBold(topRow.getHeight() * 0.88f).withExtraKerningFactor(0.05f));
    g.drawText("OpenAM", topRow, juce::Justification::centredLeft, false);
#endif
#ifndef OPENAM_AJ2_TRADEMARK_FREE
    drawRolandWordmark(g, topRow, col);
#endif
    g.setColour(col);
    const auto midRow = juce::Rectangle<float>(lx - 1.0f, area.getY() + area.getHeight() * 0.29f, area.getWidth() + 30.0f, area.getHeight() * 0.47f);
    g.setFont(displayBold(midRow.getHeight() * 1.12f).withHorizontalScale(1.48f).withExtraKerningFactor(0.02f));
    g.drawText("PG-300", midRow, juce::Justification::centredLeft, false);
    const auto botRow = juce::Rectangle<float>(lx, area.getY() + area.getHeight() * 0.78f, area.getWidth() + 30.0f, area.getHeight() * 0.22f);
    g.setFont(condensedBold(botRow.getHeight() * 0.88f).withExtraKerningFactor(0.03f));
    g.drawText("SYNTHESIZER PROGRAMMER", botRow, juce::Justification::centredLeft, false);
}

void Aj2Look::drawPulseGlyph(juce::Graphics& g, juce::Rectangle<float> r, int idx, juce::Colour col) {
    g.setColour(col);
    const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
    const float t = y + h * 0.16f, b = y + h * 0.84f, m = y + h * 0.50f;
    if (idx <= 0 || idx >= 4) {
        g.drawLine(x + w * 0.2f, m, x + w * 0.8f, m, 0.9f);
        return;
    }
    juce::Path p;
    if (idx == 1) {
        p.startNewSubPath(x, b); p.lineTo(x, t); p.lineTo(x + w * 0.5f, t);
        p.lineTo(x + w * 0.5f, b); p.lineTo(x + w, b);
    }
    if (idx == 2) {
        p.startNewSubPath(x, b); p.lineTo(x, t); p.lineTo(x + w * 0.26f, t);
        p.lineTo(x + w * 0.26f, b); p.lineTo(x + w, b);
    }
    if (idx == 3) {
        p.startNewSubPath(x, b); p.lineTo(x, t); p.lineTo(x + w * 0.45f, t);
        p.lineTo(x + w * 0.45f, b); p.lineTo(x + w, b);
        g.drawLine(x + w * 0.65f, t + 1.0f, x + w * 0.65f, b - 1.0f, 0.7f);
    }
    g.strokePath(p, juce::PathStrokeType(0.95f));
}

void Aj2Look::drawSawGlyph(juce::Graphics& g, juce::Rectangle<float> r, int idx, juce::Colour col) {
    g.setColour(col);
    const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
    const float t = y + h * 0.16f, b = y + h * 0.84f;
    juce::Path p;
    if (idx == 1) {
        p.startNewSubPath(x, b); p.lineTo(x + w, t); p.lineTo(x + w, b);
    }
    if (idx == 2) {
        p.startNewSubPath(x, b); p.lineTo(x + w * 0.45f, b); p.lineTo(x + w * 0.45f, y + h * 0.46f);
        p.lineTo(x + w * 0.68f, y + h * 0.34f); p.lineTo(x + w * 0.68f, b);
        p.lineTo(x + w * 0.84f, b); p.lineTo(x + w * 0.84f, y + h * 0.24f); p.lineTo(x + w, t); p.lineTo(x + w, b);
    }
    if (idx == 3) {
        p.startNewSubPath(x, b); p.lineTo(x + w * 0.6f, b); p.lineTo(x + w * 0.6f, y + h * 0.38f);
        p.lineTo(x + w, t); p.lineTo(x + w, b);
        g.drawLine(x + w * 0.42f, b - 1.0f, x + w * 0.56f, y + h * 0.45f, 0.7f);
    }
    if (idx == 4) {
        p.startNewSubPath(x, b);
        for (int k = 1; k <= 4; ++k) {
            const float fk = static_cast<float>(k) / 4.0f;
            const float sx = x + w * (0.2f + fk * 0.78f);
            p.lineTo(sx - w * 0.08f, b);
            p.lineTo(sx - w * 0.08f, b - (b - t) * fk);
            p.lineTo(sx, b - (b - t) * fk);
            p.lineTo(sx, b);
        }
    }
    if (idx == 5) {
        p.startNewSubPath(x, b); p.lineTo(x + w * 0.55f, b);
        p.lineTo(x + w * 0.55f, y + h * 0.40f); p.lineTo(x + w * 0.66f, b);
        p.lineTo(x + w * 0.86f, b); p.lineTo(x + w * 0.86f, t); p.lineTo(x + w, t); p.lineTo(x + w, b);
    }
    g.strokePath(p, juce::PathStrokeType(0.95f));
}

void Aj2Look::drawSubGlyph(juce::Graphics& g, juce::Rectangle<float> r, int idx, juce::Colour col) {
    g.setColour(col);
    const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
    const float t = y + h * 0.16f, b = y + h * 0.84f;
    juce::Path p;
    if (idx == 0) {
        p.startNewSubPath(x, t); p.lineTo(x, b); p.lineTo(x + w * 0.5f, b);
        p.lineTo(x + w * 0.5f, t); p.lineTo(x + w, t); p.lineTo(x + w, b);
    }
    if (idx == 1) {
        p.startNewSubPath(x, t); p.lineTo(x, b); p.lineTo(x + w * 0.72f, b);
        p.lineTo(x + w * 0.72f, t); p.lineTo(x + w, t); p.lineTo(x + w, b);
    }
    if (idx == 2 || idx == 3) {
        p.startNewSubPath(x, t); p.lineTo(x, b); p.lineTo(x + w * 0.52f, b);
        p.lineTo(x + w * 0.52f, t); p.lineTo(x + w * 0.68f, t); p.lineTo(x + w * 0.68f, b);
        p.lineTo(x + w * 0.84f, b); p.lineTo(x + w * 0.84f, t); p.lineTo(x + w, t); p.lineTo(x + w, b);
    }
    if (idx == 4) {
        p.startNewSubPath(x, t); p.lineTo(x, b); p.lineTo(x + w * 0.5f, b);
        p.lineTo(x + w * 0.5f, t); p.lineTo(x + w, t);
    }
    if (idx == 5) {
        p.startNewSubPath(x, t); p.lineTo(x, b); p.lineTo(x + w * 0.78f, b);
        p.lineTo(x + w * 0.78f, t); p.lineTo(x + w, t);
    }
    g.strokePath(p, juce::PathStrokeType(0.95f));
}

void Aj2Look::drawEnvModeGlyph(juce::Graphics& g, juce::Rectangle<float> r, int mode, bool isVca, juce::Colour col) {
    g.setColour(col);
    const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
    const float t = y + h * 0.14f, b = y + h * 0.86f;
    juce::Path p;
    const bool inverted = !isVca && (mode == 1 || mode == 3);
    const bool gate = isVca && (mode == 1 || mode == 3);
    if (gate) {
        p.startNewSubPath(x, b); p.lineTo(x + w * 0.2f, t); p.lineTo(x + w * 0.8f, t); p.lineTo(x + w, b);
        g.strokePath(p, juce::PathStrokeType(0.95f));
        return;
    }
    if (inverted) {
        p.startNewSubPath(x, t); p.lineTo(x + w * 0.28f, b); p.lineTo(x + w * 0.56f, y + h * 0.55f);
        p.lineTo(x + w * 0.78f, y + h * 0.55f); p.lineTo(x + w, t);
        g.strokePath(p, juce::PathStrokeType(0.95f));
        return;
    }
    p.startNewSubPath(x, b); p.lineTo(x + w * 0.28f, t); p.lineTo(x + w * 0.56f, y + h * 0.45f);
    p.lineTo(x + w * 0.78f, y + h * 0.45f); p.lineTo(x + w, b);
    g.strokePath(p, juce::PathStrokeType(0.95f));
}

void Aj2Look::drawReferenceCharts(juce::Graphics& g, juce::Rectangle<float> tm,
                                  juce::Rectangle<float> wf, juce::Rectangle<float> env) const {
    const juce::Colour lineCol = Palette::kChartInk.withAlpha(0.55f);
    const juce::Colour txtCol = Palette::kChartInk.withAlpha(0.92f);

    // 1) TUNE / FUNCTION & MIDI grid (exact rows from aj2_006.jpg).
    const float tmBodyH = tm.getHeight() - 10.0f;
    const juce::Rectangle<float> tmBox(tm.getX(), tm.getY(), tm.getWidth(), tmBodyH);
    g.setColour(lineCol);
    g.drawRect(tmBox, 0.75f);
    const float cW = tmBox.getWidth() / 3.0f;
    const float rH = tmBox.getHeight() / 7.0f;
    g.drawLine(tmBox.getX() + cW, tmBox.getY(), tmBox.getX() + cW, tmBox.getBottom(), 0.65f);
    g.drawLine(tmBox.getX() + cW * 2.0f, tmBox.getY() + rH, tmBox.getX() + cW * 2.0f, tmBox.getBottom(), 0.65f);
    for (int r = 1; r < 7; ++r)
        g.drawLine(tmBox.getX(), tmBox.getY() + static_cast<float>(r) * rH, tmBox.getRight(), tmBox.getY() + static_cast<float>(r) * rH, 0.6f);

    g.setColour(txtCol);
    g.setFont(condensedBold(6.8f));
    g.drawText("TUNE / FUNCTION", tmBox.getX(), tmBox.getY(), cW, rH, juce::Justification::centred, false);
    g.drawText("MIDI", tmBox.getX() + cW, tmBox.getY(), cW * 2.0f, rH, juce::Justification::centred, false);

    static constexpr const char* kCol0[6] = { "TUNE", "MOD SENS", "PORTAMENTO", "PRESET BEND", "PEDAL SW.", "" };
    static constexpr const char* kCol1[6] = { "CHANNEL", "OMNI", "LOCAL", "AFTER TOUCH", "BENDER", "EXCLUSIVE" };
    static constexpr const char* kCol2[6] = { "HOLD", "MODULATION", "PROGRAM CHANGE", "VOLUME", "PORTAMENTO", "" };
    g.setFont(condensedBold(5.7f));
    for (int r = 0; r < 6; ++r) {
        const float ry = tmBox.getY() + static_cast<float>(r + 1) * rH;
        g.drawText(kCol0[r], tmBox.getX() + 2.0f, ry, cW - 3.0f, rH, juce::Justification::centredLeft, false);
        g.drawText(kCol1[r], tmBox.getX() + cW + 2.0f, ry, cW - 3.0f, rH, juce::Justification::centredLeft, false);
        g.drawText(kCol2[r], tmBox.getX() + cW * 2.0f + 2.0f, ry, cW - 3.0f, rH, juce::Justification::centredLeft, false);
    }
    g.setFont(condensedBold(5.8f));
    g.drawText("DYNAMICS & AFTER TOUCH SENSITIVE KEYBOARD.",
               juce::Rectangle<float>{ tm.getX(), tmBox.getBottom() + 1.5f, tm.getWidth(), 8.5f },
               juce::Justification::centredLeft, false);

    // 2) WAVEFORM chart (0..5 x PULSE, SAW, SUB in sky-cyan, matches aj2_waveform_zoom.jpg).
    g.setColour(lineCol);
    g.drawRect(wf, 0.75f);
    const float wRh = wf.getHeight() / 8.0f;
    const float idxW = wf.getWidth() * 0.14f;
    const float wcW = (wf.getWidth() - idxW) / 3.0f;
    for (int r = 1; r < 8; ++r)
        g.drawLine(wf.getX(), wf.getY() + static_cast<float>(r) * wRh, wf.getRight(), wf.getY() + static_cast<float>(r) * wRh, 0.6f);
    g.drawLine(wf.getX() + idxW, wf.getY() + wRh, wf.getX() + idxW, wf.getBottom(), 0.6f);
    g.drawLine(wf.getX() + idxW + wcW, wf.getY() + wRh, wf.getX() + idxW + wcW, wf.getBottom(), 0.6f);
    g.drawLine(wf.getX() + idxW + wcW * 2.0f, wf.getY() + wRh, wf.getX() + idxW + wcW * 2.0f, wf.getBottom(), 0.6f);

    g.setColour(txtCol);
    g.setFont(condensedBold(6.8f));
    g.drawText("WAVEFORM", wf.getX(), wf.getY(), wf.getWidth(), wRh, juce::Justification::centred, false);
    g.setFont(condensedBold(5.8f));
    g.drawText("PULSE", wf.getX() + idxW, wf.getY() + wRh, wcW, wRh, juce::Justification::centred, false);
    g.drawText("SAW", wf.getX() + idxW + wcW, wf.getY() + wRh, wcW, wRh, juce::Justification::centred, false);
    g.drawText("SUB", wf.getX() + idxW + wcW * 2.0f, wf.getY() + wRh, wcW, wRh, juce::Justification::centred, false);
    for (int i = 0; i < 6; ++i) {
        const float ry = wf.getY() + static_cast<float>(i + 2) * wRh;
        g.setColour(txtCol);
        g.drawText(juce::String(i), wf.getX(), ry, idxW, wRh, juce::Justification::centred, false);
        const juce::Rectangle<float> pr(wf.getX() + idxW + 3.0f, ry + 1.5f, wcW - 6.0f, wRh - 3.0f);
        const juce::Rectangle<float> sr(wf.getX() + idxW + wcW + 3.0f, ry + 1.5f, wcW - 6.0f, wRh - 3.0f);
        const juce::Rectangle<float> br(wf.getX() + idxW + wcW * 2.0f + 3.0f, ry + 1.5f, wcW - 6.0f, wRh - 3.0f);
        if (i == 0) {
            g.setColour(Palette::kRuleCyan);
            g.drawText("OFF", pr.expanded(2.0f, 1.0f), juce::Justification::centred, false);
            g.drawText("OFF", sr.expanded(2.0f, 1.0f), juce::Justification::centred, false);
            drawSubGlyph(g, br, 0, Palette::kRuleCyan);
            continue;
        }
        drawPulseGlyph(g, pr, i, Palette::kRuleCyan);
        drawSawGlyph(g, sr, i, Palette::kRuleCyan);
        drawSubGlyph(g, br, i, Palette::kRuleCyan);
    }

    // 3) ENV diagram (T1..T4, L1..L3, KEY ON/OFF in vermilion-red, matches aj2_waveform_zoom.jpg).
    g.setColour(lineCol);
    g.drawRect(env, 0.75f);
    const float eh = env.getHeight() / 8.0f;
    g.drawLine(env.getX(), env.getY() + eh, env.getRight(), env.getY() + eh, 0.6f);
    g.setColour(txtCol);
    g.setFont(condensedBold(6.8f));
    g.drawText("ENV", env.getX(), env.getY(), env.getWidth(), eh, juce::Justification::centred, false);

    const float gx0 = env.getX() + 11.0f;
    const float gx1 = env.getRight() - 14.0f;
    const float gy0 = env.getY() + eh + 5.0f;
    const float gy1 = env.getBottom() - 20.0f;
    const float gw = gx1 - gx0;
    const float gh = gy1 - gy0;
    const float x1 = gx0 + gw * 0.22f;
    const float x2 = gx0 + gw * 0.42f;
    const float x3 = gx0 + gw * 0.66f;
    const float x4 = gx0 + gw * 0.84f;
    const float y1 = gy0 + gh * 0.08f;
    const float y2 = gy0 + gh * 0.44f;
    const float y3 = gy0 + gh * 0.64f;

    g.setColour(lineCol.withAlpha(0.55f));
    for (float yv : { y1, y2, y3, gy1 })
        g.drawLine(env.getX(), yv, env.getRight(), yv, 0.55f);
    for (float xv : { gx0, x1, x2, x3, x4 })
        g.drawLine(xv, env.getY() + eh, xv, gy1 + 8.0f, 0.55f);

    juce::Path ep;
    ep.startNewSubPath(gx0, gy1);
    ep.lineTo(x1, y1);
    ep.lineTo(x2, y2);
    ep.lineTo(x3, y3);
    ep.lineTo(x4, y3);
    ep.quadraticTo(x4 + gw * 0.04f, gy1 - gh * 0.05f, gx1, gy1);
    g.setColour(Palette::kRuleRed);
    g.strokePath(ep, juce::PathStrokeType(1.4f));
    for (auto pt : { juce::Point<float>(x1, y1), juce::Point<float>(x2, y2), juce::Point<float>(x3, y3) })
        g.fillEllipse(pt.x - 1.8f, pt.y - 1.8f, 3.6f, 3.6f);

    g.setColour(txtCol);
    g.setFont(condensedBold(5.6f));
    g.drawText("L1", gx1 + 1.0f, y1 - 3.0f, 12.0f, 7.0f, juce::Justification::centred, false);
    g.drawText("L2", gx1 + 1.0f, y2 - 3.0f, 12.0f, 7.0f, juce::Justification::centred, false);
    g.drawText("L3", gx1 + 1.0f, y3 - 3.0f, 12.0f, 7.0f, juce::Justification::centred, false);
    g.drawText("T1", juce::Rectangle<float>{ gx0, gy1 + 1.0f, x1 - gx0, 7.5f }, juce::Justification::centred, false);
    g.drawText("T2", juce::Rectangle<float>{ x1, gy1 + 1.0f, x2 - x1, 7.5f }, juce::Justification::centred, false);
    g.drawText("T3", juce::Rectangle<float>{ x2, gy1 + 1.0f, x3 - x2, 7.5f }, juce::Justification::centred, false);
    g.drawText("T4", juce::Rectangle<float>{ x4, gy1 + 1.0f, gx1 - x4, 7.5f }, juce::Justification::centred, false);
    const juce::Rectangle<float> kon(env.getX() + 3.0f, env.getBottom() - 10.5f, 25.0f, 8.2f);
    const juce::Rectangle<float> koff(env.getRight() - 31.0f, env.getBottom() - 10.5f, 28.0f, 8.2f);
    g.setColour(lineCol);
    g.drawRect(kon, 0.55f);
    g.drawRect(koff, 0.55f);
    g.setColour(txtCol);
    g.drawText("KEY ON", kon, juce::Justification::centred, false);
    g.drawText("KEY OFF", koff, juce::Justification::centred, false);
}

void Aj2Look::drawRedSlitLed(juce::Graphics& g, juce::Rectangle<float> r, bool lit) {
    // Dark rectangular bezel recess
    g.setColour(juce::Colour(0xff0b0b0c));
    g.fillRoundedRectangle(r.expanded(0.9f), 1.0f);
    if (!lit) {
        g.setColour(Palette::kLedOff);
        g.fillRect(r);
        g.setColour(juce::Colour(0x24ffffff));
        g.fillRect(r.getX(), r.getY(), r.getWidth(), 0.7f);
        return;
    }
    // Crisp emissive lens core (wide optical spill is added by DualKawaseBloom underneath!)
    g.setColour(Palette::kLedRed);
    g.fillRect(r);
    g.setColour(Palette::kLedCore.withAlpha(0.88f));
    g.fillRect(r.reduced(r.getWidth() * 0.18f, r.getHeight() * 0.25f));
}

void Aj2Look::drawRedRoundLed(juce::Graphics& g, juce::Rectangle<float> r, bool lit) {
    g.setColour(juce::Colour(0xff141414));
    g.fillEllipse(r.expanded(1.2f));
    if (!lit) {
        g.setColour(Palette::kLedOff);
        g.fillEllipse(r);
        return;
    }
    g.setColour(Palette::kLedHalo.withAlpha(0.32f));
    g.fillEllipse(r.expanded(3.5f));
    g.setColour(Palette::kLedRed);
    g.fillEllipse(r);
    g.setColour(Palette::kLedCore.withAlpha(0.85f));
    g.fillEllipse(r.reduced(r.getWidth() * 0.30f).translated(-0.5f, -0.5f));
}

void Aj2Look::drawRedDotSliderCap(juce::Graphics& g, juce::Rectangle<float> cap, bool dotLeft, bool highlighted) {
    // Grounded 11 o'clock cast shadow falling down-right onto the faceplate.
    g.setColour(juce::Colour(0x88000000));
    g.fillRoundedRectangle(cap.translated(1.8f, 2.8f), 1.6f);

    // Outer dark charcoal skirt
    g.setColour(juce::Colour(0xff141518));
    g.fillRoundedRectangle(cap, 1.4f);

    // Molded top face with slight concave grip sheen (Roland 22485103 cap).
    const auto face = cap.reduced(1.1f, 1.1f);
    juce::ColourGradient fg(Palette::kCapTop.brighter(highlighted ? 0.10f : 0.0f), face.getX(), face.getY(),
                            Palette::kCapBot, face.getX(), face.getBottom(), false);
    fg.addColour(0.42, juce::Colour(0xff2c2e33));
    fg.addColour(0.58, juce::Colour(0xff24262a));
    g.setGradientFill(fg);
    g.fillRoundedRectangle(face, 1.0f);

    // Crisp top/left 11 o'clock catch-light.
    g.setColour(juce::Colour(highlighted ? 0x62ffffff : 0x3effffff));
    g.fillRect(face.getX() + 0.5f, face.getY() + 0.5f, face.getWidth() - 1.0f, 1.0f);
    g.fillRect(face.getX() + 0.5f, face.getY() + 0.5f, 0.9f, face.getHeight() - 1.0f);

    // Iconic tiny vermilion-red dot on the Roland 22485103 cap.
    const float dotR = std::clamp(cap.getWidth() * 0.105f, 1.0f, 1.6f);
    const float dx = dotLeft ? (face.getX() + 2.6f) : face.getCentreX();
    const float dy = dotLeft ? face.getCentreY() : (face.getBottom() - 3.0f);
    g.setColour(Palette::kCapRedDot);
    g.fillEllipse(dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f);
    g.setColour(juce::Colour(0x44ffffff));
    g.fillEllipse(dx - dotR * 0.45f, dy - dotR * 0.55f, dotR * 0.7f, dotR * 0.7f);
}

void Aj2Look::drawRedDotSlider(juce::Graphics& g, juce::Rectangle<float> slot, float norm01,
                               bool dotLeft, bool ticksLeft, int tickCount, bool highlighted) {
    const float cx = slot.getCentreX();
    const float t = std::clamp(norm01, 0.0f, 1.0f);

    if (tickCount >= 2) {
        for (int i = 0; i < tickCount; ++i) {
            const float f = static_cast<float>(i) / static_cast<float>(tickCount - 1);
            const float ty = slot.getBottom() - f * slot.getHeight();
            const bool major = (i == 0 || i == tickCount - 1 || (tickCount == 11 && i == 5));
            const float len = major ? 5.2f : 3.0f;
            g.setColour(Palette::kPgInk.withAlpha(major ? 0.88f : 0.55f));
            const float tx = ticksLeft ? (slot.getX() - 2.6f - len) : (slot.getRight() + 2.6f);
            g.fillRect(tx, ty - 0.45f, len, major ? 1.0f : 0.75f);
        }
    }

    // Recessed dark slider track slot with crisp bottom-right highlight edge.
    g.setColour(Palette::kSlotDark);
    g.fillRoundedRectangle(slot, 1.2f);
    g.setColour(juce::Colour(0x2effffff));
    g.fillRect(slot.getRight() - 0.5f, slot.getY(), 0.7f, slot.getHeight());
    g.fillRect(slot.getX(), slot.getBottom() - 0.5f, slot.getWidth(), 0.7f);
    // Subtle dark metal wiper line inside slot.
    g.setColour(juce::Colour(0xff1e2024));
    g.fillRect(cx - 0.4f, slot.getY() + 1.0f, 0.8f, slot.getHeight() - 2.0f);

    // Cap dimensions sized proportionally to the slot (authentic 22485103 flat rectangle).
    const float capW = std::clamp(slot.getWidth() * 3.1f, 11.0f, 16.0f);
    const float capH = std::clamp(slot.getWidth() * 4.2f, 14.0f, 20.0f);
    const float capY = slot.getBottom() - t * slot.getHeight() - capH * 0.5f;
    drawRedDotSliderCap(g, { cx - capW * 0.5f, capY, capW, capH }, dotLeft, highlighted);
}

void Aj2Look::drawMembranePad(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour fill,
                              const juce::String& line1, const juce::String& line2,
                              bool leftAlignedDigit, bool pressed, bool hovered, bool activeHint) const {
    const auto pr = pressed ? r.translated(0.0f, 0.6f) : r;
    // Slight recessed membrane outline
    g.setColour(juce::Colour(0x90000000));
    g.fillRoundedRectangle(pr.expanded(0.6f), 1.3f);

    juce::Colour cTop = fill.brighter(pressed ? -0.10f : (hovered ? 0.14f : 0.08f));
    juce::Colour cBot = fill.darker(pressed ? 0.16f : 0.06f);
    juce::ColourGradient grad(cTop, pr.getX(), pr.getY(), cBot, pr.getX(), pr.getBottom(), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(pr, 1.1f);

    g.setColour(juce::Colour(pressed ? 0x20ffffff : 0x52ffffff));
    g.fillRect(pr.getX() + 0.5f, pr.getY() + 0.5f, pr.getWidth() - 1.0f, 0.9f);

    if (activeHint) {
        g.setColour(juce::Colour(0x88ffffff));
        g.drawRoundedRectangle(pr.expanded(0.4f), 1.3f, 0.85f);
    }

    if (line1.isEmpty())
        return;

    auto drawCrisp = [&](const juce::String& txt, juce::Rectangle<float> tr, juce::Justification just) {
        g.setColour(juce::Colour(0x52000000));
        g.drawText(txt, tr.translated(0.0f, 0.6f), just, false);
        g.setColour(juce::Colour(0xffffffff));
        g.drawText(txt, tr, just, false);
    };
    if (leftAlignedDigit) {
        g.setFont(condensedBold(pr.getHeight() * 0.68f));
        drawCrisp(line1, pr.withTrimmedLeft(3.0f), juce::Justification::centredLeft);
        return;
    }
    if (line2.isEmpty()) {
        g.setFont(condensedBold(std::min(7.9f, pr.getHeight() * 0.45f)));
        drawCrisp(line1, pr.reduced(1.0f, 0.0f), juce::Justification::centred);
        return;
    }
    const float fh = std::min(6.9f, pr.getHeight() * 0.36f);
    g.setFont(condensedBold(fh));
    drawCrisp(line1, { pr.getX(), pr.getY() + pr.getHeight() * 0.13f, pr.getWidth(), fh + 1.2f }, juce::Justification::centred);
    drawCrisp(line2, { pr.getX(), pr.getY() + pr.getHeight() * 0.49f, pr.getWidth(), fh + 1.2f }, juce::Justification::centred);
}

void Aj2Look::drawCheekButton(juce::Graphics& g, juce::Rectangle<float> r,
                              const juce::String& line1, const juce::String& line2,
                              bool pressed, bool hovered) const {
    // Deep recessed socket in matte ABS cheek.
    g.setColour(juce::Colour(0xff0b0c0e));
    g.fillRoundedRectangle(r.expanded(1.4f), 2.0f);
    g.setColour(juce::Colour(0x28ffffff));
    g.drawRoundedRectangle(r.expanded(1.8f), 2.2f, 0.75f);

    const auto pr = pressed ? r.translated(0.0f, 0.9f) : r;
    juce::ColourGradient grad(Palette::kCheekBtnTop.brighter(pressed ? -0.08f : (hovered ? 0.14f : 0.04f)),
                              pr.getX(), pr.getY(),
                              Palette::kCheekBtnBot.darker(pressed ? 0.15f : 0.0f),
                              pr.getX(), pr.getBottom(), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(pr, 1.4f);
    g.setColour(juce::Colour(pressed ? 0x1effffff : 0x42ffffff));
    g.fillRect(pr.getX() + 0.8f, pr.getY() + 0.8f, pr.getWidth() - 1.6f, 1.0f);
    g.setColour(juce::Colour(0x70000000));
    g.drawRoundedRectangle(pr, 1.4f, 0.8f);

    g.setColour(Palette::kSilverInk.withAlpha(0.95f));
    if (line2.isEmpty()) {
        g.setFont(condensedBold(7.8f));
        g.drawText(line1, pr, juce::Justification::centred, false);
        return;
    }
    g.setFont(condensedBold(6.8f));
    g.drawText(line1, pr.getX(), pr.getY() + pr.getHeight() * 0.16f, pr.getWidth(), 8.0f, juce::Justification::centred, false);
    g.drawText(line2, pr.getX(), pr.getY() + pr.getHeight() * 0.50f, pr.getWidth(), 8.0f, juce::Justification::centred, false);
}

void Aj2Look::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                   const juce::Colour& backgroundColour,
                                   bool highlighted, bool down) {
    const auto r = button.getLocalBounds().toFloat().reduced(0.5f);
    juce::Colour bg = backgroundColour;
    if (down) bg = bg.darker(0.18f);
    if (!down && highlighted) bg = bg.brighter(0.14f);
    if (!button.isEnabled()) bg = bg.withAlpha(0.45f);
    g.setColour(bg);
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(highlighted ? Palette::kRuleCyan.withAlpha(0.65f) : Palette::kTopBarBorder);
    g.drawRoundedRectangle(r, 3.0f, 1.0f);
}

juce::Font Aj2Look::getTextButtonFont(juce::TextButton&, int buttonHeight) {
    return condensedBold(std::clamp(static_cast<float>(buttonHeight) * 0.54f, 10.0f, 12.5f));
}

void Aj2Look::drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                           int, int, int, int, juce::ComboBox&) {
    const juce::Rectangle<float> r(0.5f, 0.5f, static_cast<float>(width) - 1.0f, static_cast<float>(height) - 1.0f);
    g.setColour(isButtonDown ? Palette::kTopBarHover : Palette::kTopBarSurface);
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(Palette::kTopBarBorder);
    g.drawRoundedRectangle(r, 3.0f, 1.0f);
    const float ax = static_cast<float>(width) - 11.0f;
    const float ay = static_cast<float>(height) * 0.5f;
    juce::Path tri;
    tri.addTriangle(ax - 3.2f, ay - 2.0f, ax + 3.2f, ay - 2.0f, ax, ay + 2.5f);
    g.setColour(Palette::kTopBarMuted);
    g.fillPath(tri);
}

juce::Font Aj2Look::getComboBoxFont(juce::ComboBox&) {
    return semiCondensedBold(11.5f);
}

juce::Font Aj2Look::getPopupMenuFont() {
    return displayMedium(13.0f);
}

} // namespace aj2_ui
