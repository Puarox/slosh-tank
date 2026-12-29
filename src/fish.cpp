#include "fish.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace slosh {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kTankGravity = 9.81f;

float wrapAngle(float angle) {
    while (angle > kPi) angle -= kTwoPi;
    while (angle < -kPi) angle += kTwoPi;
    return angle;
}

// Fractions of bodyLength above and below the centerline. These include fins,
// so both the spawner and the hard wall constraints leave the sprite intact.
void verticalExtents(FishSpecies species, float& top, float& bottom) {
    switch (species) {
        case FishSpecies::Angelfish:
            top = 0.78f;
            bottom = 0.72f;
            break;
        case FishSpecies::NeonTetra:
            top = 0.27f;
            bottom = 0.25f;
            break;
        case FishSpecies::Goldfish:
        case FishSpecies::CalicoGoldfish:
        default:
            top = 0.48f;
            bottom = 0.43f;
            break;
    }
}

}  // namespace

float FishSchool::random01() {
    return static_cast<float>(rng_()) * (1.0f / 4294967296.0f);
}

void FishSchool::clear() {
    fish_.clear();
    finite_ = true;
}

void FishSchool::rebuildSurface(const FluidSim& fluid) {
    const int bins = std::max(8, surfaceBins_);
    surfaceBins_ = bins;
    surface_.assign(static_cast<std::size_t>(bins), 0.0f);
    std::vector<float> tops(static_cast<std::size_t>(bins), 0.0f);
    std::vector<int> counts(static_cast<std::size_t>(bins), 0);
    const float width = std::max(1.0e-4f, fluid.width());
    for (const Particle& p : fluid.particles()) {
        if (!p.pos.finite()) continue;
        const int bin = std::clamp(static_cast<int>(p.pos.x / width * bins), 0, bins - 1);
        tops[static_cast<std::size_t>(bin)] =
            std::max(tops[static_cast<std::size_t>(bin)], p.pos.y);
        ++counts[static_cast<std::size_t>(bin)];
    }
    for (int i = 0; i < bins; ++i) {
        if (counts[static_cast<std::size_t>(i)] >= 2) {
            surface_[static_cast<std::size_t>(i)] = tops[static_cast<std::size_t>(i)];
        }
    }
    // A short horizontal blur removes single-bin spikes from splashes. Dry bins
    // are not allowed to pull the surface down; they simply have no water.
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<float> previous = surface_;
        for (int i = 0; i < bins; ++i) {
            if (previous[static_cast<std::size_t>(i)] <= 0.0f) continue;
            float sum = 0.0f;
            int samples = 0;
            for (int j = std::max(0, i - 1); j <= std::min(bins - 1, i + 1); ++j) {
                const float value = previous[static_cast<std::size_t>(j)];
                if (value <= 0.0f) continue;
                sum += value;
                ++samples;
            }
            if (samples > 0) surface_[static_cast<std::size_t>(i)] = sum / samples;
        }
    }
}

float FishSchool::surfaceAt(float x) const {
    if (surface_.empty() || width_ <= 0.0f) return 0.0f;
    const int bins = static_cast<int>(surface_.size());
    const float f = x / width_ * static_cast<float>(bins) - 0.5f;
    if (f <= 0.0f) return surface_[0];
    if (f >= static_cast<float>(bins - 1)) return surface_.back();
    const int i = static_cast<int>(std::floor(f));
    const float t = f - static_cast<float>(i);
    return surface_[static_cast<std::size_t>(i)] * (1.0f - t) +
           surface_[static_cast<std::size_t>(i + 1)] * t;
}

Vec2 FishSchool::occupancyGradient(const FluidSim& fluid, Vec2 p) const {
    const float eps = std::max(0.022f, fluid.spacing() * 1.35f);
    const float left = fluid.probe({p.x - eps, p.y}).occupancy;
    const float right = fluid.probe({p.x + eps, p.y}).occupancy;
    const float down = fluid.probe({p.x, p.y - eps}).occupancy;
    const float up = fluid.probe({p.x, p.y + eps}).occupancy;
    return {(right - left) / (2.0f * eps), (up - down) / (2.0f * eps)};
}

void FishSchool::reset(const FluidSim& fluid, int count, std::uint32_t seed) {
    fish_.clear();
    finite_ = true;
    width_ = fluid.width();
    height_ = fluid.height();
    rng_.seed(seed);
    rebuildSurface(fluid);
    count = std::clamp(count, 0, 32);
    if (count <= 0 || fluid.particles().empty()) return;

    int goldfishTotal = 1;
    int angelfishTotal = 0;
    int tetraTotal = 0;
    if (count >= 2) {
        goldfishTotal = std::max(1, static_cast<int>(std::lround(count * 0.375f)));
        angelfishTotal = std::max(1, static_cast<int>(std::lround(count * 0.125f)));
        if (goldfishTotal + angelfishTotal > count) {
            angelfishTotal = count - goldfishTotal;
        }
        tetraTotal = std::max(0, count - goldfishTotal - angelfishTotal);
    }
    int calicoTotal = 0;
    if (goldfishTotal >= 4) {
        calicoTotal = std::max(1, goldfishTotal / 4);
    } else if (goldfishTotal >= 2) {
        calicoTotal = 1;
    }
    const int orangeTotal = goldfishTotal - calicoTotal;

    struct Assignment {
        FishSpecies species;
        int variant;
    };
    std::vector<Assignment> assignments;
    assignments.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < orangeTotal; ++i) {
        assignments.push_back({FishSpecies::Goldfish, i % 3});
    }
    for (int i = 0; i < calicoTotal; ++i) {
        assignments.push_back({FishSpecies::CalicoGoldfish, i % 2});
    }
    for (int i = 0; i < angelfishTotal; ++i) {
        assignments.push_back({FishSpecies::Angelfish, i % 2});
    }
    for (int i = 0; i < tetraTotal; ++i) {
        assignments.push_back({FishSpecies::NeonTetra, i});
    }
    int nonTetraTotal = 0;
    for (const Assignment& assignment : assignments) {
        if (assignment.species != FishSpecies::NeonTetra) ++nonTetraTotal;
    }

    const float floorY = fluid.wallInset();
    const float rawTop = fluid.stats().maxY;
    int nonTetraIndex = 0;
    bool tetraAnchorSet = false;
    Vec2 tetraAnchor;
    float tetraHomeAngle = 0.0f;
    fish_.reserve(assignments.size());

    for (const Assignment& assignment : assignments) {
        Fish f;
        f.species = assignment.species;
        f.variant = assignment.variant;
        float topExtent = 0.0f;
        float bottomExtent = 0.0f;
        verticalExtents(f.species, topExtent, bottomExtent);
        float minSpeed = 0.13f, maxSpeed = 0.17f;
        float minDepth = 0.31f, maxDepth = 0.41f;
        switch (f.species) {
            case FishSpecies::Goldfish:
                f.bodyLength = 0.195f + random01() * 0.030f;
                minSpeed = 0.125f;
                maxSpeed = 0.160f;
                minDepth = 0.28f;
                maxDepth = 0.36f;
                f.wanderRate = 0.42f + random01() * 0.26f;
                break;
            case FishSpecies::CalicoGoldfish:
                f.bodyLength = 0.180f + random01() * 0.027f;
                minSpeed = 0.120f;
                maxSpeed = 0.152f;
                minDepth = 0.30f;
                maxDepth = 0.39f;
                f.wanderRate = 0.46f + random01() * 0.25f;
                break;
            case FishSpecies::Angelfish:
                f.bodyLength = 0.170f + random01() * 0.020f;
                minSpeed = 0.095f;
                maxSpeed = 0.125f;
                minDepth = 0.46f;
                maxDepth = 0.54f;
                f.wanderRate = 0.30f + random01() * 0.18f;
                break;
            case FishSpecies::NeonTetra:
                f.bodyLength = 0.112f + random01() * 0.016f;
                minSpeed = 0.145f;
                maxSpeed = 0.185f;
                minDepth = 0.54f;
                maxDepth = 0.66f;
                f.wanderRate = 0.62f + random01() * 0.38f;
                break;
            default:
                break;
        }
        f.cruiseSpeed = minSpeed + (maxSpeed - minSpeed) * random01();
        f.preferredDepth = minDepth + (maxDepth - minDepth) * random01();
        const float length = f.bodyLength;
        const float marginX = 0.84f * length;
        const float hardMinX = fluid.wallInset() + marginX;
        const float hardMaxX = width_ - fluid.wallInset() - marginX;
        const float hardMinY = fluid.wallInset() + bottomExtent * length;
        const float hardMaxY = height_ - fluid.wallInset() - topExtent * length;

        const bool tetra = f.species == FishSpecies::NeonTetra;
        f.wanderPhase = random01() * kTwoPi;
        f.wavePhase = random01() * kTwoPi;
        f.tailAmplitude = 0.10f;
        f.dartCooldown = 2.6f + random01() * 6.5f;
        const float zoneCenter =
            (static_cast<float>(nonTetraIndex) + 0.5f) /
            static_cast<float>(std::max(1, nonTetraTotal));
        const float zoneJitter = 0.56f / static_cast<float>(std::max(1, nonTetraTotal));

        f.pos = {0.5f * width_, std::max(hardMinY, 0.35f * rawTop)};
        bool placed = false;
        for (int attempt = 0; attempt < 96 && !placed; ++attempt) {
            Vec2 candidate;
            if (tetra && tetraAnchorSet) {
                candidate.x = tetraAnchor.x + (random01() - 0.5f) * 0.44f;
                candidate.y = tetraAnchor.y + (random01() - 0.5f) * 0.22f;
            } else if (tetra) {
                // Keep the school's first anchor away from either glass wall
                // so the whole formation can spread without being squeezed.
                const float safeMinX = hardMinX + 0.42f;
                const float safeMaxX = hardMaxX - 0.42f;
                candidate.x = safeMinX + (safeMaxX - safeMinX) * random01();
                const float localTop = std::max(surfaceAt(candidate.x), rawTop * 0.6f);
                const float targetY = floorY + f.preferredDepth * std::max(0.0f, localTop - floorY);
                candidate.y = targetY + (random01() - 0.5f) * 0.10f;
            } else {
                const float fraction = zoneCenter + (random01() - 0.5f) * zoneJitter;
                candidate.x = width_ * fraction;
                const float localTop = std::max(surfaceAt(candidate.x), rawTop * 0.6f);
                const float targetY = floorY + f.preferredDepth * std::max(0.0f, localTop - floorY);
                candidate.y = targetY + (random01() - 0.5f) * 0.11f;
            }
            candidate.x = clampFloat(candidate.x, hardMinX + 0.05f, hardMaxX - 0.05f);
            candidate.y = clampFloat(candidate.y, hardMinY, hardMaxY);
            const float localTop = surfaceAt(candidate.x);
            if (localTop <= floorY + 0.06f) continue;
            if (candidate.y > localTop - (topExtent * length + 0.018f)) continue;
            if (fluid.probe(candidate).occupancy < 0.66f) continue;
            if (fluid.probe({candidate.x, candidate.y + topExtent * length}).occupancy < 0.36f) {
                continue;
            }
            bool crowded = false;
            for (const Fish& other : fish_) {
                const float dx = candidate.x - other.pos.x;
                const float dy = candidate.y - other.pos.y;
                const float spacingScale =
                    (tetra && other.species == FishSpecies::NeonTetra) ? 0.40f : 0.52f;
                const float minimumDistance = spacingScale * (length + other.bodyLength);
                if (dx * dx + dy * dy < minimumDistance * minimumDistance) {
                    crowded = true;
                    break;
                }
            }
            if (crowded) continue;
            f.pos = candidate;
            placed = true;
            if (tetra && !tetraAnchorSet) {
                tetraAnchor = candidate;
                tetraAnchorSet = true;
            }
        }
        if (!placed) {
            // Extremely defensive fallback: sit in the lower middle of the
            // deepest bin. This path is normally never reached after settling.
            f.pos.x = clampFloat(0.5f * width_, hardMinX, hardMaxX);
            const float top = std::max(surfaceAt(f.pos.x), rawTop);
            f.pos.y = clampFloat(floorY + 0.35f * (top - floorY), hardMinY, hardMaxY);
        }
        if (tetra) {
            if (f.variant == 0 || !tetraAnchorSet) {
                const float baseDirection = f.pos.x < width_ * 0.5f ? 0.0f : kPi;
                tetraHomeAngle = wrapAngle(baseDirection + (random01() - 0.5f) * 0.22f);
            }
            f.homeAngle = wrapAngle(tetraHomeAngle + (random01() - 0.5f) * 0.44f);
        } else {
            // Start each fish pointing roughly towards the middle: the first
            // frame is already calm and readable, with no one pinned to glass.
            const float baseDirection = f.pos.x < width_ * 0.5f ? 0.0f : kPi;
            f.homeAngle = wrapAngle(baseDirection + (random01() - 0.5f) * 0.36f);
            ++nonTetraIndex;
        }
        f.angle = f.homeAngle;
        const float initialSpeed = f.cruiseSpeed * (0.35f + random01() * 0.25f);
        f.vel = {std::cos(f.homeAngle) * initialSpeed, std::sin(f.homeAngle) * initialSpeed};
        fish_.push_back(f);
    }
}

void FishSchool::step(float dt, const FluidSim& fluid, Vec2 effectiveAcceleration) {
    if (fish_.empty() || dt <= 0.0f) return;
    dt = std::min(dt, 1.0f / 60.0f);
    if (width_ != fluid.width() || height_ != fluid.height()) {
        width_ = fluid.width();
        height_ = fluid.height();
    }
    rebuildSurface(fluid);
    if (!effectiveAcceleration.finite()) effectiveAcceleration = {};
    // The caller passes gravity plus the fictitious shaking acceleration. Fish
    // are neutrally buoyant, so only the excess (how hard the tank is shaken)
    // is used to decide whether they should become startled.
    const float accelMagnitude =
        (effectiveAcceleration - Vec2{0.0f, -kTankGravity}).length();
    const float wallInset = fluid.wallInset();
    const float tankWidth = fluid.width();
    const float tankHeight = fluid.height();

    struct Steering {
        Vec2 desiredVelocity;
        Vec2 flow;
        float occupancy = 0.0f;
        float swimResponse = 4.0f;
    };
    std::vector<Steering> steering(fish_.size());

    for (std::size_t i = 0; i < fish_.size(); ++i) {
        Fish& f = fish_[i];
        const bool tetra = f.species == FishSpecies::NeonTetra;
        const float length = f.bodyLength;
        float topExtent = 0.0f;
        float bottomExtent = 0.0f;
        verticalExtents(f.species, topExtent, bottomExtent);

        const FluidProbe probe = fluid.probe(f.pos);
        const float flowSpeed = probe.flow.length();
        const float alarm = std::max(
            clampFloat((flowSpeed - 0.26f) / 0.78f, 0.0f, 1.0f),
            clampFloat((accelMagnitude - 3.6f) / 15.0f, 0.0f, 1.0f));
        f.panic = std::max(alarm, f.panic - dt * 0.62f);
        f.dartCooldown -= dt;
        if (f.dartTimer > 0.0f) f.dartTimer = std::max(0.0f, f.dartTimer - dt);
        if (f.dartCooldown <= 0.0f && f.panic < 0.20f) {
            f.dartTimer = 0.24f + random01() * 0.32f;
            f.dartCooldown = 2.8f + random01() * 5.6f;
        }
        f.wanderPhase += dt * f.wanderRate * (1.0f + 0.65f * f.panic);
        if (f.wanderPhase > 100.0f) f.wanderPhase -= kTwoPi;
        const float softMargin = 0.16f + 0.35f * length;
        const float earlyMinX = wallInset + 0.84f * length;
        const float earlyMaxX = tankWidth - wallInset - 0.84f * length;
        // Commit to the turn before reaching the glass. Otherwise a slow fish
        // can keep pushing into a wall while its velocity lags behind steering.
        if (f.pos.x - earlyMinX < softMargin && std::cos(f.homeAngle) < 0.0f) {
            f.homeAngle = wrapAngle(kPi - f.homeAngle);
        } else if (earlyMaxX - f.pos.x < softMargin && std::cos(f.homeAngle) > 0.0f) {
            f.homeAngle = wrapAngle(kPi - f.homeAngle);
        }
        if (f.pos.y - (wallInset + bottomExtent * length) < 0.13f &&
            std::sin(f.homeAngle) < 0.0f) {
            f.homeAngle = wrapAngle(-f.homeAngle);
        }

        const float angleJitter =
            std::sin(f.wanderPhase * 2.17f + 0.71f * static_cast<float>(f.variant) +
                     static_cast<float>(i) * 0.37f);
        const float desiredAngle =
            f.homeAngle + 0.62f * std::sin(f.wanderPhase) + 0.24f * angleJitter;
        Vec2 want{std::cos(desiredAngle), std::sin(desiredAngle)};

        const float localTop = surfaceAt(f.pos.x);
        if (localTop > wallInset + 0.07f) {
            const float targetY =
                wallInset + f.preferredDepth * std::max(0.0f, localTop - wallInset);
            want.y += clampFloat((targetY - f.pos.y) * 2.7f, -0.9f, 0.9f);
        } else {
            const float leftTop = surfaceAt(f.pos.x - 0.16f);
            const float rightTop = surfaceAt(f.pos.x + 0.16f);
            want.x += (rightTop >= leftTop ? 1.8f : -1.8f);
            want.y -= 0.7f;
        }

        const float marginX = 0.84f * length;
        const float hardMinX = wallInset + marginX;
        const float hardMaxX = tankWidth - wallInset - marginX;
        const float hardMinY = wallInset + bottomExtent * length;
        const float hardMaxY = tankHeight - wallInset - topExtent * length;
        const float leftGap = f.pos.x - hardMinX;
        const float rightGap = hardMaxX - f.pos.x;
        if (leftGap < softMargin) {
            want.x += clampFloat((softMargin - leftGap) / softMargin, 0.0f, 1.0f) * 2.8f;
        }
        if (rightGap < softMargin) {
            want.x -= clampFloat((softMargin - rightGap) / softMargin, 0.0f, 1.0f) * 2.8f;
        }
        const float bottomGap = f.pos.y - hardMinY;
        if (bottomGap < softMargin) {
            want.y += clampFloat((softMargin - bottomGap) / softMargin, 0.0f, 1.0f) * 1.7f;
        }

        const float occupancy = probe.occupancy;
        float gradientLength = 0.0f;
        if (occupancy < 0.90f) {
            const Vec2 gradient = occupancyGradient(fluid, f.pos);
            gradientLength = gradient.length();
            if (gradientLength > 1.0e-3f) {
                const float urgency = clampFloat((0.90f - occupancy) / 0.52f, 0.0f, 1.5f);
                want += gradient * (3.2f * urgency / std::max(gradientLength, 0.28f));
            }
        }
        const Vec2 topPoint{f.pos.x, f.pos.y + topExtent * length};
        const float topOccupancy = fluid.probe(topPoint).occupancy;
        if (topOccupancy < 0.43f) {
            const float urgency = clampFloat((0.43f - topOccupancy) / 0.43f, 0.0f, 1.0f);
            want.y -= 0.28f + 1.5f * urgency;
        }

        // Quick darts away from a neighbour's nose keep the school from
        // collapsing into a single sprite during a shake.
        for (std::size_t j = 0; j < fish_.size(); ++j) {
            if (j == i) continue;
            const Fish& other = fish_[j];
            const bool otherTetra = other.species == FishSpecies::NeonTetra;
            Vec2 away = f.pos - other.pos;
            float distance = away.length();
            if (distance < 1.0e-5f) {
                const float a = 1.399f * static_cast<float>(i + 1) +
                                0.913f * static_cast<float>(j + 1);
                away = {std::cos(a), std::sin(a)};
                distance = 1.0f;
            }
            const float separationScale = (tetra && otherTetra) ? 0.42f : 0.58f;
            const float minimumSeparation =
                separationScale * (f.bodyLength + other.bodyLength);
            if (distance < minimumSeparation) {
                const float overlap = (minimumSeparation - distance) / minimumSeparation;
                want += away * (overlap * (tetra ? 1.35f : 1.75f) / distance);
            }
            if (!(tetra && otherTetra)) {
                // Look a little ahead along both fish's paths and veer around
                // an approaching body before the sprites begin to overlap.
                const float lookAhead = tetra ? 0.58f : 0.48f;
                const Vec2 futureOffset =
                    (f.pos + f.vel * lookAhead) - (other.pos + other.vel * lookAhead);
                const float futureDistance = futureOffset.length();
                const float futureRadius =
                    (tetra || otherTetra ? 0.70f : 0.52f) *
                    (f.bodyLength + other.bodyLength);
                if (futureDistance < futureRadius && futureDistance > 0.02f) {
                    const float urgency = (futureRadius - futureDistance) / futureRadius;
                    want += futureOffset *
                            (urgency * (tetra ? 2.2f : 1.35f) / futureDistance);
                }
            }
        }

        Vec2 align{};
        Vec2 cohesion{};
        int schoolmates = 0;
        if (tetra) {
            for (std::size_t j = 0; j < fish_.size(); ++j) {
                if (j == i) continue;
                const Fish& other = fish_[j];
                if (other.species != FishSpecies::NeonTetra) continue;
                const Vec2 offset = other.pos - f.pos;
                const float distance = offset.length();
                if (distance > 0.54f || distance < 1.0e-4f) continue;
                Vec2 otherDirection = other.vel;
                const float otherSpeed = otherDirection.length();
                if (otherSpeed > 0.03f) otherDirection = otherDirection / otherSpeed;
                align += otherDirection;
                cohesion += offset;
                ++schoolmates;
            }
        }
        if (schoolmates > 0) {
            const float inv = 1.0f / static_cast<float>(schoolmates);
            const Vec2 alignment = align * inv;
            const Vec2 center = cohesion * inv;
            const float alignmentLength = alignment.length();
            const float centerLength = center.length();
            if (alignmentLength > 0.05f) {
                want += alignment * (0.56f / alignmentLength);
            }
            if (centerLength > 0.01f) {
                want += center * (0.36f / centerLength);
            }
        }

        // Fish are graceful, mostly horizontal swimmers. Softening the vertical
        // component lets them change depth without turning nose-up every time a
        // schoolmate or the surface clearance pushes them.
        want.y *= 0.86f;
        float wantLength = want.length();
        if (wantLength < 1.0e-4f) {
            want = {std::cos(desiredAngle), std::sin(desiredAngle)};
            wantLength = 1.0f;
        }
        want = want / wantLength;
        const float darting = f.dartTimer > 0.0f ? 1.0f : 0.0f;
        float speed = f.cruiseSpeed *
                      (0.92f + 0.10f * std::sin(f.wanderPhase * 1.7f + 0.4f)) *
                      (1.0f + 0.52f * f.panic + 1.05f * darting);
        if (occupancy < 0.56f) speed *= 1.30f;
        if (tetra) speed *= 1.06f;
        speed = std::min(speed, 1.35f);

        Steering s;
        s.desiredVelocity = want * speed;
        s.flow = probe.flow;
        s.occupancy = occupancy;
        switch (f.species) {
            case FishSpecies::NeonTetra:
                s.swimResponse = 7.0f + 2.0f * darting;
                break;
            case FishSpecies::Angelfish:
                s.swimResponse = 3.7f;
                break;
            case FishSpecies::Goldfish:
            case FishSpecies::CalicoGoldfish:
            default:
                s.swimResponse = 4.4f + 1.2f * darting;
                break;
        }
        if (occupancy < 0.55f || gradientLength > 0.25f) s.swimResponse += 2.0f;
        steering[i] = s;

        // Keep the public data used by the renderer in sync even if the fish is
        // later clamped at a wall in the integration pass.
        if (f.pos.x < hardMinX || f.pos.x > hardMaxX || f.pos.y < hardMinY ||
            f.pos.y > hardMaxY) {
            finite_ = false;
        }
    }

    for (std::size_t i = 0; i < fish_.size(); ++i) {
        Fish& f = fish_[i];
        const Steering& s = steering[i];
        const bool tetra = f.species == FishSpecies::NeonTetra;
        const float length = f.bodyLength;
        float topExtent = 0.0f;
        float bottomExtent = 0.0f;
        verticalExtents(f.species, topExtent, bottomExtent);

        const float activeResponse =
            clampFloat(s.swimResponse * dt, 0.0f, 1.0f);
        f.vel += (s.desiredVelocity - f.vel) * activeResponse;
        const float outside = 1.0f - clampFloat(s.occupancy, 0.0f, 1.0f);
        const float drag = 4.6f + 2.2f * f.panic + 8.0f * outside;
        f.vel += (s.flow - f.vel) * clampFloat(drag * dt, 0.0f, 1.0f);
        const float velocityLength = f.vel.length();
        if (velocityLength > 3.8f) f.vel = f.vel * (3.8f / velocityLength);

        const float marginX = 0.84f * length;
        const float hardMinX = wallInset + marginX;
        const float hardMaxX = tankWidth - wallInset - marginX;
        const float hardMinY = wallInset + bottomExtent * length;
        const float hardMaxY = tankHeight - wallInset - topExtent * length;
        f.pos += f.vel * dt;

        if (f.pos.x < hardMinX) {
            f.pos.x = hardMinX;
            if (f.vel.x < 0.0f) f.vel.x *= -0.22f;
            if (std::cos(f.homeAngle) < 0.0f) f.homeAngle = kPi - f.homeAngle;
        } else if (f.pos.x > hardMaxX) {
            f.pos.x = hardMaxX;
            if (f.vel.x > 0.0f) f.vel.x *= -0.22f;
            if (std::cos(f.homeAngle) > 0.0f) f.homeAngle = kPi - f.homeAngle;
        }
        if (f.pos.y < hardMinY) {
            f.pos.y = hardMinY;
            if (f.vel.y < 0.0f) f.vel.y *= -0.22f;
            if (std::sin(f.homeAngle) < 0.0f) f.homeAngle = -f.homeAngle;
        } else if (f.pos.y > hardMaxY) {
            f.pos.y = hardMaxY;
            if (f.vel.y > 0.0f) f.vel.y *= -0.22f;
            if (std::sin(f.homeAngle) > 0.0f) f.homeAngle = -f.homeAngle;
        }
        f.homeAngle = wrapAngle(f.homeAngle);

        const float speed = f.vel.length();
        if (speed > 0.018f) {
            const float targetAngle = std::atan2(f.vel.y, f.vel.x);
            const float difference = wrapAngle(targetAngle - f.angle);
            f.angle = wrapAngle(f.angle + difference * clampFloat(dt * 11.0f, 0.0f, 1.0f));
        }
        f.wavePhase += dt * (4.4f + 16.5f * speed + 4.5f * f.panic);
        if (f.wavePhase > 1000.0f) f.wavePhase -= kTwoPi;
        f.tailAmplitude = clampFloat(
            0.072f + 0.155f * speed + 0.040f * f.panic + (f.dartTimer > 0.0f ? 0.018f : 0.0f),
            0.072f, 0.255f);

        if (!f.pos.finite() || !f.vel.finite() || !std::isfinite(f.angle) ||
            !std::isfinite(f.wavePhase)) {
            finite_ = false;
            f.vel = {};
            f.pos.x = clampFloat(f.pos.x, hardMinX, hardMaxX);
            f.pos.y = clampFloat(f.pos.y, hardMinY, hardMaxY);
        }
        (void)tetra;
    }
}

FishStats FishSchool::stats() const {
    FishStats s;
    s.count = count();
    if (fish_.empty()) return s;
    float sumSpeed = 0.0f;
    s.minX = std::numeric_limits<float>::max();
    s.maxX = std::numeric_limits<float>::lowest();
    s.minY = std::numeric_limits<float>::max();
    s.maxY = std::numeric_limits<float>::lowest();
    for (const Fish& f : fish_) {
        const float speed = f.vel.length();
        sumSpeed += speed;
        s.maxSpeed = std::max(s.maxSpeed, speed);
        s.minX = std::min(s.minX, f.pos.x);
        s.maxX = std::max(s.maxX, f.pos.x);
        s.minY = std::min(s.minY, f.pos.y);
        s.maxY = std::max(s.maxY, f.pos.y);
        if (!f.pos.finite() || !f.vel.finite() || !std::isfinite(f.angle) ||
            !std::isfinite(f.wavePhase)) {
            s.finite = false;
        }
    }
    s.meanSpeed = sumSpeed / static_cast<float>(fish_.size());
    return s;
}

bool FishSchool::healthy() const {
    return finite_ && stats().finite;
}

}  // namespace slosh
