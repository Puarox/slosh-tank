#include "tank_renderer.hpp"

#include "naiwa_renderer.hpp"

#include <algorithm>
#include <cmath>

namespace slosh {

namespace {

constexpr float kPi = 3.14159265358979323846f;
// The scene is evaluated on a 2x finer grid and box-filtered into the native
// half-block pixels. This antialiases wave crests and the rounded glass rim;
// the terminal still receives one U+2580 cell per column.
constexpr int kSuperSample = 2;

float roundedBoxDistance(float px, float py, float cx, float cy, float halfW, float halfH,
                         float cornerRadius) {
    const float qx = std::fabs(px - cx) - (halfW - cornerRadius);
    const float qy = std::fabs(py - cy) - (halfH - cornerRadius);
    const float ax = std::max(qx, 0.0f);
    const float ay = std::max(qy, 0.0f);
    return std::sqrt(ax * ax + ay * ay) + std::min(std::max(qx, qy), 0.0f) - cornerRadius;
}

// Kernel sum at a particle's location in an ideal 2-D triangular lattice whose
// nearest-neighbour spacing is one. The render kernel is (1 - r^2/R^2)^2.
float latticeKernelSum(float radiusInSpacings) {
    float sum = 1.0f;  // self
    const int extent = static_cast<int>(std::ceil(radiusInSpacings)) + 1;
    const float r2Limit = radiusInSpacings * radiusInSpacings;
    for (int row = -extent; row <= extent; ++row) {
        const float y = static_cast<float>(row) * 0.866025403784f;
        const float offset = (row & 1) ? 0.5f : 0.0f;
        for (int col = -extent; col <= extent; ++col) {
            if (row == 0 && col == 0) continue;
            const float x = static_cast<float>(col) + offset;
            const float r2 = x * x + y * y;
            if (r2 >= r2Limit) continue;
            const float k = 1.0f - r2 / r2Limit;
            sum += k * k;
        }
    }
    return sum;
}

Color averageBlock(const std::vector<Color>& pixels, int width, int nativeX, int nativeY) {
    int r = 0, g = 0, b = 0;
    for (int sy = 0; sy < kSuperSample; ++sy) {
        for (int sx = 0; sx < kSuperSample; ++sx) {
            const int x = nativeX * kSuperSample + sx;
            const int y = nativeY * kSuperSample + sy;
            const Color c = pixels[static_cast<size_t>(y) * width + x];
            r += redOf(c);
            g += greenOf(c);
            b += blueOf(c);
        }
    }
    constexpr int n = kSuperSample * kSuperSample;
    return rgb((r + n / 2) / n, (g + n / 2) / n, (b + n / 2) / n);
}

}  // namespace

TankGeometry makeTankGeometry(int cols, int tankRows) {
    TankGeometry g;
    g.cols = cols;
    g.rows = tankRows;
    g.pixelHeight = tankRows * 2;
    g.innerX0 = 2;
    g.innerY0 = 2;
    g.innerWidth = cols - 4;
    g.innerHeight = g.pixelHeight - 4;
    g.worldWidth = 2.0f;
    g.worldHeight = g.innerWidth > 0
                        ? g.worldWidth * static_cast<float>(g.innerHeight) /
                              static_cast<float>(g.innerWidth)
                        : 1.0f;
    return g;
}

void TankRenderer::configure(int cols, int tankRows) {
    geometry_ = makeTankGeometry(cols, tankRows);
    const int nativeW = geometry_.cols;
    const int nativeH = geometry_.pixelHeight;
    const int w = nativeW * kSuperSample;
    const int h = nativeH * kSuperSample;
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    pixelType_.assign(count, 0);
    sheenAlpha_.assign(count, 0.0f);
    basePixels_.assign(count, backdropColor());
    pixels_.assign(count, backdropColor());
    field_.assign(count, 0.0f);
    foam_.assign(count, 0.0f);
    waterCover_.assign(count, 0.0f);

    // Signed-distance geometry is defined in native pixel units. The frame is
    // 1.8 px thick with a 2.4 px corner; the simulation's inner rectangle is
    // exactly [2, cols-2) x [2, pixelHeight-2).
    const float cx = static_cast<float>(nativeW) * 0.5f;
    const float cy = static_cast<float>(nativeH) * 0.5f;
    const float halfW = std::max(2.0f, static_cast<float>(nativeW) * 0.5f - 0.5f);
    const float halfH = std::max(2.0f, static_cast<float>(nativeH) * 0.5f - 0.5f);
    const float corner = 2.4f;
    const float frameThickness = 1.8f;

    std::vector<float> distance(count, 0.0f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            const float nx = (static_cast<float>(x) + 0.5f) / kSuperSample;
            const float ny = (static_cast<float>(y) + 0.5f) / kSuperSample;
            const float d = roundedBoxDistance(nx, ny, cx, cy, halfW, halfH, corner);
            distance[idx] = d;
            if (d > 0.02f) pixelType_[idx] = 0;
            else if (d > -frameThickness) pixelType_[idx] = 1;
            else pixelType_[idx] = 2;
        }
    }

    // Empty-tank background: deep glass-blue gradient with a faint lab grid,
    // ruler ticks by the left wall, and diagonal reflections on the glass.
    const Color bgTop = rgb(6, 16, 27);
    const Color bgBottom = rgb(10, 34, 49);
    const Color gridColor = rgb(74, 143, 160);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (pixelType_[idx] != 2) continue;
            const float sampleX = (static_cast<float>(x) + 0.5f) / kSuperSample;
            const float sampleY = (static_cast<float>(y) + 0.5f) / kSuperSample;
            const float fx = (sampleX - geometry_.innerX0) /
                             std::max(1.0f, static_cast<float>(geometry_.innerWidth - 1));
            const float fy = (sampleY - geometry_.innerY0) /
                             std::max(1.0f, static_cast<float>(geometry_.innerHeight - 1));
            Color c = mixColor(bgTop, bgBottom, smoothstep(0.0f, 1.0f, fy));
            const float gx = (fx - 0.5f) * 2.0f;
            const float gy = (fy - 0.5f) * 2.0f;
            const float vignette = clampFloat(1.0f - 0.20f * (gx * gx + gy * gy), 0.65f, 1.0f);
            c = scaleColor(c, vignette);
            c = scaleColor(c, 1.0f + 0.08f * std::exp(-((fx - 0.5f) * (fx - 0.5f) * 5.0f +
                                                          (fy - 0.18f) * (fy - 0.18f) * 15.0f)));
            const int rx = static_cast<int>(std::floor(sampleX)) - geometry_.innerX0;
            const int ry = static_cast<int>(std::floor(sampleY)) - geometry_.innerY0;
            if ((rx > 0 && rx % 23 == 0) || (ry > 0 && ry % 13 == 0)) {
                c = mixColor(c, gridColor, 0.035f);
            }
            if (rx >= 3 && rx <= ((ry % 8 == 0) ? 6 : 4) && ry > 2 &&
                ry < geometry_.innerHeight - 3) {
                c = mixColor(c, rgb(119, 188, 198), 0.20f);
            }
            basePixels_[idx] = c;

            const float rxFloat = sampleX - geometry_.innerX0;
            const float ryFloat = sampleY - geometry_.innerY0;
            const float u = rxFloat + 0.52f * ryFloat;
            const float iw = static_cast<float>(geometry_.innerWidth);
            float a = 0.0f;
            const float d1 = std::fabs(u - iw * 0.115f);
            if (d1 < 6.0f) {
                const float k = 1.0f - d1 / 6.0f;
                a += 0.040f * k * k;
            }
            const float d2 = std::fabs(u - iw * 0.675f);
            if (d2 < 1.7f) a += 0.042f * (1.0f - d2 / 1.7f);
            const float d3 = std::fabs(u - iw * 0.725f);
            if (d3 < 0.75f) a += 0.032f * (1.0f - d3 / 0.75f);
            sheenAlpha_[idx] = a;
        }
    }

    // Liquid-crystal style glass frame, shaded by the outward SDF normal. The
    // top/left lips catch the light, the bottom/right edges fall into shadow.
    const float lx = -0.46f;
    const float ly = -0.84f;
    const Color outline = rgb(5, 20, 29);
    const Color frameDark = rgb(15, 48, 61);
    const Color frameLight = rgb(57, 132, 143);
    const Color bevel = rgb(136, 226, 226);
    const Color glint = rgb(213, 253, 252);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (pixelType_[idx] != 1) continue;
            auto sampleDistance = [&](int sx, int sy) {
                sx = std::clamp(sx, 0, w - 1);
                sy = std::clamp(sy, 0, h - 1);
                return distance[static_cast<size_t>(sy) * w + sx];
            };
            const float dx = sampleDistance(x + 1, y) - sampleDistance(x - 1, y);
            const float dy = sampleDistance(x, y + 1) - sampleDistance(x, y - 1);
            const float len = std::sqrt(dx * dx + dy * dy);
            const float nx = len > 1.0e-6f ? dx / len : 0.0f;
            const float ny = len > 1.0e-6f ? dy / len : 0.0f;
            const float lit = clampFloat(0.5f + 0.5f * (nx * lx + ny * ly), 0.0f, 1.0f);
            const float depth = -distance[idx];
            Color c = mixColor(frameDark, frameLight, lit);
            const float innerBevel = smoothstep(1.02f, 1.72f, depth);
            c = mixColor(c, bevel, 0.34f * innerBevel * (0.35f + 0.65f * lit));
            if (depth < 0.72f) {
                c = mixColor(outline, c, smoothstep(0.08f, 0.72f, depth));
            }

            const float sampleX = (static_cast<float>(x) + 0.5f) / kSuperSample;
            const float sampleY = (static_cast<float>(y) + 0.5f) / kSuperSample;
            const float u = sampleX / static_cast<float>(nativeW);
            if (sampleY <= 2.0f) {
                float glow = 0.0f;
                if (u > 0.050f && u < 0.160f) {
                    const float k = std::sin(kPi * (u - 0.050f) / 0.110f);
                    glow = std::max(glow, 0.74f * k * k);
                }
                if (u > 0.195f && u < 0.225f) glow = std::max(glow, 0.65f);
                if (u > 0.715f && u < 0.755f) glow = std::max(glow, 0.34f);
                c = mixColor(c, glint, glow);
            }
            if (sampleX <= 2.0f && sampleY > std::max(3.0f, static_cast<float>(geometry_.innerY0))) {
                const float fy = (sampleY - geometry_.innerY0) /
                                 static_cast<float>(std::max(1, geometry_.innerHeight));
                if (fy > 0.035f && fy < 0.085f) {
                    const float k = std::sin(kPi * (fy - 0.035f) / 0.050f);
                    c = mixColor(c, glint, 0.45f * k);
                }
                if (fy > 0.88f && fy < 0.91f) c = mixColor(c, glint, 0.25f);
            }
            if (sampleY >= static_cast<float>(nativeH - 3) && sampleX > 3.0f &&
                sampleX < static_cast<float>(nativeW - 4)) {
                const float fyLine = (sampleY - static_cast<float>(nativeH - 3)) / 2.0f;
                c = mixColor(c, rgb(48, 125, 140),
                             0.20f * (0.4f + 0.6f * clampFloat(fyLine, 0.0f, 1.0f)));
            }
            basePixels_[idx] = c;
        }
    }
}

void TankRenderer::render(const FluidSim& sim, const NaiwaSchool& naiwas, double timeSeconds,
                          bool paused, std::vector<TankCell>& outCells) const {
    const int nativeW = geometry_.cols;
    const int nativeH = geometry_.pixelHeight;
    const int w = nativeW * kSuperSample;
    const int h = nativeH * kSuperSample;
    if (nativeW <= 0 || nativeH <= 0) return;
    pixels_ = basePixels_;
    std::fill(field_.begin(), field_.end(), 0.0f);
    std::fill(foam_.begin(), foam_.end(), 0.0f);
    std::fill(waterCover_.begin(), waterCover_.end(), 0.0f);

    if (sim.width() > 0.0f && sim.height() > 0.0f && sim.width() == geometry_.worldWidth) {
        const float pixelsPerMetre =
            static_cast<float>(geometry_.innerWidth * kSuperSample) / sim.width();
        const float spacingPx = std::max(0.5f, sim.spacing() * pixelsPerMetre);
        const float radiusSpacings = 2.05f;
        const float kernelRadius = radiusSpacings * spacingPx;
        const float kernelR2 = kernelRadius * kernelRadius;
        const float invKernelR2 = 1.0f / kernelR2;
        const int extent = static_cast<int>(std::ceil(kernelRadius));
        const float lattice = latticeKernelSum(radiusSpacings);
        const float threshold = lattice * 0.375f;
        const float lowThreshold = threshold * 0.80f;
        const float highThreshold = threshold * 1.06f;

        // Metaball-style splat: every particle deposits a smooth compact
        // kernel into the scalar field. The water surface is the iso-contour.
        for (const Particle& p : sim.particles()) {
            const float px = (geometry_.innerX0 +
                              (p.pos.x / sim.width()) * static_cast<float>(geometry_.innerWidth)) *
                             kSuperSample;
            const float py = (geometry_.innerY0 +
                              (1.0f - p.pos.y / sim.height()) * static_cast<float>(geometry_.innerHeight)) *
                             kSuperSample;
            const float speed = p.vel.length();
            const float foamAmount = clampFloat((speed - 1.4f) / 5.0f, 0.0f, 1.0f);
            const int cx = static_cast<int>(std::floor(px));
            const int cy = static_cast<int>(std::floor(py));
            const int x0 = std::max(0, cx - extent);
            const int x1 = std::min(w - 1, cx + extent + 1);
            const int y0 = std::max(0, cy - extent);
            const int y1 = std::min(h - 1, cy + extent + 1);
            for (int y = y0; y <= y1; ++y) {
                const float dy = static_cast<float>(y) + 0.5f - py;
                for (int x = x0; x <= x1; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - px;
                    const float r2 = dx * dx + dy * dy;
                    if (r2 >= kernelR2) continue;
                    const float k = 1.0f - r2 * invKernelR2;
                    const float weight = k * k;
                    const size_t idx = static_cast<size_t>(y) * w + x;
                    field_[idx] += weight;
                    foam_[idx] += weight * foamAmount;
                }
            }
        }

        const Color shallowColor = rgb(40, 211, 211);
        const Color midColor = rgb(9, 151, 186);
        const Color deepColor = rgb(7, 90, 139);
        const Color abyssColor = rgb(6, 51, 91);
        const Color rimColor = rgb(142, 250, 243);
        const Color foamColor = rgb(214, 254, 250);
        const float lightX = -0.46f;
        const float lightY = -0.84f;
        const float invInnerH =
            1.0f / static_cast<float>(std::max(1, geometry_.innerHeight - 1));
        const float time = static_cast<float>(timeSeconds);
        const float noiseGate = lattice * 0.047f;

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t idx = static_cast<size_t>(y) * w + x;
                if (pixelType_[idx] != 2) continue;
                const float d = field_[idx];
                if (d <= lowThreshold) continue;
                const float alpha = smoothstep(lowThreshold, highThreshold, d);
                waterCover_[idx] = alpha;

                const float gx = field_[x + 1 < w ? idx + 1 : idx] -
                                 field_[x > 0 ? idx - 1 : idx];
                const float gy = field_[y + 1 < h ? idx + w : idx] -
                                 field_[y > 0 ? idx - w : idx];
                const float glen = std::sqrt(gx * gx + gy * gy);
                float rawNx = 0.0f;
                float rawNy = -1.0f;
                if (glen > 1.0e-5f) {
                    rawNx = -gx / glen;
                    rawNy = -gy / glen;
                }
                // Interior density gradients are tiny and noisy; trust the
                // gradient for the surface normal only where it is strong.
                const float confidence = smoothstep(0.0f, noiseGate, glen);
                float nx = rawNx * confidence;
                float ny = rawNy * confidence - (1.0f - confidence);
                const float nlen = std::sqrt(nx * nx + ny * ny);
                if (nlen > 1.0e-6f) {
                    nx /= nlen;
                    ny /= nlen;
                } else {
                    nx = 0.0f;
                    ny = -1.0f;
                }
                const float lambert = nx * lightX + ny * lightY;
                const float depth = clampFloat((d - threshold) / (lattice - threshold), 0.0f, 1.0f);
                const float sx = (static_cast<float>(x) + 0.5f) / kSuperSample;
                const float sy = (static_cast<float>(y) + 0.5f) / kSuperSample;
                const float vy = clampFloat((sy - geometry_.innerY0) * invInnerH, 0.0f, 1.0f);
                const float t = clampFloat(0.13f + 0.44f * depth + 0.40f * vy, 0.0f, 1.0f);
                Color body;
                if (t < 0.36f) {
                    body = mixColor(shallowColor, midColor, smoothstep(0.0f, 0.36f, t));
                } else if (t < 0.72f) {
                    body = mixColor(midColor, deepColor, (t - 0.36f) / 0.36f);
                } else {
                    body = mixColor(deepColor, abyssColor, (t - 0.72f) / 0.28f);
                }
                const float diffuse = clampFloat(0.88f + 0.34f * lambert, 0.56f, 1.22f);
                body = scaleColor(body, diffuse);
                const float caustic = std::sin((sx * 0.21f + time * 1.15f) +
                                               1.8f * std::sin(sy * 0.15f - time * 0.72f + sx * 0.06f));
                body = scaleColor(body, 1.0f + 0.034f * caustic * (1.0f - 0.35f * depth));
                const float facing = smoothstep(-0.12f, 0.86f, lambert);
                const float rim = (1.0f - smoothstep(0.0f, 0.42f, depth)) * facing;
                body = mixColor(body, rimColor, 0.44f * rim);
                const float positiveLambert = std::max(lambert, 0.0f);
                const float spec = std::pow(positiveLambert, 7.0f) *
                                   (1.0f - smoothstep(0.04f, 0.55f, depth));
                body = mixColor(body, rgb(224, 255, 253), 0.34f * spec);
                const float foamAmount = clampFloat(foam_[idx] / std::max(d, 1.0e-4f) * 1.5f,
                                                    0.0f, 0.82f) *
                                         (0.35f + 0.65f * (1.0f - depth));
                body = mixColor(body, foamColor, foamAmount);
                pixels_[idx] = mixColor(pixels_[idx], body, alpha);
            }
        }
    }

    // Naiwas live under the surface: paint their crisp pixel art only where
    // there is liquid, then let glass sheen and pause dimming sit on top of
    // the complete scene.
    renderNaiwaSprites(naiwas, geometry_, kSuperSample, waterCover_, pixels_);

    // Glass reflection and pause veiling sit above the liquid, below the frame.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (pixelType_[idx] != 2) continue;
            if (paused) {
                pixels_[idx] = scaleColor(mixColor(pixels_[idx], rgb(33, 58, 74), 0.25f), 0.72f);
            }
            const float a = sheenAlpha_[idx];
            if (a > 0.0f) pixels_[idx] = mixColor(pixels_[idx], rgb(196, 244, 247), a);
        }
    }
    // Frame pixels stay crisp above everything else.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (pixelType_[idx] == 1) pixels_[idx] = basePixels_[idx];
        }
    }

    outCells.resize(static_cast<size_t>(geometry_.rows) * static_cast<size_t>(nativeW));
    for (int row = 0; row < geometry_.rows; ++row) {
        const int topY = row * 2;
        const int bottomY = topY + 1;
        for (int x = 0; x < nativeW; ++x) {
            outCells[static_cast<size_t>(row) * nativeW + x] = {
                averageBlock(pixels_, w, x, topY),
                averageBlock(pixels_, w, x, bottomY)};
        }
    }
}

}  // namespace slosh
