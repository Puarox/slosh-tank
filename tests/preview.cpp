// Offline art-direction helper: render a tank frame (without terminal HUD) to
// binary PPM so the half-block colours can be inspected at native resolution.
// Build: see the command in README "Development" or run tools/build.ps1.
#include "../src/naiwa.hpp"
#include "../src/simulation.hpp"
#include "../src/tank_renderer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace slosh;

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: preview out.ppm cols tankRows scenario [seconds] [naiwaCount]\n");
        return 2;
    }
    const char* path = argv[1];
    const int cols = std::atoi(argv[2]);
    const int rows = std::atoi(argv[3]);
    const std::string scenario = argv[4];
    const float seconds = argc > 5 ? static_cast<float>(std::atof(argv[5])) : 0.45f;
    const int autoNaiwa = std::clamp(static_cast<int>(std::lround(cols / 30.0)), 3, 8);
    const int naiwaCount = argc > 6 ? std::clamp(std::atoi(argv[6]), 0, 16) : autoNaiwa;
    if (cols < 40 || rows < 8) return 2;

    const TankGeometry geo = makeTankGeometry(cols, rows);
    FluidSim sim;
    const int targetN = std::clamp(static_cast<int>(std::lround(cols * rows * 0.36f)), 700, 1500);
    sim.reset(geo.worldWidth, geo.worldHeight, targetN, 0.52f);
    const float dt = 1.0f / 240.0f;
    auto advanceSim = [&](float secs, float ax, float ay = 0.0f) {
        const int count = static_cast<int>(std::lround(secs * 240.0f));
        for (int i = 0; i < count; ++i) sim.step(dt, {ax, -9.81f + ay});
    };
    advanceSim(1.25f, 0.0f);
    NaiwaSchool naiwas;
    naiwas.reset(sim, naiwaCount);
    float time = 0.0f;
    auto advance = [&](float secs, float ax, float ay = 0.0f) {
        const int count = static_cast<int>(std::lround(secs * 240.0f));
        for (int i = 0; i < count; ++i) {
            sim.step(dt, {ax, -9.81f + ay});
            naiwas.step(dt, sim, {ax, -9.81f + ay});
            time += dt;
        }
    };
    if (scenario == "calm") {
        advance(seconds, 0.0f);
    } else if (scenario == "pulse") {
        advance(0.14f, -16.0f);
        advance(seconds, 0.0f);
        time = 0.14f + seconds;
    } else if (scenario == "resonant") {
        const int count = static_cast<int>(std::lround(seconds * 240.0f));
        for (int i = 0; i < count; ++i) {
            const float t = static_cast<float>(i) * dt;
            const float env = std::sin(3.14159265f * t / 2.6f);
            const float ax = 26.0f * env * std::sin(2.0f * 3.14159265f * 1.65f * t);
            sim.step(dt, {ax, -9.81f});
            naiwas.step(dt, sim, {ax, -9.81f});
            time += dt;
        }
    } else if (scenario == "kick") {
        sim.kick({2.0f, 0.25f});
        advance(seconds, 0.0f);
        time = seconds;
    } else if (scenario == "shakehard") {
        advance(0.3f, 40.0f, 12.0f);
        advance(seconds, 0.0f);
        time = 0.3f + seconds;
    }

    TankRenderer renderer;
    renderer.configure(cols, rows);
    std::vector<TankCell> cells;
    renderer.render(sim, naiwas, time, false, cells);

    const int width = cols;
    const int height = rows * 2;
    std::ofstream out(path, std::ios::binary);
    if (!out) return 3;
    out << "P6\n" << width << " " << height << "\n255\n";
    auto writeColor = [&](Color c) {
        const unsigned char bytes[3] = {static_cast<unsigned char>(redOf(c)),
                                        static_cast<unsigned char>(greenOf(c)),
                                        static_cast<unsigned char>(blueOf(c))};
        out.write(reinterpret_cast<const char*>(bytes), 3);
    };
    // PPM scanlines: all upper-half pixels of a cell row, then all lower-half
    // pixels. (Writing top/bottom per cell in sequence interleaves the rows.)
    for (int row = 0; row < rows; ++row) {
        for (int x = 0; x < cols; ++x) writeColor(cells[static_cast<size_t>(row) * cols + x].top);
        for (int x = 0; x < cols; ++x) writeColor(cells[static_cast<size_t>(row) * cols + x].bottom);
    }

    const FluidStats s = sim.stats();
    std::printf("%s: %dx%d cells -> %dx%d px, n=%d naiwa=%d comX=%.3f rms=%.3f vmax=%.3f "
                "density=%.3f/%.3f\n",
                scenario.c_str(), cols, rows, width, height, sim.particleCount(), naiwas.count(),
                s.centerOfMassX, s.rmsSpeed, s.maxSpeed, s.meanDensityRatio,
                s.maxDensityRatio);
    if (argc > 7 && std::string(argv[7]) == "verbose") {
        for (const Naiwa& n : naiwas.naiwas()) {
            std::printf("  pos=(%.3f, %.3f) vel=(%.3f, %.3f) size=%.3f facing=%d bob=%.2f startle=%.2f\n",
                        n.pos.x, n.pos.y, n.vel.x, n.vel.y, n.bodyLength, n.facing, n.bobPhase,
                        n.startle);
        }
    }
    return 0;
}
