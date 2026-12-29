#include "fish_renderer.hpp"

#include "fish.hpp"
#include "tank_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace slosh {

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct Sample {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float alpha = 0.0f;

    void over(Color source, float sourceAlpha) {
        sourceAlpha = clampFloat(sourceAlpha, 0.0f, 1.0f);
        if (sourceAlpha <= 0.0f) return;
        const float outAlpha = sourceAlpha + alpha * (1.0f - sourceAlpha);
        if (outAlpha <= 1.0e-6f) return;
        const float oldWeight = alpha * (1.0f - sourceAlpha);
        r = (static_cast<float>(redOf(source)) * sourceAlpha + r * oldWeight) / outAlpha;
        g = (static_cast<float>(greenOf(source)) * sourceAlpha + g * oldWeight) / outAlpha;
        b = (static_cast<float>(blueOf(source)) * sourceAlpha + b * oldWeight) / outAlpha;
        alpha = outAlpha;
    }

    [[nodiscard]] Color color() const {
        return rgb(static_cast<int>(std::lround(r)), static_cast<int>(std::lround(g)),
                   static_cast<int>(std::lround(b)));
    }
};

float sq(float value) { return value * value; }

float blobValue(float x, float y, float cx, float cy, float rx, float ry) {
    return 1.0f - sq((x - cx) / rx) - sq((y - cy) / ry);
}

struct GoldPalette {
    Color back;
    Color mid;
    Color belly;
    Color highlight;
    Color finBase;
    Color finTip;
    Color outline;
    Color iris;
};

GoldPalette goldPalette(FishSpecies species, int variant) {
    if (species == FishSpecies::CalicoGoldfish) {
        return {rgb(208, 188, 170), rgb(245, 230, 209), rgb(255, 247, 229),
                rgb(255, 253, 242), rgb(246, 209, 162), rgb(255, 241, 214),
                rgb(57, 37, 31), rgb(255, 184, 91)};
    }
    switch (variant % 3) {
        case 1:
            return {rgb(185, 55, 17), rgb(244, 106, 30), rgb(255, 211, 133),
                    rgb(255, 224, 146), rgb(255, 126, 56), rgb(255, 196, 134),
                    rgb(102, 33, 14), rgb(255, 197, 89)};
        case 2:
            return {rgb(198, 117, 15), rgb(252, 177, 39), rgb(255, 238, 173),
                    rgb(255, 245, 190), rgb(251, 180, 61), rgb(255, 229, 151),
                    rgb(102, 57, 14), rgb(255, 216, 107)};
        case 0:
        default:
            return {rgb(200, 79, 15), rgb(255, 143, 30), rgb(255, 222, 145),
                    rgb(255, 232, 154), rgb(255, 155, 53), rgb(255, 219, 150),
                    rgb(105, 39, 12), rgb(255, 207, 99)};
    }
}

void drawGoldfishSample(FishSpecies species, int variant, float u, float v, float phase,
                        float amplitude, Sample& out) {
    const GoldPalette pal = goldPalette(species, variant);
    const bool calico = species == FishSpecies::CalicoGoldfish;
    const float bendWeight = clampFloat((1.0f - u) / 2.65f, 0.0f, 1.0f);
    const float bend = amplitude * std::pow(bendWeight, 1.55f) *
                       std::sin(phase - bendWeight * 5.8f);
    const float rel = v - bend;
    const float absRel = std::fabs(rel);
    constexpr float bodyDepth = 0.56f;
    auto bodyHalf = [](float x) {
        if (std::fabs(x) >= 1.0f) return 0.0f;
        return 0.56f * std::sqrt(std::max(0.0f, 1.0f - x * x));
    };

    // Flowing forked tail. Its two lobes reach further than the central notch,
    // and the whole fan swings with the body wave.
    if (u <= -0.77f && u >= -1.67f && absRel <= 0.67f) {
        const float q = clampFloat((-0.77f - u) / 0.89f, 0.0f, 1.0f);
        const float halfWidth = 0.07f + 0.57f * q;
        const float notch = -1.67f +
                            0.34f * (1.0f - clampFloat(absRel / 0.64f, 0.0f, 1.0f));
        if (absRel <= halfWidth && u >= notch) {
            const float rayAngle = std::atan2(rel, u + 0.81f);
            const float ray = 0.5f + 0.5f * std::sin(rayAngle * 13.0f - phase * 0.8f);
            Color c = mixColor(pal.finBase, pal.finTip,
                               clampFloat(0.20f + 0.55f * q + 0.13f * ray, 0.0f, 1.0f));
            if (q > 0.945f || absRel > halfWidth - 0.048f || u < notch + 0.05f) {
                c = mixColor(c, pal.outline, 0.50f);
            }
            out.over(c, 0.84f);
        }
    }

    // Dorsal sail.
    if (u > -0.33f && u < 0.39f) {
        const float frac = (u + 0.33f) / 0.72f;
        const float ridge = 0.275f *
                            std::pow(clampFloat(std::sin(kPi * frac), 0.0f, 1.0f), 0.80f);
        const float bh = bodyHalf(u);
        if (ridge > 0.002f && rel < -bh + 0.08f && rel > -bh - ridge) {
            const float h = clampFloat((-rel - bh) / ridge, 0.0f, 1.0f);
            Color c = mixColor(pal.finBase, pal.finTip, h);
            c = mixColor(c, pal.highlight,
                         0.10f * (0.5f + 0.5f * std::sin(u * 36.0f + phase * 0.4f)));
            if (h > 0.94f || rel < -bh - ridge + 0.032f) {
                c = mixColor(c, pal.outline, 0.34f);
            }
            out.over(c, 0.82f);
        }
    }

    // Small anal fin below the trailing belly.
    if (u > -0.50f && u < 0.07f) {
        const float frac = (u + 0.50f) / 0.57f;
        const float ridge = 0.185f *
                            std::pow(clampFloat(std::sin(kPi * frac), 0.0f, 1.0f), 0.80f);
        const float bh = bodyHalf(u);
        if (ridge > 0.002f && rel > bh - 0.07f && rel < bh + ridge) {
            const float h = clampFloat((rel - bh) / ridge, 0.0f, 1.0f);
            Color c = mixColor(pal.finBase, pal.finTip, 0.2f + 0.65f * h);
            if (h > 0.93f || rel > bh + ridge - 0.03f) {
                c = mixColor(c, pal.outline, 0.32f);
            }
            out.over(c, 0.80f);
        }
    }

    // Body and markings.
    const float bh = bodyHalf(u);
    if (bh > 0.0f && absRel < bh) {
        const float t = clampFloat(rel / bh, -1.0f, 1.0f);
        Color c;
        if (calico) {
            c = mixColor(rgb(203, 182, 165), rgb(250, 238, 219),
                         smoothstep(-1.0f, -0.05f, t));
            c = mixColor(c, rgb(255, 251, 239), 0.46f * smoothstep(0.0f, 0.95f, t));
            const float orange1 = blobValue(u, rel, 0.14f, -0.15f, 0.34f, 0.38f);
            if (orange1 > 0.0f) {
                c = mixColor(c, rgb(255, 133, 39), clampFloat(orange1 * 5.0f, 0.0f, 1.0f));
            }
            const float orange2 = blobValue(u, rel, -0.53f, 0.12f, 0.27f, 0.40f);
            if (orange2 > 0.0f) {
                c = mixColor(c, rgb(244, 105, 30), clampFloat(orange2 * 5.0f, 0.0f, 1.0f));
            }
            const float redPatch = blobValue(u, rel, 0.44f, 0.26f, 0.22f, 0.25f);
            if (redPatch > 0.0f) {
                c = mixColor(c, rgb(229, 82, 31), clampFloat(redPatch * 4.0f, 0.0f, 1.0f));
            }
            const float ink1 = blobValue(u, rel, 0.28f, -0.34f, 0.19f, 0.22f);
            if (ink1 > 0.0f) {
                c = mixColor(c, rgb(32, 27, 35), clampFloat(ink1 * 5.5f, 0.0f, 1.0f));
            }
            const float ink2 = blobValue(u, rel, -0.19f, 0.30f, 0.14f, 0.17f);
            if (ink2 > 0.0f) {
                c = mixColor(c, rgb(39, 30, 36), clampFloat(ink2 * 5.0f, 0.0f, 1.0f));
            }
            const float ink3 = blobValue(u, rel, -0.71f, -0.29f, 0.13f, 0.19f);
            if (ink3 > 0.0f) {
                c = mixColor(c, rgb(37, 30, 35), clampFloat(ink3 * 5.0f, 0.0f, 1.0f));
            }
            const float shine = std::exp(-sq((t + 0.48f) / 0.23f));
            c = mixColor(c, rgb(255, 252, 239), 0.18f * shine);
        } else {
            c = mixColor(pal.back, pal.mid, smoothstep(-1.0f, -0.08f, t));
            c = mixColor(c, pal.belly, smoothstep(0.0f, 0.94f, t));
            const float shine = std::exp(-sq((t + 0.50f) / 0.22f));
            c = mixColor(c, pal.highlight, 0.21f * shine);
            const float scales =
                std::sin(u * 29.0f + 0.9f * static_cast<float>(variant)) *
                std::sin(rel * 22.0f + 0.5f * static_cast<float>(variant));
            c = scaleColor(c, 1.0f + 0.025f * scales);
        }

        const float edge = std::min(bh - absRel, (1.0f - std::fabs(u)) * 1.08f);
        if (edge < 0.065f) c = mixColor(c, pal.outline, 0.86f);
        if (edge >= 0.075f && u > 0.08f && u < 0.43f) {
            const float gu = (u - 0.34f) / 0.18f;
            const float gv = (rel + 0.05f * bh) / (0.79f * bh);
            const float ring = std::sqrt(gu * gu + gv * gv);
            if (std::fabs(ring - 1.0f) < 0.075f) {
                c = mixColor(c, pal.outline, 0.30f);
            }
        }
        if (u > 0.865f && std::fabs(rel - 0.20f * bh) < 0.045f) {
            c = mixColor(c, pal.outline, 0.82f);
        }
        out.over(c, 1.0f);
    }

    // Translucent, fluttering pectoral fin over the lower flank.
    {
        const float baseU = 0.16f;
        const float baseV = 0.17f;
        const float du = u - baseU;
        const float dv = rel - baseV;
        const float along = du * -0.80f + dv * 0.60f;
        const float across = du * -0.60f + dv * -0.80f;
        const float length = 0.45f;
        if (along > 0.0f && along < length) {
            const float q = along / length;
            const float flutter = 0.86f + 0.14f * std::sin(phase * 0.95f + 0.4f);
            const float halfWidth = (0.032f + 0.108f * q) * flutter;
            if (std::fabs(across) < halfWidth) {
                Color c = mixColor(pal.finTip, pal.finBase, 0.20f + 0.65f * q);
                if (std::fabs(across) > halfWidth - 0.022f || q > 0.94f) {
                    c = mixColor(c, pal.outline, 0.28f);
                }
                out.over(c, 0.68f);
            }
        }
    }

    // Big glossy eye. A dark orbit keeps it readable against every pattern.
    {
        constexpr float eyeU = 0.56f;
        const float eyeHalf = bodyHalf(eyeU);
        const float eyeV = -0.20f * eyeHalf;
        const float dx = u - eyeU;
        const float dy = rel - eyeV;
        const float distance = std::sqrt(dx * dx + dy * dy);
        constexpr float radius = 0.132f;
        if (distance < radius) {
            out.over(pal.outline, 1.0f);
            if (distance < radius * 0.80f) out.over(pal.iris, 1.0f);
            if (distance < radius * 0.51f) out.over(rgb(17, 17, 25), 1.0f);
            const float glintX = dx + 0.034f;
            const float glintY = dy + 0.036f;
            if (glintX * glintX + glintY * glintY < sq(radius * 0.20f)) {
                out.over(rgb(255, 255, 250), 1.0f);
            }
        }
    }
    (void)bodyDepth;
}

struct AngelPalette {
    Color back;
    Color mid;
    Color belly;
    Color highlight;
    Color bar;
    Color finBase;
    Color finTip;
    Color outline;
    Color iris;
};

AngelPalette angelPalette(int variant) {
    if (variant % 2 == 1) {
        return {rgb(150, 102, 55), rgb(235, 203, 149), rgb(255, 243, 209),
                rgb(255, 252, 231), rgb(77, 51, 34), rgb(226, 184, 121),
                rgb(128, 82, 45), rgb(49, 33, 23), rgb(255, 190, 82)};
    }
    return {rgb(73, 110, 132), rgb(190, 221, 222), rgb(252, 247, 230),
            rgb(255, 255, 247), rgb(18, 37, 53), rgb(127, 176, 190),
            rgb(43, 83, 105), rgb(11, 31, 45), rgb(255, 168, 62)};
}

float angelRidge(float u, float front, float apex, float back, float height) {
    if (u > front || u < back) return 0.0f;
    if (u >= apex) {
        const float t = (front - u) / (front - apex);
        return height * std::pow(clampFloat(t, 0.0f, 1.0f), 0.72f);
    }
    const float t = (u - back) / (apex - back);
    return height * std::pow(clampFloat(t, 0.0f, 1.0f), 0.92f);
}

void drawAngelfishSample(int variant, float u, float v, float phase, float amplitude,
                         Sample& out) {
    const AngelPalette pal = angelPalette(variant);
    const float bendWeight = clampFloat((1.0f - u) / 2.65f, 0.0f, 1.0f);
    const float bend = amplitude * std::pow(bendWeight, 1.55f) *
                       std::sin(phase - bendWeight * 5.8f);
    const float rel = v - bend;
    const float absRel = std::fabs(rel);
    auto bodyHalf = [](float x) {
        if (std::fabs(x) >= 1.0f) return 0.0f;
        return 0.56f * std::pow(std::max(0.0f, 1.0f - x * x), 0.58f);
    };
    auto mixBar = [&pal](Color c, float uPosition, float alpha) {
        static constexpr float centers[4] = {0.43f, -0.05f, -0.47f, -0.82f};
        static constexpr float widths[4] = {0.082f, 0.118f, 0.103f, 0.087f};
        for (int i = 0; i < 4; ++i) {
            const float distance = std::fabs(uPosition - centers[i]);
            if (distance < widths[i]) {
                const float edge = clampFloat((widths[i] - distance) /
                                                  (widths[i] * 0.36f),
                                              0.0f, 1.0f);
                c = mixColor(c, pal.bar, alpha * edge);
            }
        }
        return c;
    };

    // Swept, slightly forked tail.
    if (u <= -0.88f && u >= -1.68f && absRel <= 0.49f) {
        const float q = clampFloat((-0.88f - u) / 0.80f, 0.0f, 1.0f);
        const float halfWidth = 0.055f + 0.400f * q;
        const float notch = -1.68f + 0.255f * (1.0f - clampFloat(absRel / 0.45f, 0.0f, 1.0f));
        if (absRel <= halfWidth && u >= notch) {
            const float ray = 0.5f + 0.5f * std::sin(std::atan2(rel, u + 0.91f) * 15.0f -
                                                     phase * 0.65f);
            Color c = mixColor(pal.finBase, pal.finTip,
                               clampFloat(0.16f + 0.70f * q + 0.08f * ray, 0.0f, 1.0f));
            c = mixBar(c, u, 0.34f);
            if (q > 0.93f || absRel > halfWidth - 0.040f || u < notch + 0.042f) {
                c = mixColor(c, pal.outline, 0.62f);
            }
            out.over(c, 0.86f);
        }
    }

    // Tall dorsal sail, the signature angelfish silhouette.
    {
        const float ridge = angelRidge(u, 0.40f, -0.30f, -1.04f, 0.92f);
        const float bh = bodyHalf(u);
        if (ridge > 0.002f && rel < -bh + 0.07f && rel > -bh - ridge) {
            const float h = clampFloat((-rel - bh) / ridge, 0.0f, 1.0f);
            Color c = mixColor(pal.finBase, pal.finTip, std::pow(h, 0.82f));
            c = mixBar(c, u, 0.42f);
            const float rays = 0.5f + 0.5f * std::sin((u * 33.0f + h * 3.0f) + phase * 0.25f);
            c = mixColor(c, pal.highlight, 0.07f * rays);
            if (h > 0.92f || rel < -bh - ridge + 0.036f) {
                c = mixColor(c, pal.outline, 0.64f);
            }
            if (u < -0.93f || u > 0.35f) c = mixColor(c, pal.outline, 0.46f);
            out.over(c, 0.90f);
        }
    }

    // Long trailing anal fin below.
    {
        const float ridge = angelRidge(u, 0.18f, -0.35f, -1.04f, 0.82f);
        const float bh = bodyHalf(u);
        if (ridge > 0.002f && rel > bh - 0.07f && rel < bh + ridge) {
            const float h = clampFloat((rel - bh) / ridge, 0.0f, 1.0f);
            Color c = mixColor(pal.finBase, pal.finTip, std::pow(h, 0.82f));
            c = mixBar(c, u, 0.42f);
            const float rays = 0.5f + 0.5f * std::sin((u * 31.0f + h * 3.0f) + phase * 0.25f);
            c = mixColor(c, pal.highlight, 0.07f * rays);
            if (h > 0.92f || rel > bh + ridge - 0.036f) {
                c = mixColor(c, pal.outline, 0.64f);
            }
            if (u < -0.93f || u > 0.14f) c = mixColor(c, pal.outline, 0.46f);
            out.over(c, 0.90f);
        }
    }

    // Tall, laterally compressed silver body with four dark bars.
    const float bh = bodyHalf(u);
    if (bh > 0.0f && absRel < bh) {
        const float t = clampFloat(rel / bh, -1.0f, 1.0f);
        Color c = mixColor(pal.back, pal.mid, smoothstep(-1.0f, -0.05f, t));
        c = mixColor(c, pal.belly, smoothstep(0.0f, 0.96f, t));
        c = mixBar(c, u, 0.91f);
        const float shine = std::exp(-sq((t + 0.48f) / 0.22f));
        c = mixColor(c, pal.highlight, 0.26f * shine);
        const float edge = std::min(bh - absRel, (1.0f - std::fabs(u)) * 1.10f);
        if (edge < 0.062f) c = mixColor(c, pal.outline, 0.88f);
        if (edge >= 0.072f && u > 0.12f && u < 0.46f) {
            const float gu = (u - 0.40f) / 0.17f;
            const float gv = (rel + 0.035f * bh) / (0.80f * bh);
            const float ring = std::sqrt(gu * gu + gv * gv);
            if (std::fabs(ring - 1.0f) < 0.07f) c = mixColor(c, pal.outline, 0.34f);
        }
        if (u > 0.88f && std::fabs(rel - 0.13f * bh) < 0.043f) {
            c = mixColor(c, pal.outline, 0.84f);
        }
        out.over(c, 1.0f);
    }

    // Pectoral fin: longer and narrower than the goldfish's.
    {
        const float baseU = 0.11f;
        const float baseV = 0.115f;
        const float du = u - baseU;
        const float dv = rel - baseV;
        const float along = du * -0.82f + dv * 0.57f;
        const float across = du * -0.57f + dv * -0.82f;
        const float length = 0.47f;
        if (along > 0.0f && along < length) {
            const float q = along / length;
            const float flutter = 0.84f + 0.16f * std::sin(phase * 0.82f + 0.8f);
            const float halfWidth = (0.030f + 0.075f * q) * flutter;
            if (std::fabs(across) < halfWidth) {
                Color c = mixColor(pal.finTip, pal.finBase, 0.16f + 0.64f * q);
                if (std::fabs(across) > halfWidth - 0.021f || q > 0.94f) {
                    c = mixColor(c, pal.outline, 0.38f);
                }
                out.over(c, 0.70f);
            }
        }
    }

    // Warm amber eye, outlined in charcoal.
    {
        constexpr float eyeU = 0.56f;
        const float eyeHalf = bodyHalf(eyeU);
        const float eyeV = -0.17f * eyeHalf;
        const float dx = u - eyeU;
        const float dy = rel - eyeV;
        const float distance = std::sqrt(dx * dx + dy * dy);
        constexpr float radius = 0.140f;
        if (distance < radius) {
            out.over(pal.outline, 1.0f);
            if (distance < radius * 0.80f) out.over(pal.iris, 1.0f);
            if (distance < radius * 0.50f) out.over(rgb(19, 16, 19), 1.0f);
            const float glintX = dx + 0.032f;
            const float glintY = dy + 0.036f;
            if (glintX * glintX + glintY * glintY < sq(radius * 0.20f)) {
                out.over(rgb(255, 254, 241), 1.0f);
            }
        }
    }
}

void drawTetraSample(int variant, float u, float v, float phase, float amplitude,
                     Sample& out) {
    const float bendWeight = clampFloat((1.0f - u) / 2.55f, 0.0f, 1.0f);
    const float bend = amplitude * std::pow(bendWeight, 1.50f) *
                       std::sin(phase - bendWeight * 5.4f);
    const float rel = v - bend;
    const float absRel = std::fabs(rel);
    auto bodyHalf = [](float x) {
        if (std::fabs(x) >= 1.0f) return 0.0f;
        return 0.30f * std::pow(std::max(0.0f, 1.0f - x * x), 0.54f);
    };
    const Color finBase = variant % 2 == 0 ? rgb(59, 174, 202) : rgb(72, 184, 199);
    const Color finTip = rgb(191, 248, 246);
    const Color outline = rgb(6, 29, 47);

    // Translucent forked tail with a pale blue cast.
    if (u <= -0.91f && u >= -1.60f && absRel <= 0.44f) {
        const float q = clampFloat((-0.91f - u) / 0.69f, 0.0f, 1.0f);
        const float halfWidth = 0.050f + 0.38f * q;
        const float notch = -1.60f + 0.23f * (1.0f - clampFloat(absRel / 0.42f, 0.0f, 1.0f));
        if (absRel <= halfWidth && u >= notch) {
            Color c = mixColor(finBase, finTip, 0.18f + 0.55f * q);
            const float ray = 0.5f + 0.5f * std::sin(std::atan2(rel, u + 0.93f) * 11.0f -
                                                     phase * 0.9f);
            c = mixColor(c, finTip, 0.16f * ray);
            if (q > 0.94f || absRel > halfWidth - 0.026f) c = mixColor(c, outline, 0.42f);
            out.over(c, 0.80f);
        }
    }

    // Tiny dorsal fin.
    if (u > -0.32f && u < 0.25f) {
        const float frac = (u + 0.32f) / 0.57f;
        const float ridge = 0.16f *
                            std::pow(clampFloat(std::sin(kPi * frac), 0.0f, 1.0f), 0.78f);
        const float bh = bodyHalf(u);
        if (ridge > 0.002f && rel < -bh + 0.045f && rel > -bh - ridge) {
            const float h = clampFloat((-rel - bh) / ridge, 0.0f, 1.0f);
            Color c = mixColor(finBase, finTip, 0.25f + 0.6f * h);
            if (h > 0.93f) c = mixColor(c, outline, 0.35f);
            out.over(c, 0.82f);
        }
    }

    // Tiny anal fin.
    if (u > -0.43f && u < 0.05f) {
        const float frac = (u + 0.43f) / 0.48f;
        const float ridge = 0.135f *
                            std::pow(clampFloat(std::sin(kPi * frac), 0.0f, 1.0f), 0.80f);
        const float bh = bodyHalf(u);
        if (ridge > 0.002f && rel > bh - 0.045f && rel < bh + ridge) {
            const float h = clampFloat((rel - bh) / ridge, 0.0f, 1.0f);
            Color c = mixColor(finBase, finTip, 0.3f + 0.55f * h);
            if (h > 0.93f) c = mixColor(c, outline, 0.35f);
            out.over(c, 0.82f);
        }
    }

    const float bh = bodyHalf(u);
    if (bh > 0.0f && absRel < bh) {
        const float t = clampFloat(rel / bh, -1.0f, 1.0f);
        Color c = mixColor(rgb(14, 63, 89), rgb(56, 166, 190),
                           smoothstep(-1.0f, -0.10f, t));
        c = mixColor(c, rgb(190, 243, 242), smoothstep(0.0f, 0.92f, t));

        // Electric blue neon stripe along the upper flank.
        const float stripeStart = clampFloat((0.86f - u) / 0.14f, 0.0f, 1.0f);
        const float stripeEnd = clampFloat((u + 0.94f) / 0.10f, 0.0f, 1.0f);
        const float stripeLength = stripeStart * stripeEnd;
        const float blueCenter = -0.26f + 0.05f * std::sin(u * 5.0f);
        const float blueWidth = 0.245f - 0.030f * std::fabs(u);
        if (stripeLength > 0.0f && std::fabs(t - blueCenter) < blueWidth) {
            const float edge = 1.0f - std::fabs(t - blueCenter) / blueWidth;
            c = mixColor(c, rgb(25, 222, 255), 0.98f * stripeLength * clampFloat(edge * 2.3f, 0.0f, 1.0f));
            const float core = 1.0f - std::fabs(t - blueCenter) / (blueWidth * 0.44f);
            if (core > 0.0f) {
                c = mixColor(c, rgb(183, 255, 255), 0.76f * stripeLength * clampFloat(core, 0.0f, 1.0f));
            }
        }

        // Flame-red rear belly.
        const float redFront = clampFloat((0.19f - u) / 0.10f, 0.0f, 1.0f);
        const float redRear = clampFloat((u + 0.97f) / 0.08f, 0.0f, 1.0f);
        const float redCenter = 0.33f + 0.07f * std::sin((u + 0.4f) * 4.0f);
        const float redWidth = 0.265f + 0.035f * clampFloat(-u, 0.0f, 1.0f);
        if (redFront > 0.0f && redRear > 0.0f && std::fabs(t - redCenter) < redWidth) {
            const float edge = 1.0f - std::fabs(t - redCenter) / redWidth;
            c = mixColor(c, rgb(255, 43, 65), 0.96f * redFront * redRear *
                                               clampFloat(edge * 2.2f, 0.0f, 1.0f));
            const float core = 1.0f - std::fabs(t - redCenter) / (redWidth * 0.42f);
            if (core > 0.0f) {
                c = mixColor(c, rgb(255, 130, 98), 0.65f * redFront * redRear *
                                                       clampFloat(core, 0.0f, 1.0f));
            }
        }

        const float edge = std::min(bh - absRel, (1.0f - std::fabs(u)) * 1.05f);
        if (edge < 0.046f) c = mixColor(c, outline, 0.86f);
        if (u > 0.885f && std::fabs(rel - 0.20f * bh) < 0.043f) {
            c = mixColor(c, outline, 0.78f);
        }
        out.over(c, 1.0f);
    }

    // Big eye for a tiny fish.
    {
        constexpr float eyeU = 0.61f;
        const float eyeHalf = bodyHalf(eyeU);
        const float eyeV = -0.20f * eyeHalf;
        const float dx = u - eyeU;
        const float dy = rel - eyeV;
        const float distance = std::sqrt(dx * dx + dy * dy);
        constexpr float radius = 0.162f;
        if (distance < radius) {
            out.over(outline, 1.0f);
            if (distance < radius * 0.79f) out.over(rgb(213, 249, 244), 1.0f);
            if (distance < radius * 0.51f) out.over(rgb(8, 24, 34), 1.0f);
            const float glintX = dx + 0.020f;
            const float glintY = dy + 0.025f;
            if (glintX * glintX + glintY * glintY < sq(radius * 0.21f)) {
                out.over(rgb(255, 255, 249), 1.0f);
            }
        }
    }
}

}  // namespace

void renderFishSprites(const FishSchool& school, const TankGeometry& geometry, int superSample,
                       const std::vector<float>& waterCover, std::vector<Color>& pixels) {
    if (school.count() <= 0 || geometry.cols <= 0 || geometry.pixelHeight <= 0 ||
        superSample <= 0) {
        return;
    }
    const int width = geometry.cols * superSample;
    const int height = geometry.pixelHeight * superSample;
    const std::size_t expected = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (pixels.size() != expected || waterCover.size() != expected) return;
    const float pixelsPerMetre =
        static_cast<float>(geometry.innerWidth) / std::max(1.0e-5f, geometry.worldWidth);
    if (pixelsPerMetre <= 0.0f) return;

    for (const Fish& fish : school.fish()) {
        const float cx = geometry.innerX0 + fish.pos.x / std::max(1.0e-5f, geometry.worldWidth) *
                                              static_cast<float>(geometry.innerWidth);
        const float cy = geometry.innerY0 +
                         (1.0f - fish.pos.y / std::max(1.0e-5f, geometry.worldHeight)) *
                             static_cast<float>(geometry.innerHeight);
        const float unit = fish.bodyLength * pixelsPerMetre * 0.5f;
        if (!(unit > 0.01f) || !std::isfinite(cx) || !std::isfinite(cy)) continue;

        float extentX = 1.74f;
        float extentY = 0.96f;
        switch (fish.species) {
            case FishSpecies::Angelfish:
                extentY = 1.52f;
                break;
            case FishSpecies::NeonTetra:
                extentX = 1.66f;
                extentY = 0.56f;
                break;
            case FishSpecies::Goldfish:
            case FishSpecies::CalicoGoldfish:
            default:
                break;
        }
        const float radiusSuper =
            std::sqrt(extentX * extentX + extentY * extentY) * unit * static_cast<float>(superSample) + 2.0f;
        const float centerX = cx * static_cast<float>(superSample);
        const float centerY = cy * static_cast<float>(superSample);
        const int x0 = std::max(0, static_cast<int>(std::floor(centerX - radiusSuper)));
        const int x1 = std::min(width - 1, static_cast<int>(std::ceil(centerX + radiusSuper)));
        const int y0 = std::max(0, static_cast<int>(std::floor(centerY - radiusSuper)));
        const int y1 = std::min(height - 1, static_cast<int>(std::ceil(centerY + radiusSuper)));
        const float cosA = std::cos(fish.angle);
        const float sinA = std::sin(fish.angle);

        for (int y = y0; y <= y1; ++y) {
            const float nativeY = (static_cast<float>(y) + 0.5f) / static_cast<float>(superSample);
            const float dy = (nativeY - cy) / unit;
            for (int x = x0; x <= x1; ++x) {
                const std::size_t idx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(x);
                const float cover = waterCover[idx];
                if (cover <= 0.005f) continue;
                const float nativeX =
                    (static_cast<float>(x) + 0.5f) / static_cast<float>(superSample);
                const float dx = (nativeX - cx) / unit;
                const float u = dx * cosA - dy * sinA;
                const float v = dx * sinA + dy * cosA;
                Sample sample;
                switch (fish.species) {
                    case FishSpecies::Goldfish:
                    case FishSpecies::CalicoGoldfish:
                        drawGoldfishSample(fish.species, fish.variant, u, v, fish.wavePhase,
                                           fish.tailAmplitude, sample);
                        break;
                    case FishSpecies::Angelfish:
                        drawAngelfishSample(fish.variant, u, v, fish.wavePhase,
                                            fish.tailAmplitude, sample);
                        break;
                    case FishSpecies::NeonTetra:
                        drawTetraSample(fish.variant, u, v, fish.wavePhase, fish.tailAmplitude,
                                        sample);
                        break;
                    default:
                        break;
                }
                if (sample.alpha <= 0.004f) continue;
                pixels[idx] = mixColor(pixels[idx], sample.color(),
                                       clampFloat(sample.alpha * cover, 0.0f, 1.0f));
            }
        }
    }
}

}  // namespace slosh
