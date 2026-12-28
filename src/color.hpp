#pragma once

#include <algorithm>
#include <cstdint>

namespace slosh {

using Color = std::uint32_t;  // 0xRRGGBB

constexpr Color rgb(int r, int g, int b) {
    return (static_cast<Color>(r & 0xFF) << 16) |
           (static_cast<Color>(g & 0xFF) << 8) |
           static_cast<Color>(b & 0xFF);
}

constexpr int redOf(Color c) { return static_cast<int>((c >> 16) & 0xFFu); }
constexpr int greenOf(Color c) { return static_cast<int>((c >> 8) & 0xFFu); }
constexpr int blueOf(Color c) { return static_cast<int>(c & 0xFFu); }

inline Color mixColor(Color a, Color b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    const int r = static_cast<int>(redOf(a) * inv + redOf(b) * t + 0.5f);
    const int g = static_cast<int>(greenOf(a) * inv + greenOf(b) * t + 0.5f);
    const int bl = static_cast<int>(blueOf(a) * inv + blueOf(b) * t + 0.5f);
    return rgb(r, g, bl);
}

inline Color scaleColor(Color c, float factor) {
    const int r = static_cast<int>(redOf(c) * factor + 0.5f);
    const int g = static_cast<int>(greenOf(c) * factor + 0.5f);
    const int b = static_cast<int>(blueOf(c) * factor + 0.5f);
    return rgb(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
}

}  // namespace slosh
