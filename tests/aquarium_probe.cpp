// Checks the rendered fish layer and the extended HUD layout without a console.
#include "../src/fish.hpp"
#include "../src/hud.hpp"
#include "../src/simulation.hpp"
#include "../src/tank_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace slosh;

namespace {

constexpr float kDt = 1.0f / 240.0f;
constexpr float kGravity = 9.81f;
int g_failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("  [FAIL] %s\n", what);
        ++g_failures;
    }
}

void settle(FluidSim& sim, float seconds) {
    const int steps = static_cast<int>(std::lround(seconds / kDt));
    for (int i = 0; i < steps; ++i) sim.step(kDt, {0.0f, -kGravity});
}

void advance(FluidSim& sim, FishSchool& fish, float seconds) {
    const int steps = static_cast<int>(std::lround(seconds / kDt));
    for (int i = 0; i < steps; ++i) {
        sim.step(kDt, {0.0f, -kGravity});
        fish.step(kDt, sim, {0.0f, -kGravity});
    }
}

int warmPixels(const std::vector<TankCell>& cells) {
    int count = 0;
    for (const TankCell& cell : cells) {
        for (Color c : {cell.top, cell.bottom}) {
            if (redOf(c) > greenOf(c) + 14 && redOf(c) > blueOf(c) + 35) ++count;
        }
    }
    return count;
}

double meanLuma(const std::vector<TankCell>& cells) {
    double sum = 0.0;
    for (const TankCell& cell : cells) {
        for (Color c : {cell.top, cell.bottom}) {
            sum += 0.2126 * redOf(c) + 0.7152 * greenOf(c) + 0.0722 * blueOf(c);
        }
    }
    return cells.empty() ? 0.0 : sum / (2.0 * static_cast<double>(cells.size()));
}

int changedCells(const std::vector<TankCell>& a, const std::vector<TankCell>& b) {
    int count = 0;
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        if (a[i] != b[i]) ++count;
    }
    return count;
}

void testFishLayer() {
    std::printf("\n== Fish sprite layer ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    FluidSim sim;
    sim.reset(geo.worldWidth, geo.worldHeight, 1123, 0.52f);
    settle(sim, 1.25f);
    FishSchool fish;
    fish.reset(sim, 8, 0x51F15EEDu);
    advance(sim, fish, 2.0f);
    FishSchool empty;

    TankRenderer renderer;
    renderer.configure(geo.cols, geo.rows);
    std::vector<TankCell> withFish, withoutFish, clearedFish, pausedWithFish, pausedWithoutFish;
    renderer.render(sim, fish, sim.simulationTime(), false, withFish);
    renderer.render(sim, empty, sim.simulationTime(), false, withoutFish);
    renderer.render(sim, fish, sim.simulationTime(), true, pausedWithFish);
    renderer.render(sim, empty, sim.simulationTime(), true, pausedWithoutFish);
    FishSchool cleared;
    cleared.reset(sim, 8, 0x51F15EEDu);
    cleared.clear();
    renderer.render(sim, cleared, sim.simulationTime(), false, clearedFish);
    check(static_cast<int>(withFish.size()) == geo.cols * geo.rows, "cell buffer has the right size");
    check(clearedFish == withoutFish && empty.count() == 0, "clearing the school leaves the water untouched");

    const int changed = changedCells(withFish, withoutFish);
    const int warmWith = warmPixels(withFish);
    const int warmWithout = warmPixels(withoutFish);
    const int pausedChanged = changedCells(pausedWithFish, pausedWithoutFish);
    const int pausedWarm = warmPixels(pausedWithFish);
    std::printf("  changed cells=%d warm px=%d (empty=%d) paused changed=%d warm=%d\n", changed,
                warmWith, warmWithout, pausedChanged, pausedWarm);
    check(changed > 70, "fish visibly paint over the water");
    check(warmWith > warmWithout + 80, "warm goldfish colours are clearly present");
    check(pausedChanged > 40, "pausing keeps the frozen fish visible under the veil");
    check(pausedWarm > 40, "paused fish remain warm and legible");
    check(meanLuma(pausedWithFish) < meanLuma(withFish),
          "pause veil dims the complete scene rather than erasing the water");
    check(meanLuma(pausedWithoutFish) > 10.0, "paused empty tank still shows the frozen water");

    for (int row = 0; row < geo.rows; ++row) {
        for (int col = 0; col < geo.cols; ++col) {
            const std::size_t idx = static_cast<std::size_t>(row) * geo.cols + col;
            if (withFish[idx] == withoutFish[idx]) continue;
            check(col >= geo.innerX0 && col < geo.innerX0 + geo.innerWidth &&
                      row * 2 >= geo.innerY0 && row * 2 + 1 < geo.innerY0 + geo.innerHeight,
                  "sprite pixels never escape the glass interior");
        }
    }

    TankRenderer smallRenderer;
    const TankGeometry smallGeo = makeTankGeometry(72, 16);
    FluidSim smallSim;
    smallSim.reset(smallGeo.worldWidth, smallGeo.worldHeight, 415, 0.52f);
    settle(smallSim, 1.25f);
    FishSchool smallFish, smallEmpty;
    smallFish.reset(smallSim, 5, 0x51F15EEDu);
    advance(smallSim, smallFish, 1.0f);
    smallRenderer.configure(72, 16);
    std::vector<TankCell> smallWith, smallWithout;
    smallRenderer.render(smallSim, smallFish, smallSim.simulationTime(), false, smallWith);
    smallRenderer.render(smallSim, smallEmpty, smallSim.simulationTime(), false, smallWithout);
    const int smallChanged = changedCells(smallWith, smallWithout);
    const int smallWarmWith = warmPixels(smallWith);
    const int smallWarmWithout = warmPixels(smallWithout);
    std::printf("  minimum terminal tank: changed cells=%d warm=%d (empty=%d)\n", smallChanged,
                smallWarmWith, smallWarmWithout);
    check(smallChanged > 45, "minimum-size terminal still shows fish clearly");
    check(smallWarmWith > smallWarmWithout + 20, "minimum-size terminal has readable warm colours");
}

std::wstring spansText(const std::vector<TextSpan>& spans) {
    std::wstring text;
    for (const TextSpan& span : spans) text += span.text;
    return text;
}

int spansWidth(const std::vector<TextSpan>& spans) {
    int width = 0;
    for (const TextSpan& span : spans) width += displayWidth(span.text);
    return width;
}

void testHudLayout() {
    std::printf("\n== HUD layout with fish ==\n");
    for (int columns : {72, 80, 88, 92, 104, 120, 160}) {
        for (int fishCount : {0, 8}) {
            for (bool demo : {false, true}) {
                HudInput in;
                in.columns = columns;
                in.fps = 60;
                in.particles = 1123;
                in.fishCount = fishCount;
                in.shakeX = 1.2f;
                in.shakeY = -0.4f;
                in.flowSpeed = 0.06f;
                in.sensorFound = true;
                in.sensorLive = !demo;
                in.sensorDemo = demo;
                in.demo = demo;
                in.paused = false;
                in.shakeHistory.assign(40, 2.0f);
                const HudFrame h = buildHud(in);
                const std::vector<std::wstring> lines = {spansText(h.headerTop),
                                                         spansText(h.headerSub),
                                                         spansText(h.footerHint),
                                                         spansText(h.footerTrace)};
                const std::vector<int> widths = {spansWidth(h.headerTop), spansWidth(h.headerSub),
                                                 spansWidth(h.footerHint),
                                                 spansWidth(h.footerTrace)};
                const bool widthsOk = widths[0] == columns && widths[1] == columns &&
                                      widths[2] == columns && widths[3] == columns;
                if (!widthsOk) {
                    std::printf("  widths at columns=%d fish=%d demo=%d: %d,%d,%d,%d\n", columns,
                                fishCount, demo ? 1 : 0, widths[0], widths[1], widths[2],
                                widths[3]);
                }
                check(widthsOk, "all four HUD rows have exactly the terminal width");
                check(lines[1].find(L"FISH " + std::to_wstring(fishCount)) != std::wstring::npos,
                      "telemetry reports the fish count");
                check(lines[2].find(L"[F]") != std::wstring::npos,
                      "F key hint is never truncated");
                check(lines[2].find(fishCount > 0 ? L"捞鱼" : L"放鱼") != std::wstring::npos,
                      "F hint reflects whether fish are in the tank");
                if (demo) {
                    check(lines[2].find(L"演示模式") != std::wstring::npos,
                          "demo hint explains that the app supplies the inertia");
                } else if (columns >= 120) {
                    check(lines[2].find(fishCount > 0 ? L"水波会带着鱼群一起晃荡"
                                                      : L"惯性会推动水槽里的每一滴水") !=
                              std::wstring::npos,
                          "wide hint explains the fish/water motion or the fishless tank");
                }
            }
        }
    }
    // Paused label still toggles and fits with the extra key.
    HudInput paused;
    paused.columns = 92;
    paused.fishCount = 8;
    paused.paused = true;
    paused.shakeHistory.assign(40, 0.0f);
    const HudFrame h = buildHud(paused);
    check(spansText(h.headerTop).find(L"PAUSED") != std::wstring::npos,
          "paused badge survives at the 92-column layout");
    check(spansWidth(h.footerHint) == 92, "paused hint row still fits");
    check(spansText(h.footerHint).find(L"[P]") != std::wstring::npos &&
              spansText(h.footerHint).find(L"继续") != std::wstring::npos,
          "paused hint offers resume");
    std::printf("  widths 72..160 and fish counts 0/8 checked in normal and demo modes\n");
}

}  // namespace

int main() {
    testFishLayer();
    testHudLayout();
    std::printf("\n%s (%d failure%s)\n",
                g_failures == 0 ? "AQUARIUM PROBE PASSED" : "AQUARIUM PROBE FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
