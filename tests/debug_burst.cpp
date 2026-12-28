#include "../src/simulation.hpp"
#include <cmath>
#include <cstdio>

int main() {
    slosh::FluidSim sim;
    sim.reset(2.0f, 0.966f, 1245, 0.52f);
    for (int i = 0; i < 90; ++i) sim.step(1.0f / 120.0f, {0.0f, -9.81f});
    float worst = 0.0f;
    int worstStep = -1;
    for (int i = 0; i < 480; ++i) {
        const float t = static_cast<float>(i) / 120.0f;
        const float env = t < 2.0f ? std::sin(3.14159265f * t / 2.0f) : 0.0f;
        const float ax = 24.0f * env * std::sin(2.0f * 3.14159265f * 1.7f * t);
        sim.step(1.0f / 120.0f, {ax, -9.81f});
        const auto s = sim.stats();
        if (s.maxDensityRatio > worst) { worst = s.maxDensityRatio; worstStep = i; }
        if (s.maxDensityRatio > 1.7f && (i - worstStep < 2 || i % 10 == 0)) {
            std::printf("i=%3d t=%.3f drive=%.2f comX=%.3f rms=%.3f vmax=%.2f dens=%.2f/%.2f x=[%.2f,%.2f] y=[%.2f,%.2f]\n",
                        i, sim.simulationTime(), ax, s.centerOfMassX, s.rmsSpeed, s.maxSpeed,
                        s.meanDensityRatio, s.maxDensityRatio, s.minX, s.maxX, s.minY, s.maxY);
        }
        if (i % 3 == 0 && i <= 120) {
            std::printf("  tick i=%3d t=%.2f drive=%+.2f comX=%.3f rms=%.3f dens=%.2f/%.2f\n",
                        i, sim.simulationTime(), ax, s.centerOfMassX, s.rmsSpeed,
                        s.meanDensityRatio, s.maxDensityRatio);
        }
        if (!sim.healthy() || s.maxDensityRatio > 50.0f) break;
    }
    std::printf("worst density %.2f at step %d\n", worst, worstStep);
}
