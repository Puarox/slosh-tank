#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "terminal.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace slosh {

namespace {

std::atomic<bool>* g_stopFlag = nullptr;

BOOL WINAPI consoleControlHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT ||
        type == CTRL_LOGOFF_EVENT || type == CTRL_SHUTDOWN_EVENT) {
        if (g_stopFlag) g_stopFlag->store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}

std::string win32ErrorText(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                       FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring w;
    if (n > 0 && buffer) {
        w.assign(buffer, n);
        while (!w.empty() && (w.back() == L'\r' || w.back() == L'\n')) w.pop_back();
        LocalFree(buffer);
    }
    if (w.empty()) return "Win32 error " + std::to_string(code);
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                          nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(0, bytes)), '\0');
    if (bytes > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), bytes,
                            nullptr, nullptr);
    return out;
}

}  // namespace

TerminalSession::TerminalSession() = default;

TerminalSession::~TerminalSession() { close(); }

void TerminalSession::setStopFlag(std::atomic<bool>* flag) {
    g_stopFlag = flag;
}

bool TerminalSession::open(ColorMode mode, std::wstring* errorOut) {
    if (open_) return true;
    colorMode_ = mode;
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if (hOut == nullptr || hOut == INVALID_HANDLE_VALUE) {
        if (errorOut) *errorOut = L"stdout is not available";
        return false;
    }
    DWORD outMode = 0;
    if (!GetConsoleMode(hOut, &outMode)) {
        if (errorOut) *errorOut = L"stdout is not an interactive console (pipe or file redirection)";
        return false;
    }
    DWORD inMode = 0;
    inputUsable_ = GetConsoleMode(hIn, &inMode) != 0;
    if (!inputUsable_) {
        if (errorOut) *errorOut = L"stdin is not an interactive console";
        return false;
    }

    outputHandle_ = hOut;
    inputHandle_ = hIn;
    originalOutputMode_ = outMode;
    originalInputMode_ = inMode;
    originalOutputCodePage_ = GetConsoleOutputCP();

    wchar_t titleBuffer[1024] = {};
    GetConsoleTitleW(titleBuffer, static_cast<DWORD>(std::size(titleBuffer)));
    originalTitle_ = titleBuffer;

    SetConsoleOutputCP(CP_UTF8);
    DWORD newOutMode = outMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    newOutMode &= ~ENABLE_WRAP_AT_EOL_OUTPUT;
    if (!SetConsoleMode(hOut, newOutMode)) {
        if (errorOut) {
            const std::string detail = win32ErrorText(GetLastError());
            *errorOut = L"this console does not support VT/ANSI sequences: " +
                        std::wstring(detail.begin(), detail.end());
        }
        SetConsoleOutputCP(originalOutputCodePage_);
        outputHandle_ = nullptr;
        inputHandle_ = nullptr;
        return false;
    }
    // Turn off QuickEdit so an accidental click cannot freeze rendering, clear
    // line/echo input and enable key-up + WINDOW_BUFFER_SIZE events.
    DWORD newInMode = inMode;
    newInMode &= ~(ENABLE_QUICK_EDIT_MODE | ENABLE_MOUSE_INPUT | ENABLE_LINE_INPUT |
                   ENABLE_ECHO_INPUT);
    newInMode |= ENABLE_EXTENDED_FLAGS | ENABLE_WINDOW_INPUT;
    if (!SetConsoleMode(hIn, newInMode)) {
        // Non-fatal: keep original input mode; ReadConsoleInput still works.
    }
    SetConsoleTitleW(L"SLOSH | 晃动水槽");
    SetConsoleCtrlHandler(consoleControlHandler, TRUE);
    open_ = true;
    std::memset(keysDown_, 0, sizeof(keysDown_));
    // Alternate screen, hidden cursor, no styles, clear, home.
    write("\x1b[?1049h\x1b[?25l\x1b[0m\x1b[2J\x1b[H");
    return true;
}

void TerminalSession::close() {
    if (!open_) return;
    // Leave sync-update mode, reset styles, show cursor, leave alternate screen.
    write("\x1b[?2026l\x1b[0m\x1b[?25h\x1b[?1049l");
    SetConsoleCtrlHandler(consoleControlHandler, FALSE);
    if (outputHandle_) {
        SetConsoleMode(outputHandle_, originalOutputMode_);
        if (originalOutputCodePage_ != 0) SetConsoleOutputCP(originalOutputCodePage_);
    }
    if (inputHandle_) SetConsoleMode(inputHandle_, originalInputMode_);
    if (!originalTitle_.empty()) SetConsoleTitleW(originalTitle_.c_str());
    open_ = false;
    outputHandle_ = nullptr;
    inputHandle_ = nullptr;
}

void TerminalSession::write(std::string_view bytes) {
    if (!open_ || bytes.empty()) return;
    HANDLE h = static_cast<HANDLE>(outputHandle_);
    size_t offset = 0;
    while (offset < bytes.size()) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(
            std::min<size_t>(bytes.size() - offset, 1024u * 1024u));
        if (!WriteFile(h, bytes.data() + offset, chunk, &written, nullptr) || written == 0) {
            writeFailed_ = true;
            break;
        }
        offset += written;
        bytesWritten_ += written;
    }
}

void TerminalSession::setTitle(const std::wstring& title) {
    if (open_) SetConsoleTitleW(title.c_str());
}

bool TerminalSession::querySize(int& columns, int& rows) const {
    columns = 0;
    rows = 0;
    if (!open_) return false;
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(static_cast<HANDLE>(outputHandle_), &info)) return false;
    columns = static_cast<int>(info.srWindow.Right - info.srWindow.Left + 1);
    rows = static_cast<int>(info.srWindow.Bottom - info.srWindow.Top + 1);
    return columns > 0 && rows > 0;
}

TerminalEvents TerminalSession::pollEvents() {
    TerminalEvents events;
    if (!open_ || !inputUsable_) return events;
    HANDLE hIn = static_cast<HANDLE>(inputHandle_);
    DWORD available = 0;
    if (!GetNumberOfConsoleInputEvents(hIn, &available) || available == 0) return events;
    // Drain in bounded batches so a burst of mouse/resize events cannot starve
    // rendering. 128 records is far more than one frame normally sees.
    const DWORD batch = std::min<DWORD>(available, 128);
    std::vector<INPUT_RECORD> records(batch);
    DWORD read = 0;
    if (!ReadConsoleInputW(hIn, records.data(), batch, &read)) return events;
    for (DWORD i = 0; i < read; ++i) {
        const INPUT_RECORD& rec = records[i];
        if (rec.EventType == KEY_EVENT) {
            const KEY_EVENT_RECORD& key = rec.Event.KeyEvent;
            const unsigned vk = key.wVirtualKeyCode;
            if (vk >= 256) continue;
            if (key.bKeyDown) {
                if (!keysDown_[vk]) {
                    keysDown_[vk] = true;
                    events.keys.push_back(vk);
                }
            } else {
                keysDown_[vk] = false;
            }
        } else if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
            events.resized = true;
        }
    }
    return events;
}

// ---------------------------------------------------------------------------
// FramePainter
// ---------------------------------------------------------------------------

FramePainter::FramePainter(TerminalSession& terminal) : terminal_(terminal) {}

void FramePainter::invalidate() {
    cacheColumns_ = 0;
    cacheRows_ = 0;
    tankCache_.clear();
    tankValid_.clear();
    cursorRow_ = -1;
    cursorCol_ = -1;
    styleValid_ = false;
    // Force a full repaint after a resize.
    buffer_.clear();
    buffer_ += "\x1b[0m\x1b[2J\x1b[H";
    flush();
}

void FramePainter::appendCursor(int row0, int col0) {
    char text[40];
    const int n = std::snprintf(text, sizeof(text), "\x1b[%d;%dH", row0 + 1, col0 + 1);
    if (n > 0) buffer_.append(text, static_cast<size_t>(n));
    cursorRow_ = row0;
    cursorCol_ = col0;
}

int FramePainter::xtermIndex(Color c) const {
    auto found = xtermCache_.find(c);
    if (found != xtermCache_.end()) return found->second;
    static const std::vector<Color> palette = [] {
        std::vector<Color> p;
        p.reserve(256);
        static const int base[16][3] = {
            {0, 0, 0},       {205, 49, 49},    {13, 188, 121},   {229, 229, 16},
            {36, 114, 200},  {188, 63, 188},   {17, 168, 205},   {229, 229, 229},
            {102, 102, 102}, {241, 76, 76},    {35, 209, 139},   {245, 245, 67},
            {59, 142, 234},  {214, 112, 214},  {41, 184, 219},   {255, 255, 255}};
        for (const auto& b : base) p.push_back(rgb(b[0], b[1], b[2]));
        const int levels[6] = {0, 95, 135, 175, 215, 255};
        for (int r = 0; r < 6; ++r)
            for (int g = 0; g < 6; ++g)
                for (int b = 0; b < 6; ++b) p.push_back(rgb(levels[r], levels[g], levels[b]));
        for (int i = 0; i < 24; ++i) {
            const int v = 8 + i * 10;
            p.push_back(rgb(v, v, v));
        }
        return p;
    }();
    int best = 0;
    long long bestDistance = (1LL << 60);
    const int r = redOf(c), g = greenOf(c), b = blueOf(c);
    for (int i = 0; i < static_cast<int>(palette.size()); ++i) {
        const int dr = r - redOf(palette[i]);
        const int dg = g - greenOf(palette[i]);
        const int db = b - blueOf(palette[i]);
        const long long distance = 2LL * dr * dr + 4LL * dg * dg + 3LL * db * db;
        if (distance < bestDistance) {
            bestDistance = distance;
            best = i;
        }
    }
    xtermCache_.emplace(c, best);
    return best;
}

void FramePainter::appendStyle(Color foreground, Color background, bool bold) {
    char text[96];
    int n = 0;
    if (terminal_.colorMode() == ColorMode::TrueColor) {
        if (bold) {
            n = std::snprintf(text, sizeof(text), "\x1b[0;1;38;2;%d;%d;%d;48;2;%d;%d;%dm",
                              redOf(foreground), greenOf(foreground), blueOf(foreground),
                              redOf(background), greenOf(background), blueOf(background));
        } else {
            n = std::snprintf(text, sizeof(text), "\x1b[0;38;2;%d;%d;%d;48;2;%d;%d;%dm",
                              redOf(foreground), greenOf(foreground), blueOf(foreground),
                              redOf(background), greenOf(background), blueOf(background));
        }
    } else {
        n = std::snprintf(text, sizeof(text), "\x1b[0%s;38;5;%d;48;5;%dm", bold ? ";1" : "",
                          xtermIndex(foreground), xtermIndex(background));
    }
    if (n > 0) buffer_.append(text, static_cast<size_t>(n));
    currentFg_ = foreground;
    currentBg_ = background;
    currentBold_ = bold;
    styleValid_ = true;
}

void FramePainter::appendUtf8(const std::wstring& text) {
    if (text.empty()) return;
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return;
    const size_t old = buffer_.size();
    buffer_.resize(old + static_cast<size_t>(bytes));
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), buffer_.data() + old,
                        bytes, nullptr, nullptr);
}

void FramePainter::beginFrame() {
    buffer_.clear();
    buffer_ += "\x1b[?2026h";
    cursorRow_ = -1;
    cursorCol_ = -1;
    styleValid_ = false;
}

void FramePainter::drawTank(int screenTopRow, const std::vector<TankCell>& cells, int columns,
                            int tankRows) {
    if (columns <= 0 || tankRows <= 0 ||
        cells.size() < static_cast<size_t>(columns) * static_cast<size_t>(tankRows))
        return;
    if (cacheColumns_ != columns || cacheRows_ != tankRows) {
        cacheColumns_ = columns;
        cacheRows_ = tankRows;
        tankCache_.assign(cells.begin(), cells.begin() + static_cast<std::ptrdiff_t>(
                                                           static_cast<size_t>(columns) * tankRows));
        tankValid_.assign(static_cast<size_t>(columns) * tankRows, 0);
    }
    static constexpr char kHalfBlock[] = "\xE2\x96\x80";  // U+2580
    for (int r = 0; r < tankRows; ++r) {
        const int row = screenTopRow + r;
        const size_t base = static_cast<size_t>(r) * columns;
        for (int x = 0; x < columns; ++x) {
            const size_t idx = base + static_cast<size_t>(x);
            const TankCell& target = cells[idx];
            if (tankValid_[idx] && tankCache_[idx] == target) continue;
            if (cursorRow_ != row || cursorCol_ != x) appendCursor(row, x);
            if (!styleValid_ || currentFg_ != target.top || currentBg_ != target.bottom ||
                currentBold_) {
                appendStyle(target.top, target.bottom, false);
            }
            buffer_.append(kHalfBlock, 3);
            cursorCol_ = x + 1;
            if (cursorCol_ >= columns) {
                // Wrap is disabled on the console; mark the cursor unknown so
                // the next write moves explicitly instead of assuming a column.
                cursorRow_ = -1;
                cursorCol_ = -1;
            }
            tankCache_[idx] = target;
            tankValid_[idx] = 1;
        }
    }
}

void FramePainter::drawHudLine(int screenRow, const std::vector<TextSpan>& spans, Color background,
                               int columns) {
    appendCursor(screenRow, 0);
    styleValid_ = false;
    int used = 0;
    Color lastFg = rgb(113, 151, 163);
    for (const TextSpan& span : spans) {
        if (used >= columns) break;
        const int w = displayWidth(span.text);
        if (w <= 0) continue;
        std::wstring text = span.text;
        if (used + w > columns) text = truncateToWidth(text, columns - used);
        appendStyle(span.foreground, background, span.bold);
        lastFg = span.foreground;
        appendUtf8(text);
        used += std::min(w, columns - used);
        cursorRow_ = -1;
        cursorCol_ = -1;
    }
    if (used < columns) {
        appendStyle(lastFg, background, false);
        buffer_.append(static_cast<size_t>(columns - used), ' ');
    }
    buffer_ += "\x1b[0m";
    cursorRow_ = screenRow;
    cursorCol_ = -1;
    styleValid_ = false;
}

void FramePainter::endFrame() {
    buffer_ += "\x1b[?2026l";
    lastFrameBytes_ = buffer_.size();
    flush();
}

void FramePainter::flush() {
    terminal_.write(buffer_);
    buffer_.clear();
}

}  // namespace slosh
