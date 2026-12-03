#include "workout/workout_manager.hpp"

#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include "render/draw_packet.h"
#include "usb_transport/usb_transport.hpp"

#define LOG_TAG "FitnessApp"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace fitness_app {

WorkoutManager::WorkoutManager() = default;

WorkoutManager::~WorkoutManager() {
    stopPolling();
}

void WorkoutManager::setDrawPacketSink(DrawPacketSink sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    drawPacketSink_ = std::move(sink);
}

void WorkoutManager::startPolling(UsbTransport& usb, const BoardInfo& boardInfo, int pollIntervalMs) {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        usbConnected_ = usb.isOpen();
    }

    const int clampedInterval = std::max(50, pollIntervalMs);
    pollThread_ = std::thread(&WorkoutManager::pollLoop, this, std::ref(usb), boardInfo, clampedInterval);
}

void WorkoutManager::stopPolling() {
    running_.store(false);
    if (pollThread_.joinable()) {
        pollThread_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    usbConnected_ = false;
}

bool WorkoutManager::isPolling() const noexcept {
    return running_.load();
}

void WorkoutManager::selectResistance(int level) {
    std::lock_guard<std::mutex> lock(mutex_);
    selectedResistance_ = std::clamp(level, 1, 22);
    hasPendingResistanceWrite_ = true;
}

void WorkoutManager::startWorkout() {
    std::lock_guard<std::mutex> lock(mutex_);
    pendingWorkoutMode_ = WorkoutMode::Running;  // WorkoutMode = 2
    hasPendingWorkoutModeWrite_ = true;
    selectedResistance_ = 1;
    hasPendingResistanceWrite_ = true;
    phase_ = WorkoutState::ACTIVE;
    pauseElapsedSec_ = 0;
    pausedTimeSec_ = 0;
}

void WorkoutManager::stopWorkout() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (phase_ == WorkoutState::ACTIVE || phase_ == WorkoutState::PAUSED) {
        pendingWorkoutMode_ = WorkoutMode::Results;  // WorkoutMode = 4
        hasPendingWorkoutModeWrite_ = true;
        
        // test this, hardware should automatically drop resistance to 0 after 30s of IDLE
        // selectedResistance_ = 1;
        // hasPendingResistanceWrite_ = true        
        pendingIdleAfterResults_ = true;
        phase_ = WorkoutState::RESULTS;
    }
}

void WorkoutManager::adjustTargetCalPerMin(double delta) {
    std::lock_guard<std::mutex> lock(mutex_);
    targetCalPerMin_ = std::clamp(targetCalPerMin_ + delta, 1.0, 50.0);
}

WorkoutState WorkoutManager::phase() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return phase_;
}

void WorkoutManager::setPhase(WorkoutState nextPhase) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (phase_ == nextPhase) {
        return;
    }

    if (nextPhase == WorkoutState::PAUSED && phase_ != WorkoutState::PAUSED) {
        pauseElapsedSec_ = 0;
    } else if (nextPhase == WorkoutState::IDLE) {
        pauseElapsedSec_ = 0;
        pausedTimeSec_ = 0;
    }

    phase_ = nextPhase;
}

void WorkoutManager::setPauseTimeout(uint32_t seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    pauseTimeoutSec_ = seconds;
}

uint32_t WorkoutManager::pauseTimeout() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return pauseTimeoutSec_;
}

uint32_t WorkoutManager::pausedTime() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return pausedTimeSec_;
}

void WorkoutManager::updateTelemetry(
    const Telemetry& telemetry,
    bool hasBoardPausedTime,
    uint32_t boardPausedTimeSec) {
    std::lock_guard<std::mutex> lock(mutex_);
    telemetry_ = telemetry;

    // Auto-pause / auto-resume based on hardware state & pedalling
    if (phase_ == WorkoutState::ACTIVE && telemetry.workout_mode == WorkoutMode::Pause) {
        phase_ = WorkoutState::PAUSED;
        pauseElapsedSec_ = 0;
    } else if (phase_ == WorkoutState::PAUSED &&
               (telemetry.workout_mode == WorkoutMode::Running || telemetry.rpm > 0)) {
        phase_ = WorkoutState::ACTIVE;
        pauseElapsedSec_ = 0;
    }

    stepStateMachine(hasBoardPausedTime, boardPausedTimeSec);
}

WorkoutSnapshot WorkoutManager::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    WorkoutSnapshot snap;
    snap.phase = phase_;
    snap.pauseTimeoutSec = pauseTimeoutSec_;
    snap.pauseRemainingSec = (phase_ == WorkoutState::PAUSED && pauseTimeoutSec_ > pauseElapsedSec_)
        ? (pauseTimeoutSec_ - pauseElapsedSec_)
        : 0;
    snap.pausedTimeSec = pausedTimeSec_;
    snap.usbConnected = usbConnected_;
    snap.pollRunning = running_.load();
    snap.selectedResistance = selectedResistance_;
    snap.targetCalPerMin = targetCalPerMin_;
    snap.currentCalPerMin = computeCurrentCalPerMinLocked();
    snap.caloriesDelta = std::round((snap.currentCalPerMin - targetCalPerMin_) * 100.0) / 100.0;
    snap.telemetry = telemetry_;
    return snap;
}

void WorkoutManager::stepStateMachine(bool hasBoardPausedTime, uint32_t boardPausedTimeSec) {
    if (hasBoardPausedTime) {
        pausedTimeSec_ = boardPausedTimeSec;
    }
    if (phase_ == WorkoutState::PAUSED && pauseElapsedSec_ < pauseTimeoutSec_) {
        ++pauseElapsedSec_;
    }
}

double WorkoutManager::computeCurrentCalPerMinLocked() const {
    if (telemetry_.running_time_sec == 0) {
        return 0.0;
    }
    double minutes = static_cast<double>(telemetry_.running_time_sec) / 60.0;
    return telemetry_.calories_kcal / minutes;
}

UiDrawPacket WorkoutManager::buildDrawPacketLocked() const {
    UiDrawPacket packet;
    packet.phase = phase_;
    packet.pauseTimeoutSec = pauseTimeoutSec_;
    packet.pauseRemainingSec = (phase_ == WorkoutState::PAUSED && pauseTimeoutSec_ > pauseElapsedSec_)
        ? (pauseTimeoutSec_ - pauseElapsedSec_)
        : 0;
    packet.pausedTimeSec = pausedTimeSec_;
    packet.usbConnected = usbConnected_;
    packet.pollRunning = running_.load();
    packet.selectedResistance = selectedResistance_;
    packet.targetCalPerMin = targetCalPerMin_;
    packet.currentCalPerMin = computeCurrentCalPerMinLocked();
    packet.caloriesDelta = std::round((packet.currentCalPerMin - targetCalPerMin_) * 100.0) / 100.0;
    packet.telemetry = telemetry_;
    return packet;
}

void WorkoutManager::pollLoop(UsbTransport& usb, BoardInfo boardInfo, int pollIntervalMs) {
    auto lastWrite = std::chrono::steady_clock::now() - std::chrono::seconds(1);

    while (running_.load()) {
        int targetToWrite = -1;
        int maxRes = 22;
        bool writeMode = false;
        WorkoutMode modeToWrite = WorkoutMode::Unknown;
        bool isIdle = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            isIdle = (phase_ == WorkoutState::IDLE);
            maxRes = std::max(1, telemetry_.max_resistance);

            if (hasPendingWorkoutModeWrite_) {
                writeMode = true;
                modeToWrite = pendingWorkoutMode_;
                hasPendingWorkoutModeWrite_ = false;
            } else if (pendingIdleAfterResults_) {
                writeMode = true;
                modeToWrite = WorkoutMode::Idle;  // WorkoutMode = 1
                pendingIdleAfterResults_ = false;
                phase_ = WorkoutState::IDLE;
            }

            if (hasPendingResistanceWrite_) {
                auto now = std::chrono::steady_clock::now();
                if (now - lastWrite >= std::chrono::milliseconds(250)) {
                    targetToWrite = std::clamp(selectedResistance_, 1, maxRes);
                    hasPendingResistanceWrite_ = false;
                    lastWrite = now;
                }
            }
        }

        std::string err;
        std::vector<uint8_t> reply, payload;
        uint8_t dev = 0, cmd = 0;
        CmdStatus status = CmdStatus::UnknownFailure;

        if (writeMode) {
            auto modeReq = buildWriteWorkoutModeReq(boardInfo.device_id, modeToWrite);
            if (usb.exchange(modeReq, reply, err)) {
                if (!parseFrame(reply, dev, cmd, status, payload)) {
                    LOGE("WriteWorkoutMode reply error: status=%d", static_cast<int>(status));
                }
            }
        }

        if (targetToWrite > 0) {
            auto req = buildWriteResistanceReq(boardInfo.device_id, targetToWrite, maxRes);
            if (usb.exchange(req, reply, err)) {
                if (!parseFrame(reply, dev, cmd, status, payload)) {
                    LOGE("WriteResistance reply error: status=%d", static_cast<int>(status));
                }
            }
        }

        // Use prebuilt kDefaultTelemetryReadReq
        std::vector<uint8_t> pollReq(kDefaultTelemetryReadReq.begin(), kDefaultTelemetryReadReq.end());
        if (usb.exchange(pollReq, reply, err)) {
            if (parseFrame(reply, dev, cmd, status, payload)) {
                Telemetry t;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    t = telemetry_;
                }
                if (parseTelemetryReply(payload, t)) {
                    updateTelemetry(t);
                }
            }
        }

        UiDrawPacket packet;
        DrawPacketSink sink;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            usbConnected_ = usb.isOpen();
            packet = buildDrawPacketLocked();
            sink = drawPacketSink_;
        }

        if (sink) {
            sink(packet);
        }

        const int sleepMs = isIdle ? 1000 : pollIntervalMs;
        std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
    }
}

}  // namespace fitness_app
