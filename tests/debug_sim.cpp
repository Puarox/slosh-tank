#include "../src/simulation.hpp"
#include <cstdio>

int main() {
    slosh::FluidSim sim;
    sim.reset(2.0f, 0.966f, 1300, 0.52f);
    auto dump = [&](const char* label, int step) {
        const auto s = sim.stats();
        const auto& p = sim.particles();
        float dmin = 1e9f, dmax = 0.0f, lmin = 1e9f, lmax = -1e9f;
        for (const auto& q : p) {
            dmin = std::min(dmin, q.density);
            dmax = std::max(dmax, q.density);
            lmin = std::min(lmin, q.lambda);
            lmax = std::max(lmax, q.lambda);
        }
        std::printf("%-8s n=%d step=%3d t=%.4f comX=%.4f comY=%.4f rms=%.3f vmax=%.2f dens(mean/max/min)=%.3f/%.3f/%.3f raw=[%.1f..%.1f] lambda=[%.6f..%.6f] rho0=%.1f\n",
                    label, sim.particleCount(), step, sim.simulationTime(), s.centerOfMassX,
                    s.centerOfMassY, s.rmsSpeed, s.maxSpeed, s.meanDensityRatio,
                    s.maxDensityRatio, dmin / sim.restDensity(), dmin, dmax, lmin, lmax,
                    sim.restDensity());
    };
    dump("reset", -1);
    for (int i = 0; i < 160; ++i) {
        sim.step(1.0f / 120.0f, {0.0f, -9.81f});
        if (i < 8 || i == 15 || i == 31 || i == 63 || i == 119 || i == 159) dump("step", i);
        if (!sim.healthy()) break;
    }
}
