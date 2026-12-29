#pragma once

#include "vec2.hpp"

#include <cstdint>
#include <vector>

namespace slosh {

struct Particle {
    Vec2 pos;
    Vec2 vel;
    float density = 0.0f;  // Kernel density, in simulation units.
    float lambda = 0.0f;   // PBF multiplier from the final solver iteration.
};

struct FluidStats {
    float rmsSpeed = 0.0f;       // m/s
    float maxSpeed = 0.0f;       // m/s
    float energy = 0.0f;         // 1/2 * sum(v^2), in simulation mass units.
    float centerOfMassX = 0.0f;  // m, measured from the left inner wall.
    float centerOfMassY = 0.0f;  // m, measured from the floor.
    float minX = 0.0f;
    float maxX = 0.0f;
    float minY = 0.0f;
    float maxY = 0.0f;
    float meanDensityRatio = 0.0f;
    float maxDensityRatio = 0.0f;
    bool finite = true;
};

struct FluidTuning {
    int solverIterations = 3;
    float epsilon = 0.05f;               // CFM relaxation in the density constraint.
    float artificialPressure = 0.0001f;  // Anti-clumping s_corr strength.
    float xsphStrength = 0.02f;          // Per-tick XSPH velocity exchange.
    float wallFriction = 0.985f;
    float maxSpeed = 18.0f;
    float restDensityScale = 0.985f;
    // Short-range contact guard. These constraints only activate when two
    // particles compress closer than a fraction of the rest lattice spacing.
    // They give the solver a well-defined separation direction even at r = 0,
    // where the SPH kernel gradient would otherwise vanish.
    int contactIterations = 2;
    float contactDistanceScale = 0.72f;  // Minimum separation / spacing.
    float contactRelaxation = 0.8f;      // Fraction of overlap corrected per pass.
};

// Local kernel estimate of the liquid around a world-space point. occupancy is
// the PBF density divided by the rest density: roughly 1 deep inside the water,
// falls to 0 in air. flow is the density-weighted particle velocity (m/s).
struct FluidProbe {
    float occupancy = 0.0f;
    Vec2 flow;
};

// A 2-D Position Based Fluids (PBF) solver.
//
// World units are metres, +X points right and +Y points up. The solver runs in
// the non-inertial frame of the tank, so the caller passes gravity plus the
// fictitious acceleration caused by moving the terminal window:
//
//     effectiveAcceleration = (0, -g) - windowAccelerationInTankCoordinates
//
// Mass is one simulation unit per particle. This keeps the constraint math
// compact while all kinematic and force quantities retain SI units.
class FluidSim {
public:
    FluidSim();

    // Rebuilds a calm, slightly jittered hexagonal packing. targetParticles
    // controls the resolution; the actual count can differ by up to one row.
    void reset(float width, float height, int targetParticles,
               float fillFraction = 0.52f, std::uint32_t seed = 0x51F15EEDu);

    // Advances the liquid by one fixed physics tick. Use dt <= 1/120 s.
    void step(float dt, Vec2 effectiveAcceleration);

    // Adds the same velocity increment to every fluid particle. Used only by
    // the optional Space-bar nudge; real shaking enters through acceleration.
    void kick(Vec2 velocityChange);
    void setTuning(const FluidTuning& tuning);
    [[nodiscard]] const FluidTuning& tuning() const { return tuning_; }

    [[nodiscard]] int particleCount() const { return static_cast<int>(particles_.size()); }
    [[nodiscard]] float width() const { return width_; }
    [[nodiscard]] float height() const { return height_; }
    [[nodiscard]] float spacing() const { return spacing_; }
    [[nodiscard]] float smoothingRadius() const { return h_; }
    [[nodiscard]] float restDensity() const { return restDensity_; }
    [[nodiscard]] float wallInset() const { return wallInset_; }
    [[nodiscard]] float targetFillFraction() const { return targetFillFraction_; }
    [[nodiscard]] double simulationTime() const { return time_; }
    [[nodiscard]] std::uint64_t stepCount() const { return stepCount_; }
    [[nodiscard]] const std::vector<Particle>& particles() const { return particles_; }
    [[nodiscard]] FluidStats stats() const;
    [[nodiscard]] bool healthy() const;
    [[nodiscard]] FluidProbe probe(Vec2 position) const;

private:
    void buildGrid(const std::vector<Vec2>& positions);
    void computeDensityAndLambda(const std::vector<Vec2>& positions);
    void computeRestDensity(const std::vector<Vec2>& positions);
    [[nodiscard]] inline float poly6(float r2) const;
    [[nodiscard]] inline float spikyWeight(float r) const;  // |grad W| = spikyWeight * direction

    std::vector<Particle> particles_;
    std::vector<Vec2> predicted_;
    std::vector<Vec2> correction_;
    std::vector<Vec2> xsphDelta_;
    std::vector<Vec2> contactDelta_;
    std::vector<float> lambda_;
    std::vector<float> density_;

    std::vector<int> cellStart_;
    std::vector<int> cellItems_;
    std::vector<int> particleCell_;

    int gridWidth_ = 1;
    int gridHeight_ = 1;

    float width_ = 2.0f;
    float height_ = 1.0f;
    float spacing_ = 0.03f;
    float h_ = 0.07f;
    float h2_ = 0.0049f;
    float poly6Coefficient_ = 0.0f;
    float spikyCoefficient_ = 0.0f;
    float w0_ = 0.0f;
    float restDensity_ = 1.0f;
    float wDeltaQ_ = 1.0f;
    float wallInset_ = 0.010f;
    float targetFillFraction_ = 0.52f;
    FluidTuning tuning_;

    double time_ = 0.0;
    std::uint64_t stepCount_ = 0;
    bool finite_ = true;
};

}  // namespace slosh
