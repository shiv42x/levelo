#pragma once

#include <array>
#include <cstdint>
#include <vector>

/**
 * Board protocol encoder/decoder (no Android or USB dependencies).
 *
 *   - Only the 5 known-safe commands are in the Command enum.
 *   - Every incoming packet is checked for valid length, checksum, and Done status.
 *   - Resistance writes are clamped to [1, max_resistance].
 */
namespace fitness_app {

// Allowed commands only (dangerous commands like Update/Calibrate/Raw are excluded).
enum class Command : uint8_t {
    ReadWriteData  = 0x02,
    DeviceInfo     = 0x81,
    SystemInfo     = 0x82,
    VersionInfo    = 0x84,
    VerifySecurity = 0x90,
};

// Status byte returned in every reply packet.
enum class CmdStatus : uint8_t {
    DevNotSupported = 0,
    CmdNotSupported = 1,
    Done            = 2,
    InProgress      = 3,
    Failed          = 4,
    TimeLeft        = 5,
    UnknownFailure  = 7,
    SecurityBlock   = 8,
    CommFailed      = 9,
};

// ConsoleState enum from modeConverter (bit 12: WorkoutMode).
enum class WorkoutMode : uint8_t {
    Unknown       = 0,
    Idle          = 1,
    Running       = 2,
    Pause         = 3,
    Results       = 4,
    Debug         = 5,
    Log           = 6,
    Maintenance   = 7,
    Dmk           = 8,
    Demo          = 9,
    WarmUp        = 10,
    CoolDown      = 11,
    Sleep         = 12,
    Resume        = 13,
    Locked        = 14,
    PauseOverride = 20,
};

// Identity values read from the board during the startup handshake.
struct BoardInfo {
    uint8_t  device_id          = 0x07;
    uint32_t serial             = 0;
    uint32_t model              = 0;
    uint32_t part               = 0;
    uint8_t  master_lib_version = 0;
};

// Live bike metrics decoded from ReadWriteData replies.
struct Telemetry {
    int         resistance_level    = 0;      // Bit 2: Resistance (decoded 1..max)
    int         watts               = 0;      // Bit 3: Watts (u16)
    uint32_t    current_distance    = 0;      // Bit 4: CurrentDistance (u32, raw units)
    int         rpm                 = 0;      // Bit 5: Rpm (u16)
    uint32_t    running_time_sec    = 0;      // Bit 11: RunningTime (u32 seconds)
    WorkoutMode workout_mode        = WorkoutMode::Unknown; // Bit 12: WorkoutMode (u8)
    double      calories_kcal       = 0.0;    // Bit 13: Calories (u32 * 1024 / 1e8)
    uint16_t    raw_actual_kph      = 0;      // Bit 16: ActualKph (u16, scaling untraced)
    int         max_resistance      = 22;     // Bit 42: MaxResistanceLevel (u8)
    // Note: AvgBurnRate (bit 84) is unsupported on this bike's DeviceInfo bitmap.
    bool        valid               = false;
};

inline constexpr std::array<uint8_t, 12> kDefaultTelemetryReadReq = 
    {0x07, 0x0c, 0x02, 0x00, 0x06, 0x3c, 0x38, 0x01, 0x00, 0x00, 0x04, 0x94};

// Packet framing: [device][len][cmd][content...][checksum]
std::vector<uint8_t> buildFrame(
    uint8_t                     device,
    Command                     cmd,
    const std::vector<uint8_t>& content
);

bool parseFrame(
    const std::vector<uint8_t>& raw,
    uint8_t&                    out_device,
    uint8_t&                    out_cmd,
    CmdStatus&                  out_status,
    std::vector<uint8_t>&       out_payload
);

// Startup handshake packet builders & parsers
std::vector<uint8_t> buildDeviceInfoReq();
std::vector<uint8_t> buildSystemInfoReq();
std::vector<uint8_t> buildVersionInfoReq();
std::vector<uint8_t> buildVerifySecurityReq(
    const BoardInfo& info
);

bool parseDeviceInfoReply(
    const std::vector<uint8_t>& payload,
    uint8_t                     reply_device,
    BoardInfo&                  info
);
bool parseSystemInfoReply(
    const std::vector<uint8_t>& payload,
    BoardInfo&                  info
);
bool parseVersionInfoReply(
    const std::vector<uint8_t>& payload,
    BoardInfo&                  info
);

// Resistance conversion between level (1..22) and raw 16-bit board value
uint16_t encodeResistance(
    int level,
    int max_resistance
);
int decodeResistance(
    uint16_t raw,
    int      max_resistance
);

const char* workoutModeToString(
    WorkoutMode mode
);

std::array<uint8_t, 12> getDefaultTelemetryReadReq();

// ReadWriteData (0x02) helpers for supported dashboard telemetry bits:
//   2 (Resistance), 3 (Watts), 4 (CurrentDistance), 5 (Rpm),
//   11 (RunningTime), 12 (WorkoutMode), 13 (Calories),
//   16 (ActualKph), 42 (MaxResistanceLevel)
std::vector<uint8_t> buildPollTelemetryReq(
    uint8_t device_id
);
std::vector<uint8_t> buildWriteResistanceReq(
    uint8_t device_id,
    int     level,
    int     max_resistance
);
std::vector<uint8_t> buildWriteWorkoutModeReq(
    uint8_t     device_id,
    WorkoutMode mode
);
bool parseTelemetryReply(
    const std::vector<uint8_t>& payload,
    Telemetry&                  out
);

}  // namespace fitness_app
