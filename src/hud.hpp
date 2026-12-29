#pragma once

#include "color.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace slosh {

struct TextSpan {
    std::wstring text;
    Color foreground = 0;
    bool bold = false;
};

struct HudInput {
    int columns = 120;
    int fps = 60;
    int particles = 0;
    int naiwaCount = 0;
    float shakeX = 0.0f;
    float shakeY = 0.0f;
    float flowSpeed = 0.0f;
    bool sensorFound = false;
    bool sensorLive = false;
    bool sensorDemo = false;
    bool demo = false;
    bool paused = false;
    std::wstring notice;
    std::vector<float> shakeHistory;
};

struct HudFrame {
    std::vector<TextSpan> headerTop;
    std::vector<TextSpan> headerSub;
    std::vector<TextSpan> footerHint;
    std::vector<TextSpan> footerTrace;
    Color headerTopBg = 0;
    Color headerSubBg = 0;
    Color footerHintBg = 0;
    Color footerTraceBg = 0;
};

// Width in terminal cells, treating CJK ideographs/full-width punctuation as
// double-width and the Latin/technical glyphs used by the HUD as single-width.
int displayWidth(std::wstring_view text);
std::wstring truncateToWidth(std::wstring_view text, int maxWidth);

// Builds four complete HUD rows. Every row is padded so its display width is
// exactly columns (assuming the wide-character table above).
HudFrame buildHud(const HudInput& input);

}  // namespace slosh
