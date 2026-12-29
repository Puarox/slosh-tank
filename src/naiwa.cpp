#include "naiwa.hpp"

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

// Half the height of the 18x22 sprite, expressed in sprite-widths. The art
// fills its bounding box from top to bottom, so the same clearance applies
// above and below the Naiwa's centre.
void verticalExtents(float& top, float& bottom) {
    top = 0.5f * static_cast<float>(kNaiwaPixelHeight) /
          static_cast<float>(kNaiwaPixelWidth);
    bottom = top;
}

}  // namespace

float NaiwaSchool::random01() {
    return static_cast<float>(rng_()) * (1.0f / 4294967296.0f);
}

void NaiwaSchool::clear() {
    naiwas_.clear();
    finite_ = true;
}

void NaiwaSchool::rebuildSurface(const FluidSim& fluid) {
    const int bins = std::max(8, surfaceBins_);
    surfaceBins_ = bins;
    surface_.assign(static_cast<std::size_t>(bins), 0.0f);
    std::vector<float> tops(static_cast<std::size_t>(bins), 0.0f);
    std::vector<int> counts(static_cast<std::size_t>(bins), 0);
    const float width = std::max(1.0e-4f, fluid.width());
    for (const Particle& p : fluid.particles()) {
        if (!p.pos.finite()) continue;
        const int bin = std::clamp(static_cast<int>(p.pos.x / width * bins), 0, bins - 1);
        const std::size_t slot = static_cast<std::size_t>(bin);
        tops[slot] = std::max(tops[slot], p.pos.y);
        ++counts[slot];
    }
    for (int i = 0; i < bins; ++i) {
        const std::size_t slot = static_cast<std::size_t>(i);
        if (counts[slot] >= 2) surface_[slot] = tops[slot];
    }
    // A short horizontal blur removes single-bin spikes from splashes. Dry bins
    // are not allowed to pull the surface down; they simply have no water.
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<float> previous = surface_;
        for (int i = 0; i < bins; ++i) {
            const std::size_t slot = static_cast<std::size_t>(i);
            if (previous[slot] <= 0.0f) continue;
            float sum = 0.0f;
            int samples = 0;
            for (int j = std::max(0, i - 1); j <= std::min(bins - 1, i + 1); ++j) {
                const float value = previous[static_cast<std::size_t>(j)];
                if (value <= 0.0f) continue;
                sum += value;
                ++samples;
            }
            if (samples > 0) surface_[slot] = sum / static_cast<float>(samples);
        }
    }
}

float NaiwaSchool::surfaceAt(float x) const {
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

Vec2 NaiwaSchool::occupancyGradient(const FluidSim& fluid, Vec2 p) const {
    const float eps = std::max(0.022f, fluid.spacing() * 1.35f);
    const float left = fluid.probe({p.x - eps, p.y}).occupancy;
    const float right = fluid.probe({p.x + eps, p.y}).occupancy;
    const float down = fluid.probe({p.x, p.y - eps}).occupancy;
    const float up = fluid.probe({p.x, p.y + eps}).occupancy;
    return {(right - left) / (2.0f * eps), (up - down) / (2.0f * eps)};
}

void NaiwaSchool::reset(const FluidSim& fluid, int count, std::uint32_t seed) {
    naiwas_.clear();
    finite_ = true;
    width_ = fluid.width();
    height_ = fluid.height();
    rng_.seed(seed);
    rebuildSurface(fluid);
    count = std::clamp(count, 0, 16);
    if (count <= 0 || fluid.particles().empty()) return;

    const float floorY = fluid.wallInset();
    const float rawTop = fluid.stats().maxY;
    naiwas_.reserve(static_cast<std::size_t>(count));

    for (int i = 0; i < count; ++i) {
        Naiwa n;
        // Different Naiwas are a little plumper or slimmer. The size is tied to
        // the sprite's world-space width so the pixel footprint stays round.
        n.bodyLength = 0.276f + random01() * 0.028f;
        n.cruiseSpeed = 0.068f + random01() * 0.036f;
        n.preferredDepth = 0.28f + random01() * 0.40f;
        n.wanderRate = 0.32f + random01() * 0.22f;
        n.wanderPhase = random01() * kTwoPi;
        n.bobPhase = random01() * kTwoPi;
        n.burstCooldown = 3.2f + random01() * 6.5f;
        float topExtent = 0.0f;
        float bottomExtent = 0.0f;
        verticalExtents(topExtent, bottomExtent);
        const float length = n.bodyLength;
        const float marginX = 0.85f * length;
        const float hardMinX = fluid.wallInset() + marginX;
        const float hardMaxX = width_ - fluid.wallInset() - marginX;
        const float hardMinY = fluid.wallInset() + bottomExtent * length;
        const float hardMaxY = height_ - fluid.wallInset() - topExtent * length;

        n.pos = {0.5f * width_, std::max(hardMinY, 0.45f * rawTop)};
        bool placed = false;
        const float zoneJitter = 0.46f / static_cast<float>(count);
        for (int attempt = 0; attempt < 128 && !placed; ++attempt) {
            // Spread the group across the whole water column, not only its
            // centre: each Naiwa owns a loose vertical slice of the tank.
            const float zoneCenter = (static_cast<float>(i) + 0.5f) /
                                     static_cast<float>(count);
            const float fraction =
                clampFloat(zoneCenter + (random01() - 0.5f) * zoneJitter, 0.0f, 1.0f);
            Vec2 candidate;
            candidate.x = hardMinX + 0.035f + fraction *
                                              (hardMaxX - hardMinX - 0.070f);
            const float localTop = std::max(surfaceAt(candidate.x), rawTop * 0.6f);
            // Prefer a height where the *whole* 18x22 sprite fits between the
            // floor and free surface; preferredDepth chooses within that
            // remaining vertical room.
            const float bottomCenter = floorY + bottomExtent * length;
            const float topCenter = localTop - topExtent * length;
            const float room = topCenter - bottomCenter;
            if (room <= 0.010f) continue;
            const float targetY = bottomCenter + n.preferredDepth * room;
            candidate.y = targetY + (random01() - 0.5f) * std::min(0.06f, room * 0.45f);
            candidate.x = clampFloat(candidate.x, hardMinX + 0.03f, hardMaxX - 0.03f);
            candidate.y = clampFloat(candidate.y, bottomCenter + 0.002f, topCenter - 0.003f);
            const float top = surfaceAt(candidate.x);
            if (top <= floorY + 0.08f) continue;
            if (candidate.y > top - (topExtent * length + 0.004f)) continue;
            if (fluid.probe(candidate).occupancy < 0.66f) continue;
            if (fluid.probe({candidate.x, candidate.y + topExtent * length * 0.82f})
                    .occupancy < 0.36f) {
                continue;
            }
            bool crowded = false;
            for (const Naiwa& other : naiwas_) {
                const float dx = candidate.x - other.pos.x;
                const float dy = candidate.y - other.pos.y;
                const float minimumDistance = 0.50f * (length + other.bodyLength);
                if (dx * dx + dy * dy < minimumDistance * minimumDistance) {
                    crowded = true;
                    break;
                }
            }
            if (crowded) continue;
            n.pos = candidate;
            placed = true;
        }
        if (!placed) {
            // Defensive fallback: sit in the lower middle of the deepest bin.
            // This is only expected when the caller asks for an absurdly
            // crowded tank well above the normal default count.
            n.pos.x = clampFloat(0.5f * width_, hardMinX, hardMaxX);
            const float top = std::max(surfaceAt(n.pos.x), rawTop);
            const float bottomCenter = floorY + bottomExtent * length;
            const float topCenter = std::max(bottomCenter, top - topExtent * length);
            n.pos.y = clampFloat(bottomCenter + 0.5f * (topCenter - bottomCenter),
                                 hardMinY, hardMaxY);
        }
        // Start facing roughly toward the middle of the tank. The left-facing
        // master art is mirrored by the renderer when moving right.
        const float baseDirection = n.pos.x < width_ * 0.5f ? 0.0f : kPi;
        n.homeAngle = wrapAngle(baseDirection + (random01() - 0.5f) * 0.34f);
        n.facing = std::cos(n.homeAngle) >= 0.0f ? 1 : -1;
        const float initialSpeed = n.cruiseSpeed * (0.35f + random01() * 0.25f);
        n.vel = {std::cos(n.homeAngle) * initialSpeed, std::sin(n.homeAngle) * initialSpeed};
        naiwas_.push_back(n);
    }
}

void NaiwaSchool::step(float dt, const FluidSim& fluid, Vec2 effectiveAcceleration) {
    if (naiwas_.empty() || dt <= 0.0f) return;
    dt = std::min(dt, 1.0f / 60.0f);
    if (width_ != fluid.width() || height_ != fluid.height()) {
        width_ = fluid.width();
        height_ = fluid.height();
    }
    rebuildSurface(fluid);
    if (!effectiveAcceleration.finite()) effectiveAcceleration = {};
    // The caller passes gravity plus the fictitious shaking acceleration.
    // Naiwas are neutrally buoyant, so only the excess (how hard the tank is
    // shaken) makes them startle.
    const float accelMagnitude =
        (effectiveAcceleration - Vec2{0.0f, -kTankGravity}).length();
    const float wallInset = fluid.wallInset();
    const float tankWidth = fluid.width();
    const float tankHeight = fluid.height();

    struct Steering {
        Vec2 desiredVelocity;
        Vec2 flow;
        float occupancy = 0.0f;
        float swimResponse = 3.8f;
    };
    std::vector<Steering> steering(naiwas_.size());

    for (std::size_t i = 0; i < naiwas_.size(); ++i) {
        Naiwa& n = naiwas_[i];
        const float length = n.bodyLength;
        float topExtent = 0.0f;
        float bottomExtent = 0.0f;
        verticalExtents(topExtent, bottomExtent);

        const FluidProbe probe = fluid.probe(n.pos);
        const float flowSpeed = probe.flow.length();
        const float alarm = std::max(
            clampFloat((flowSpeed - 0.26f) / 0.78f, 0.0f, 1.0f),
            clampFloat((accelMagnitude - 3.6f) / 15.0f, 0.0f, 1.0f));
        n.startle = std::max(alarm, n.startle - dt * 0.56f);
        n.burstCooldown -= dt;
        if (n.burstTimer > 0.0f) n.burstTimer = std::max(0.0f, n.burstTimer - dt);
        if (n.burstCooldown <= 0.0f && n.startle < 0.20f) {
            // A short, happy little scoot every few seconds.
            n.burstTimer = 0.28f + random01() * 0.30f;
            n.burstCooldown = 3.4f + random01() * 6.8f;
        }
        n.wanderPhase += dt * n.wanderRate * (1.0f + 0.55f * n.startle);
        if (n.wanderPhase > 100.0f) n.wanderPhase -= kTwoPi;

        const float softMargin = 0.15f + 0.34f * length;
        const float marginX = 0.85f * length;
        const float earlyMinX = wallInset + marginX;
        const float earlyMaxX = tankWidth - wallInset - marginX;
        // Commit to the turn before reaching the glass. Otherwise a slow
        // drifting Naiwa can keep nudging a wall while its velocity lags.
        if (n.pos.x - earlyMinX < softMargin && std::cos(n.homeAngle) < 0.0f) {
            n.homeAngle = wrapAngle(kPi - n.homeAngle);
        } else if (earlyMaxX - n.pos.x < softMargin && std::cos(n.homeAngle) > 0.0f) {
            n.homeAngle = wrapAngle(kPi - n.homeAngle);
        }
        if (n.pos.y - (wallInset + bottomExtent * length) < 0.13f &&
            std::sin(n.homeAngle) < 0.0f) {
            n.homeAngle = wrapAngle(-n.homeAngle);
        }

        const float angleJitter =
            std::sin(n.wanderPhase * 2.17f + 0.71f +
                     static_cast<float>(i) * 0.61f);
        const float desiredAngle =
            n.homeAngle + 0.56f * std::sin(n.wanderPhase) + 0.22f * angleJitter;
        Vec2 want{std::cos(desiredAngle), std::sin(desiredAngle)};

        const float localTop = surfaceAt(n.pos.x);
        if (localTop > wallInset + 0.07f) {
            const float bottomCenter = wallInset + bottomExtent * length;
            const float topCenter = localTop - topExtent * length;
            const float targetY =
                bottomCenter + n.preferredDepth * std::max(0.0f, topCenter - bottomCenter);
            want.y += clampFloat((targetY - n.pos.y) * 2.7f, -0.9f, 0.9f);
        } else {
            const float leftTop = surfaceAt(n.pos.x - 0.16f);
            const float rightTop = surfaceAt(n.pos.x + 0.16f);
            want.x += (rightTop >= leftTop ? 1.8f : -1.8f);
            want.y -= 0.7f;
        }

        const float hardMinX = wallInset + marginX;
        const float hardMaxX = tankWidth - wallInset - marginX;
        const float hardMinY = wallInset + bottomExtent * length;
        const float hardMaxY = tankHeight - wallInset - topExtent * length;
        const float leftGap = n.pos.x - hardMinX;
        const float rightGap = hardMaxX - n.pos.x;
        if (leftGap < softMargin) {
            want.x += clampFloat((softMargin - leftGap) / softMargin, 0.0f, 1.0f) * 2.8f;
        }
        if (rightGap < softMargin) {
            want.x -= clampFloat((softMargin - rightGap) / softMargin, 0.0f, 1.0f) * 2.8f;
        }
        const float bottomGap = n.pos.y - hardMinY;
        if (bottomGap < softMargin) {
            want.y += clampFloat((softMargin - bottomGap) / softMargin, 0.0f, 1.0f) * 1.7f;
        }

        const float occupancy = probe.occupancy;
        float gradientLength = 0.0f;
        if (occupancy < 0.90f) {
            const Vec2 gradient = occupancyGradient(fluid, n.pos);
            gradientLength = gradient.length();
            if (gradientLength > 1.0e-3f) {
                const float urgency = clampFloat((0.90f - occupancy) / 0.52f, 0.0f, 1.5f);
                want += gradient * (3.2f * urgency / std::max(gradientLength, 0.28f));
            }
        }
        const float topOccupancy = fluid.probe({n.pos.x, n.pos.y + topExtent * length}).occupancy;
        if (topOccupancy < 0.43f) {
            const float urgency = clampFloat((0.43f - topOccupancy) / 0.43f, 0.0f, 1.0f);
            want.y -= 0.28f + 1.5f * urgency;
        }

        // Give one another elbow room: chubby little Naiwas should not stack
        // into one blob during a shake.
        for (std::size_t j = 0; j < naiwas_.size(); ++j) {
            if (j == i) continue;
            const Naiwa& other = naiwas_[j];
            Vec2 away = n.pos - other.pos;
            float distance = away.length();
            if (distance < 1.0e-5f) {
                const float a = 1.399f * static_cast<float>(i + 1) +
                                0.913f * static_cast<float>(j + 1);
                away = {std::cos(a), std::sin(a)};
                distance = 1.0f;
            }
            const float minimumSeparation = 0.47f * (length + other.bodyLength);
            if (distance < minimumSeparation) {
                const float overlap = (minimumSeparation - distance) / minimumSeparation;
                want += away * (overlap * 1.65f / distance);
            }
            // Look a little ahead along both paths and veer around an
            // approaching round tummy before sprites overlap.
            constexpr float lookAhead = 0.48f;
            const Vec2 futureOffset =
                (n.pos + n.vel * lookAhead) - (other.pos + other.vel * lookAhead);
            const float futureDistance = futureOffset.length();
            const float futureRadius = 0.48f * (length + other.bodyLength);
            if (futureDistance < futureRadius && futureDistance > 0.02f) {
                const float urgency = (futureRadius - futureDistance) / futureRadius;
                want += futureOffset * (urgency * 1.25f / futureDistance);
            }
        }

        // Mostly upright, gentle drifters. Softening the vertical steering
        // keeps them from bobbing nose-up whenever they change depth.
        want.y *= 0.84f;
        float wantLength = want.length();
        if (wantLength < 1.0e-4f) {
            want = {std::cos(desiredAngle), std::sin(desiredAngle)};
            wantLength = 1.0f;
        }
        want = want / wantLength;
        const float bursting = n.burstTimer > 0.0f ? 1.0f : 0.0f;
        float speed = n.cruiseSpeed *
                      (0.94f + 0.10f * std::sin(n.wanderPhase * 1.7f + 0.4f)) *
                      (1.0f + 0.55f * n.startle + 1.00f * bursting);
        if (occupancy < 0.56f) speed *= 1.25f;
        speed = std::min(speed, 0.90f);

        Steering s;
        s.desiredVelocity = want * speed;
        s.flow = probe.flow;
        s.occupancy = occupancy;
        s.swimResponse = 3.8f + 1.0f * bursting;
        if (occupancy < 0.55f || gradientLength > 0.25f) s.swimResponse += 1.8f;
        steering[i] = s;

        if (n.pos.x < hardMinX || n.pos.x > hardMaxX || n.pos.y < hardMinY ||
            n.pos.y > hardMaxY) {
            finite_ = false;
        }
    }

    for (std::size_t i = 0; i < naiwas_.size(); ++i) {
        Naiwa& n = naiwas_[i];
        const Steering& s = steering[i];
        const float length = n.bodyLength;
        float topExtent = 0.0f;
        float bottomExtent = 0.0f;
        verticalExtents(topExtent, bottomExtent);

        const float activeResponse = clampFloat(s.swimResponse * dt, 0.0f, 1.0f);
        n.vel += (s.desiredVelocity - n.vel) * activeResponse;
        const float outside = 1.0f - clampFloat(s.occupancy, 0.0f, 1.0f);
        const float drag = 4.6f + 2.2f * n.startle + 8.0f * outside;
        n.vel += (s.flow - n.vel) * clampFloat(drag * dt, 0.0f, 1.0f);
        const float velocityLength = n.vel.length();
        if (velocityLength > 3.8f) n.vel = n.vel * (3.8f / velocityLength);

        const float marginX = 0.85f * length;
        const float hardMinX = wallInset + marginX;
        const float hardMaxX = tankWidth - wallInset - marginX;
        const float hardMinY = wallInset + bottomExtent * length;
        const float hardMaxY = tankHeight - wallInset - topExtent * length;
        n.pos += n.vel * dt;

        if (n.pos.x < hardMinX) {
            n.pos.x = hardMinX;
            if (n.vel.x < 0.0f) n.vel.x *= -0.22f;
            if (std::cos(n.homeAngle) < 0.0f) n.homeAngle = kPi - n.homeAngle;
        } else if (n.pos.x > hardMaxX) {
            n.pos.x = hardMaxX;
            if (n.vel.x > 0.0f) n.vel.x *= -0.22f;
            if (std::cos(n.homeAngle) > 0.0f) n.homeAngle = kPi - n.homeAngle;
        }
        if (n.pos.y < hardMinY) {
            n.pos.y = hardMinY;
            if (n.vel.y < 0.0f) n.vel.y *= -0.22f;
            if (std::sin(n.homeAngle) < 0.0f) n.homeAngle = -n.homeAngle;
        } else if (n.pos.y > hardMaxY) {
            n.pos.y = hardMaxY;
            if (n.vel.y > 0.0f) n.vel.y *= -0.22f;
            if (std::sin(n.homeAngle) > 0.0f) n.homeAngle = -n.homeAngle;
        }
        n.homeAngle = wrapAngle(n.homeAngle);

        const float speed = n.vel.length();
        // The upright sprite mirrors horizontally when it really commits to a
        // new direction; a small dead band avoids flickering when hovering.
        if (n.vel.x > 0.022f) n.facing = 1;
        else if (n.vel.x < -0.022f) n.facing = -1;
        // Slow, chubby floating bob: one whole pixel up and down in the art.
        n.bobPhase += dt * (2.5f + 7.0f * speed + 2.5f * n.startle);
        if (n.bobPhase > 1000.0f) n.bobPhase -= kTwoPi;

        if (!n.pos.finite() || !n.vel.finite() || !std::isfinite(n.bobPhase)) {
            finite_ = false;
            n.vel = {};
            n.pos.x = clampFloat(n.pos.x, hardMinX, hardMaxX);
            n.pos.y = clampFloat(n.pos.y, hardMinY, hardMaxY);
        }
    }
}

NaiwaStats NaiwaSchool::stats() const {
    NaiwaStats s;
    s.count = count();
    if (naiwas_.empty()) return s;
    float sumSpeed = 0.0f;
    s.minX = std::numeric_limits<float>::max();
    s.maxX = std::numeric_limits<float>::lowest();
    s.minY = std::numeric_limits<float>::max();
    s.maxY = std::numeric_limits<float>::lowest();
    for (const Naiwa& n : naiwas_) {
        const float speed = n.vel.length();
        sumSpeed += speed;
        s.maxSpeed = std::max(s.maxSpeed, speed);
        s.maxStartle = std::max(s.maxStartle, n.startle);
        s.minX = std::min(s.minX, n.pos.x);
        s.maxX = std::max(s.maxX, n.pos.x);
        s.minY = std::min(s.minY, n.pos.y);
        s.maxY = std::max(s.maxY, n.pos.y);
        if (n.facing >= 0) ++s.facingRight;
        else ++s.facingLeft;
        if (!n.pos.finite() || !n.vel.finite() || !std::isfinite(n.bobPhase)) {
            s.finite = false;
        }
    }
    s.meanSpeed = sumSpeed / static_cast<float>(naiwas_.size());
    return s;
}

bool NaiwaSchool::healthy() const {
    return finite_ && stats().finite;
}

}  // namespace slosh
