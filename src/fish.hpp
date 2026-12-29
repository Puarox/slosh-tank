#pragma once

#include "simulation.hpp"
#include "vec2.hpp"

#include <cstdint>
#include <random>
#include <vector>

namespace slosh {

enum class FishSpecies : std::uint8_t {
    Goldfish = 0,
    CalicoGoldfish = 1,
    Angelfish = 2,
    NeonTetra = 3,
};

// One small swimmer. Positions and velocities are in the same tank-fixed world
// coordinates as FluidSim. bodyLength is measured from the nose to the tail
// root; the renderer extends the flowing tail beyond that point.
struct Fish {
    Vec2 pos;
    Vec2 vel;
    FishSpecies species = FishSpecies::Goldfish;
    float bodyLength = 0.25f;
    float angle = 0.0f;          // radians, +X right / +Y up; follows velocity
    float wavePhase = 0.0f;      // tail-beat phase
    float tailAmplitude = 0.10f; // local body units, updated from swim speed
    float preferredDepth = 0.4f; // fraction of the local water column
    float cruiseSpeed = 0.15f;   // m/s
    float homeAngle = 0.0f;
    float wanderPhase = 0.0f;
    float wanderRate = 0.5f;
    float panic = 0.0f;
    float dartTimer = 0.0f;
    float dartCooldown = 3.0f;
    int variant = 0;
};

struct FishStats {
    int count = 0;
    float meanSpeed = 0.0f;
    float maxSpeed = 0.0f;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
    bool finite = true;
};

// A lightweight school layered on top of the PBF liquid. The fish are not
// particles: they steer themselves inside the water column, get dragged by the
// local SPH velocity, and swim towards denser liquid whenever a slosh leaves
// them behind. A 32-bin surface profile keeps them below the moving free
// surface without changing the water solver.
class FishSchool {
public:
    FishSchool() = default;

    // Places count fish in the current water body. The count is clamped to
    // [0, 32]. Pass zero to keep the school empty.
    void reset(const FluidSim& fluid, int count, std::uint32_t seed = 0xF15A5EEDu);
    void clear();

    // Call once per physics tick, immediately after FluidSim::step().
    void step(float dt, const FluidSim& fluid, Vec2 effectiveAcceleration);

    [[nodiscard]] int count() const { return static_cast<int>(fish_.size()); }
    [[nodiscard]] const std::vector<Fish>& fish() const { return fish_; }
    [[nodiscard]] FishStats stats() const;
    [[nodiscard]] bool healthy() const;
    [[nodiscard]] float width() const { return width_; }
    [[nodiscard]] float height() const { return height_; }

private:
    void rebuildSurface(const FluidSim& fluid);
    [[nodiscard]] float surfaceAt(float x) const;
    [[nodiscard]] Vec2 occupancyGradient(const FluidSim& fluid, Vec2 p) const;
    [[nodiscard]] float random01();

    std::vector<Fish> fish_;
    std::vector<float> surface_;
    std::mt19937 rng_{0xF15A5EEDu};
    int surfaceBins_ = 32;
    float width_ = 2.0f;
    float height_ = 1.0f;
    bool finite_ = true;
};

}  // namespace slosh
