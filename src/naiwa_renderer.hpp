#pragma once

#include "color.hpp"

#include <vector>

namespace slosh {

class NaiwaSchool;
struct TankGeometry;

// One pixel of the canonical, left-facing 18x22 Naiwa artwork. Exposed so art
// tools and probes can inspect the exact same master sprite used in the tank.
struct NaiwaSpritePixel {
    bool visible = false;
    Color color = 0;
};
[[nodiscard]] NaiwaSpritePixel naiwaSpritePixel(int x, int y);

// Paints every Naiwa as crisp, nearest-neighbour pixel art over the already
// rendered liquid. No rotation, smoothing or sub-pixel blending is applied to
// the sprites: each master pixel becomes a solid block of terminal pixels,
// mirrored left/right to face the Naiwa's direction of travel. A Naiwa is
// visible only where there is water in front of it.
void renderNaiwaSprites(const NaiwaSchool& school, const TankGeometry& geometry,
                        int superSample, const std::vector<float>& waterCover,
                        std::vector<Color>& pixels);

}  // namespace slosh
