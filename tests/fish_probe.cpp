// Behavioural checks for the fish school layered on the PBF water.
#include "../src/fish.hpp"
#include "../src/simulation.hpp"
#include "../src/tank_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

using namespace slosh;

namespace {

constexpr float kDt = 1.0f / 240.0f;
constexpr float kGravity = 9.81f;
constexpr int kSeed = 0x51F15EED;
int g_failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("  [FAIL] %s\n", what);
        ++g_failures;
    }
}

int ticks(float seconds) { return static_cast<int>(std::lround(seconds / kDt)); }

void settleWater(FluidSim& sim, float seconds) {
    for (int i = 0; i < ticks(seconds); ++i) sim.step(kDt, {0.0f, -kGravity});
}

void stepWorld(FluidSim& sim, FishSchool& fish, Vec2 acceleration) {
    sim.step(kDt, acceleration);
    fish.step(kDt, sim, acceleration);
}

void extents(FishSpecies species, float& top, float& bottom) {
    switch (species) {
        case FishSpecies::Angelfish:
            top = 0.78f;
            bottom = 0.72f;
            break;
        case FishSpecies::NeonTetra:
            top = 0.27f;
            bottom = 0.25f;
            break;
        default:
            top = 0.48f;
            bottom = 0.43f;
            break;
    }
}

struct ProbeSummary {
    float minimumOccupancy = 1.0e9f;
    float meanOccupancy = 0.0f;
    float topOccupancySum = 0.0f;
    float minimumTopOccupancy = 1.0e9f;
    int samples = 0;
    int submerged = 0;
    int aboveHalf = 0;
};

void sampleFish(const FluidSim& sim, const FishSchool& fish, ProbeSummary& summary) {
    for (const Fish& f : fish.fish()) {
        float top = 0.0f, bottom = 0.0f;
        extents(f.species, top, bottom);
        const FluidProbe center = sim.probe(f.pos);
        const FluidProbe crown = sim.probe({f.pos.x, f.pos.y + top * f.bodyLength});
        summary.minimumOccupancy = std::min(summary.minimumOccupancy, center.occupancy);
        summary.meanOccupancy += center.occupancy;
        summary.topOccupancySum += crown.occupancy;
        summary.minimumTopOccupancy = std::min(summary.minimumTopOccupancy, crown.occupancy);
        ++summary.samples;
        if (center.occupancy >= 0.35f) ++summary.submerged;
        if (center.occupancy >= 0.60f) ++summary.aboveHalf;
    }
}

void testProbe() {
    std::printf("\n== SPH probe ==\n");
    FluidSim sim;
    sim.reset(2.0f, 0.9655f, 1245, 0.52f);
    settleWater(sim, 1.2f);
    const FluidProbe deep = sim.probe({1.0f, 0.15f});
    const FluidProbe air = sim.probe({1.0f, 0.85f});
    check(std::fabs(deep.occupancy - 1.0f) < 0.08f, "interior occupancy is near rest density");
    check(air.occupancy < 0.02f, "air occupancy is near zero");
    sim.kick({0.8f, -0.3f});
    const FluidProbe kicked = sim.probe({1.0f, 0.15f});
    check(std::fabs(kicked.flow.x - 0.8f) < 0.16f, "probe flow follows bulk velocity X");
    check(std::fabs(kicked.flow.y + 0.3f) < 0.16f, "probe flow follows bulk velocity Y");
    std::printf("deep occupancy=%.3f air=%.3f kicked flow=(%+.2f,%+.2f)\n", deep.occupancy,
                air.occupancy, kicked.flow.x, kicked.flow.y);
}

void testSpawnAndComposition() {
    std::printf("\n== Spawn and composition ==\n");
    for (int terminalColumns : {72, 120}) {
        const int tankRows = terminalColumns == 72 ? 16 : 26;
        const TankGeometry geo = makeTankGeometry(terminalColumns, tankRows);
        const int particles = static_cast<int>(std::lround(terminalColumns * tankRows * 0.36));
        FluidSim sim;
        sim.reset(geo.worldWidth, geo.worldHeight, particles, 0.52f);
        settleWater(sim, 1.25f);
        FishSchool fish;
        const int count = terminalColumns == 72 ? 5 : 8;
        fish.reset(sim, count, kSeed);
        check(fish.count() == count, "requested school size");
        check(fish.healthy(), "fresh school is finite");
        int counts[4] = {0, 0, 0, 0};
        for (const Fish& f : fish.fish()) {
            ++counts[static_cast<int>(f.species)];
            const FluidProbe p = sim.probe(f.pos);
            check(p.occupancy > 0.60f, "spawn point is well inside water");
            check(f.pos.x > sim.wallInset() && f.pos.x < sim.width() - sim.wallInset(),
                  "spawn X inside glass");
            check(f.pos.y > sim.wallInset() && f.pos.y < sim.height() - sim.wallInset(),
                  "spawn Y inside glass");
            check(std::fabs(f.panic) < 1.0e-4f, "spawned fish are calm");
            check(std::isfinite(f.angle) && f.tailAmplitude > 0.0f, "sprite state is valid");
        }
        std::printf("  %d cols/%d rows: fish=%d species=%d/%d/%d/%d\n", terminalColumns, tankRows,
                    fish.count(), counts[0], counts[1], counts[2], counts[3]);
        check(counts[0] >= 1, "has orange goldfish");
        check(counts[3] >= 2, "has a small tetra school");
        if (terminalColumns == 120) {
            check(counts[1] == 1, "one calico goldfish in the default school");
            check(counts[2] == 1, "one angelfish in the default school");
        }
    }
}

void testCalmSwimming() {
    std::printf("\n== Calm swimming (8 s) ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim sim;
    sim.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settleWater(sim, 1.25f);
    FishSchool fish;
    fish.reset(sim, 8, kSeed);
    std::vector<Vec2> start;
    for (const Fish& f : fish.fish()) start.push_back(f.pos);
    ProbeSummary summary;
    float peakSpeed = 0.0f;
    for (int i = 0; i < ticks(8.0f); ++i) {
        stepWorld(sim, fish, {0.0f, -kGravity});
        peakSpeed = std::max(peakSpeed, fish.stats().maxSpeed);
        if (i % 12 == 0) sampleFish(sim, fish, summary);
        if (!fish.healthy()) {
            check(false, "fish stayed finite during calm swimming");
            break;
        }
    }
    const FishStats stats = fish.stats();
    float meanDisplacement = 0.0f;
    float maxDisplacement = 0.0f;
    for (int i = 0; i < fish.count(); ++i) {
        const float moved = (fish.fish()[static_cast<std::size_t>(i)].pos - start[static_cast<std::size_t>(i)]).length();
        meanDisplacement += moved;
        maxDisplacement = std::max(maxDisplacement, moved);
    }
    meanDisplacement /= static_cast<float>(fish.count());
    const float meanOccupancy = summary.meanOccupancy / static_cast<float>(summary.samples);
    const float submergedFraction = static_cast<float>(summary.submerged) /
                                    static_cast<float>(summary.samples);
    const float deepFraction = static_cast<float>(summary.aboveHalf) /
                               static_cast<float>(summary.samples);
    const float meanTopOccupancy =
        summary.topOccupancySum / static_cast<float>(summary.samples);
    std::printf("  displacement mean=%.3f max=%.3f | speed mean=%.3f peak=%.3f | "
                "occupancy mean=%.3f min=%.3f topMean=%.3f topMin=%.3f submerged=%.3f deep=%.3f\n",
                meanDisplacement, maxDisplacement, stats.meanSpeed, peakSpeed, meanOccupancy,
                summary.minimumOccupancy, meanTopOccupancy, summary.minimumTopOccupancy,
                submergedFraction, deepFraction);
    check(fish.healthy(), "calm school is healthy");
    check(stats.finite, "stats finite");
    check(meanDisplacement > 0.10f && maxDisplacement > 0.25f, "fish actually swim around");
    check(stats.meanSpeed > 0.035f && stats.meanSpeed < 0.30f, "calm swimming speeds are moderate");
    check(peakSpeed < 1.6f, "calm fish do not teleport");
    check(submergedFraction > 0.98f && deepFraction > 0.95f,
          "calm fish stay in dense water at all sampled moments");
    check(meanOccupancy > 0.88f, "calm mean occupancy is high");
    check(meanTopOccupancy > 0.75f, "dorsal fins stay covered on average");
    for (const Fish& f : fish.fish()) {
        const float marginX = 0.84f * f.bodyLength;
        check(f.pos.x >= geo.worldWidth * 0.0f + sim.wallInset() + marginX - 1.0e-3f &&
                  f.pos.x <= sim.width() - sim.wallInset() - marginX + 1.0e-3f,
              "calm fish X inside its wall margin");
    }
}

void testDeterministicReset() {
    std::printf("\n== Deterministic reset ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim a, b;
    a.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    b.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settleWater(a, 1.0f);
    settleWater(b, 1.0f);
    FishSchool fa, fb;
    fa.reset(a, 8, 1234u);
    fb.reset(b, 8, 1234u);
    for (int i = 0; i < ticks(1.5f); ++i) {
        stepWorld(a, fa, {0.0f, -kGravity});
        stepWorld(b, fb, {0.0f, -kGravity});
    }
    float maxDifference = 0.0f;
    for (int i = 0; i < fa.count(); ++i) {
        maxDifference = std::max(maxDifference,
                                 (fa.fish()[static_cast<std::size_t>(i)].pos -
                                  fb.fish()[static_cast<std::size_t>(i)].pos)
                                     .length());
    }
    std::printf("  max position difference after 1.5 s = %.8f m\n", maxDifference);
    check(fa.count() == fb.count() && fa.healthy() && fb.healthy(), "two seeded runs are valid");
    check(maxDifference < 1.0e-4f, "same seed produces the same swim");
}

void testKickCarriesFish() {
    std::printf("\n== Space nudge carries the school ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim sim;
    sim.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settleWater(sim, 1.25f);
    FishSchool fish;
    fish.reset(sim, 8, kSeed);
    for (int i = 0; i < ticks(1.0f); ++i) stepWorld(sim, fish, {0.0f, -kGravity});
    float comXBefore = 0.0f;
    for (const Fish& f : fish.fish()) comXBefore += f.pos.x;
    comXBefore /= static_cast<float>(fish.count());
    ProbeSummary summary;
    sim.kick({2.0f, 0.10f});
    float peakFishSpeed = 0.0f;
    for (int i = 0; i < ticks(0.9f); ++i) {
        stepWorld(sim, fish, {0.0f, -kGravity});
        peakFishSpeed = std::max(peakFishSpeed, fish.stats().maxSpeed);
        if (i % 12 == 0) sampleFish(sim, fish, summary);
    }
    float comXAfter = 0.0f;
    for (const Fish& f : fish.fish()) comXAfter += f.pos.x;
    comXAfter /= static_cast<float>(fish.count());
    const float submerged = static_cast<float>(summary.submerged) /
                            static_cast<float>(summary.samples);
    std::printf("  COM X %.3f -> %.3f (%.3f m) peak fish speed=%.3f submerged=%.3f\n", comXBefore,
                comXAfter, comXAfter - comXBefore, peakFishSpeed, submerged);
    check(fish.healthy(), "kicked fish remain valid");
    check(comXAfter - comXBefore > 0.12f, "nudge pushes the school sideways");
    check(peakFishSpeed > 0.45f, "fish are visibly carried by the current");
    check(submerged > 0.96f, "kicked fish remain in the water");
}

void testResonantShake() {
    std::printf("\n== Resonant shake and recovery ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim sim;
    sim.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settleWater(sim, 1.0f);
    FishSchool fish;
    fish.reset(sim, 8, kSeed);
    for (int i = 0; i < ticks(0.6f); ++i) stepWorld(sim, fish, {0.0f, -kGravity});
    ProbeSummary summary;
    float peakPanic = 0.0f;
    float peakFishSpeed = 0.0f;
    bool boundsOk = true;
    for (int i = 0; i < ticks(2.0f); ++i) {
        const float t = static_cast<float>(i) * kDt;
        const float envelope = std::sin(3.14159265f * t / 2.0f);
        const float a = 24.0f * envelope * std::sin(2.0f * 3.14159265f * 1.7f * t);
        const Vec2 effective{a, -kGravity};
        stepWorld(sim, fish, effective);
        peakFishSpeed = std::max(peakFishSpeed, fish.stats().maxSpeed);
        for (const Fish& f : fish.fish()) {
            peakPanic = std::max(peakPanic, f.panic);
            const float marginX = 0.84f * f.bodyLength;
            if (f.pos.x < sim.wallInset() + marginX - 2.0e-3f ||
                f.pos.x > sim.width() - sim.wallInset() - marginX + 2.0e-3f ||
                f.pos.y < sim.wallInset() || f.pos.y > sim.height() - sim.wallInset()) {
                boundsOk = false;
            }
        }
        if (i % 12 == 0) sampleFish(sim, fish, summary);
        if (!fish.healthy()) {
            check(false, "fish stayed finite through resonant shake");
            break;
        }
    }
    const float meanOccupancy = summary.meanOccupancy / static_cast<float>(summary.samples);
    const float submerged = static_cast<float>(summary.submerged) /
                            static_cast<float>(summary.samples);
    const float deep = static_cast<float>(summary.aboveHalf) /
                       static_cast<float>(summary.samples);
    std::printf("  shake: peak panic=%.2f peak fish speed=%.2f occupancy mean=%.3f min=%.3f "
                "submerged=%.3f deep=%.3f bounds=%s\n",
                peakPanic, peakFishSpeed, meanOccupancy, summary.minimumOccupancy, submerged,
                deep, boundsOk ? "ok" : "BAD");
    check(fish.healthy(), "post-shake school is healthy");
    check(boundsOk, "fish never leave the glass tank");
    check(peakPanic > 0.45f, "strong water motion startles the fish");
    check(peakFishSpeed > 0.45f, "water current drags the fish visibly");
    check(submerged > 0.93f, "fish spend essentially all shake samples in water");
    check(deep > 0.80f, "fish mostly remain in dense water during shake");

    float peakSpeedAfter = 0.0f;
    ProbeSummary recovery;
    for (int i = 0; i < ticks(5.0f); ++i) {
        stepWorld(sim, fish, {0.0f, -kGravity});
        peakSpeedAfter = std::max(peakSpeedAfter, fish.stats().maxSpeed);
        if (i % 12 == 0) sampleFish(sim, fish, recovery);
    }
    float meanPanic = 0.0f;
    for (const Fish& f : fish.fish()) meanPanic += f.panic;
    meanPanic /= static_cast<float>(fish.count());
    const float recoverySubmerged = static_cast<float>(recovery.submerged) /
                                    static_cast<float>(recovery.samples);
    const float recoveryDeep = static_cast<float>(recovery.aboveHalf) /
                               static_cast<float>(recovery.samples);
    std::printf("  recovery: mean panic=%.3f peakspeed=%.3f occupancy=%.3f submerged=%.3f deep=%.3f\n",
                meanPanic, peakSpeedAfter,
                recovery.meanOccupancy / static_cast<float>(recovery.samples), recoverySubmerged,
                recoveryDeep);
    check(fish.healthy(), "recovered school is valid");
    check(meanPanic < 0.08f, "panic subsides after the tank is still");
    check(recoverySubmerged > 0.985f && recoveryDeep > 0.97f,
          "fish return to and stay in dense water after settling");
    check(fish.stats().meanSpeed < 0.25f, "swimming slows back to calm cruising");
}

void testViolentShake() {
    std::printf("\n== Violent shaking stability ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim sim;
    sim.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settleWater(sim, 0.8f);
    FishSchool fish;
    fish.reset(sim, 8, kSeed);
    for (int i = 0; i < ticks(0.4f); ++i) stepWorld(sim, fish, {0.0f, -kGravity});
    ProbeSummary summary;
    float peakSpeed = 0.0f;
    for (int i = 0; i < ticks(2.5f); ++i) {
        const float t = static_cast<float>(i) * kDt;
        const Vec2 effective{55.0f * std::sin(2.0f * 3.14159265f * 8.0f * t),
                             -kGravity + 22.0f * std::sin(2.0f * 3.14159265f * 13.0f * t)};
        stepWorld(sim, fish, effective);
        peakSpeed = std::max(peakSpeed, fish.stats().maxSpeed);
        if (i % 12 == 0) sampleFish(sim, fish, summary);
        if (!fish.healthy()) {
            check(false, "fish stay finite in violent shake");
            break;
        }
    }
    const float meanOccupancy = summary.meanOccupancy / static_cast<float>(summary.samples);
    const float submerged = static_cast<float>(summary.submerged) /
                            static_cast<float>(summary.samples);
    std::printf("  peak fish speed=%.2f occupancy mean=%.3f min=%.3f submerged=%.3f\n", peakSpeed,
                meanOccupancy, summary.minimumOccupancy, submerged);
    check(fish.healthy(), "school survives extreme acceleration");
    check(peakSpeed > 0.60f, "violent water flings the school around");
    check(submerged > 0.80f, "at least four fifths of shake samples stay in liquid");
    for (const Fish& f : fish.fish()) {
        const float marginX = 0.84f * f.bodyLength;
        check(f.pos.x >= sim.wallInset() + marginX - 2.0e-3f &&
                  f.pos.x <= sim.width() - sim.wallInset() - marginX + 2.0e-3f &&
                  f.pos.y >= sim.wallInset() - 1.0e-3f &&
                  f.pos.y <= sim.height() - sim.wallInset() + 1.0e-3f,
              "violently shaken fish stay inside the tank");
    }
    // Let the solver recover and verify the fish find their way back.
    for (int i = 0; i < ticks(4.0f); ++i) stepWorld(sim, fish, {0.0f, -kGravity});
    ProbeSummary recovered;
    for (int i = 0; i < ticks(1.0f); ++i) {
        stepWorld(sim, fish, {0.0f, -kGravity});
        sampleFish(sim, fish, recovered);
    }
    const float recoveredDeep = static_cast<float>(recovered.aboveHalf) /
                                static_cast<float>(recovered.samples);
    std::printf("  recovery deep occupancy fraction=%.3f\n", recoveredDeep);
    check(fish.healthy(), "fish remain valid after violence");
    check(recoveredDeep > 0.90f, "fish swim back into dense water after violence");
}

void testLimits() {
    std::printf("\n== Count limits and empty tanks ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim sim;
    sim.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settleWater(sim, 1.0f);
    FishSchool fish;
    fish.reset(sim, 0, kSeed);
    check(fish.count() == 0 && fish.healthy(), "zero fish creates a healthy empty school");
    for (int i = 0; i < 100; ++i) fish.step(kDt, sim, {0.0f, -kGravity});
    check(fish.count() == 0, "empty school stays empty while stepping");
    fish.reset(sim, 1, kSeed);
    check(fish.count() == 1 && fish.fish()[0].species == FishSpecies::Goldfish,
          "one fish is an orange goldfish");
    fish.reset(sim, 24, kSeed);
    check(fish.count() == 24 && fish.healthy(), "24 fish can be spawned");
    for (int i = 0; i < 240; ++i) stepWorld(sim, fish, {0.0f, -kGravity});
    check(fish.healthy(), "large school stays valid for a second");
    fish.reset(sim, 99, kSeed);
    check(fish.count() == 32, "count is clamped to 32");
    fish.clear();
    check(fish.count() == 0 && fish.healthy(), "clear removes all fish");
}

}  // namespace

int main() {
    testProbe();
    testSpawnAndComposition();
    testCalmSwimming();
    testDeterministicReset();
    testKickCarriesFish();
    testResonantShake();
    testViolentShake();
    testLimits();
    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "FISH PROBE PASSED" : "FISH PROBE FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
