#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "hud.hpp"
#include "naiwa.hpp"
#include "simulation.hpp"
#include "tank_renderer.hpp"
#include "terminal.hpp"
#include "window_sensor.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

constexpr int kMinColumns = 72;
constexpr int kMinRows = 20;
constexpr int kHeaderRows = 2;
constexpr int kFooterRows = 2;
constexpr int kPhysicsHz = 240;
constexpr float kDt = 1.0f / static_cast<float>(kPhysicsHz);
constexpr float kGravity = 9.81f;
constexpr float kPi = 3.14159265358979323846f;
constexpr std::uint32_t kSeed = 0x51F15EEDu;
constexpr double kNoticeSeconds = 2.6;

using slosh::Color;
using slosh::ColorMode;
using slosh::NaiwaSchool;
using slosh::FluidSim;
using slosh::FluidTuning;
using slosh::FramePainter;
using slosh::HudFrame;
using slosh::HudInput;
using slosh::MotionReadout;
using slosh::TankCell;
using slosh::TankGeometry;
using slosh::TankRenderer;
using slosh::TerminalSession;
using slosh::TextSpan;
using slosh::WindowSensor;

std::string toUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string out(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), bytes,
                        nullptr, nullptr);
    return out;
}

void writeOut(std::string_view text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

void writeErr(std::string_view text) {
    std::fwrite(text.data(), 1, text.size(), stderr);
    std::fflush(stderr);
}

const char* kHelp = R"(SLOSH — 晃动水槽，水里住着像素奶娃
在命令行里运行的真实二维物理水体。水槽固定在终端窗口上；
拖动窗口标题栏晃动，惯性力会真实地推动每一颗水粒子。
金黄梨形、奶油色大肚皮、深棕色小手的像素奶娃住在真正的水里，
会自己漂游，也会被水波带着晃荡。

用法
  slosh.exe [选项]

玩法
  1. 直接运行 slosh.exe，等水槽出现。
  2. 按住终端窗口的标题栏，左右（也可以上下）晃动并突然停下。
  3. 水会撞向一侧槽壁、溅起、回卷，再慢慢平静下来。
  4. 看看奶娃：它们会自己漂游、偶尔轻轻加速；晃动时被水流推着走，
     水退开后又会游回水里。按 N 可以把奶娃捞走或重新放进去。
  程序每约 1 ms 读取一次真实窗口左上角的位置，换算成窗口加速度，
  再作为惯性力送入 240 Hz 的位置约束流体（PBF）求解器。
  水槽不会被直接“推动”——运动完全由惯性产生。

按键
  [空格]   轻推水体一次（左右方向交替；与窗口晃动无关的辅助操作）
  [N]      放奶娃 / 捞奶娃（默认水槽里有奶娃）
  [R]      重新注水并让奶娃回到水中
  [P]      暂停 / 继续
  [Q] Esc  退出
  也可按 Ctrl+C 正常退出并恢复终端。

选项
  --fps N         渲染帧率，20 到 60，默认 60（物理始终 240 Hz）
  --particles N   目标粒子数，300 到 2200；默认按水槽面积自动选择
  --naiwa N       奶娃的数量，0 到 16；默认按水槽宽度自动选择（0 只表示空缸）
  --color MODE    24 = 24 位真彩色（默认），256 = 256 色回退
  --demo          不读取窗口，改为自动施加 8 秒周期的规则惯性力
  --diagnose      打印窗口传感器诊断并采样 2.5 秒（可在此时拖动窗口）
  --help, -h      显示此帮助
  --version, -v   显示版本

环境与提示
  * 推荐在独立的 Windows Terminal 或 cmd/conhost 窗口中运行。
    VS Code 等 IDE 的内嵌终端可能没有可跟踪的独立窗口；此时右上角
    会显示 [ 离线 ]，空格仍可轻推水体，--demo 可看物理效果。
  * 最小窗口 72 列 x 20 行；窗口拉大后会自动重新注水并继续。
  * 控制台需要支持 ANSI/VT 序列与 UTF-8（Windows 10 1511+ 的
    Windows Terminal / conhost 均支持；真彩色老旧终端用 --color 256）。
  * 调整窗口大小会重置水体；这是有意的，避免槽壁几何突变撕裂流体。
)";

const char* kVersion = "SLOSH 1.2.0\n";

struct Options {
    int fps = 60;
    int particles = 0;  // 0 = automatic
    int naiwa = -1;     // -1 = automatic by width; 0 = empty tank
    ColorMode color = ColorMode::TrueColor;
    bool demo = false;
    bool diagnose = false;
    bool help = false;
    bool version = false;
    std::string error;
};

bool parseInteger(const char* text, int& out) {
    if (!text || !*text) return false;
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (!end || *end != '\0' || value < -100000 || value > 100000) return false;
    out = static_cast<int>(value);
    return true;
}

Options parseOptions(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            options.help = true;
        } else if (arg == "--version" || arg == "-v") {
            options.version = true;
        } else if (arg == "--demo") {
            options.demo = true;
        } else if (arg == "--diagnose") {
            options.diagnose = true;
        } else if (arg == "--fps") {
            if (i + 1 >= argc || !parseInteger(argv[++i], options.fps)) {
                options.error = "--fps needs an integer between 20 and 60";
                return options;
            }
            if (options.fps < 20 || options.fps > 60) {
                options.error = "--fps must be between 20 and 60";
                return options;
            }
        } else if (arg == "--particles") {
            if (i + 1 >= argc || !parseInteger(argv[++i], options.particles)) {
                options.error = "--particles needs an integer between 300 and 2200";
                return options;
            }
            if (options.particles < 300 || options.particles > 2200) {
                options.error = "--particles must be between 300 and 2200";
                return options;
            }
        } else if (arg == "--naiwa") {
            if (i + 1 >= argc || !parseInteger(argv[++i], options.naiwa)) {
                options.error = "--naiwa needs an integer between 0 and 16";
                return options;
            }
            if (options.naiwa < 0 || options.naiwa > 16) {
                options.error = "--naiwa must be between 0 and 16";
                return options;
            }
        } else if (arg == "--color") {
            if (i + 1 >= argc) {
                options.error = "--color needs 24 or 256";
                return options;
            }
            const std::string mode = argv[++i];
            if (mode == "24" || mode == "truecolor" || mode == "auto") {
                options.color = ColorMode::TrueColor;
            } else if (mode == "256" || mode == "8bit") {
                options.color = ColorMode::Ansi256;
            } else {
                options.error = "--color accepts 24 (truecolor) or 256";
                return options;
            }
        } else {
            options.error = "unknown argument: " + arg;
            return options;
        }
    }
    return options;
}

// Sensor diagnostics can run without the full-screen UI, so it is useful even
// when stdout is captured by a script. It samples for 2.5 s; drag the window
// while it runs to see measured acceleration values change.
int runDiagnose() {
    SetConsoleOutputCP(CP_UTF8);
    const HWND console = GetConsoleWindow();
    CONSOLE_SCREEN_BUFFER_INFO info{};
    int cols = 0, rows = 0;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        cols = info.srWindow.Right - info.srWindow.Left + 1;
        rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    }
    DWORD consolePid = 0;
    if (console) GetWindowThreadProcessId(console, &consolePid);

    WindowSensor sensor;
    sensor.start(2.0, 1.0);
    const auto start = std::chrono::steady_clock::now();
    float maxAbsAx = 0.0f, maxAbsAy = 0.0f, maxMag = 0.0f;
    int liveSamples = 0;
    for (int i = 0; i < 125; ++i) {
        const MotionReadout r = sensor.read();
        if (r.live) {
            ++liveSamples;
            maxAbsAx = std::max(maxAbsAx, std::fabs(r.accelerationX));
            maxAbsAy = std::max(maxAbsAy, std::fabs(r.accelerationY));
            maxMag = std::max(maxMag, r.magnitude);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const MotionReadout latest = sensor.read();
    const slosh::SensorDiagnostics diagnostics = sensor.diagnostics();
    sensor.stop();
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    std::printf("SLOSH sensor diagnostics\n");
    std::printf("  console window : 0x%llX  (pid %lu)\n",
                static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(console)),
                static_cast<unsigned long>(consolePid));
    std::printf("  terminal size  : %d x %d cells\n", cols, rows);
    std::printf("  backend        : %s\n", toUtf8(diagnostics.backend).c_str());
    std::printf("  target hwnd    : 0x%llX\n",
                static_cast<unsigned long long>(diagnostics.hwnd));
    std::printf("  target class   : %s\n", toUtf8(diagnostics.windowClass).c_str());
    std::printf("  target title   : %s\n", toUtf8(diagnostics.windowTitle).c_str());
    std::printf("  candidates     : %d\n", diagnostics.candidateWindows);
    std::printf("  polling        : %.0f Hz\n", latest.sampleHz);
    std::printf("  live samples   : %d / 125  (%.2f s)\n", liveSamples, elapsed);
    std::printf("  measured |a|   : max X %.2f, max Y %.2f, peak magnitude %.2f m/s^2\n",
                maxAbsAx, maxAbsAy, maxMag);
    std::printf("  latest         : X %+.2f, Y %+.2f m/s^2  magnitude %.2f\n",
                latest.accelerationX, latest.accelerationY, latest.magnitude);
    if (!diagnostics.found) {
        std::printf("  result         : NO USABLE TOP-LEVEL WINDOW FOUND\n");
        std::printf("                   Run slosh.exe directly in a standalone cmd / Windows Terminal.\n");
    } else if (maxMag < 0.05f) {
        std::printf("  result         : window found, no motion observed during this sample.\n");
        std::printf("                   Run --diagnose again and drag its title bar to see motion.\n");
    } else {
        std::printf("  result         : real window motion detected.\n");
    }
    return 0;
}

int spansWidth(const std::vector<TextSpan>& spans) {
    int total = 0;
    for (const TextSpan& span : spans) total += slosh::displayWidth(span.text);
    return total;
}

std::vector<TextSpan> centeredLine(std::vector<TextSpan> content, int columns) {
    while (spansWidth(content) > columns && !content.empty()) content.pop_back();
    const int width = spansWidth(content);
    const int left = std::max(0, (columns - width) / 2);
    if (left > 0) {
        content.insert(content.begin(),
                       TextSpan{std::wstring(static_cast<size_t>(left), L' '),
                                slosh::rgb(113, 151, 163), false});
    }
    return content;
}

void paintWaitingScreen(FramePainter& painter, int cols, int rows) {
    const Color bg = TankRenderer::backdropColor();
    const Color accent = slosh::rgb(104, 235, 224);
    const Color bright = slosh::rgb(230, 252, 250);
    const Color text = slosh::rgb(191, 224, 230);
    const Color muted = slosh::rgb(113, 151, 163);
    const Color faint = slosh::rgb(65, 99, 114);
    painter.beginFrame();
    for (int r = 0; r < rows; ++r) {
        std::vector<TextSpan> line;
        const int mid = rows / 2;
        if (r == 1) {
            line = centeredLine({{L"~", accent, true},
                                 {L"   S L O S H   ", bright, true},
                                 {L"晃动水槽", text, false}},
                                cols);
        } else if (r == mid - 2) {
            line = centeredLine({{L"请把终端窗口拉大一些", bright, true}}, cols);
        } else if (r == mid - 1) {
            line = centeredLine({{L"至少需要 72 列 x 20 行", accent, true}}, cols);
        } else if (r == mid + 1) {
            line = centeredLine({{L"当前 " + std::to_wstring(cols) + L" 列 x " +
                                      std::to_wstring(rows) + L" 行，拉大后会自动开始",
                                  muted, false}},
                                cols);
        } else if (r == rows - 2) {
            line = centeredLine({{L"[Q] 退出", faint, false}}, cols);
        }
        painter.drawHudLine(r, line, bg, cols);
    }
    painter.endFrame();
}

}  // namespace

int main(int argc, char** argv) {
    Options options = parseOptions(argc, argv);
    if (!options.error.empty()) {
        SetConsoleOutputCP(CP_UTF8);
        writeErr("slosh: " + options.error + "\nRun slosh.exe --help for usage.\n");
        return 2;
    }
    if (options.help) {
        const UINT previous = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        writeOut(kHelp);
        SetConsoleOutputCP(previous);
        return 0;
    }
    if (options.version) {
        writeOut(kVersion);
        return 0;
    }
    if (options.diagnose) return runDiagnose();

    timeBeginPeriod(1);
    std::atomic<bool> quitRequested{false};
    TerminalSession terminal;
    terminal.setStopFlag(&quitRequested);
    std::wstring openError;
    if (!terminal.open(options.color, &openError)) {
        timeEndPeriod(1);
        const std::string detail = toUtf8(openError);
        writeErr("slosh: 无法启动交互式终端界面");
        if (!detail.empty()) writeErr(" (" + detail + ")");
        writeErr("\n请在独立的 Windows Terminal 或 cmd 窗口中直接运行 slosh.exe，且不要重定向标准输出。\n");
        return 1;
    }

    FramePainter painter(terminal);
    TankRenderer renderer;
    FluidSim sim;
    NaiwaSchool naiwas;
    WindowSensor sensor;
    bool sensorStarted = false;
    std::vector<TankCell> tankCells;

    int columns = 0, rows = 0;
    if (!terminal.querySize(columns, rows)) columns = kMinColumns, rows = kMinRows;
    int seenColumns = -1, seenRows = -1;
    int tankRows = 0;
    int targetParticles = 0;
    int autoNaiwaCount = 4;
    int targetNaiwaCount = 0;
    bool naiwaEnabled = options.naiwa != 0;
    TankGeometry geometry = slosh::makeTankGeometry(kMinColumns, kMinRows - 4);
    bool ready = false;
    bool tooSmall = false;
    bool everLaidOut = false;
    bool waitingDirty = true;
    bool paused = false;
    double accumulator = 0.0;
    double demoTime = 0.0;
    int nudgeDirection = 1;
    std::vector<float> shakeHistory;
    shakeHistory.reserve(96);

    const auto appStart = std::chrono::steady_clock::now();
    auto realSeconds = [&]() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - appStart).count();
    };
    std::wstring notice;
    double noticeUntil = -1.0e9;
    auto showNotice = [&](std::wstring text, double seconds = kNoticeSeconds) {
        notice = std::move(text);
        noticeUntil = realSeconds() + seconds;
    };

    const double frameInterval = 1.0 / static_cast<double>(std::clamp(options.fps, 20, 60));
    auto lastFrameTime = std::chrono::steady_clock::now();
    auto nextFrameTime = lastFrameTime;
    double fpsAccum = 0.0;
    int fpsFrames = 0;
    int fpsDisplay = options.fps;
    MotionReadout latestMotion;
    float displayShakeX = 0.0f, displayShakeY = 0.0f;

    auto demoEffectiveAcceleration = [](double t) -> float {
        constexpr double period = 8.0;
        constexpr double driveDuration = 2.6;
        constexpr double frequency = 1.65;
        constexpr double amplitude = 26.0;
        double p = std::fmod(t, period);
        if (p < 0.0) p += period;
        if (p >= driveDuration) return 0.0f;
        const double envelope = std::sin(kPi * p / driveDuration);
        return static_cast<float>(amplitude * envelope *
                                  std::sin(2.0 * kPi * frequency * p));
    };

    auto resetWater = [&](bool settle, bool announce) {
        sim.setTuning(FluidTuning{});
        sim.reset(geometry.worldWidth, geometry.worldHeight, targetParticles, 0.52f, kSeed);
        if (settle) {
            for (int i = 0; i < 180; ++i) sim.step(kDt, {0.0f, -kGravity});
        }
        if (naiwaEnabled && targetNaiwaCount > 0) {
            naiwas.reset(sim, targetNaiwaCount, kSeed);
        } else {
            naiwas.clear();
        }
        accumulator = 0.0;
        demoTime = 0.0;
        shakeHistory.clear();
        paused = false;
        nudgeDirection = 1;
        if (announce) {
            if (naiwas.count() > 0) {
                showNotice(L"水槽已重新注水，奶娃们也回来了，拖动标题栏试试", kNoticeSeconds);
            } else {
                showNotice(L"水槽已重新注水，拖动标题栏试试", kNoticeSeconds);
            }
        }
    };

    auto layout = [&](int newColumns, int newRows, bool userResize) -> bool {
        if (newColumns < kMinColumns || newRows < kMinRows) return false;
        columns = newColumns;
        rows = newRows;
        tankRows = rows - kHeaderRows - kFooterRows;
        geometry = slosh::makeTankGeometry(columns, tankRows);
        renderer.configure(columns, tankRows);
        int desired = options.particles;
        if (desired <= 0) {
            desired = static_cast<int>(std::lround(static_cast<double>(columns) * tankRows * 0.36));
        }
        targetParticles = std::clamp(desired, 300, 2200);
        // Naiwas are rounder and wider than the old swimmers, so fewer fit
        // comfortably across a tank while each one stays crisply readable.
        autoNaiwaCount = std::clamp(static_cast<int>(std::lround(columns / 30.0)), 3, 8);
        if (naiwaEnabled) {
            targetNaiwaCount = options.naiwa > 0 ? options.naiwa : autoNaiwaCount;
        } else {
            targetNaiwaCount = 0;
        }
        resetWater(true, false);
        if (!sensorStarted) {
            sensor.start(geometry.worldWidth, geometry.worldHeight);
            sensorStarted = true;
        } else {
            sensor.setTankSize(geometry.worldWidth, geometry.worldHeight);
        }
        ready = true;
        tooSmall = false;
        waitingDirty = true;
        accumulator = 0.0;
        demoTime = 0.0;
        paused = false;
        shakeHistory.clear();
        displayShakeX = displayShakeY = 0.0f;
        notice.clear();
        noticeUntil = -1.0e9;
        painter.invalidate();
        const auto t = std::chrono::steady_clock::now();
        lastFrameTime = t;
        nextFrameTime = t;
        fpsAccum = 0.0;
        fpsFrames = 0;
        fpsDisplay = options.fps;
        if (userResize) {
            showNotice(naiwas.count() > 0 ? L"窗口尺寸已改变，水槽与奶娃重新安置"
                                       : L"窗口尺寸已改变，水槽重新注水",
                       kNoticeSeconds);
        } else if (!options.demo && !sensor.read().found) {
            showNotice(L"未找到独立终端窗口：请直接运行 exe，再拖动标题栏", 6.0);
        }
        return true;
    };

    while (!quitRequested.load(std::memory_order_relaxed) && !terminal.writeFailed()) {
        const auto now = std::chrono::steady_clock::now();
        if (now < nextFrameTime) {
            std::this_thread::sleep_until(nextFrameTime);
            continue;
        }
        const auto tickNow = std::chrono::steady_clock::now();
        double frameDt = std::chrono::duration<double>(tickNow - lastFrameTime).count();
        lastFrameTime = tickNow;
        frameDt = std::clamp(frameDt, 0.0, 0.06);

        int currentColumns = 0, currentRows = 0;
        if (!terminal.querySize(currentColumns, currentRows)) break;
        const bool sizeChanged = currentColumns != seenColumns || currentRows != seenRows;
        if (sizeChanged) {
            seenColumns = currentColumns;
            seenRows = currentRows;
            columns = currentColumns;
            rows = currentRows;
            if (currentColumns < kMinColumns || currentRows < kMinRows) {
                if (!tooSmall) painter.invalidate();
                tooSmall = true;
                ready = false;
                waitingDirty = true;
            } else {
                const bool wasLaidOut = everLaidOut;
                layout(currentColumns, currentRows, wasLaidOut);
                everLaidOut = true;
                frameDt = 0.0;
            }
        }

        const slosh::TerminalEvents events = terminal.pollEvents();
        for (unsigned vk : events.keys) {
            if (vk == 'Q' || vk == VK_ESCAPE) {
                quitRequested.store(true, std::memory_order_relaxed);
                break;
            }
        }
        if (quitRequested.load(std::memory_order_relaxed)) break;
        for (unsigned vk : events.keys) {
            if (!ready) continue;
            if (vk == 'R') {
                resetWater(true, true);
                const auto t = std::chrono::steady_clock::now();
                lastFrameTime = t;
                nextFrameTime = t;
                frameDt = 0.0;
            } else if (vk == VK_SPACE) {
                if (!paused) {
                    sim.kick({2.05f * static_cast<float>(nudgeDirection), 0.10f});
                    nudgeDirection = -nudgeDirection;
                    showNotice(L"已轻推水体，看它荡起来", 1.8);
                }
            } else if (vk == 'P') {
                paused = !paused;
                accumulator = 0.0;
                if (!paused) {
                    const auto t = std::chrono::steady_clock::now();
                    lastFrameTime = t;
                    nextFrameTime = t;
                    frameDt = 0.0;
                    showNotice(L"继续运行", 1.2);
                } else {
                    showNotice(L"已暂停，按 P 继续", 1.5);
                }
                break;
            } else if (vk == 'N') {
                naiwaEnabled = !naiwaEnabled;
                if (naiwaEnabled) {
                    targetNaiwaCount = options.naiwa > 0 ? options.naiwa : autoNaiwaCount;
                    naiwas.reset(sim, targetNaiwaCount, kSeed);
                    showNotice(L"放进了 " + std::to_wstring(naiwas.count()) +
                                   L" 只奶娃，晃一晃看它们漂",
                               3.0);
                } else {
                    targetNaiwaCount = 0;
                    naiwas.clear();
                    showNotice(L"已把奶娃捞走，再按 N 放回去", 2.2);
                }
                break;
            }
        }

        if (tooSmall) {
            if (waitingDirty) {
                paintWaitingScreen(painter, currentColumns, currentRows);
                waitingDirty = false;
            }
            nextFrameTime = tickNow + std::chrono::milliseconds(40);
            continue;
        }
        if (!ready) {
            nextFrameTime = tickNow + std::chrono::milliseconds(20);
            continue;
        }

        accumulator += frameDt;
        if (accumulator > 0.05) accumulator = 0.05;
        if (!paused) {
            int stepCount = 0;
            while (accumulator >= static_cast<double>(kDt) && stepCount < 16) {
                float effectiveX = 0.0f;
                float effectiveY = -kGravity;
                if (options.demo) {
                    effectiveX = demoEffectiveAcceleration(demoTime);
                } else {
                    latestMotion = sensor.read();
                    if (latestMotion.found && latestMotion.live) {
                        effectiveX = -latestMotion.accelerationX;
                        effectiveY = -kGravity - latestMotion.accelerationY;
                    }
                }
                const slosh::Vec2 effectiveAcceleration{effectiveX, effectiveY};
                sim.step(kDt, effectiveAcceleration);
                if (naiwaEnabled && naiwas.count() > 0) {
                    naiwas.step(kDt, sim, effectiveAcceleration);
                }
                accumulator -= static_cast<double>(kDt);
                if (options.demo) demoTime += static_cast<double>(kDt);
                ++stepCount;
                if (!sim.healthy()) break;
            }
            if (accumulator > 0.035) accumulator = 0.035;
            if (!sim.healthy()) {
                resetWater(true, false);
                showNotice(L"数值异常，已自动重新注水", 3.0);
                frameDt = 0.0;
            } else if (naiwaEnabled && naiwas.count() > 0 && !naiwas.healthy()) {
                naiwas.reset(sim, targetNaiwaCount, kSeed);
                showNotice(L"奶娃们已重新聚拢，继续漂游", 2.0);
            }
        }

        if (sensorStarted) latestMotion = sensor.read();
        if (options.demo) {
            const float effectiveX = demoEffectiveAcceleration(demoTime);
            displayShakeX = -effectiveX;
            displayShakeY = 0.0f;
        } else if (latestMotion.found && latestMotion.live) {
            displayShakeX = latestMotion.accelerationX;
            displayShakeY = latestMotion.accelerationY;
        } else {
            displayShakeX = displayShakeY = 0.0f;
        }
        if (!paused) {
            shakeHistory.push_back(std::sqrt(displayShakeX * displayShakeX +
                                             displayShakeY * displayShakeY));
            if (shakeHistory.size() > 96) shakeHistory.erase(shakeHistory.begin());
        }

        if (frameDt > 0.0) {
            ++fpsFrames;
            fpsAccum += frameDt;
            if (fpsAccum >= 0.5) {
                fpsDisplay = std::clamp(static_cast<int>(std::lround(fpsFrames / fpsAccum)), 1, 999);
                fpsFrames = 0;
                fpsAccum = 0.0;
            }
        }

        const double nowSeconds = realSeconds();
        const std::wstring activeNotice = nowSeconds < noticeUntil ? notice : std::wstring();
        HudInput hud;
        hud.columns = columns;
        hud.fps = fpsDisplay;
        hud.particles = sim.particleCount();
        hud.naiwaCount = naiwas.count();
        hud.shakeX = displayShakeX;
        hud.shakeY = displayShakeY;
        hud.flowSpeed = sim.stats().rmsSpeed;
        hud.sensorDemo = options.demo;
        hud.demo = options.demo;
        hud.paused = paused;
        hud.notice = activeNotice;
        hud.shakeHistory = shakeHistory;
        if (options.demo) {
            hud.sensorFound = true;
            hud.sensorLive = true;
        } else {
            hud.sensorFound = latestMotion.found;
            hud.sensorLive = latestMotion.live;
        }
        const HudFrame hudFrame = slosh::buildHud(hud);

        renderer.render(sim, naiwas, sim.simulationTime(), paused, tankCells);
        painter.beginFrame();
        painter.drawTank(kHeaderRows, tankCells, columns, tankRows);
        painter.drawHudLine(0, hudFrame.headerTop, hudFrame.headerTopBg, columns);
        painter.drawHudLine(1, hudFrame.headerSub, hudFrame.headerSubBg, columns);
        painter.drawHudLine(rows - 2, hudFrame.footerHint, hudFrame.footerHintBg, columns);
        painter.drawHudLine(rows - 1, hudFrame.footerTrace, hudFrame.footerTraceBg, columns);
        painter.endFrame();
        if (terminal.writeFailed()) break;

        nextFrameTime = tickNow + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                       std::chrono::duration<double>(frameInterval));
    }

    if (sensorStarted) sensor.stop();
    terminal.close();
    timeEndPeriod(1);
    return 0;
}
