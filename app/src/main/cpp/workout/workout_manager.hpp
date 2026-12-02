#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

#include "board_codec/board_codec.hpp"

namespace fitness_app {

class UsbTransport;
struct UiDrawPacket;

enum class WorkoutState : uint8_t {
    IDLE,
    ACTIVE,
    PAUSED,
    RESULTS
};

struct WorkoutSnapshot {
    WorkoutState phase = WorkoutState::IDLE;
    uint32_t pauseTimeoutSec = 120;
    uint32_t pauseRemainingSec = 0;
    uint32_t pausedTimeSec = 0;      // Non-resetting session counter (e.g., bit 103)
    bool usbConnected = false;
    bool pollRunning = false;
    int selectedResistance = 1;
    double targetCalPerMin = 10.0;
    double currentCalPerMin = 0.0;
    double caloriesDelta = -10.0;
    Telemetry telemetry{};
};

class WorkoutManager {
public:
    using DrawPacketSink = std::function<void(const UiDrawPacket&)>;

    WorkoutManager();
    ~WorkoutManager();

    WorkoutManager(const WorkoutManager&) = delete;
    WorkoutManager& operator=(const WorkoutManager&) = delete;

    // Lifecycle & polling thread control
    void startPolling(UsbTransport& usb, const BoardInfo& boardInfo, int pollIntervalMs = 250);
    void stopPolling();
    bool isPolling() const noexcept;

    void setDrawPacketSink(DrawPacketSink sink);

    // Controls
    void selectResistance(int level);
    void startWorkout();
    void stopWorkout();
    void adjustTargetCalPerMin(double delta);

    // State machine & pause window helpers
    WorkoutState phase() const noexcept;
    void setPhase(WorkoutState nextPhase);
    void setPauseTimeout(uint32_t seconds);
    uint32_t pauseTimeout() const noexcept;
    uint32_t pausedTime() const noexcept;

    // Telemetry updates & snapshot reads
    void updateTelemetry(
        const Telemetry& telemetry,
        bool hasBoardPausedTime = false,
        uint32_t boardPausedTimeSec = 0);
    WorkoutSnapshot snapshot() const;

private:
    void pollLoop(UsbTransport& usb, BoardInfo boardInfo, int pollIntervalMs);
    void stepStateMachine(bool hasBoardPausedTime, uint32_t boardPausedTimeSec);
    double computeCurrentCalPerMinLocked() const;
    UiDrawPacket buildDrawPacketLocked() const;

    mutable std::mutex mutex_;
    WorkoutState phase_ = WorkoutState::IDLE;
    uint32_t pauseTimeoutSec_ = 120;
    uint32_t pauseElapsedSec_ = 0;
    uint32_t pausedTimeSec_ = 0;
    bool usbConnected_ = false;

    int selectedResistance_ = 1;
    bool hasPendingResistanceWrite_ = false;
    bool hasPendingWorkoutModeWrite_ = false;
    bool pendingIdleAfterResults_ = false;
    WorkoutMode pendingWorkoutMode_ = WorkoutMode::Unknown;

    double targetCalPerMin_ = 10.0;
    Telemetry telemetry_{};

    DrawPacketSink drawPacketSink_;
    std::atomic<bool> running_{false};
    std::thread pollThread_;
};

}  // namespace fitness_app
