#include "hud.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace slosh {

namespace {

constexpr Color kBg = rgb(5, 12, 20);
constexpr Color kHeaderSubBg = rgb(7, 18, 29);
constexpr Color kFooterTraceBg = rgb(6, 15, 24);
constexpr Color kAccent = rgb(104, 235, 224);
constexpr Color kAccentSoft = rgb(65, 190, 192);
constexpr Color kBright = rgb(230, 252, 250);
constexpr Color kText = rgb(191, 224, 230);
constexpr Color kMuted = rgb(113, 151, 163);
constexpr Color kFaint = rgb(65, 99, 114);
constexpr Color kLive = rgb(111, 238, 174);
constexpr Color kAmber = rgb(255, 196, 105);
constexpr Color kRed = rgb(255, 132, 132);

bool isWide(char32_t c) {
    return (c >= 0x1100 && c <= 0x115F) || (c >= 0x2329 && c <= 0x232A) ||
           (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) ||
           (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFE10 && c <= 0xFE19) || (c >= 0xFE30 && c <= 0xFE6F) ||
           (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6);
}

bool isCombining(char32_t c) {
    return (c >= 0x0300 && c <= 0x036F) || (c >= 0x1AB0 && c <= 0x1AFF) ||
           (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x20D0 && c <= 0x20FF) ||
           (c >= 0xFE20 && c <= 0xFE2F);
}

int charWidth(wchar_t wc) {
    const char32_t c = static_cast<char32_t>(wc);
    if (isCombining(c)) return 0;
    return isWide(c) ? 2 : 1;
}

int spansWidth(const std::vector<TextSpan>& spans) {
    int total = 0;
    for (const TextSpan& s : spans) total += displayWidth(s.text);
    return total;
}

void append(std::vector<TextSpan>& out, std::wstring text, Color fg, bool bold = false) {
    if (text.empty()) return;
    out.push_back(TextSpan{std::move(text), fg, bold});
}

std::wstring spaces(int count) {
    return count > 0 ? std::wstring(static_cast<size_t>(count), L' ') : std::wstring();
}

std::wstring signedOne(float value) {
    if (std::fabs(value) < 0.05f) value = 0.0f;
    wchar_t buffer[24];
    std::swprintf(buffer, 24, L"%+05.1f", static_cast<double>(value));
    return std::wstring(buffer);
}

std::vector<TextSpan> dropFromEndToFit(std::vector<TextSpan> spans, int maxWidth) {
    int total = spansWidth(spans);
    while (total > maxWidth && !spans.empty()) {
        const int w = displayWidth(spans.back().text);
        total -= w;
        spans.pop_back();
    }
    return spans;
}

std::vector<TextSpan> compose(const std::vector<TextSpan>& rawLeft,
                              const std::vector<TextSpan>& rawRight,
                              int columns, Color padColor) {
    std::vector<TextSpan> left = rawLeft;
    std::vector<TextSpan> right = rawRight;
    int leftW = spansWidth(left);
    int rightW = spansWidth(right);
    if (leftW + rightW + (right.empty() ? 0 : 1) > columns) {
        left = dropFromEndToFit(std::move(left), std::max(0, columns - rightW - 1));
        leftW = spansWidth(left);
    }
    if (leftW + rightW > columns) {
        const int room = std::max(0, columns - leftW);
        std::vector<TextSpan> compact;
        for (const TextSpan& span : right) {
            if (room <= 0) break;
            const int w = displayWidth(span.text);
            if (w <= room) {
                compact.push_back(span);
            } else {
                const std::wstring cut = truncateToWidth(span.text, room);
                if (!cut.empty()) compact.push_back({cut, span.foreground, span.bold});
                break;
            }
        }
        right = std::move(compact);
        rightW = spansWidth(right);
    }
    std::vector<TextSpan> line;
    line.reserve(left.size() + right.size() + 2);
    for (TextSpan& s : left) line.push_back(std::move(s));
    int gap = columns - leftW - rightW;
    if (gap > 0) append(line, spaces(gap), padColor);
    for (TextSpan& s : right) line.push_back(std::move(s));
    return line;
}

std::vector<TextSpan> buildSensorBadge(const HudInput& input) {
    std::vector<TextSpan> right;
    if (input.paused) append(right, L"|| PAUSED   ", kAmber, true);
    if (input.sensorDemo) {
        append(right, L"演示模式  ", kMuted);
        append(right, L"[ DEMO ]", kAmber, true);
    } else if (input.sensorLive) {
        append(right, L"窗口传感  ", kMuted);
        append(right, L"[ LIVE ]", kLive, true);
    } else if (input.sensorFound) {
        append(right, L"窗口传感  ", kMuted);
        append(right, L"[ 已暂停 ]", kAmber, true);
    } else {
        append(right, L"窗口传感  ", kMuted);
        append(right, L"[ 离线 ]", kRed, true);
    }
    return right;
}

}  // namespace

int displayWidth(std::wstring_view text) {
    int width = 0;
    for (wchar_t wc : text) width += charWidth(wc);
    return width;
}

std::wstring truncateToWidth(std::wstring_view text, int maxWidth) {
    if (maxWidth <= 0) return {};
    std::wstring out;
    int width = 0;
    for (wchar_t wc : text) {
        const int cw = charWidth(wc);
        if (width + cw > maxWidth) break;
        out.push_back(wc);
        width += cw;
    }
    return out;
}

HudFrame buildHud(const HudInput& in) {
    HudFrame frame;
    const int columns = std::max(40, in.columns);
    frame.headerTopBg = kBg;
    frame.headerSubBg = kHeaderSubBg;
    frame.footerHintBg = kBg;
    frame.footerTraceBg = kFooterTraceBg;

    // ---- Brand and sensor state ------------------------------------------
    {
        std::vector<TextSpan> left;
        append(left, L"~", kAccent, true);
        append(left, L" ", kAccent);
        append(left, L"S L O S H", kBright, true);
        append(left, L"  ", kText);
        append(left, L"晃动水槽", kText);
        if (columns >= 96) append(left, L"   /   INERTIAL AQUARIUM", kFaint);
        frame.headerTop = compose(left, buildSensorBadge(in), columns, kFaint);
    }

    // ---- Live telemetry ---------------------------------------------------
    {
        std::vector<TextSpan> left;
        const bool moving = std::fabs(in.shakeX) + std::fabs(in.shakeY) > 0.3f;
        append(left, L"SHAKE ", kMuted);
        append(left, L"X ", kFaint);
        append(left, signedOne(in.shakeX), moving ? kAmber : kMuted, moving);
        append(left, L"  Y ", kFaint);
        append(left, signedOne(in.shakeY), moving ? kAmber : kMuted, moving);
        append(left, L" m/s²", kMuted);
        append(left, L"  |  ", kFaint);
        append(left, L"FLOW ", kMuted);
        wchar_t flowBuffer[24];
        std::swprintf(flowBuffer, 24, L"%.2f", static_cast<double>(std::max(0.0f, in.flowSpeed)));
        append(left, flowBuffer, in.flowSpeed > 0.22f ? kAccent : kText, in.flowSpeed > 0.22f);
        append(left, L" m/s", kMuted);

        std::vector<TextSpan> right;
        if (columns >= 104) {
            append(right, L"PBF 240 Hz", kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"N " + std::to_wstring(in.particles), kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"NAIWA " + std::to_wstring(in.naiwaCount),
                   in.naiwaCount > 0 ? kText : kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"FPS " + std::to_wstring(in.fps), kText);
        } else if (columns >= 88) {
            append(right, L"PBF", kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"N " + std::to_wstring(in.particles), kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"NAIWA " + std::to_wstring(in.naiwaCount),
                   in.naiwaCount > 0 ? kText : kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"FPS " + std::to_wstring(in.fps), kText);
        } else {
            append(right, L"N " + std::to_wstring(in.particles), kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"NAIWA " + std::to_wstring(in.naiwaCount),
                   in.naiwaCount > 0 ? kText : kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"FPS " + std::to_wstring(in.fps), kText);
        }
        frame.headerSub = compose(left, right, columns, kFaint);
    }

    // ---- Hint line (or a transient notice) --------------------------------
    {
        std::vector<TextSpan> left;
        if (!in.notice.empty()) {
            append(left, L"* ", kAmber, true);
            append(left, in.notice, kAmber, true);
        } else if (in.demo) {
            append(left, L"演示模式：自动施加规则惯性力", kBright, true);
            if (columns >= 95) append(left, L"  /  真实晃动请去掉 --demo 参数", kText);
        } else if (columns >= 92) {
            append(left, L"拖动标题栏左右晃动窗口", kBright, true);
            append(left, in.naiwaCount > 0 ? L"  /  水波会带着奶娃一起晃荡"
                                          : L"  /  惯性会推动水槽里的每一滴水",
                   kText);
        } else {
            append(left, L"拖动标题栏晃动窗口", kBright, true);
            append(left, in.naiwaCount > 0 ? L"  /  水波带着奶娃晃荡"
                                          : L"  /  水会因惯性荡起来",
                   kText);
        }

        std::vector<TextSpan> right;
        const std::wstring pauseKey = in.paused ? L"继续" : L"暂停";
        const std::wstring naiwaKey = in.naiwaCount > 0 ? L"捞奶娃" : L"放奶娃";
        if (columns >= 92) {
            append(right, L"[空格] ", kAccentSoft);
            append(right, L"轻推", kText);
            append(right, L"   [R] ", kAccentSoft);
            append(right, L"重置", kText);
            append(right, L"   [P] ", kAccentSoft);
            append(right, pauseKey, kText);
            append(right, L"   [N] ", kAccentSoft);
            append(right, naiwaKey, kText);
            append(right, L"   [Q] ", kAccentSoft);
            append(right, L"退出", kText);
        } else {
            if (!in.demo) {
                append(right, L"[空格] ", kAccentSoft);
                append(right, L"轻推", kText);
                append(right, L"  ", kText);
            }
            append(right, L"[R] ", kAccentSoft);
            append(right, L"重置", kText);
            append(right, L"  ", kText);
            append(right, L"[P]", kAccentSoft);
            append(right, pauseKey, kText);
            append(right, L"  ", kText);
            append(right, L"[N]", kAccentSoft);
            append(right, naiwaKey, kText);
            append(right, L"  ", kText);
            append(right, L"[Q]", kAccentSoft);
            append(right, L"退出", kText);
        }
        frame.footerHint = compose(left, right, columns, kFaint);
    }

    // ---- Acceleration sparkline ------------------------------------------
    {
        std::vector<TextSpan> left;
        append(left, L"WINDOW TRACE  ", kMuted);
        const int legendWidth = columns >= 80 ? 17 : 10;
        const int barCount = std::clamp(columns - 14 - 3 - legendWidth, 14, 44);
        static const wchar_t* const kBlocks[8] = {L"▁", L"▂", L"▃", L"▄",
                                                  L"▅", L"▆", L"▇", L"█"};
        const int historySize = static_cast<int>(in.shakeHistory.size());
        for (int i = 0; i < barCount; ++i) {
            const int histIndex = historySize - barCount + i;
            float mag = histIndex >= 0 ? in.shakeHistory[static_cast<size_t>(histIndex)] : 0.0f;
            if (!(mag >= 0.0f)) mag = 0.0f;
            const float normalized = std::clamp(mag / 34.0f, 0.0f, 1.0f);
            int level = static_cast<int>(std::lround(normalized * 7.0f));
            level = std::clamp(level, 0, 7);
            Color color = kFaint;
            bool bold = false;
            if (normalized >= 0.05f) color = rgb(43, 100, 117);
            if (normalized >= 0.16f) color = rgb(52, 174, 180);
            if (normalized >= 0.36f) color = rgb(92, 229, 211);
            if (normalized >= 0.62f) color = kAmber;
            if (normalized >= 0.86f) {
                color = rgb(255, 235, 194);
                bold = true;
            }
            if (normalized < 0.01f) level = 0;
            append(left, kBlocks[level], color, bold);
        }
        std::vector<TextSpan> right;
        if (columns >= 80) {
            append(right, L"2D PBF", kMuted);
            append(right, L"  |  ", kFaint);
            append(right, L"240 Hz", kMuted);
        } else {
            append(right, L"PBF 240Hz", kMuted);
        }
        frame.footerTrace = compose(left, right, columns, kFaint);
    }
    return frame;
}

}  // namespace slosh
