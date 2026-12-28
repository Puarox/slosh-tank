#include "../src/simulation.hpp"
#include "../src/color.hpp"
#define private public
#include "../src/tank_renderer.hpp"
#undef private
#include <cstdio>

int main() {
    slosh::TankRenderer r;
    r.configure(120, 30);
    for (int y = 0; y < 4; ++y) {
        std::printf("y=%d:", y);
        for (int x = 20; x < 28; ++x) {
            const size_t i = static_cast<size_t>(y) * 120 + x;
            std::printf(" [%d,%06x,a=%.3f]", (int)r.pixelType_[i], r.basePixels_[i], r.sheenAlpha_[i]);
        }
        std::printf("\n");
    }
    std::printf("row1 at y=1 (cell row 0 bottom):");
    for (int x = 20; x < 28; ++x) std::printf(" %06x", r.basePixels_[1 * 120 + x]);
    std::printf("\n");
}
