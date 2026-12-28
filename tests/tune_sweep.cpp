#include "../src/simulation.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace slosh;

static void trial(const char* name, FluidTuning tune, float gravity, int steps,
                  float pulseStart = -1.0f, float pulseEnd = -1.0f, float ax = 0.0f) {
    FluidSim sim;
    sim.setTuning(tune);
    sim.reset(2.0f, 0.966f, 1245, 0.52f);
    float peakRms = 0.0f, peakDens = 0.0f;
    int unhealthyAt = -1;
    for (int i = 0; i < steps; ++i) {
        float accelX = 0.0f;
        if (static_cast<float>(i) / 120.0f >= pulseStart && static_cast<float>(i) / 120.0f < pulseEnd)
            accelX = ax;
        sim.step(1.0f / 120.0f, {accelX, -gravity});
        const FluidStats s = sim.stats();
        peakRms = std::max(peakRms, s.rmsSpeed);
        peakDens = std::max(peakDens, s.maxDensityRatio);
        if (!sim.healthy()) { unhealthyAt = i; break; }
    }
    const FluidStats s = sim.stats();
    std::printf("%-38s it=%d eps=%.4g sc=%.4g xsph=%.3g rhoS=%.3f | t=%.2f comX=%.3f comY=%.3f rms=%.3f peakRms=%.2f vmax=%.2f dens=%.3f/%.3f bad=%d\n",
                name, tune.solverIterations, tune.epsilon, tune.artificialPressure, tune.xsphStrength,
                tune.restDensityScale, sim.simulationTime(), s.centerOfMassX, s.centerOfMassY, s.rmsSpeed,
                peakRms, s.maxSpeed, s.meanDensityRatio, peakDens, unhealthyAt);
}

int main(int argc, char** argv) {
    FluidTuning base;
    if (argc > 1 && std::strcmp(argv[1], "calm") == 0) {
        base.artificialPressure = 0.0f;
        base.xsphStrength = 0.0f;
        for (float eps : {0.0001f, 0.001f, 0.01f, 0.05f, 0.2f, 1.0f, 4.0f}) {
            FluidTuning t = base;
            t.epsilon = eps;
            trial("calm sweep", t, 9.81f, 120);
        }
        for (float scale : {0.85f, 0.90f, 0.94f, 0.97f, 1.0f}) {
            FluidTuning t = base;
            t.epsilon = 0.05f;
            t.restDensityScale = scale;
            trial("density scale", t, 9.81f, 120);
        }
    } else if (argc > 1 && std::strcmp(argv[1], "sc") == 0) {
        base.epsilon = 0.05f;
        for (float sc : {0.0f, 0.00001f, 0.00003f, 0.00006f, 0.0001f, 0.0002f, 0.0004f, 0.0008f}) {
            FluidTuning t = base;
            t.artificialPressure = sc;
            trial("sc sweep calm 3s", t, 9.81f, 360);
        }
    } else if (argc > 1 && std::strcmp(argv[1], "it") == 0) {
        base.epsilon = 0.05f;
        base.artificialPressure = 0.0001f;
        for (int it : {1, 2, 3, 4, 5}) {
            FluidTuning t = base;
            t.solverIterations = it;
            trial("iteration sweep 2s", t, 9.81f, 240);
        }
        for (float xs : {0.0f, 0.003f, 0.01f, 0.02f, 0.04f, 0.08f}) {
            FluidTuning t = base;
            t.xsphStrength = xs;
            trial("xsph sweep", t, 9.81f, 240);
        }
    } else if (argc > 1 && std::strcmp(argv[1], "pulse") == 0) {
        FluidTuning t;
        t.epsilon = argc > 2 ? std::atof(argv[2]) : 0.05f;
        t.artificialPressure = argc > 3 ? std::atof(argv[3]) : 0.0015f;
        t.xsphStrength = argc > 4 ? std::atof(argv[4]) : 0.012f;
        trial("pulse", t, 9.81f, 480, 1.0f, 1.15f, -14.0f);
    } else if (argc > 1 && std::strcmp(argv[1], "burst") == 0) {
        FluidSim sim;
        sim.reset(2.0f, 0.966f, 1245, 0.52f);
        for (int i = 0; i < 90; ++i) sim.step(1.0f / 120.0f, {0.0f, -9.81f});
        const float com0 = sim.stats().centerOfMassX;
        float pcom = 0, prms = 0, pd = 0;
        for (int i = 0; i < 480; ++i) {
            const float t = static_cast<float>(i) / 120.0f;
            const float env = t < 2.0f ? std::sin(3.14159265f * t / 2.0f) : 0.0f;
            // Acceleration is the derivative of a window moving with A*sin(wt):
            // a = -w^2 A sin(wt) => phase chosen to start smoothly at zero.
            const float freq = 1.7f;
            const float ax = 24.0f * env * std::sin(2.0f * 3.14159265f * freq * t);
            sim.step(1.0f / 120.0f, {ax, -9.81f});
            const FluidStats s = sim.stats();
            pcom = std::max(pcom, std::fabs(s.centerOfMassX - com0));
            prms = std::max(prms, s.rmsSpeed);
            pd = std::max(pd, s.maxDensityRatio);
        }
        const FluidStats s = sim.stats();
        std::printf("burst 1.7Hz 24m/s2 2s -> t=%.2f comX=%.3f |dCom|max=%.3f rms=%.3f peakRms=%.3f vmax=%.3f dens=%.3f/%.3f\n",
                    sim.simulationTime(), s.centerOfMassX, pcom, s.rmsSpeed, prms, s.maxSpeed, s.meanDensityRatio, pd);
    } else if (argc > 1 && std::strcmp(argv[1], "robust") == 0) {
        for (int hz : {120, 180, 240, 360}) {
            for (int it : {3, 4}) {
                FluidTuning t;
                t.solverIterations = it;
                const float dt = 1.0f / static_cast<float>(hz);
                FluidSim sim;
                sim.setTuning(t);
                sim.reset(2.0f, 0.966f, 1245, 0.52f);
                for (int i = 0; i < 90; ++i) sim.step(1.0f / 120.0f, {0.0f, -9.81f});
                float pcom = 0, prms = 0, pd = 0;
                int badAt = -1;
                const int total = 480 * hz / 120;
                for (int i = 0; i < total; ++i) {
                    const float tt = static_cast<float>(i) * dt;
                    const float env = (tt >= 0.0f && tt < 2.0f) ? std::sin(3.14159265f * tt / 2.0f) : 0.0f;
                    const float ax = 24.0f * env * std::sin(2.0f * 3.14159265f * 1.7f * tt);
                    sim.step(dt, {ax, -9.81f});
                    const FluidStats s = sim.stats();
                    pcom = std::max(pcom, std::fabs(s.centerOfMassX - 1.0f));
                    prms = std::max(prms, s.rmsSpeed);
                    pd = std::max(pd, s.maxDensityRatio);
                    if ((!sim.healthy() || s.maxDensityRatio > 5.0f) && badAt < 0) { badAt = i; break; }
                }
                std::printf("hz=%3d it=%d -> t=%.2f peakRms=%.2f peakDens=%.2f |dCom|max=%.3f badAt=%d\n",
                            hz, it, sim.simulationTime(), prms, pd, pcom, badAt);
            }
        }
    } else {
        trial("default", base, 9.81f, 120);
        trial("zero scorr", FluidTuning{3, 1e-4f, 0.0f, 0.012f, 0.985f, 18.0f, 0.985f}, 9.81f, 120);
    }
    return 0;
}
