#pragma once

#include <cstdint>

#include "board_codec/board_codec.hpp"
#include "workout/workout_manager.hpp"

namespace fitness_app {

struct UiDrawPacket {
    WorkoutState phase = WorkoutState::IDLE;
    uint32_t pauseTimeoutSec = 120;
    uint32_t pauseRemainingSec = 0;
    uint32_t pausedTimeSec = 0;

    bool usbConnected = false;
    bool pollRunning = false;
    int selectedResistance = 1;

    double targetCalPerMin = 10.0;
    double currentCalPerMin = 0.0;
    double caloriesDelta = -10.0;

    Telemetry telemetry{};
};

}  // namespace fitness_app
