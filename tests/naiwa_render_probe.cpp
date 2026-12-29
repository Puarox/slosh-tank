// Rendering and HUD probe for the pixel Naiwas.
// Build with the renderer, tank renderer, simulation and HUD sources.
#include "../src/hud.hpp"
#include "../src/naiwa.hpp"
#include "../src/naiwa_renderer.hpp"
#include "../src/simulation.hpp"
#include "../src/tank_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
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

FluidSim makeCalmSim(int columns, int tankRows, const TankGeometry& geo) {
    FluidSim sim;
    const int targetN = std::clamp(
        static_cast<int>(std::lround(columns * tankRows * 0.36f)), 700, 1500);
    sim.reset(geo.worldWidth, geo.worldHeight, targetN, 0.52f, kSeed);
    for (int i = 0; i < 300; ++i) sim.step(kDt, {0.0f, -kGravity});
    return sim;
}

std::set<Color> masterPalette() {
    std::set<Color> colors;
    for (int y = 0; y < kNaiwaPixelHeight; ++y) {
        for (int x = 0; x < kNaiwaPixelWidth; ++x) {
            const NaiwaSpritePixel p = naiwaSpritePixel(x, y);
            if (p.visible) colors.insert(p.color);
        }
    }
    return colors;
}

struct RenderStats {
    int nativePixels = 0;
    int exactPalettePixels = 0;
    int glints = 0;
    int changedCells = 0;
};

RenderStats renderAndMeasure(const FluidSim& sim, const NaiwaSchool& school, int cols, int rows,
                             bool paused, TankRenderer& renderer, std::vector<TankCell>* result,
                             const std::set<Color>& palette) {
    std::vector<TankCell> cells;
    renderer.configure(cols, rows);
    renderer.render(sim, school, 0.75, paused, cells);
    RenderStats stats;
    for (const TankCell& c : cells) {
        for (Color color : {c.top, c.bottom}) {
            ++stats.nativePixels;
            if (palette.count(color) != 0) ++stats.exactPalettePixels;
            if (color == rgb(255, 252, 237)) ++stats.glints;
        }
    }
    if (result) *result = std::move(cells);
    return stats;
}

int countChanged(const std::vector<TankCell>& a, const std::vector<TankCell>& b) {
    if (a.size() != b.size()) return -1;
    int changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++changed;
    }
    return changed;
}

void artMaster() {
    std::printf("\n== Master pixel art ==\n");
    int visible = 0, clear = 0;
    const std::set<Color> colors = masterPalette();
    for (int y = 0; y < kNaiwaPixelHeight; ++y) {
        for (int x = 0; x < kNaiwaPixelWidth; ++x) {
            const NaiwaSpritePixel p = naiwaSpritePixel(x, y);
            if (p.visible) {
                ++visible;
                check(p.color != 0, "visible master pixels have a real palette colour");
            } else {
                ++clear;
                check(p.color == 0, "transparent master pixels have no colour");
            }
        }
    }
    std::printf("  %dx%d master: %d opaque, %d transparent, %d distinct colours\n",
                kNaiwaPixelWidth, kNaiwaPixelHeight, visible, clear,
                static_cast<int>(colors.size()));
    check(kNaiwaPixelWidth == 18 && kNaiwaPixelHeight == 22, "canonical sprite is 18x22");
    check(visible == 304 && clear == 92, "expected pixel coverage and transparency");
    check(colors.size() >= 16, "pixel art uses a limited but rich hand palette");
    const Color required[] = {
        rgb(246, 183, 55),   // golden body
        rgb(250, 222, 163),  // light cream tummy
        rgb(70, 38, 18),     // warm dark outline
        rgb(98, 54, 25),     // little brown hands
        rgb(235, 175, 100),  // knuckle highlight
        rgb(63, 71, 31),     // olive eye ring
        rgb(137, 151, 64),   // iris green
        rgb(15, 17, 10),     // pupil
        rgb(255, 252, 237),  // glossy glint
    };
    for (Color c : required) check(colors.count(c) != 0, "signature palette colour is present");
    check(naiwaSpritePixel(7, 2).visible && naiwaSpritePixel(7, 2).color == rgb(255, 252, 237),
          "left-facing master has its eye glint at (7,2)");
    check(!naiwaSpritePixel(-1, 0).visible && !naiwaSpritePixel(18, 0).visible &&
              !naiwaSpritePixel(0, 22).visible,
          "out-of-bounds art samples are transparent");
}

void crispSpriteComposition() {
    std::printf("\n== Crisp composition, mirroring and bobbing ==\n");
    const TankGeometry geo = makeTankGeometry(120, 26);
    const FluidSim sim = makeCalmSim(120, 26, geo);
    const std::set<Color> palette = masterPalette();
    const int ss = 2;
    const int w = geo.cols * ss;
    const int h = geo.pixelHeight * ss;
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::vector<float> water(count, 1.0f);

    NaiwaSchool school;
    school.reset(sim, 1, 0xA11CEu);
    // The renderer is intentionally a pure function of public Naiwa state, so
    // pin one Naiwa in place to inspect its exact pixels and mirroring.
    std::vector<Naiwa>& mutableNaiwas = const_cast<std::vector<Naiwa>&>(school.naiwas());
    Naiwa& n = mutableNaiwas[0];
    n.pos = {1.0f, 0.224f};
    n.vel = {};
    n.bodyLength = 0.31f;
    n.bobPhase = 0.0f;
    n.facing = -1;

    auto renderPlain = [&](std::vector<Color>& pixels) {
        pixels.assign(count, 0);
        renderNaiwaSprites(school, geo, ss, water, pixels);
    };
    auto measure = [&](const std::vector<Color>& pixels, int& minX, int& maxX, int& minY,
                       int& maxY, int& nativeUsed, int& glintX, int& glintY, int& invalidBlocks) {
        minX = geo.cols; maxX = -1; minY = geo.pixelHeight; maxY = -1; nativeUsed = 0;
        glintX = glintY = -1; invalidBlocks = 0;
        for (int ny = 0; ny < geo.pixelHeight; ++ny) {
            for (int nx = 0; nx < geo.cols; ++nx) {
                const Color first = pixels[static_cast<std::size_t>(ny * ss) * w + nx * ss];
                bool uniform = true;
                for (int sy = 0; sy < ss; ++sy) {
                    for (int sx = 0; sx < ss; ++sx) {
                        if (pixels[static_cast<std::size_t>(ny * ss + sy) * w + nx * ss + sx] != first)
                            uniform = false;
                    }
                }
                if (!uniform) ++invalidBlocks;
                if (first == 0) continue;
                if (palette.count(first) == 0) ++invalidBlocks;
                ++nativeUsed;
                minX = std::min(minX, nx); maxX = std::max(maxX, nx);
                minY = std::min(minY, ny); maxY = std::max(maxY, ny);
                if (first == rgb(255, 252, 237)) { glintX = nx; glintY = ny; }
            }
        }
    };

    std::vector<Color> pixels;
    int minX, maxX, minY, maxY, used, glintX, glintY, bad;
    renderPlain(pixels);
    measure(pixels, minX, maxX, minY, maxY, used, glintX, glintY, bad);
    std::printf("  left-facing: used=%d bbox x[%d,%d] y[%d,%d] glint=(%d,%d) badBlocks=%d\n",
                used, minX, maxX, minY, maxY, glintX, glintY, bad);
    check(used == 304, "1:1 rendering emits every opaque master pixel");
    check(maxX - minX + 1 == 18 && maxY - minY + 1 == 22, "1:1 sprite keeps 18x22 bounds");
    check(bad == 0, "every native pixel is one solid palette colour block");
    check(glintX - minX == 7 && glintY - minY == 2, "left-facing eye glint is at master (7,2)");
    const int leftMinX = minX, leftMinY = minY;

    n.facing = 1;
    renderPlain(pixels);
    measure(pixels, minX, maxX, minY, maxY, used, glintX, glintY, bad);
    std::printf("  right-facing: used=%d bbox x[%d,%d] glint=(%d,%d) badBlocks=%d\n",
                used, minX, maxX, glintX, glintY, bad);
    check(used == 304 && bad == 0, "mirroring keeps exact crisp opaque pixel coverage");
    check(minX == leftMinX && maxX - minX + 1 == 18, "mirroring flips in place");
    check(glintX - minX == 10 && glintY - minY == 2, "right-facing eye glint is mirrored to x=10");

    n.facing = -1;
    n.bobPhase = 1.57079632679f;
    renderPlain(pixels);
    measure(pixels, minX, maxX, minY, maxY, used, glintX, glintY, bad);
    std::printf("  bob at +pi/2: bbox y[%d,%d] (base minY=%d)\n", minY, maxY, leftMinY);
    check(used == 304 && bad == 0 && minY == leftMinY + 1 && maxY == leftMinY + 22,
          "bob is a one-pixel integer shift, never a blur");

    std::vector<float> dry(count, 0.0f);
    pixels.assign(count, 0);
    renderNaiwaSprites(school, geo, ss, dry, pixels);
    int changed = 0;
    for (Color c : pixels) if (c != 0) ++changed;
    check(changed == 0, "nothing is painted without water cover");
    check(pixels.size() == count, "renderer preserves the supersampled buffer size");
}

void tankIntegration() {
    std::printf("\n== Full tank rendering ==\n");
    const std::set<Color> palette = masterPalette();
    TankRenderer renderer;
    const TankGeometry geo = makeTankGeometry(120, 26);
    const FluidSim sim = makeCalmSim(120, 26, geo);
    NaiwaSchool empty;
    empty.reset(sim, 0, kSeed);
    std::vector<TankCell> emptyCells;
    const RenderStats none = renderAndMeasure(sim, empty, 120, 26, false, renderer, &emptyCells, palette);
    check(none.exactPalettePixels == 0, "empty tank has no Naiwa palette pixels");

    NaiwaSchool school;
    school.reset(sim, 4, kSeed);
    std::vector<TankCell> withCells;
    const RenderStats with = renderAndMeasure(sim, school, 120, 26, false, renderer, &withCells, palette);
    const int changed = countChanged(emptyCells, withCells);
    std::printf("  120x26 default: changed cells=%d, exact palette pixels=%d, eye glints=%d\n",
                changed, with.exactPalettePixels, with.glints);
    check(changed > 250, "four Naiwas visibly change the settled tank image");
    check(with.exactPalettePixels > 500,
          "tank keeps large areas of unblended master palette colours");
    check(with.glints >= 2, "open eyes show bright glints in the tank");

    std::vector<TankCell> pausedCells;
    std::vector<TankCell> emptyPausedCells;
    renderAndMeasure(sim, empty, 120, 26, true, renderer, &emptyPausedCells, palette);
    const RenderStats paused = renderAndMeasure(sim, school, 120, 26, true, renderer, &pausedCells, palette);
    std::printf("  paused: cells changed by Naiwas=%d, exact palette pixels=%d\n",
                countChanged(emptyPausedCells, pausedCells), paused.exactPalettePixels);
    check(countChanged(emptyPausedCells, pausedCells) > 200, "Naiwas remain visible while paused");
    check(paused.exactPalettePixels < with.exactPalettePixels,
          "pause veil dims the pixel colours rather than skipping sprites");
    check(countChanged(withCells, pausedCells) > 250, "pause visibly dims the whole scene");

    NaiwaSchool cleared = school;
    cleared.clear();
    std::vector<TankCell> clearedCells;
    renderAndMeasure(sim, cleared, 120, 26, false, renderer, &clearedCells, palette);
    check(countChanged(clearedCells, emptyCells) == 0, "cleared school equals an empty tank");

    const TankGeometry smallGeo = makeTankGeometry(72, 16);
    const FluidSim smallSim = makeCalmSim(72, 16, smallGeo);
    NaiwaSchool smallSchool;
    smallSchool.reset(smallSim, 3, kSeed);
    TankRenderer smallRenderer;
    std::vector<TankCell> smallCells;
    const RenderStats small = renderAndMeasure(smallSim, smallSchool, 72, 16, false, smallRenderer,
                                               &smallCells, palette);
    std::printf("  72x16 minimum: exact palette pixels=%d, glints=%d\n", small.exactPalettePixels,
                small.glints);
    check(small.exactPalettePixels > 80, "pixel Naiwas remain visible at minimum terminal size");
}

std::wstring join(const std::vector<TextSpan>& spans) {
    std::wstring out;
    for (const TextSpan& s : spans) out += s.text;
    return out;
}

bool contains(const std::wstring& text, const wchar_t* needle) {
    return text.find(needle) != std::wstring::npos;
}

int probeWidth(const std::vector<TextSpan>& spans) {
    int total = 0;
    for (const TextSpan& s : spans) total += displayWidth(s.text);
    return total;
}

void hudLayouts() {
    std::printf("\n== HUD wording and widths ==\n");
    int layouts = 0;
    for (int cols : {72, 80, 88, 92, 104, 120, 144, 160}) {
        for (int count : {0, 4, 12}) {
            for (bool demo : {false, true}) {
                HudInput in;
                in.columns = cols;
                in.fps = 60;
                in.particles = cols == 72 ? 700 : 1114;
                in.naiwaCount = count;
                in.demo = demo;
                in.sensorFound = true;
                in.sensorLive = true;
                in.shakeHistory.assign(48, 0.0f);
                const HudFrame f = buildHud(in);
                const std::vector<TextSpan>* lines[] = {&f.headerTop, &f.headerSub, &f.footerHint,
                                                         &f.footerTrace};
                for (const auto* spans : lines) {
                    check(displayWidth(join(*spans)) == cols, "every HUD line is exactly terminal width");
                    check(probeWidth(*spans) == cols, "HUD span widths add up to columns");
                }
                const std::wstring all = join(f.headerTop) + join(f.headerSub) + join(f.footerHint) +
                                         join(f.footerTrace);
                for (const wchar_t* gone : {L"FISH", L"鱼", L"[F]", L"捞鱼", L"放鱼"}) {
                    check(!contains(all, gone), "old fish wording is gone from the HUD");
                }
                std::wstring expected = L"NAIWA " + std::to_wstring(count);
                if (cols >= 72) check(contains(join(f.headerSub), expected.c_str()), "HUD shows NAIWA count");
                if (!demo && cols >= 80) check(contains(join(f.footerHint), L"[N]"), "HUD shows the N key");
                if (!demo && cols >= 120 && count > 0) {
                    check(contains(join(f.footerHint), L"奶娃"), "wide HUD mentions Naiwas in the hint");
                    check(contains(join(f.footerHint), L"捞奶娃"), "wide HUD offers picking up Naiwas");
                }
                if (!demo && cols >= 120 && count == 0) {
                    check(contains(join(f.footerHint), L"放奶娃"), "empty wide HUD offers placing Naiwas");
                }
                if (demo) check(contains(join(f.footerHint), L"演示模式"), "demo hint survives");
                ++layouts;
            }
        }
    }
    std::printf("  checked %d HUD variants across 72..160 columns\n", layouts);
}

}  // namespace

int main() {
    std::printf("=== NAIWA RENDER PROBE ===\n");
    artMaster();
    crispSpriteComposition();
    tankIntegration();
    hudLayouts();
    std::printf("\n%s (%d failure%s)\n",
                g_failures == 0 ? "NAIWA RENDER PROBE PASSED" : "NAIWA RENDER PROBE FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
