#pragma once

#include "simulation.hpp"
#include "vec2.hpp"

#include <cstdint>
#include <random>
#include <vector>

namespace slosh {

// Logical dimensions of the hand-drawn Naiwa sprite (see naiwa_art.inc).
// bodyLength below is the creature's world-space width; its height is
// bodyLength * kNaiwaPixelHeight / kNaiwaPixelWidth.
inline constexpr int kNaiwaPixelWidth = 18;
inline constexpr int kNaiwaPixelHeight = 22;

// One little Naiwa drifting in the tank. Positions and velocities use the same
// tank-fixed world coordinates as FluidSim. The artwork is deliberately kept
// upright: it flips left/right to face its direction of travel and bobs one
// pixel at a time, but is never rotated or blurred by sub-pixel anti-aliasing.
struct Naiwa {
    Vec2 pos;
    Vec2 vel;
    float bodyLength = 0.31f;     // world metres across the 18-pixel-wide sprite
    int facing = -1;              // -1 = looks left, +1 = looks right
    float bobPhase = 0.0f;        // gentle vertical drift; integer pixel offsets
    float preferredDepth = 0.50f; // favourite height in the room left for the sprite
    float cruiseSpeed = 0.09f;    // m/s
    float homeAngle = 0.0f;
    float wanderPhase = 0.0f;
    float wanderRate = 0.4f;
    float startle = 0.0f;
    float burstTimer = 0.0f;
    float burstCooldown = 3.0f;
};

struct NaiwaStats {
    int count = 0;
    int facingLeft = 0;
    int facingRight = 0;
    float meanSpeed = 0.0f;
    float maxSpeed = 0.0f;
    float maxStartle = 0.0f;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
    bool finite = true;
};

// A small group of pixel Naiwas layered over the PBF liquid. They are not
// particles: each drifts through the water column, is carried by local flow,
// steers away from glass and the free surface, and hurries back into denser
// water when a slosh leaves it behind. A 32-bin surface profile keeps their
// full sprite footprint submerged without changing the fluid solver.
class NaiwaSchool {
public:
    NaiwaSchool() = default;

    // Places count Naiwas in the current water body. The count is clamped to
    // [0, 16]. Pass zero to keep the tank empty of Naiwas.
    void reset(const FluidSim& fluid, int count, std::uint32_t seed = 0x4E414957u);
    void clear();

    // Call once per physics tick, immediately after FluidSim::step().
    void step(float dt, const FluidSim& fluid, Vec2 effectiveAcceleration);

    [[nodiscard]] int count() const { return static_cast<int>(naiwas_.size()); }
    [[nodiscard]] const std::vector<Naiwa>& naiwas() const { return naiwas_; }
    [[nodiscard]] NaiwaStats stats() const;
    [[nodiscard]] bool healthy() const;
    [[nodiscard]] float width() const { return width_; }
    [[nodiscard]] float height() const { return height_; }

private:
    void rebuildSurface(const FluidSim& fluid);
    [[nodiscard]] float surfaceAt(float x) const;
    [[nodiscard]] Vec2 occupancyGradient(const FluidSim& fluid, Vec2 p) const;
    [[nodiscard]] float random01();

    std::vector<Naiwa> naiwas_;
    std::vector<float> surface_;
    std::mt19937 rng_{0x4E414957u};
    int surfaceBins_ = 32;
    float width_ = 2.0f;
    float height_ = 1.0f;
    bool finite_ = true;
};

}  // namespace slosh
