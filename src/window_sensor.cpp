#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "window_sensor.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

namespace slosh {

namespace {

using Clock = std::chrono::steady_clock;

std::wstring classNameOf(HWND hwnd) {
    wchar_t buffer[128] = {};
    const int n = GetClassNameW(hwnd, buffer, static_cast<int>(std::size(buffer)));
    return std::wstring(buffer, static_cast<size_t>(std::max(0, n)));
}

std::wstring titleOf(HWND hwnd) {
    const int n = GetWindowTextLengthW(hwnd);
    if (n <= 0) return {};
    std::wstring text(static_cast<size_t>(n) + 1, L'\0');
    const int written = GetWindowTextW(hwnd, text.data(), n + 1);
    text.resize(static_cast<size_t>(std::max(0, written)));
    return text;
}

bool usableTopLevelWindow(HWND hwnd, RECT* rectOut = nullptr) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return false;
    RECT r{};
    if (!GetWindowRect(hwnd, &r)) return false;
    const long w = r.right - r.left;
    const long h = r.bottom - r.top;
    if (w < 200 || h < 150) return false;
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) return false;
    if (rectOut) *rectOut = r;
    return true;
}

struct WindowSearch {
    HWND best = nullptr;
    int candidates = 0;
    std::vector<HWND> list;
};

WindowSearch findTerminalWindow(HWND consoleWindow, HWND currentTarget) {
    WindowSearch result;
    if (!consoleWindow) return result;

    // Classic conhost: GetConsoleWindow() is the visible frame itself. For
    // ConPTY hosts, it can be a hidden pseudo window owned by the terminal.
    HWND h = consoleWindow;
    for (int depth = 0; depth < 8 && h; ++depth) {
        if (usableTopLevelWindow(h)) {
            result.best = h;
            result.candidates = 1;
            result.list.push_back(h);
            return result;
        }
        HWND parent = GetParent(h);
        HWND owner = GetWindow(h, GW_OWNER);
        HWND next = parent ? parent : owner;
        if (!next || next == h) break;
        h = next;
    }

    DWORD consolePid = 0;
    GetWindowThreadProcessId(consoleWindow, &consolePid);
    if (consolePid == 0) return result;

    struct EnumContext {
        DWORD pid = 0;
        std::vector<HWND> windows;
    } context;
    context.pid = consolePid;
    EnumWindows(
        [](HWND hwnd, LPARAM param) -> BOOL {
            auto* ctx = reinterpret_cast<EnumContext*>(param);
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid != ctx->pid) return TRUE;
            if (usableTopLevelWindow(hwnd)) ctx->windows.push_back(hwnd);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&context));
    result.list = context.windows;
    result.candidates = static_cast<int>(context.windows.size());
    if (context.windows.empty()) return result;

    const HWND foreground = GetForegroundWindow();
    for (HWND candidate : context.windows) {
        if (candidate == foreground) {
            result.best = candidate;
            return result;
        }
    }
    for (HWND candidate : context.windows) {
        if (candidate == currentTarget) {
            result.best = candidate;
            return result;
        }
    }
    auto score = [](HWND candidate) {
        int s = 0;
        const std::wstring cls = classNameOf(candidate);
        if (cls == L"CASCADIA_HOSTING_WINDOW_CLASS") s += 100;
        if (cls == L"ConsoleWindowClass") s += 90;
        if (!titleOf(candidate).empty()) s += 20;
        return s;
    };
    result.best = context.windows.front();
    int bestScore = score(result.best);
    for (HWND candidate : context.windows) {
        const int candidateScore = score(candidate);
        if (candidateScore > bestScore) {
            bestScore = candidateScore;
            result.best = candidate;
        }
    }
    return result;
}

std::wstring detectBackend(HWND window) {
    if (window) {
        const std::wstring cls = classNameOf(window);
        if (cls == L"CASCADIA_HOSTING_WINDOW_CLASS") return L"Windows Terminal";
        if (cls == L"ConsoleWindowClass") return L"Console Host";
    }
    wchar_t wt[8] = {};
    if (GetEnvironmentVariableW(L"WT_SESSION", wt, static_cast<DWORD>(std::size(wt))) > 0) {
        return L"Windows Terminal";
    }
    return L"terminal window";
}

}  // namespace

struct WindowSensor::Impl {
    std::atomic<bool> running{false};
    std::atomic<bool> stopRequested{false};
    std::thread thread;

    HWND consoleWindow = nullptr;
    HWND targetWindow = nullptr;

    std::atomic<double> tankWidth{2.0};
    std::atomic<double> tankHeight{1.0};

    std::atomic<double> accelerationX{0.0};
    std::atomic<double> accelerationY{0.0};
    std::atomic<double> sampleHz{0.0};
    std::atomic<double> windowWidth{0.0};
    std::atomic<double> windowHeight{0.0};
    std::atomic<std::uint64_t> sequence{0};
    std::atomic<bool> found{false};
    std::atomic<bool> live{false};
    std::atomic<int> candidateCount{0};
    std::atomic<std::uint64_t> targetHwnd{0};

    mutable std::mutex infoMutex;
    std::wstring backend;
    std::wstring windowTitle;
    std::wstring windowClass;

    void publishInfo();
    void run();
};

void WindowSensor::Impl::publishInfo() {
    std::lock_guard<std::mutex> lock(infoMutex);
    targetHwnd.store(reinterpret_cast<std::uintptr_t>(targetWindow), std::memory_order_relaxed);
    backend = detectBackend(targetWindow);
    windowTitle = targetWindow ? titleOf(targetWindow) : std::wstring();
    windowClass = targetWindow ? classNameOf(targetWindow) : std::wstring();
}

void WindowSensor::Impl::run() {
    timeBeginPeriod(1);
    constexpr double kTauVelocity = 0.034;    // seconds
    constexpr double kTauAcceleration = 0.030;  // seconds
    constexpr double kMaxAcceleration = 85.0;  // m/s^2 per axis

    HWND target = nullptr;
    bool haveBaseline = false;
    int lastWidth = 0;
    int lastHeight = 0;
    double lastRateX = 0.0;
    double lastRateY = 0.0;
    double lastPxX = 0.0;
    double lastPxY = 0.0;
    double smoothedVx = 0.0;
    double smoothedVy = 0.0;
    double previousSmoothedVx = 0.0;
    double previousSmoothedVy = 0.0;
    double smoothedAx = 0.0;
    double smoothedAy = 0.0;
    auto lastSampleTime = Clock::now();
    auto lastDiscovery = lastSampleTime - std::chrono::seconds(5);
    auto hzWindowStart = lastSampleTime;
    int hzSamples = 0;

    auto resetMotion = [&]() {
        haveBaseline = false;
        smoothedVx = smoothedVy = previousSmoothedVx = previousSmoothedVy = 0.0;
        smoothedAx = smoothedAy = 0.0;
    };

    while (!stopRequested.load(std::memory_order_relaxed)) {
        const auto loopStart = Clock::now();

        if (!target || !usableTopLevelWindow(target) ||
            loopStart - lastDiscovery > std::chrono::milliseconds(850)) {
            lastDiscovery = loopStart;
            WindowSearch search = findTerminalWindow(consoleWindow, target);
            const HWND newTarget = search.best;
            candidateCount.store(search.candidates, std::memory_order_relaxed);
            if (newTarget != target) {
                target = newTarget;
                targetHwnd.store(reinterpret_cast<std::uintptr_t>(target),
                                 std::memory_order_relaxed);
                publishInfo();
                resetMotion();
            }
        }

        if (!target) {
            found.store(false, std::memory_order_relaxed);
            live.store(false, std::memory_order_relaxed);
            accelerationX.store(0.0, std::memory_order_relaxed);
            accelerationY.store(0.0, std::memory_order_relaxed);
            found.store(false, std::memory_order_release);
            lastSampleTime = Clock::now();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        found.store(true, std::memory_order_relaxed);

        RECT rect{};
        const bool positioned = GetWindowRect(target, &rect) != 0;
        const bool minimized = IsIconic(target) != 0;
        if (!positioned || minimized) {
            resetMotion();
            accelerationX.store(0.0, std::memory_order_relaxed);
            accelerationY.store(0.0, std::memory_order_relaxed);
            live.store(false, std::memory_order_relaxed);
            // The trailing store provides release ordering for all readout fields.
            sequence.fetch_add(1, std::memory_order_release);
            lastSampleTime = Clock::now();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }

        const auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - lastSampleTime).count();
        lastSampleTime = now;
        dt = std::clamp(dt, 0.0002, 0.050);

        const int width = std::max(1, static_cast<int>(rect.right - rect.left));
        const int height = std::max(1, static_cast<int>(rect.bottom - rect.top));
        const double tankW = std::max(0.1, tankWidth.load(std::memory_order_relaxed));
        const double tankH = std::max(0.1, tankHeight.load(std::memory_order_relaxed));
        const double rateX = tankW / static_cast<double>(width);
        const double rateY = tankH / static_cast<double>(height);

        const bool sizeChanged = width != lastWidth || height != lastHeight ||
                                 std::fabs(rateX - lastRateX) > 1.0e-7 ||
                                 std::fabs(rateY - lastRateY) > 1.0e-7;
        if (!haveBaseline || sizeChanged) {
            lastPxX = rect.left;
            lastPxY = rect.top;
            lastWidth = width;
            lastHeight = height;
            lastRateX = rateX;
            lastRateY = rateY;
            resetMotion();
            haveBaseline = true;
            accelerationX.store(0.0, std::memory_order_relaxed);
            accelerationY.store(0.0, std::memory_order_relaxed);
        } else {
            // Window top-left in metres, with +Y up to match the fluid frame.
            const double dxMetres = (static_cast<double>(rect.left) - lastPxX) * rateX;
            const double dyMetres = -(static_cast<double>(rect.top) - lastPxY) * rateY;
            const double rawVx = dxMetres / dt;
            const double rawVy = dyMetres / dt;
            const double alphaV = 1.0 - std::exp(-dt / kTauVelocity);
            smoothedVx += alphaV * (rawVx - smoothedVx);
            smoothedVy += alphaV * (rawVy - smoothedVy);

            double rawAx = (smoothedVx - previousSmoothedVx) / dt;
            double rawAy = (smoothedVy - previousSmoothedVy) / dt;
            rawAx = std::clamp(rawAx, -180.0, 180.0);
            rawAy = std::clamp(rawAy, -180.0, 180.0);
            const double alphaA = 1.0 - std::exp(-dt / kTauAcceleration);
            smoothedAx += alphaA * (rawAx - smoothedAx);
            smoothedAy += alphaA * (rawAy - smoothedAy);
            previousSmoothedVx = smoothedVx;
            previousSmoothedVy = smoothedVy;

            // Remove low-level exponential residue so a stationary window reads
            // exactly zero and the HUD does not flicker at 0.01 m/s^2.
            double outAx = smoothedAx;
            double outAy = smoothedAy;
            const double deadband = 0.06;
            if (std::fabs(outAx) < deadband) outAx = 0.0;
            if (std::fabs(outAy) < deadband) outAy = 0.0;
            if (!std::isfinite(outAx)) outAx = 0.0;
            if (!std::isfinite(outAy)) outAy = 0.0;
            outAx = std::clamp(outAx, -kMaxAcceleration, kMaxAcceleration);
            outAy = std::clamp(outAy, -kMaxAcceleration, kMaxAcceleration);
            accelerationX.store(outAx, std::memory_order_relaxed);
            accelerationY.store(outAy, std::memory_order_relaxed);
            windowWidth.store(static_cast<double>(width), std::memory_order_relaxed);
            windowHeight.store(static_cast<double>(height), std::memory_order_relaxed);
            lastPxX = rect.left;
            lastPxY = rect.top;
        }

        live.store(true, std::memory_order_relaxed);
        sequence.fetch_add(1, std::memory_order_release);

        ++hzSamples;
        const double hzSpan = std::chrono::duration<double>(now - hzWindowStart).count();
        if (hzSpan >= 0.40) {
            sampleHz.store(static_cast<double>(hzSamples) / hzSpan, std::memory_order_relaxed);
            hzSamples = 0;
            hzWindowStart = now;
        }
        // Keep the polling loop light but fast: 1 ms sleep -> 500-900 Hz on
        // Windows 10/11 once the 1 ms timer resolution request is active.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    accelerationX.store(0.0, std::memory_order_relaxed);
    accelerationY.store(0.0, std::memory_order_relaxed);
    live.store(false, std::memory_order_relaxed);
    timeEndPeriod(1);
}

WindowSensor::WindowSensor() : impl_(std::make_unique<Impl>()) {}

WindowSensor::~WindowSensor() { stop(); }

bool WindowSensor::start(double tankWidthMetres, double tankHeightMetres) {
    if (impl_->running.load()) return true;
    impl_->consoleWindow = GetConsoleWindow();
    impl_->tankWidth.store(std::max(0.1, tankWidthMetres));
    impl_->tankHeight.store(std::max(0.1, tankHeightMetres));
    impl_->stopRequested.store(false);
    impl_->running.store(true);
    // Discover synchronously once so diagnostics are meaningful immediately.
    WindowSearch search = findTerminalWindow(impl_->consoleWindow, nullptr);
    impl_->targetWindow = search.best;
    impl_->candidateCount.store(search.candidates);
    impl_->publishInfo();
    impl_->thread = std::thread([this]() { impl_->run(); });
    return impl_->targetWindow != nullptr;
}

void WindowSensor::stop() {
    if (!impl_ || !impl_->running.load()) return;
    impl_->stopRequested.store(true);
    if (impl_->thread.joinable()) impl_->thread.join();
    impl_->running.store(false);
}

void WindowSensor::setTankSize(double tankWidthMetres, double tankHeightMetres) {
    if (!impl_) return;
    impl_->tankWidth.store(std::max(0.1, tankWidthMetres), std::memory_order_relaxed);
    impl_->tankHeight.store(std::max(0.1, tankHeightMetres), std::memory_order_relaxed);
}

MotionReadout WindowSensor::read() const {
    MotionReadout out;
    if (!impl_) return out;
    // Sequence is written last with release ordering; read it twice to get a
    // consistent snapshot without adding a mutex to every 240 Hz physics tick.
    std::uint64_t before = 0;
    std::uint64_t after = 0;
    do {
        before = impl_->sequence.load(std::memory_order_acquire);
        out.found = impl_->found.load(std::memory_order_relaxed);
        out.live = impl_->live.load(std::memory_order_relaxed);
        out.accelerationX = static_cast<float>(impl_->accelerationX.load(std::memory_order_relaxed));
        out.accelerationY = static_cast<float>(impl_->accelerationY.load(std::memory_order_relaxed));
        out.sampleHz = static_cast<float>(impl_->sampleHz.load(std::memory_order_relaxed));
        out.windowWidthPx = static_cast<float>(impl_->windowWidth.load(std::memory_order_relaxed));
        out.windowHeightPx = static_cast<float>(impl_->windowHeight.load(std::memory_order_relaxed));
        after = impl_->sequence.load(std::memory_order_acquire);
    } while (before != after);
    out.sequence = after;
    out.magnitude = std::sqrt(out.accelerationX * out.accelerationX +
                              out.accelerationY * out.accelerationY);
    if (!out.live) {
        out.accelerationX = 0.0f;
        out.accelerationY = 0.0f;
        out.magnitude = 0.0f;
    }
    return out;
}

SensorDiagnostics WindowSensor::diagnostics() const {
    SensorDiagnostics d;
    if (!impl_) return d;
    d.found = impl_->found.load(std::memory_order_relaxed) ||
              (impl_->targetWindow != nullptr);
    d.live = impl_->live.load(std::memory_order_relaxed);
    d.hwnd = impl_->targetHwnd.load(std::memory_order_relaxed);
    d.candidateWindows = impl_->candidateCount.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(impl_->infoMutex);
    d.backend = impl_->backend;
    d.windowTitle = impl_->windowTitle;
    d.windowClass = impl_->windowClass;
    return d;
}

bool WindowSensor::isRunning() const { return impl_ && impl_->running.load(); }

}  // namespace slosh
