// Behavioural probe for the pixel Naiwas living in the SLOSH tank.
// Build with src/simulation.cpp + src/naiwa.cpp and the other usual sources.
#include "../src/naiwa.hpp"
#include "../src/simulation.hpp"
#include "../src/tank_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace slosh;

namespace {

int g_failures = 0;
constexpr float kDt = 1.0f / 240.0f;
constexpr float kGravity = 9.81f;
constexpr std::uint32_t kSeed = 0x51F15EEDu;

void check(bool condition, const char* what) {
    if (!condition) {
        ++g_failures;
        std::printf("  [FAIL] %s\n", what);
    }
}

float halfHeight(const Naiwa& n) {
    return 0.5f * static_cast<float>(kNaiwaPixelHeight) /
           static_cast<float>(kNaiwaPixelWidth) * n.bodyLength;
}

TankGeometry geometryFor(int columns, int tankRows) {
    return makeTankGeometry(columns, tankRows);
}

FluidSim makeCalmSim(int columns, int tankRows) {
    const TankGeometry geo = geometryFor(columns, tankRows);
    FluidSim sim;
    const int targetN = std::clamp(
        static_cast<int>(std::lround(columns * tankRows * 0.36f)), 700, 1500);
    sim.reset(geo.worldWidth, geo.worldHeight, targetN, 0.52f, kSeed);
    for (int i = 0; i < 300; ++i) sim.step(kDt, {0.0f, -kGravity});
    return sim;
}

Vec2 meanPosition(const NaiwaSchool& school) {
    Vec2 sum{};
    for (const Naiwa& n : school.naiwas()) sum = sum + n.pos;
    const float inv = school.count() > 0 ? 1.0f / static_cast<float>(school.count()) : 0.0f;
    return sum * inv;
}

void spawnAndLimits() {
    std::printf("\n== Spawn, variety and count limits ==\n");
    const FluidSim sim = makeCalmSim(120, 26);
    for (int count : {0, 1, 2, 4, 8}) {
        NaiwaSchool school;
        school.reset(sim, count, 0x1234u + static_cast<std::uint32_t>(count));
        check(school.count() == count, "requested Naiwa count is created");
        check(school.healthy(), "fresh school is finite");
        const NaiwaStats st = school.stats();
        check(st.facingLeft + st.facingRight == count, "every Naiwa has a valid facing");
        if (count == 4) {
            check(st.facingLeft > 0 && st.facingRight > 0,
                  "default group contains both left- and right-facing Naiwas");
        }
        for (const Naiwa& n : school.naiwas()) {
            check(n.pos.finite() && n.vel.finite(), "spawned state is finite");
            check(std::isfinite(n.bobPhase) && std::isfinite(n.wanderPhase), "phases are finite");
            check(n.startle < 1.0e-4f, "spawned Naiwas are calm");
            check(n.facing == -1 || n.facing == 1, "facing is only -1 or +1");
            check(n.bodyLength > 0.26f && n.bodyLength < 0.31f, "sprite width is in range");
            check(n.pos.x > sim.wallInset() && n.pos.x < sim.width() - sim.wallInset(),
                  "spawn is inside the glass horizontally");
            const float hh = halfHeight(n);
            check(n.pos.y - hh > sim.wallInset() - 1.0e-3f &&
                      n.pos.y + hh < sim.height() - sim.wallInset() + 1.0e-3f,
                  "whole pixel footprint is inside the glass vertically");
            check(sim.probe(n.pos).occupancy > 0.55f, "spawn is in real liquid");
        }
        if (count == 4) {
            for (std::size_t i = 0; i < school.naiwas().size(); ++i) {
                for (std::size_t j = i + 1; j < school.naiwas().size(); ++j) {
                    const float dx = school.naiwas()[i].pos.x - school.naiwas()[j].pos.x;
                    const float dy = school.naiwas()[i].pos.y - school.naiwas()[j].pos.y;
                    check(std::sqrt(dx * dx + dy * dy) > 0.20f,
                          "default Naiwas spawn spread out, not stacked");
                }
            }
            std::printf("  120x26 default: count=4, left=%d right=%d, sizes ~%.3f m\n",
                        st.facingLeft, st.facingRight, school.naiwas()[0].bodyLength);
        }
    }
    NaiwaSchool school;
    school.reset(sim, 16, 0xBEEFu);
    check(school.count() == 16 && school.healthy(), "sixteen Naiwas can be requested");
    for (int i = 0; i < 240; ++i) school.step(kDt, sim, {0.0f, -kGravity});
    check(school.healthy(), "large group stays valid for a second");
    school.reset(sim, 17, 0xBEEFu);
    check(school.count() == 16, "count is clamped to 16");
    school.clear();
    check(school.count() == 0 && school.healthy(), "clear removes every Naiwa");
    for (int i = 0; i < 100; ++i) school.step(kDt, sim, {0.0f, -kGravity});
    check(school.count() == 0, "empty school stays empty while stepping");
    school.reset(sim, 1, 0x1u);
    check(school.count() == 1 && school.healthy(), "a single Naiwa is valid");
    school.reset(sim, 0, 0x1u);
    check(school.count() == 0 && school.healthy(), "zero creates a healthy empty school");
}

void deterministicReset() {
    std::printf("\n== Deterministic reset ==\n");
    const FluidSim sim = makeCalmSim(120, 26);
    NaiwaSchool a, b;
    a.reset(sim, 4, 0x5EEDu);
    b.reset(sim, 4, 0x5EEDu);
    float maxDifference = 0.0f;
    for (int i = 0; i < 360; ++i) {
        a.step(kDt, sim, {0.0f, -kGravity});
        b.step(kDt, sim, {0.0f, -kGravity});
    }
    for (int i = 0; i < a.count(); ++i) {
        const Vec2 d = a.naiwas()[i].pos - b.naiwas()[i].pos;
        maxDifference = std::max(maxDifference, d.length());
    }
    std::printf("  max position difference after 1.5 s = %.8f m\n", maxDifference);
    check(a.healthy() && b.healthy(), "both seeded runs are valid");
    check(maxDifference < 1.0e-4f, "same seed produces identical drifting and bobbing");
}

void calmDrift() {
    std::printf("\n== Calm drifting and bobbing (8 s) ==\n");
    FluidSim sim = makeCalmSim(120, 26);
    NaiwaSchool school;
    school.reset(sim, 4, kSeed);
    std::vector<Vec2> start;
    for (const Naiwa& n : school.naiwas()) start.push_back(n.pos);
    std::vector<float> bobStart;
    for (const Naiwa& n : school.naiwas()) bobStart.push_back(n.bobPhase);

    double speedSum = 0.0;
    int samples = 0;
    float peakSpeed = 0.0f;
    float minCenterOccupancy = 1.0f;
    double centerOccupancySum = 0.0;
    double topOccupancySum = 0.0;
    int submerged = 0, deep = 0, total = 0, boundsOk = 0;
    int seenLeft = 0, seenRight = 0;
    bool finite = true;
    float maxBobAdvance = 0.0f;
    const int steps = 8 * 240;
    for (int i = 0; i < steps; ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        school.step(kDt, sim, {0.0f, -kGravity});
        if (!school.healthy()) finite = false;
        const NaiwaStats st = school.stats();
        speedSum += st.meanSpeed;
        ++samples;
        peakSpeed = std::max(peakSpeed, st.maxSpeed);
        if (i % 12 == 0) {
            seenLeft += st.facingLeft > 0 ? 1 : 0;
            seenRight += st.facingRight > 0 ? 1 : 0;
            for (const Naiwa& n : school.naiwas()) {
                const FluidProbe p = sim.probe(n.pos);
                minCenterOccupancy = std::min(minCenterOccupancy, p.occupancy);
                centerOccupancySum += p.occupancy;
                topOccupancySum += sim.probe({n.pos.x, n.pos.y + halfHeight(n)}).occupancy;
                ++total;
                if (p.occupancy > 0.15f) ++submerged;
                if (p.occupancy > 0.75f) ++deep;
                const float marginX = 0.85f * n.bodyLength;
                const float marginY = halfHeight(n);
                if (n.pos.x >= sim.wallInset() + marginX - 1.0e-3f &&
                    n.pos.x <= sim.width() - sim.wallInset() - marginX + 1.0e-3f &&
                    n.pos.y >= sim.wallInset() + marginY - 1.0e-3f &&
                    n.pos.y <= sim.height() - sim.wallInset() - marginY + 1.0e-3f) {
                    ++boundsOk;
                }
            }
        }
    }
    float meanDisplacement = 0.0f, maxDisplacement = 0.0f;
    for (int i = 0; i < school.count(); ++i) {
        const float d = (school.naiwas()[i].pos - start[static_cast<std::size_t>(i)]).length();
        meanDisplacement += d;
        maxDisplacement = std::max(maxDisplacement, d);
    }
    meanDisplacement /= static_cast<float>(school.count());
    for (int i = 0; i < school.count(); ++i) {
        maxBobAdvance = std::max(maxBobAdvance, school.naiwas()[i].bobPhase -
                                                    bobStart[static_cast<std::size_t>(i)]);
    }
    const float meanSpeed = static_cast<float>(speedSum / std::max(1, samples));
    const float centerOccupancy = static_cast<float>(centerOccupancySum / std::max(1, total));
    const float topOccupancy = static_cast<float>(topOccupancySum / std::max(1, total));
    std::printf("  displacement mean=%.3f max=%.3f | speed mean=%.3f peak=%.3f | "
                "occ center=%.3f min=%.3f top=%.3f | submerged=%.3f deep=%.3f\n",
                meanDisplacement, maxDisplacement, meanSpeed, peakSpeed, centerOccupancy,
                minCenterOccupancy, topOccupancy,
                static_cast<double>(submerged) / std::max(1, total),
                static_cast<double>(deep) / std::max(1, total));
    std::printf("  bounds=%d/%d facing seen left=%d right=%d bobAdvance(max)=%.2f\n",
                boundsOk, total, seenLeft, seenRight, maxBobAdvance);
    check(finite && school.healthy(), "school stays finite throughout calm drifting");
    check(meanDisplacement > 0.06f && maxDisplacement > 0.18f, "Naiwas actually drift around");
    check(meanSpeed > 0.03f && meanSpeed < 0.25f, "calm drifting speeds are moderate");
    check(peakSpeed < 1.6f, "calm Naiwas never teleport");
    check(centerOccupancy > 0.90f && minCenterOccupancy > 0.45f,
          "calm Naiwas keep their bodies in liquid");
    check(submerged == total && deep > total * 0.95, "calm drifting stays submerged");
    check(boundsOk == total, "calm Naiwas respect glass clearance");
    check(seenLeft > 0 && seenRight > 0, "both facings occur in the calm group");
    check(maxBobAdvance > 10.0f, "bob phase advances to animate the floating pixel art");
}

void kickCarry() {
    std::printf("\n== Space nudge carries the Naiwas ==\n");
    FluidSim sim = makeCalmSim(120, 26);
    NaiwaSchool school;
    school.reset(sim, 4, kSeed);
    for (int i = 0; i < 72; ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        school.step(kDt, sim, {0.0f, -kGravity});
    }
    const float before = meanPosition(school).x;
    sim.kick({2.0f, 0.25f});
    float peakSchoolSpeed = 0.0f;
    float maxShift = 0.0f;
    int submerged = 0, total = 0;
    for (int i = 0; i < 360; ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        school.step(kDt, sim, {0.0f, -kGravity});
        const NaiwaStats st = school.stats();
        peakSchoolSpeed = std::max(peakSchoolSpeed, st.maxSpeed);
        maxShift = std::max(maxShift, std::fabs(meanPosition(school).x - before));
        if (i % 12 == 0) {
            for (const Naiwa& n : school.naiwas()) {
                ++total;
                if (sim.probe(n.pos).occupancy > 0.05f) ++submerged;
            }
        }
    }
    const float after = meanPosition(school).x;
    std::printf("  COM X %.3f -> %.3f (peak excursion %.3f m) peak speed=%.3f submerged=%.3f\n",
                before, after, maxShift, peakSchoolSpeed, static_cast<double>(submerged) / total);
    check(school.healthy(), "kicked Naiwas remain valid");
    check(maxShift > 0.07f, "current pushes the group sideways");
    check(peakSchoolSpeed > 0.30f, "Naiwas are visibly carried by the current");
    check(submerged > total * 0.90, "kicked Naiwas remain in the water");
}

void resonantShake() {
    std::printf("\n== Resonant shake and recovery ==\n");
    FluidSim sim = makeCalmSim(120, 26);
    NaiwaSchool school;
    school.reset(sim, 4, kSeed);
    float peakStartle = 0.0f, peakSpeed = 0.0f, minOccupancy = 1.0f;
    double occupancySum = 0.0;
    int submerged = 0, deep = 0, total = 0, boundsOk = 0;
    bool finite = true;
    const double duration = 2.6;
    const int steps = static_cast<int>(std::lround(duration * 240.0));
    for (int i = 0; i < steps; ++i) {
        const float t = static_cast<float>(i) * kDt;
        const float env = std::sin(3.14159265f * t / 2.6f);
        const float ax = 26.0f * env * std::sin(2.0f * 3.14159265f * 1.65f * t);
        const Vec2 accel{ax, -kGravity};
        sim.step(kDt, accel);
        school.step(kDt, sim, accel);
        if (!school.healthy()) finite = false;
        const NaiwaStats st = school.stats();
        peakStartle = std::max(peakStartle, st.maxStartle);
        peakSpeed = std::max(peakSpeed, st.maxSpeed);
        if (i % 8 == 0) {
            for (const Naiwa& n : school.naiwas()) {
                const float occ = sim.probe(n.pos).occupancy;
                minOccupancy = std::min(minOccupancy, occ);
                occupancySum += occ;
                ++total;
                if (occ > 0.05f) ++submerged;
                if (occ > 0.75f) ++deep;
                const float marginX = 0.85f * n.bodyLength;
                const float marginY = halfHeight(n);
                if (n.pos.x >= sim.wallInset() + marginX - 2.0e-3f &&
                    n.pos.x <= sim.width() - sim.wallInset() - marginX + 2.0e-3f &&
                    n.pos.y >= sim.wallInset() + marginY - 2.0e-3f &&
                    n.pos.y <= sim.height() - sim.wallInset() - marginY + 2.0e-3f) {
                    ++boundsOk;
                }
            }
        }
    }
    std::printf("  shake: startle=%.2f peak speed=%.2f occ mean=%.3f min=%.3f "
                "submerged=%.3f deep=%.3f bounds=%d/%d\n",
                peakStartle, peakSpeed, occupancySum / std::max(1, total), minOccupancy,
                static_cast<double>(submerged) / std::max(1, total),
                static_cast<double>(deep) / std::max(1, total), boundsOk, total);
    check(finite && school.healthy(), "school stays finite through resonant shake");
    check(peakStartle > 0.45f, "strong water motion startles the Naiwas");
    check(peakSpeed > 0.35f, "current drags the pixel Naiwas visibly");
    check(submerged > total * 0.85, "Naiwas spend essentially all shake samples in water");
    check(deep > total * 0.60, "Naiwas mostly remain in denser water during shake");
    check(boundsOk == total, "glass containment holds throughout shake");

    double recoveryOcc = 0.0;
    int recoveryDeep = 0, recoveryTotal = 0;
    for (int i = 0; i < 600; ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        school.step(kDt, sim, {0.0f, -kGravity});
        if (i % 12 == 0) {
            for (const Naiwa& n : school.naiwas()) {
                const float occ = sim.probe(n.pos).occupancy;
                recoveryOcc += occ;
                ++recoveryTotal;
                if (occ > 0.75f) ++recoveryDeep;
            }
        }
    }
    const NaiwaStats st = school.stats();
    std::printf("  recovery: startle=%.3f mean speed=%.3f occupancy=%.3f deep=%.3f\n",
                st.maxStartle, st.meanSpeed, recoveryOcc / std::max(1, recoveryTotal),
                static_cast<double>(recoveryDeep) / std::max(1, recoveryTotal));
    check(school.healthy(), "recovered school is valid");
    check(st.maxStartle < 0.08f, "startle subsides after the tank is still");
    check(recoveryOcc / std::max(1, recoveryTotal) > 0.90 &&
              recoveryDeep > recoveryTotal * 0.90,
          "Naiwas return to dense water after settling");
    check(st.meanSpeed < 0.25f, "drifting slows back to calm cruising");
}

void violentShake() {
    std::printf("\n== Violent shaking stability ==\n");
    FluidSim sim = makeCalmSim(120, 26);
    NaiwaSchool school;
    school.reset(sim, 4, kSeed);
    float peakSpeed = 0.0f;
    bool finite = true;
    for (int i = 0; i < 216; ++i) {
        const float t = static_cast<float>(i) * kDt;
        const float env = std::sin(3.14159265f * t / 0.9f);
        const float ax = 42.0f * env * std::sin(2.0f * 3.14159265f * 2.2f * t);
        const Vec2 accel{ax, -kGravity + 11.0f * env * std::sin(2.0f * 3.14159265f * 1.7f * t)};
        sim.step(kDt, accel);
        school.step(kDt, sim, accel);
        if (!school.healthy()) finite = false;
        peakSpeed = std::max(peakSpeed, school.stats().maxSpeed);
    }
    std::printf("  peak speed=%.2f\n", peakSpeed);
    check(finite && school.healthy(), "school stays finite through violent shaking");
    check(peakSpeed > 0.30f, "violent water visibly carries the group");
    for (int i = 0; i < 360; ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        school.step(kDt, sim, {0.0f, -kGravity});
    }
    float deep = 0.0f;
    for (const Naiwa& n : school.naiwas()) {
        if (sim.probe(n.pos).occupancy > 0.75f) deep += 1.0f;
    }
    deep /= static_cast<float>(school.count());
    std::printf("  recovery deep fraction=%.3f\n", deep);
    check(school.healthy(), "school remains valid after violence");
    check(deep > 0.70f, "Naiwas find their way back into dense water");
}

}  // namespace

int main() {
    std::printf("=== NAIWA PROBE ===\n");
    spawnAndLimits();
    deterministicReset();
    calmDrift();
    kickCarry();
    resonantShake();
    violentShake();
    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "NAIWA PROBE PASSED" : "NAIWA PROBE FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
