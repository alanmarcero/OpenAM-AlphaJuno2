// SPDX-License-Identifier: MPL-2.0
#include "ui/Aj2Bloom.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aj2_ui {

void DualKawaseBloom::Buf::resize(int nw, int nh) {
    if (w == nw && h == nh && rgb.size() == static_cast<size_t>(nw) * static_cast<size_t>(nh) * 3u)
        return;
    w = std::max(1, nw);
    h = std::max(1, nh);
    rgb.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u, 0.0f);
}

void DualKawaseBloom::Buf::clear() {
    std::fill(rgb.begin(), rgb.end(), 0.0f);
}

void DualKawaseBloom::ensureSize(int halfW, int halfH) {
    const int nw = std::max(16, halfW);
    const int nh = std::max(16, halfH);
    if (nw == w_ && nh == h_)
        return;
    w_ = nw;
    h_ = nh;
    mip0_.resize(w_, h_);
    mip1_.resize(std::max(8, w_ / 2), std::max(8, h_ / 2));
    mip2_.resize(std::max(4, w_ / 4), std::max(4, h_ / 4));
    mip3_.resize(std::max(2, w_ / 8), std::max(2, h_ / 8));
    mip4_.resize(std::max(2, w_ / 16), std::max(2, h_ / 16));
    up3_.resize(mip3_.w, mip3_.h);
    up2_.resize(mip2_.w, mip2_.h);
    up1_.resize(mip1_.w, mip1_.h);
    up0_.resize(mip0_.w, mip0_.h);
}

void DualKawaseBloom::clearEmissive() {
    mip0_.clear();
}

void DualKawaseBloom::addEmissiveRect(juce::Rectangle<float> r, juce::Colour col, float intensity, float cornerRadius) {
    if (w_ <= 0 || h_ <= 0 || intensity <= 0.0f)
        return;
    const float cr = std::min({ cornerRadius, r.getWidth() * 0.5f, r.getHeight() * 0.5f });
    const int x0 = std::max(0, static_cast<int>(std::floor(r.getX() - 1.0f)));
    const int y0 = std::max(0, static_cast<int>(std::floor(r.getY() - 1.0f)));
    const int x1 = std::min(w_ - 1, static_cast<int>(std::ceil(r.getRight() + 1.0f)));
    const int y1 = std::min(h_ - 1, static_cast<int>(std::ceil(r.getBottom() + 1.0f)));
    const float er = col.getFloatRed() * intensity;
    const float eg = col.getFloatGreen() * intensity;
    const float eb = col.getFloatBlue() * intensity;
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float hx = std::max(0.0f, r.getWidth() * 0.5f - cr);
    const float hy = std::max(0.0f, r.getHeight() * 0.5f - cr);

    for (int y = y0; y <= y1; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        const float qy = std::max(0.0f, std::abs(py - cy) - hy);
        for (int x = x0; x <= x1; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float qx = std::max(0.0f, std::abs(px - cx) - hx);
            const float dist = std::sqrt(qx * qx + qy * qy) - cr;
            const float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
            if (cov <= 0.0f)
                continue;
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)) * 3u;
            mip0_.rgb[idx + 0u] += er * cov;
            mip0_.rgb[idx + 1u] += eg * cov;
            mip0_.rgb[idx + 2u] += eb * cov;
        }
    }
}

void DualKawaseBloom::addEmissiveEllipse(juce::Rectangle<float> r, juce::Colour col, float intensity) {
    if (w_ <= 0 || h_ <= 0 || intensity <= 0.0f)
        return;
    const float rx = std::max(0.5f, r.getWidth() * 0.5f);
    const float ry = std::max(0.5f, r.getHeight() * 0.5f);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const int x0 = std::max(0, static_cast<int>(std::floor(r.getX() - 1.5f)));
    const int y0 = std::max(0, static_cast<int>(std::floor(r.getY() - 1.5f)));
    const int x1 = std::min(w_ - 1, static_cast<int>(std::ceil(r.getRight() + 1.5f)));
    const int y1 = std::min(h_ - 1, static_cast<int>(std::ceil(r.getBottom() + 1.5f)));
    const float er = col.getFloatRed() * intensity;
    const float eg = col.getFloatGreen() * intensity;
    const float eb = col.getFloatBlue() * intensity;

    for (int y = y0; y <= y1; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f - cy) / ry;
        for (int x = x0; x <= x1; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f - cx) / rx;
            const float d = std::sqrt(dx * dx + dy * dy);
            const float cov = std::clamp(1.2f - d, 0.0f, 1.0f);
            if (cov <= 0.0f)
                continue;
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)) * 3u;
            mip0_.rgb[idx + 0u] += er * cov;
            mip0_.rgb[idx + 1u] += eg * cov;
            mip0_.rgb[idx + 2u] += eb * cov;
        }
    }
}

void DualKawaseBloom::sampleBilinear(const Buf& b, float u, float v, float& r, float& g, float& bl) noexcept {
    const float fx = std::clamp(u * static_cast<float>(b.w) - 0.5f, 0.0f, static_cast<float>(b.w - 1));
    const float fy = std::clamp(v * static_cast<float>(b.h) - 0.5f, 0.0f, static_cast<float>(b.h - 1));
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = std::min(b.w - 1, x0 + 1);
    const int y1 = std::min(b.h - 1, y0 + 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const float w00 = (1.0f - tx) * (1.0f - ty);
    const float w10 = tx * (1.0f - ty);
    const float w01 = (1.0f - tx) * ty;
    const float w11 = tx * ty;
    const size_t i00 = (static_cast<size_t>(y0) * static_cast<size_t>(b.w) + static_cast<size_t>(x0)) * 3u;
    const size_t i10 = (static_cast<size_t>(y0) * static_cast<size_t>(b.w) + static_cast<size_t>(x1)) * 3u;
    const size_t i01 = (static_cast<size_t>(y1) * static_cast<size_t>(b.w) + static_cast<size_t>(x0)) * 3u;
    const size_t i11 = (static_cast<size_t>(y1) * static_cast<size_t>(b.w) + static_cast<size_t>(x1)) * 3u;
    r = b.rgb[i00] * w00 + b.rgb[i10] * w10 + b.rgb[i01] * w01 + b.rgb[i11] * w11;
    g = b.rgb[i00 + 1u] * w00 + b.rgb[i10 + 1u] * w10 + b.rgb[i01 + 1u] * w01 + b.rgb[i11 + 1u] * w11;
    bl = b.rgb[i00 + 2u] * w00 + b.rgb[i10 + 2u] * w10 + b.rgb[i01 + 2u] * w01 + b.rgb[i11 + 2u] * w11;
}

void DualKawaseBloom::downsampleKawase(const Buf& src, Buf& dst, float offset) {
    const float ox = offset / static_cast<float>(src.w);
    const float oy = offset / static_cast<float>(src.h);
    const float invDw = 1.0f / static_cast<float>(dst.w);
    const float invDh = 1.0f / static_cast<float>(dst.h);
    for (int y = 0; y < dst.h; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * invDh;
        for (int x = 0; x < dst.w; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * invDw;
            float rc = 0.0f, gc = 0.0f, bc = 0.0f;
            float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
            float r2 = 0.0f, g2 = 0.0f, b2 = 0.0f;
            float r3 = 0.0f, g3 = 0.0f, b3 = 0.0f;
            float r4 = 0.0f, g4 = 0.0f, b4 = 0.0f;
            sampleBilinear(src, u, v, rc, gc, bc);
            sampleBilinear(src, u - ox, v - oy, r1, g1, b1);
            sampleBilinear(src, u + ox, v - oy, r2, g2, b2);
            sampleBilinear(src, u - ox, v + oy, r3, g3, b3);
            sampleBilinear(src, u + ox, v + oy, r4, g4, b4);
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(dst.w) + static_cast<size_t>(x)) * 3u;
            dst.rgb[idx + 0u] = (rc * 4.0f + r1 + r2 + r3 + r4) * 0.125f;
            dst.rgb[idx + 1u] = (gc * 4.0f + g1 + g2 + g3 + g4) * 0.125f;
            dst.rgb[idx + 2u] = (bc * 4.0f + b1 + b2 + b3 + b4) * 0.125f;
        }
    }
}

void DualKawaseBloom::upsampleKawase(const Buf& src, Buf& dst, float offset) {
    const float ox = offset / static_cast<float>(src.w);
    const float oy = offset / static_cast<float>(src.h);
    const float invDw = 1.0f / static_cast<float>(dst.w);
    const float invDh = 1.0f / static_cast<float>(dst.h);
    for (int y = 0; y < dst.h; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * invDh;
        for (int x = 0; x < dst.w; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * invDw;
            float sr = 0.0f, sg = 0.0f, sb = 0.0f;
            auto acc = [&](float du, float dv, float wt) noexcept {
                float r = 0.0f, g = 0.0f, b = 0.0f;
                sampleBilinear(src, u + du, v + dv, r, g, b);
                sr += r * wt;
                sg += g * wt;
                sb += b * wt;
            };
            acc(-ox * 2.0f, 0.0f, 1.0f);
            acc(-ox, oy, 2.0f);
            acc(0.0f, oy * 2.0f, 1.0f);
            acc(ox, oy, 2.0f);
            acc(ox * 2.0f, 0.0f, 1.0f);
            acc(ox, -oy, 2.0f);
            acc(0.0f, -oy * 2.0f, 1.0f);
            acc(-ox, -oy, 2.0f);
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(dst.w) + static_cast<size_t>(x)) * 3u;
            dst.rgb[idx + 0u] = sr * (1.0f / 12.0f);
            dst.rgb[idx + 1u] = sg * (1.0f / 12.0f);
            dst.rgb[idx + 2u] = sb * (1.0f / 12.0f);
        }
    }
}

void DualKawaseBloom::blur() {
    if (w_ <= 0 || h_ <= 0)
        return;
    // Dual-Kawase pyramid with effective radii 1, 2, 4, 8 in mask pixels
    // (1.0 texel offset per octave: 1x at mip0, 2x at mip1, 4x at mip2, 8x at mip3).
    downsampleKawase(mip0_, mip1_, 1.0f);
    downsampleKawase(mip1_, mip2_, 1.0f);
    downsampleKawase(mip2_, mip3_, 1.0f);
    downsampleKawase(mip3_, mip4_, 1.0f);
    upsampleKawase(mip4_, up3_, 1.0f);
    upsampleKawase(up3_, up2_, 1.0f);
    upsampleKawase(up2_, up1_, 1.0f);
    upsampleKawase(up1_, up0_, 1.0f);

    // Combine tight (mip1/up1), medium (up2), and wide (up0) halos for realistic optical falloff.
    const float invW = 1.0f / static_cast<float>(w_);
    const float invH = 1.0f / static_cast<float>(h_);
    for (int y = 0; y < h_; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * invH;
        for (int x = 0; x < w_; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * invW;
            float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;
            float r2 = 0.0f, g2 = 0.0f, b2 = 0.0f;
            sampleBilinear(mip1_, u, v, r1, g1, b1);
            sampleBilinear(up2_, u, v, r2, g2, b2);
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)) * 3u;
            up0_.rgb[idx + 0u] = mip0_.rgb[idx + 0u] * 0.45f + r1 * 0.85f + r2 * 0.65f + up0_.rgb[idx + 0u] * 0.90f;
            up0_.rgb[idx + 1u] = mip0_.rgb[idx + 1u] * 0.45f + g1 * 0.85f + g2 * 0.65f + up0_.rgb[idx + 1u] * 0.90f;
            up0_.rgb[idx + 2u] = mip0_.rgb[idx + 2u] * 0.45f + b1 * 0.85f + b2 * 0.65f + up0_.rgb[idx + 2u] * 0.90f;
        }
    }
}

void DualKawaseBloom::compositeAdditive(const juce::Image& base, juce::Image& outDst, float gain) const {
    if (!base.isValid() || !outDst.isValid() || base.getWidth() != outDst.getWidth() || base.getHeight() != outDst.getHeight())
        return;
    const int bw = base.getWidth();
    const int bh = base.getHeight();
    const juce::Image::BitmapData src(base, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dst(outDst, juce::Image::BitmapData::writeOnly);
    const float invW = 1.0f / static_cast<float>(bw);
    const float invH = 1.0f / static_cast<float>(bh);
    const float scale = gain * 255.0f;

    for (int y = 0; y < bh; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * invH;
        const auto* sRow = src.getLinePointer(y);
        auto* dRow = dst.getLinePointer(y);
        for (int x = 0; x < bw; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * invW;
            float br = 0.0f, bg = 0.0f, bb = 0.0f;
            sampleBilinear(up0_, u, v, br, bg, bb);
            const auto* sp = reinterpret_cast<const juce::PixelARGB*>(sRow + x * src.pixelStride);
            auto* dp = reinterpret_cast<juce::PixelARGB*>(dRow + x * dst.pixelStride);
            if (br < 0.002f && bg < 0.002f && bb < 0.002f) {
                *dp = *sp;
                continue;
            }
            const int nr = std::min(255, static_cast<int>(sp->getRed()) + static_cast<int>(br * scale));
            const int ng = std::min(255, static_cast<int>(sp->getGreen()) + static_cast<int>(bg * scale));
            const int nb = std::min(255, static_cast<int>(sp->getBlue()) + static_cast<int>(bb * scale));
            dp->setARGB(255, static_cast<uint8_t>(nr), static_cast<uint8_t>(ng), static_cast<uint8_t>(nb));
        }
    }
}

} // namespace aj2_ui
