#include "simulation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

namespace slosh {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// At exactly coincident positions the SPH gradient has no direction. Synthesize
// a deterministic, antisymmetric direction for the pair so that the contact
// constraint can split it. Using the pair of particle indices (rather than a
// global random engine) keeps the simulation reproducible.
Vec2 coincidentPairDirection(int i, int j) {
    const std::uint32_t a = static_cast<std::uint32_t>(std::min(i, j));
    const std::uint32_t b = static_cast<std::uint32_t>(std::max(i, j));
    std::uint32_t hash = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    hash ^= hash >> 16;
    hash *= 0x7FEB352Du;
    hash ^= hash >> 15;
    hash *= 0x846CA68Bu;
    hash ^= hash >> 16;
    const float angle = static_cast<float>(hash >> 8) *
                        (2.0f * kPi / 16777216.0f);
    Vec2 direction{std::cos(angle), std::sin(angle)};
    if (i > j) direction = direction * -1.0f;
    return direction;
}
}

FluidSim::FluidSim() = default;

float FluidSim::poly6(float r2) const {
    if (r2 >= h2_) return 0.0f;
    const float d = h2_ - r2;
    return poly6Coefficient_ * d * d * d;
}

float FluidSim::spikyWeight(float r) const {
    if (r >= h_ || r <= 1.0e-8f) return 0.0f;
    const float d = h_ - r;
    // |grad W_spiky| = 30/(pi*h^5) * (h-r)^2 in 2-D.
    return spikyCoefficient_ * d * d / r;
}

void FluidSim::reset(float width, float height, int targetParticles,
                     float fillFraction, std::uint32_t seed) {
    width_ = std::max(0.2f, width);
    height_ = std::max(0.2f, height);
    targetFillFraction_ = clampFloat(fillFraction, 0.18f, 0.72f);
    targetParticles = std::clamp(targetParticles, 180, 4000);

    const float fillArea = width_ * height_ * targetFillFraction_;
    // Area of one cell in a 2-D hexagonal lattice is sqrt(3)/2 * spacing^2.
    spacing_ = std::sqrt(fillArea / (0.866025403784f * static_cast<float>(targetParticles)));
    spacing_ = clampFloat(spacing_, 0.006f, 0.060f);
    h_ = 2.35f * spacing_;
    h2_ = h_ * h_;
    poly6Coefficient_ = 4.0f / (kPi * std::pow(h_, 8.0f));
    spikyCoefficient_ = 30.0f / (kPi * std::pow(h_, 5.0f));
    w0_ = poly6(0.0f);
    wDeltaQ_ = poly6(0.04f * h2_);  // 0.2*h
    wallInset_ = std::max(0.006f, spacing_ * 0.35f);

    std::vector<Vec2> positions;
    const float dy = spacing_ * 0.866025403784f;
    const float baseY = wallInset_ + spacing_ * 0.55f;
    int total = 0;
    int row = 0;
    // Only commit a row when it fits completely, so the top surface starts flat.
    for (;;) {
        const float xOffset = (row & 1) ? spacing_ * 0.5f : 0.0f;
        std::vector<float> xs;
        const float firstX = wallInset_ + spacing_ * 0.55f + xOffset;
        const float lastX = width_ - wallInset_ - spacing_ * 0.55f;
        for (float x = firstX; x <= lastX + 1.0e-6f; x += spacing_) xs.push_back(x);
        if (xs.empty() || total + static_cast<int>(xs.size()) > targetParticles) break;
        const float y = baseY + static_cast<float>(row) * dy;
        if (y > height_ - wallInset_ - spacing_) break;
        for (float x : xs) positions.push_back({x, y});
        total += static_cast<int>(xs.size());
        ++row;
    }
    if (positions.empty()) {
        // Extremely defensive fallback; cannot normally be reached.
        for (int r = 0; r < 8; ++r)
            for (int c = 0; c < 16; ++c)
                positions.push_back({wallInset_ + spacing_ * (c + 0.5f),
                                     wallInset_ + spacing_ * (r + 0.5f)});
    }

    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> jitter(-0.055f * spacing_, 0.055f * spacing_);
    particles_.clear();
    particles_.reserve(positions.size());
    for (const Vec2& q : positions) {
        Particle p;
        p.pos = {q.x + jitter(rng), q.y + jitter(rng)};
        p.pos.x = clampFloat(p.pos.x, wallInset_, width_ - wallInset_);
        p.pos.y = clampFloat(p.pos.y, wallInset_, height_ - wallInset_);
        p.vel = {0.0f, 0.0f};
        particles_.push_back(p);
    }

    predicted_.resize(particles_.size());
    correction_.resize(particles_.size());
    xsphDelta_.resize(particles_.size());
    contactDelta_.resize(particles_.size());
    lambda_.resize(particles_.size());
    density_.resize(particles_.size());
    time_ = 0.0;
    stepCount_ = 0;
    finite_ = true;

    buildGrid(positions);
    computeRestDensity(positions);
}

void FluidSim::computeRestDensity(const std::vector<Vec2>& positions) {
    // Use particles well away from the walls and the initial free surface. Their
    // kernel sum is the density of a relaxed, interior fluid particle.
    const float initialTop = positions.empty() ? 0.0f : positions.back().y;
    double sum = 0.0;
    int count = 0;
    double allSum = 0.0;
    for (int i = 0; i < static_cast<int>(positions.size()); ++i) {
        double rho = 0.0;
        const int cx = std::clamp(static_cast<int>(positions[i].x / h_), 0, gridWidth_ - 1);
        const int cy = std::clamp(static_cast<int>(positions[i].y / h_), 0, gridHeight_ - 1);
        for (int gy = std::max(0, cy - 1); gy <= std::min(gridHeight_ - 1, cy + 1); ++gy) {
            for (int gx = std::max(0, cx - 1); gx <= std::min(gridWidth_ - 1, cx + 1); ++gx) {
                const int cell = gy * gridWidth_ + gx;
                for (int k = cellStart_[cell]; k < cellStart_[cell + 1]; ++k) {
                    const int j = cellItems_[k];
                    const Vec2 d = positions[i] - positions[j];
                    rho += poly6(d.lengthSquared());
                }
            }
        }
        allSum += rho;
        const bool interiorX = positions[i].x > wallInset_ + 1.8f * h_ &&
                               positions[i].x < width_ - wallInset_ - 1.8f * h_;
        const bool interiorY = positions[i].y > wallInset_ + 1.8f * h_ &&
                               positions[i].y < initialTop - 1.8f * h_;
        if (interiorX && interiorY) {
            sum += rho;
            ++count;
        }
    }
    restDensity_ = static_cast<float>(count > 20 ? sum / count : allSum / std::max<size_t>(1, positions.size()));
    // PBF's density constraint is C = rho/rho0 - 1. A very slightly relaxed
    // reference keeps the free surface from pulling itself into clumps.
    restDensity_ *= tuning_.restDensityScale;
}

void FluidSim::buildGrid(const std::vector<Vec2>& positions) {
    gridWidth_ = std::max(1, static_cast<int>(width_ / h_));
    gridHeight_ = std::max(1, static_cast<int>(height_ / h_));
    const int cellCount = gridWidth_ * gridHeight_;
    cellStart_.assign(static_cast<size_t>(cellCount) + 1, 0);
    particleCell_.resize(positions.size());
    cellItems_.resize(positions.size());

    for (size_t i = 0; i < positions.size(); ++i) {
        const int cx = std::clamp(static_cast<int>(positions[i].x / h_), 0, gridWidth_ - 1);
        const int cy = std::clamp(static_cast<int>(positions[i].y / h_), 0, gridHeight_ - 1);
        const int c = cy * gridWidth_ + cx;
        particleCell_[i] = c;
        ++cellStart_[c + 1];
    }
    for (int c = 1; c <= cellCount; ++c) cellStart_[c] += cellStart_[c - 1];
    std::vector<int> writeHead(cellStart_.begin(), cellStart_.end() - 1);
    for (size_t i = 0; i < positions.size(); ++i) {
        const int c = particleCell_[i];
        cellItems_[writeHead[c]++] = static_cast<int>(i);
    }
}

void FluidSim::computeDensityAndLambda(const std::vector<Vec2>& positions) {
    const int n = static_cast<int>(positions.size());
    for (int i = 0; i < n; ++i) {
        const Vec2 pi = positions[i];
        const int cx = std::clamp(static_cast<int>(pi.x / h_), 0, gridWidth_ - 1);
        const int cy = std::clamp(static_cast<int>(pi.y / h_), 0, gridHeight_ - 1);
        float rho = w0_;
        Vec2 gradSum{0.0f, 0.0f};
        float gradSqSum = 0.0f;
        for (int gy = std::max(0, cy - 1); gy <= std::min(gridHeight_ - 1, cy + 1); ++gy) {
            for (int gx = std::max(0, cx - 1); gx <= std::min(gridWidth_ - 1, cx + 1); ++gx) {
                const int cell = gy * gridWidth_ + gx;
                for (int k = cellStart_[cell]; k < cellStart_[cell + 1]; ++k) {
                    const int j = cellItems_[k];
                    if (j == i) continue;
                    const Vec2 d = positions[j] - pi;  // points from i towards j
                    const float r2 = d.lengthSquared();
                    if (r2 >= h2_) continue;
                    const float r = std::sqrt(r2);
                    rho += poly6(r2);
                    const float mag = spikyWeight(r);  // coefficient * (h-r)^2 / r
                    const Vec2 g = d * mag;            // grad_i W(x_i - x_j)
                    gradSum += g;
                    gradSqSum += g.lengthSquared();
                }
            }
        }
        gradSqSum += gradSum.lengthSquared();
        const float invRho0 = 1.0f / restDensity_;
        // One-sided pressure: only compression is projected. Allowing negative
        // constraints lets under-dense free-surface particles attract one
        // another, which is a well-known tensile-instability failure mode (the
        // liquid balls up and collapses). A free surface should instead simply
        // stop pulling; artificial pressure below still spaces neighbours apart.
        const float rawConstraint = rho * invRho0 - 1.0f;
        const float constraint = std::max(rawConstraint, 0.0f);
        float denom = gradSqSum * invRho0 * invRho0 + tuning_.epsilon;
        // A tiny amount of CFM-style relaxation improves stability during the
        // sharp accelerations produced when a window drag abruptly stops.
        const float lambdaValue = (constraint > 0.0f) ? (-constraint / denom) : 0.0f;
        lambda_[i] = lambdaValue;
        density_[i] = rho;
        particles_[i].density = rho;
        particles_[i].lambda = lambdaValue;
    }
}

void FluidSim::step(float dt, Vec2 effectiveAcceleration) {
    if (particles_.empty() || dt <= 0.0f) return;
    const int n = static_cast<int>(particles_.size());
    const float dt2 = dt * dt;

    if (!effectiveAcceleration.finite()) effectiveAcceleration = {0.0f, 0.0f};
    effectiveAcceleration.x = clampFloat(effectiveAcceleration.x, -180.0f, 180.0f);
    effectiveAcceleration.y = clampFloat(effectiveAcceleration.y, -180.0f, 180.0f);

    const float minX = wallInset_;
    const float maxX = width_ - wallInset_;
    const float minY = wallInset_;
    const float maxY = height_ - wallInset_;

    auto clampPosition = [&](Vec2& p) {
        p.x = clampFloat(p.x, minX, maxX);
        p.y = clampFloat(p.y, minY, maxY);
    };

    for (int i = 0; i < n; ++i) {
        const Vec2 old = particles_[i].pos;
        Vec2 q = old + particles_[i].vel * dt + effectiveAcceleration * dt2;
        clampPosition(q);
        predicted_[i] = q;
    }

    const float invRho0 = 1.0f / restDensity_;
    for (int iteration = 0; iteration < tuning_.solverIterations; ++iteration) {
        // Rebuild the spatial grid from the current iterate. Corrections can
        // move particles by far more than one cell during a hard impact, so
        // querying a stale grid with the updated positions would look in the
        // wrong cells and silently drop the pressure forces that should stop
        // the compression. Density and its correction share this snapshot.
        buildGrid(predicted_);
        computeDensityAndLambda(predicted_);
        for (int i = 0; i < n; ++i) {
            const Vec2 pi = predicted_[i];
            const int cx = std::clamp(static_cast<int>(pi.x / h_), 0, gridWidth_ - 1);
            const int cy = std::clamp(static_cast<int>(pi.y / h_), 0, gridHeight_ - 1);
            Vec2 dp{0.0f, 0.0f};
            const float lambdaI = lambda_[i];
            for (int gy = std::max(0, cy - 1); gy <= std::min(gridHeight_ - 1, cy + 1); ++gy) {
                for (int gx = std::max(0, cx - 1); gx <= std::min(gridWidth_ - 1, cx + 1); ++gx) {
                    const int cell = gy * gridWidth_ + gx;
                    for (int k = cellStart_[cell]; k < cellStart_[cell + 1]; ++k) {
                        const int j = cellItems_[k];
                        if (j == i) continue;
                        const Vec2 d = predicted_[j] - pi;
                        const float r2 = d.lengthSquared();
                        if (r2 >= h2_) continue;
                        const float r = std::sqrt(r2);
                        const float wRatio = poly6(r2) / wDeltaQ_;
                        const float wRatio2 = wRatio * wRatio;
                        const float sCorr = -tuning_.artificialPressure * wRatio2 * wRatio2;
                        const Vec2 g = d * spikyWeight(r);
                        dp += g * (lambdaI + lambda_[j] + sCorr);
                    }
                }
            }
            correction_[i] = dp * invRho0;
        }
        for (int i = 0; i < n; ++i) {
            predicted_[i] += correction_[i];
            clampPosition(predicted_[i]);
        }
    }

    // Short-range contact guard. PBF's density gradient vanishes for an exact
    // overlap (and a symmetric pile-up can nearly cancel the gradients), so a
    // collapsed cluster has no direction in which to expand. Position-based
    // pair constraints give every pair a minimum separation and explicitly
    // split coincident particles along coincidentPairDirection(). At normal
    // density nearest neighbours are about spacing_ apart, well outside this
    // constraint, so ordinary sloshing is unchanged.
    const float contactDistance = spacing_ * tuning_.contactDistanceScale;
    const float contactDistanceSq = contactDistance * contactDistance;
    bool gridCurrent = false;
    if (contactDistance > 0.0f && tuning_.contactRelaxation > 0.0f) {
        const float maxStep = 0.5f * spacing_;
        for (int contactIteration = 0; contactIteration < tuning_.contactIterations;
             ++contactIteration) {
            contactDelta_.assign(static_cast<std::size_t>(n), Vec2{});
            buildGrid(predicted_);
            bool touched = false;
            for (int i = 0; i < n; ++i) {
                const Vec2 pi = predicted_[i];
                const int cx = std::clamp(static_cast<int>(pi.x / h_), 0, gridWidth_ - 1);
                const int cy = std::clamp(static_cast<int>(pi.y / h_), 0, gridHeight_ - 1);
                for (int gy = std::max(0, cy - 1);
                     gy <= std::min(gridHeight_ - 1, cy + 1); ++gy) {
                    for (int gx = std::max(0, cx - 1);
                         gx <= std::min(gridWidth_ - 1, cx + 1); ++gx) {
                        const int cell = gy * gridWidth_ + gx;
                        for (int k = cellStart_[cell]; k < cellStart_[cell + 1]; ++k) {
                            const int j = cellItems_[k];
                            if (j <= i) continue;  // One visit per unordered pair.
                            const Vec2 d = predicted_[j] - pi;
                            const float r2 = d.lengthSquared();
                            if (r2 >= contactDistanceSq) continue;
                            touched = true;
                            Vec2 direction;
                            float r;
                            if (r2 > 1.0e-20f) {
                                r = std::sqrt(r2);
                                direction = d / r;
                            } else {
                                r = 0.0f;
                                direction = coincidentPairDirection(i, j);
                            }
                            const float push =
                                0.5f * tuning_.contactRelaxation * (contactDistance - r);
                            contactDelta_[i] -= direction * push;
                            contactDelta_[j] += direction * push;
                        }
                    }
                }
            }
            if (!touched) {
                // No pair needed correction, so positions and this grid are
                // still current. The XSPH pass below can reuse the grid.
                gridCurrent = true;
                break;
            }
            for (int i = 0; i < n; ++i) {
                Vec2 delta = contactDelta_[i];
                const float stepSq = delta.lengthSquared();
                if (stepSq > maxStep * maxStep) delta *= maxStep / std::sqrt(stepSq);
                predicted_[i] += delta;
                clampPosition(predicted_[i]);
            }
        }
    }

    // Finite-difference velocity, then XSPH velocity smoothing. The first pass
    // gives us a stable particle velocity; the second exchanges momentum with
    // neighbours and supplies the rolling, swirling look of a real liquid.
    for (int i = 0; i < n; ++i) {
        Vec2 v = (predicted_[i] - particles_[i].pos) / dt;
        const float speed = v.length();
        if (speed > tuning_.maxSpeed) v *= tuning_.maxSpeed / speed;
        particles_[i].vel = v;
    }

    if (!gridCurrent) buildGrid(predicted_);
    for (int i = 0; i < n; ++i) {
        const Vec2 pi = predicted_[i];
        const Vec2 vi = particles_[i].vel;
        const int cx = std::clamp(static_cast<int>(pi.x / h_), 0, gridWidth_ - 1);
        const int cy = std::clamp(static_cast<int>(pi.y / h_), 0, gridHeight_ - 1);
        Vec2 dv{0.0f, 0.0f};
        float weight = 0.0f;
        for (int gy = std::max(0, cy - 1); gy <= std::min(gridHeight_ - 1, cy + 1); ++gy) {
            for (int gx = std::max(0, cx - 1); gx <= std::min(gridWidth_ - 1, cx + 1); ++gx) {
                const int cell = gy * gridWidth_ + gx;
                for (int k = cellStart_[cell]; k < cellStart_[cell + 1]; ++k) {
                    const int j = cellItems_[k];
                    if (j == i) continue;
                    const float r2 = (predicted_[j] - pi).lengthSquared();
                    if (r2 >= h2_) continue;
                    const float w = poly6(r2);
                    dv += (particles_[j].vel - vi) * w;
                    weight += w;
                }
            }
        }
        xsphDelta_[i] = (weight > 0.0f) ? dv * (tuning_.xsphStrength / weight) : Vec2{0.0f, 0.0f};
    }
    for (int i = 0; i < n; ++i) {
        particles_[i].vel += xsphDelta_[i];
    }

    // Wall-constrained velocity update. Position clamping gives the PBD
    // inelastic boundary; removing residual outward velocity prevents high
    // pressure particles resting on the floor from accumulating energy.
    for (int i = 0; i < n; ++i) {
        Particle& p = particles_[i];
        p.pos = predicted_[i];
        const float e = 1.0e-5f;
        if ((p.pos.x <= minX + e && p.vel.x < 0.0f) || (p.pos.x >= maxX - e && p.vel.x > 0.0f)) {
            p.vel.x = 0.0f;
        }
        if ((p.pos.y <= minY + e && p.vel.y < 0.0f) || (p.pos.y >= maxY - e && p.vel.y > 0.0f)) {
            p.vel.y = 0.0f;
        }
        // Light Coulomb-like friction lets the liquid grip the glass slightly.
        if (p.pos.y <= minY + e) {
            p.vel.x *= tuning_.wallFriction;
        }
        if (p.pos.x <= minX + e || p.pos.x >= maxX - e) {
            p.vel.y *= tuning_.wallFriction;
        }
        if (!p.pos.finite() || !p.vel.finite()) finite_ = false;
    }
    if (!finite_) return;

    time_ += static_cast<double>(dt);
    ++stepCount_;
}

void FluidSim::kick(Vec2 velocityChange) {
    if (particles_.empty()) return;
    for (Particle& p : particles_) {
        p.vel += velocityChange;
        const float speed = p.vel.length();
        if (speed > tuning_.maxSpeed) p.vel *= tuning_.maxSpeed / speed;
    }
}

void FluidSim::setTuning(const FluidTuning& tuning) {
    tuning_ = tuning;
    tuning_.solverIterations = std::clamp(tuning_.solverIterations, 1, 8);
    tuning_.epsilon = std::max(tuning_.epsilon, 0.0f);
    tuning_.artificialPressure = std::max(tuning_.artificialPressure, 0.0f);
    tuning_.xsphStrength = clampFloat(tuning_.xsphStrength, 0.0f, 1.0f);
    tuning_.wallFriction = clampFloat(tuning_.wallFriction, 0.0f, 1.0f);
    tuning_.maxSpeed = clampFloat(tuning_.maxSpeed, 1.0f, 40.0f);
    tuning_.restDensityScale = clampFloat(tuning_.restDensityScale, 0.80f, 1.05f);
    tuning_.contactIterations = std::clamp(tuning_.contactIterations, 0, 8);
    tuning_.contactDistanceScale = clampFloat(tuning_.contactDistanceScale, 0.0f, 0.95f);
    tuning_.contactRelaxation = clampFloat(tuning_.contactRelaxation, 0.0f, 1.0f);
}

FluidStats FluidSim::stats() const {
    FluidStats s;
    if (particles_.empty()) return s;
    double sumV2 = 0.0;
    double sumX = 0.0;
    double sumY = 0.0;
    double sumDensityRatio = 0.0;
    float maxDensityRatio = 0.0f;
    float minX = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float minY = std::numeric_limits<float>::max();
    float maxY = std::numeric_limits<float>::lowest();
    for (const Particle& p : particles_) {
        const float v2 = p.vel.lengthSquared();
        sumV2 += v2;
        s.maxSpeed = std::max(s.maxSpeed, std::sqrt(v2));
        sumX += p.pos.x;
        sumY += p.pos.y;
        minX = std::min(minX, p.pos.x);
        maxX = std::max(maxX, p.pos.x);
        minY = std::min(minY, p.pos.y);
        maxY = std::max(maxY, p.pos.y);
        const float ratio = p.density / std::max(1.0e-9f, restDensity_);
        sumDensityRatio += ratio;
        maxDensityRatio = std::max(maxDensityRatio, ratio);
        if (!p.pos.finite() || !p.vel.finite()) s.finite = false;
    }
    const float invN = 1.0f / static_cast<float>(particles_.size());
    s.rmsSpeed = static_cast<float>(std::sqrt(sumV2 * invN));
    s.energy = static_cast<float>(0.5 * sumV2);
    s.centerOfMassX = static_cast<float>(sumX * invN);
    s.centerOfMassY = static_cast<float>(sumY * invN);
    s.minX = minX;
    s.maxX = maxX;
    s.minY = minY;
    s.maxY = maxY;
    s.meanDensityRatio = static_cast<float>(sumDensityRatio * invN);
    s.maxDensityRatio = maxDensityRatio;
    s.finite = s.finite && finite_;
    return s;
}

FluidProbe FluidSim::probe(Vec2 position) const {
    FluidProbe result;
    if (particles_.empty() || !position.finite() || restDensity_ <= 0.0f) return result;
    float weightedVelocityX = 0.0f;
    float weightedVelocityY = 0.0f;
    for (const Particle& p : particles_) {
        const Vec2 d = p.pos - position;
        const float r2 = d.lengthSquared();
        if (r2 >= h2_) continue;
        const float w = poly6(r2);
        result.occupancy += w;
        weightedVelocityX += w * p.vel.x;
        weightedVelocityY += w * p.vel.y;
    }
    if (result.occupancy > 0.0f) {
        result.flow = {weightedVelocityX / result.occupancy,
                       weightedVelocityY / result.occupancy};
    }
    result.occupancy /= restDensity_;
    if (!std::isfinite(result.occupancy)) result.occupancy = 0.0f;
    if (!result.flow.finite()) result.flow = {};
    return result;
}

bool FluidSim::healthy() const {
    return finite_ && stats().finite;
}

}  // namespace slosh
