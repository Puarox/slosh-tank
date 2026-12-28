#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "color.hpp"
#include "hud.hpp"
#include "tank_renderer.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace slosh {

enum class ColorMode {
    TrueColor,
    Ansi256,
};

struct TerminalEvents {
    std::vector<unsigned> keys;  // Virtual-key codes, one entry per fresh press.
    bool resized = false;
};

// Owns the console state for the duration of the program: UTF-8 output, VT
// processing, raw-ish keyboard input, hidden cursor, and the alternate screen.
// Destructor (and close()) restore the user's terminal.
class TerminalSession {
public:
    TerminalSession();
    ~TerminalSession();

    TerminalSession(const TerminalSession&) = delete;
    TerminalSession& operator=(const TerminalSession&) = delete;

    bool open(ColorMode mode, std::wstring* errorOut = nullptr);
    void close();
    [[nodiscard]] bool isOpen() const { return open_; }
    [[nodiscard]] ColorMode colorMode() const { return colorMode_; }

    void write(std::string_view bytes);
    [[nodiscard]] bool writeFailed() const { return writeFailed_; }
    [[nodiscard]] std::uint64_t bytesWritten() const { return bytesWritten_; }

    [[nodiscard]] bool querySize(int& columns, int& rows) const;
    [[nodiscard]] TerminalEvents pollEvents();

    void setStopFlag(std::atomic<bool>* flag);
    void setTitle(const std::wstring& title);

private:
    void* inputHandle_ = nullptr;   // HANDLE without dragging windows.h into the header.
    void* outputHandle_ = nullptr;
    unsigned long originalInputMode_ = 0;
    unsigned long originalOutputMode_ = 0;
    unsigned int originalOutputCodePage_ = 0;
    std::wstring originalTitle_;
    bool inputUsable_ = false;
    bool open_ = false;
    bool writeFailed_ = false;
    bool keysDown_[256] = {};
    ColorMode colorMode_ = ColorMode::TrueColor;
    std::uint64_t bytesWritten_ = 0;
};

// Differential half-block painter. Only changed cells are sent, with explicit
// cursor moves for gaps. This keeps a 60 FPS tank quiet on a console transport
// that was designed for human-speed text.
class FramePainter {
public:
    explicit FramePainter(TerminalSession& terminal);

    void invalidate();
    void beginFrame();
    void drawTank(int screenTopRow, const std::vector<TankCell>& cells, int columns, int tankRows);
    void drawHudLine(int screenRow, const std::vector<TextSpan>& spans, Color background,
                     int columns);
    void endFrame();
    [[nodiscard]] std::size_t lastFrameBytes() const { return lastFrameBytes_; }

private:
    void appendStyle(Color foreground, Color background, bool bold);
    void appendCursor(int row0, int col0);
    void appendUtf8(const std::wstring& text);
    void flush();
    [[nodiscard]] int xtermIndex(Color c) const;

    TerminalSession& terminal_;
    std::string buffer_;
    std::vector<TankCell> tankCache_;
    std::vector<std::uint8_t> tankValid_;
    int cacheColumns_ = 0;
    int cacheRows_ = 0;
    int cursorRow_ = -1;
    int cursorCol_ = -1;
    Color currentFg_ = 0;
    Color currentBg_ = 0;
    bool currentBold_ = false;
    bool styleValid_ = false;
    std::size_t lastFrameBytes_ = 0;
    mutable std::unordered_map<Color, int> xtermCache_;
};

}  // namespace slosh
