#pragma once

#include "color.hpp"
#include "naiwa.hpp"
#include "simulation.hpp"

#include <cstdint>
#include <vector>

namespace slosh {

struct TankGeometry {
    int cols = 0;
    int rows = 0;          // Character rows covered by the tank renderer.
    int pixelHeight = 0;   // Two square-ish pixels per character cell.
    int innerX0 = 0;
    int innerY0 = 0;
    int innerWidth = 0;
    int innerHeight = 0;
    float worldWidth = 2.0f;
    float worldHeight = 1.0f;
};

// Geometry shared by the physics world, renderer, and window sensor. Each
// character cell is a half-block, so one cell column x one half-block pixel is
// treated as square (the usual 1:2 aspect ratio of monospace terminal cells).
TankGeometry makeTankGeometry(int cols, int tankRows);

struct TankCell {
    Color top = 0;     // Foreground of U+2580 (upper half block).
    Color bottom = 0;  // Background of U+2580.

    bool operator==(const TankCell& other) const {
        return top == other.top && bottom == other.bottom;
    }
    bool operator!=(const TankCell& other) const { return !(*this == other); }
};

// Turns the particle state into a compact half-block image. Physics and
// rendering are deliberately independent from Win32 so the complete picture
// can be unit-tested and exported without a terminal.
class TankRenderer {
public:
    TankRenderer() = default;

    void configure(int cols, int tankRows);
    void render(const FluidSim& sim, const NaiwaSchool& naiwas, double timeSeconds, bool paused,
                std::vector<TankCell>& outCells) const;

    [[nodiscard]] const TankGeometry& geometry() const { return geometry_; }
    [[nodiscard]] static Color backdropColor() { return rgb(5, 12, 20); }

private:
    TankGeometry geometry_;
    std::vector<std::uint8_t> pixelType_;  // 0 outside, 1 glass frame, 2 interior.
    std::vector<float> sheenAlpha_;
    std::vector<Color> basePixels_;
    mutable std::vector<Color> pixels_;
    mutable std::vector<float> field_;
    mutable std::vector<float> foam_;
    mutable std::vector<float> waterCover_;
};

}  // namespace slosh
