#include "../src/simulation.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using slosh::FluidSim;
using slosh::FluidStats;
using slosh::Vec2;

namespace {

constexpr float kDt = 1.0f / 240.0f;
constexpr float kGravity = 9.81f;
int g_failures = 0;

int ticks(float seconds) { return static_cast<int>(std::lround(seconds / kDt)); }

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("  [FAIL] %s\n", what);
        ++g_failures;
    }
}

void printStats(const char* label, const FluidSim& sim) {
    const FluidStats s = sim.stats();
    std::printf("%-24s t=%5.2f comX=%+.4f rms=%.4f vmax=%.3f dens=%.3f/%.3f\n",
                label, sim.simulationTime(), s.centerOfMassX, s.rmsSpeed, s.maxSpeed,
                s.meanDensityRatio, s.maxDensityRatio);
}

void runPulse() {
    std::printf("\n== Pulse response (1300 particles, 2.0 x 0.966 m) ==\n");
    FluidSim sim;
    sim.reset(2.0f, 0.966f, 1300, 0.52f);
    const float initialCom = sim.stats().centerOfMassX;
    std::printf("particles=%d spacing=%.4f h=%.4f rho0=%.1f fillRatio=%.3f\n",
                sim.particleCount(), sim.spacing(), sim.smoothingRadius(), sim.restDensity(),
                initialCom);

    for (int i = 0; i < ticks(1.0f); ++i) sim.step(kDt, {0.0f, -kGravity});
    printStats("settled 1.0s", sim);
    const FluidStats settled = sim.stats();
    check(settled.finite, "settled state is finite");
    check(std::fabs(settled.centerOfMassX - initialCom) < 0.08f, "settled COM remains near center");
    check(settled.rmsSpeed < 0.35f, "settled rms speed is modest");
    check(settled.minX >= sim.wallInset() - 1e-4f, "left bound");
    check(settled.maxX <= sim.width() - sim.wallInset() + 1e-4f, "right bound");
    check(settled.minY >= sim.wallInset() - 1e-4f, "lower bound");
    check(settled.maxY <= sim.height() - sim.wallInset() + 1e-4f, "upper bound");

    // Effective acceleration of -14 m/s^2 points left, so inertia appears to
    // push the water towards the right wall.
    for (int i = 0; i < ticks(0.15f); ++i) sim.step(kDt, {-14.0f, -kGravity});
    printStats("after 0.15s accel left", sim);
    const FluidStats pushed = sim.stats();
    check(pushed.centerOfMassX < settled.centerOfMassX - 0.035f, "effective leftward acceleration pushes COM left");

    float maxCom = -1e9f;
    float minCom = 1e9f;
    float maxRms = 0.0f;
    for (int i = 0; i < ticks(2.0f); ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        const FluidStats s = sim.stats();
        maxCom = std::max(maxCom, s.centerOfMassX);
        minCom = std::min(minCom, s.centerOfMassX);
        maxRms = std::max(maxRms, s.rmsSpeed);
    }
    printStats("released, +2.0s", sim);
    std::printf("released extremes: minCom=%.4f maxCom=%.4f maxRms=%.3f\n", minCom, maxCom, maxRms);
    check(maxCom > pushed.centerOfMassX + 0.12f, "released liquid overshoots strongly back to the right");
    check(minCom < maxCom - 0.25f, "released liquid also rebounds far to the left");
    check(maxRms > 0.35f, "release produces real kinetic energy");

    for (int i = 0; i < ticks(10.0f); ++i) sim.step(kDt, {0.0f, -kGravity});
    printStats("after 12s total", sim);
    const FluidStats late = sim.stats();
    check(late.finite, "late state finite");
    check(late.rmsSpeed < 0.18f, "liquid eventually calms down");
    check(late.meanDensityRatio > 0.82f && late.meanDensityRatio < 1.25f, "density stays in a healthy range");
}

void runShakeBurst() {
    std::printf("\n== Slow resonant window shake (1.7 Hz, +/- 24 m/s^2, 2.0 s) ==\n");
    FluidSim sim;
    sim.reset(2.0f, 0.966f, 1300, 0.52f);
    for (int i = 0; i < ticks(0.75f); ++i) sim.step(kDt, {0.0f, -kGravity});
    const float startCom = sim.stats().centerOfMassX;
    float peakAbsCom = 0.0f;
    float peakRms = 0.0f;
    float peakDensity = 0.0f;
    const float startY = sim.stats().centerOfMassY;
    float peakRise = 0.0f;
    for (int i = 0; i < ticks(2.0f); ++i) {
        const float t = static_cast<float>(i) * kDt;
        const float envelope = std::sin(3.14159265f * t / 2.0f);
        const float a = 24.0f * envelope * std::sin(2.0f * 3.14159265f * 1.7f * t);
        sim.step(kDt, {a, -kGravity});
        const FluidStats s = sim.stats();
        peakAbsCom = std::max(peakAbsCom, std::fabs(s.centerOfMassX - startCom));
        peakRise = std::max(peakRise, s.centerOfMassY - startY);
        peakRms = std::max(peakRms, s.rmsSpeed);
        peakDensity = std::max(peakDensity, s.maxDensityRatio);
    }
    printStats("end of shake", sim);
    std::printf("shake extremes: peak|dComX|=%.4f peakRiseY=%.4f peakRms=%.3f peakDens=%.3f\n",
                peakAbsCom, peakRise, peakRms, peakDensity);
    check(sim.healthy(), "shaken state finite");
    check(peakAbsCom > 0.12f, "resonant shaking rocks the center of mass");
    check(peakRise > 0.02f, "sloshing waves lift the center of mass");
    check(peakRms > 0.8f, "resonant shaking injects kinetic energy");
    check(peakDensity < 1.8f, "PBF keeps peak compression bounded");
    float postPeak = 0.0f;
    for (int i = 0; i < ticks(3.0f); ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        postPeak = std::max(postPeak, sim.stats().rmsSpeed);
    }
    printStats("3 s after shake", sim);
    check(sim.stats().rmsSpeed < 0.5f, "wave motion decays after the window stops");
}

void runViolent() {
    std::printf("\n== Violent shaking stability (8 Hz, +/- 55 m/s^2, 3 s) ==\n");
    FluidSim sim;
    sim.reset(2.0f, 0.966f, 1300, 0.52f);
    for (int i = 0; i < ticks(0.5f); ++i) sim.step(kDt, {0.0f, -kGravity});
    double totalMs = 0.0;
    int steps = 0;
    float peakDens = 0.0f;
    for (int i = 0; i < ticks(3.0f); ++i) {
        const float t = static_cast<float>(i) * kDt;
        const float ax = 55.0f * std::sin(2.0f * 3.14159265f * 8.0f * t);
        const float ay = 22.0f * std::sin(2.0f * 3.14159265f * 13.0f * t);
        const auto t0 = std::chrono::steady_clock::now();
        sim.step(kDt, {ax, -kGravity + ay});
        totalMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ++steps;
        peakDens = std::max(peakDens, sim.stats().maxDensityRatio);
        if (!sim.healthy()) {
            std::printf("  became unhealthy at step %d\n", i);
            break;
        }
    }
    printStats("end of violent shake", sim);
    std::printf("avg step=%.3f ms, peak density=%.3f\n", totalMs / steps, peakDens);
    check(sim.healthy(), "violently shaken state is finite");
    check(peakDens < 2.2f, "violent shake density remains bounded");
    const FluidStats s = sim.stats();
    check(s.minX >= sim.wallInset() - 0.001f && s.maxX <= sim.width() - sim.wallInset() + 0.001f,
          "X stays inside tank");
    check(s.minY >= sim.wallInset() - 0.001f && s.maxY <= sim.height() - sim.wallInset() + 0.001f,
          "Y stays inside tank");
}

void runViolentRecovery() {
    std::printf("\n== Violent shake recovery (1.35 Hz X, 2 Hz vertical, 2.7 s) ==\n");
    // This is the 120x30 terminal configuration that could collapse into a
    // permanently over-compressed pile before the contact guard existed.
    FluidSim sim;
    sim.reset(2.0f, 0.8275862f, 1114, 0.52f);
    for (int i = 0; i < ticks(0.75f); ++i) sim.step(kDt, {0.0f, -kGravity});
    std::printf("particles=%d spacing=%.4f\n", sim.particleCount(), sim.spacing());

    const float driveDuration = 2.7f;
    const int driveSteps = ticks(driveDuration);
    float peakMeanDensity = 0.0f;
    float peakMaxDensity = 0.0f;
    for (int i = 0; i < driveSteps; ++i) {
        const float t = static_cast<float>(i) * kDt;
        const float envelope = std::min(1.0f, t / 0.18f) *
                               std::min(1.0f, (driveDuration - t) / 0.30f);
        const float ax = 38.0f * envelope * std::sin(2.0f * 3.14159265f * 1.35f * t);
        const float ay = -kGravity +
                         55.0f * envelope * std::sin(2.0f * 3.14159265f * 2.0f * t);
        sim.step(kDt, {ax, ay});
        const FluidStats s = sim.stats();
        peakMeanDensity = std::max(peakMeanDensity, s.meanDensityRatio);
        peakMaxDensity = std::max(peakMaxDensity, s.maxDensityRatio);
    }
    printStats("end of shake", sim);
    std::printf("peak mean/max density=%.3f/%.3f\n", peakMeanDensity, peakMaxDensity);
    check(sim.healthy(), "violently shaken state stays finite");
    check(peakMeanDensity < 1.5f, "mean density stays bounded during the hard shake");

    // Previously particles collapsed onto a handful of wall positions and the
    // density stayed ~200 forever. The liquid must relax and spread back out.
    for (int i = 0; i < ticks(8.0f); ++i) sim.step(kDt, {0.0f, -kGravity});
    printStats("8 s after shake", sim);
    const FluidStats late = sim.stats();
    check(sim.healthy(), "post-shake state stays finite");
    check(late.meanDensityRatio > 0.82f && late.meanDensityRatio < 1.20f,
          "post-shake mean density returns to a healthy range");
    check(late.maxDensityRatio < 2.5f, "post-shake peak compression recovers");
    check(late.rmsSpeed < 0.25f && late.maxSpeed < 1.0f,
          "post-shake motion decays instead of staying stuck");
    check(late.centerOfMassX > 0.65f && late.centerOfMassX < 1.35f &&
              late.centerOfMassY > 0.12f,
          "recovered liquid settles near the centre of the tank");
}

void runDeterminism() {
    std::printf("\n== Determinism ==\n");
    FluidSim a, b;
    a.reset(2.0f, 0.966f, 800, 0.52f, 42);
    b.reset(2.0f, 0.966f, 800, 0.52f, 42);
    for (int i = 0; i < ticks(0.75f); ++i) {
        const float ax = 10.0f * std::sin(static_cast<float>(i) * 0.23f);
        a.step(kDt, {ax, -kGravity});
        b.step(kDt, {ax, -kGravity});
    }
    float maxDifference = 0.0f;
    for (int i = 0; i < a.particleCount(); ++i) {
        maxDifference = std::max(maxDifference, std::fabs(a.particles()[i].pos.x - b.particles()[i].pos.x));
        maxDifference = std::max(maxDifference, std::fabs(a.particles()[i].pos.y - b.particles()[i].pos.y));
    }
    std::printf("max position difference = %.9f\n", maxDifference);
    check(a.particleCount() == b.particleCount(), "same particle count");
    check(maxDifference == 0.0f, "same seed and inputs produce bit-identical state");
}

}  // namespace

int main() {
    runPulse();
    runShakeBurst();
    runViolent();
    runViolentRecovery();
    runDeterminism();
    std::printf("\n%s (%d failures)\n", g_failures == 0 ? "ALL CHECKS PASSED" : "SOME CHECKS FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
