#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace slosh {

struct MotionReadout {
    float accelerationX = 0.0f;  // Measured window acceleration, +right, m/s^2.
    float accelerationY = 0.0f;  // +up, m/s^2.
    float magnitude = 0.0f;      // sqrt(ax^2 + ay^2), m/s^2.
    float sampleHz = 0.0f;
    float windowWidthPx = 0.0f;
    float windowHeightPx = 0.0f;
    std::uint64_t sequence = 0;
    bool found = false;          // A usable top-level terminal window was found.
    bool live = false;           // Not minimised; position is being sampled.
};

struct SensorDiagnostics {
    bool found = false;
    bool live = false;
    std::uint64_t hwnd = 0;
    int candidateWindows = 0;
    std::wstring backend;
    std::wstring windowTitle;
    std::wstring windowClass;
};

// Samples the top-left corner of the real console/terminal window on a
// dedicated high-priority-ish polling thread. It works even while the Windows
// move/size modal loop is running, because the terminal owns that loop, not us.
//
// The sensor outputs the physical acceleration of the window frame. The
// simulation converts it to a fictitious force by subtracting it from gravity.
class WindowSensor {
public:
    WindowSensor();
    ~WindowSensor();

    WindowSensor(const WindowSensor&) = delete;
    WindowSensor& operator=(const WindowSensor&) = delete;

    bool start(double tankWidthMetres, double tankHeightMetres);
    void stop();
    void setTankSize(double tankWidthMetres, double tankHeightMetres);
    [[nodiscard]] MotionReadout read() const;
    [[nodiscard]] SensorDiagnostics diagnostics() const;
    [[nodiscard]] bool isRunning() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace slosh
