#include "naiwa_renderer.hpp"

#include "naiwa.hpp"
#include "naiwa_art.inc"
#include "tank_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace slosh {

namespace {

static_assert(kNaiwaArtWidth == kNaiwaPixelWidth);
static_assert(kNaiwaArtHeight == kNaiwaPixelHeight);
static_assert(sizeof(kNaiwaArt[0]) == kNaiwaArtWidth + 1);

Color naiwaPalette(char code) {
    switch (code) {
        // Roasted outline and golden volume.
        case '#': return rgb(70, 38, 18);
        case 'd': return rgb(151, 83, 22);
        case 's': return rgb(197, 119, 26);
        case 'g': return rgb(226, 153, 38);
        case 'y': return rgb(246, 183, 55);
        case 'h': return rgb(255, 213, 96);
        case 'H': return rgb(255, 236, 154);
        // Cream tummy, from reflected light to deep underside shade.
        case 'L': return rgb(255, 239, 193);
        case 'C': return rgb(250, 222, 163);
        case 'c': return rgb(232, 196, 135);
        case 'b': return rgb(195, 149, 97);
        case 'B': return rgb(165, 118, 71);
        // Dipped-in-custard little hands.
        case 'r': return rgb(98, 54, 25);
        case 't': return rgb(185, 123, 64);
        case 'T': return rgb(235, 175, 100);
        // Glossy olive-ringed eye.
        case 'e': return rgb(63, 71, 31);
        case 'E': return rgb(137, 151, 64);
        case 'p': return rgb(15, 17, 10);
        case 'w': return rgb(255, 252, 237);
        default: return 0;
    }
}

struct DrawOrder {
    const Naiwa* naiwa = nullptr;
    std::size_t index = 0;
};

}  // namespace

NaiwaSpritePixel naiwaSpritePixel(int x, int y) {
    if (x < 0 || x >= kNaiwaArtWidth || y < 0 || y >= kNaiwaArtHeight) return {};
    const char code = kNaiwaArt[y][x];
    if (code == '.') return {};
    return {true, naiwaPalette(code)};
}

void renderNaiwaSprites(const NaiwaSchool& school, const TankGeometry& geometry,
                        int superSample, const std::vector<float>& waterCover,
                        std::vector<Color>& pixels) {
    if (school.count() <= 0 || geometry.cols <= 0 || geometry.pixelHeight <= 0 ||
        superSample <= 0) {
        return;
    }
    const int width = geometry.cols * superSample;
    const int height = geometry.pixelHeight * superSample;
    const std::size_t expected =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (pixels.size() != expected || waterCover.size() != expected) return;
    const float pixelsPerMetre =
        static_cast<float>(geometry.innerWidth) / std::max(1.0e-5f, geometry.worldWidth);
    if (!(pixelsPerMetre > 0.0f) || !(geometry.worldHeight > 0.0f)) return;

    // Lower Naiwas are closer to the viewer and are painted last. The sort is
    // stable so equal depths keep the school's deterministic seed order.
    std::vector<DrawOrder> order;
    order.reserve(school.naiwas().size());
    for (std::size_t i = 0; i < school.naiwas().size(); ++i) {
        order.push_back({&school.naiwas()[i], i});
    }
    std::stable_sort(order.begin(), order.end(), [](const DrawOrder& a, const DrawOrder& b) {
        if (a.naiwa->pos.y != b.naiwa->pos.y) return a.naiwa->pos.y < b.naiwa->pos.y;
        return a.index < b.index;
    });

    for (const DrawOrder& entry : order) {
        const Naiwa& n = *entry.naiwa;
        if (!n.pos.finite() || !(n.bodyLength > 0.0f)) continue;
        const float cx = geometry.innerX0 + n.pos.x / geometry.worldWidth *
                                                 static_cast<float>(geometry.innerWidth);
        const float cy = geometry.innerY0 +
                         (1.0f - n.pos.y / geometry.worldHeight) *
                             static_cast<float>(geometry.innerHeight);
        if (!std::isfinite(cx) || !std::isfinite(cy)) continue;

        // One master pixel is one terminal pixel at the 120-column default.
        // Nearest-neighbour scaling keeps the edges blocky at every size.
        const int targetWidth = std::clamp(
            static_cast<int>(std::lround(n.bodyLength * pixelsPerMetre)), 1, 96);
        const int targetHeight = std::max(
            1, static_cast<int>(std::lround(
                   static_cast<float>(targetWidth) * static_cast<float>(kNaiwaArtHeight) /
                   static_cast<float>(kNaiwaArtWidth))));
        const int bob = std::clamp(static_cast<int>(std::lround(std::sin(n.bobPhase))), -1, 1);
        const int left = static_cast<int>(std::lround(cx - 0.5f * targetWidth));
        const int top = static_cast<int>(std::lround(cy - 0.5f * targetHeight)) + bob;
        const bool faceRight = n.facing > 0;

        for (int dy = 0; dy < targetHeight; ++dy) {
            const int nativeY = top + dy;
            if (nativeY < 0 || nativeY >= geometry.pixelHeight) continue;
            const int sy = std::min(kNaiwaArtHeight - 1, dy * kNaiwaArtHeight / targetHeight);
            for (int dx = 0; dx < targetWidth; ++dx) {
                const int nativeX = left + dx;
                if (nativeX < 0 || nativeX >= geometry.cols) continue;
                int sx = std::min(kNaiwaArtWidth - 1, dx * kNaiwaArtWidth / targetWidth);
                if (faceRight) sx = kNaiwaArtWidth - 1 - sx;
                const NaiwaSpritePixel pixel = naiwaSpritePixel(sx, sy);
                if (!pixel.visible) continue;

                // Opaque, crisp pixel blocks: test whether this whole terminal
                // pixel sits inside enough water, then fill all of its
                // supersamples with one flat palette colour. This stays sharp
                // when the tank renderer box-filters back to native pixels.
                float cover = 0.0f;
                for (int sy2 = 0; sy2 < superSample; ++sy2) {
                    const int py = nativeY * superSample + sy2;
                    for (int sx2 = 0; sx2 < superSample; ++sx2) {
                        const int px = nativeX * superSample + sx2;
                        cover += waterCover[static_cast<std::size_t>(py) *
                                                static_cast<std::size_t>(width) +
                                            static_cast<std::size_t>(px)];
                    }
                }
                cover /= static_cast<float>(superSample * superSample);
                if (cover < 0.50f) continue;
                for (int sy2 = 0; sy2 < superSample; ++sy2) {
                    const int py = nativeY * superSample + sy2;
                    for (int sx2 = 0; sx2 < superSample; ++sx2) {
                        const int px = nativeX * superSample + sx2;
                        pixels[static_cast<std::size_t>(py) *
                                   static_cast<std::size_t>(width) +
                               static_cast<std::size_t>(px)] = pixel.color;
                    }
                }
            }
        }
    }
}

}  // namespace slosh
