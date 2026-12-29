#pragma once

#include "color.hpp"

#include <vector>

namespace slosh {

class FishSchool;
struct TankGeometry;

// Paints every fish with coverage from the already-rendered liquid, using the
// renderer's super-sampled pixel grid. Sprites are analytic so they stay crisp
// at any terminal size and never need external image assets.
void renderFishSprites(const FishSchool& school, const TankGeometry& geometry,
                       int superSample, const std::vector<float>& waterCover,
                       std::vector<Color>& pixels);

}  // namespace slosh
