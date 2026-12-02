#include "board_codec.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace fitness_app {

namespace {

inline uint16_t readU16LE(
    const uint8_t* p
) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readU32LE(
    const uint8_t* p
) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void appendU16LE(
    std::vector<uint8_t>& buf,
    uint16_t              v
) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

inline void appendU32LE(
    std::vector<uint8_t>& buf,
    uint32_t              v
) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void appendBitmapSection(
    std::vector<uint8_t>&       dst,
    const std::vector<uint8_t>& bitfields
) {
    if (bitfields.empty()) {
        dst.push_back(0x00);
        return;
    }
    uint8_t max_bit = *std::max_element(bitfields.begin(), bitfields.end());
    uint8_t num_bytes = static_cast<uint8_t>(max_bit / 8 + 1);
    dst.push_back(num_bytes);

    size_t start = dst.size();
    dst.resize(start + num_bytes, 0x00);
    for (uint8_t bf : bitfields) {
        dst[start + (bf / 8)] |= static_cast<uint8_t>(1u << (bf % 8));
    }
}

}

std::vector<uint8_t> buildFrame(
    uint8_t                     device,
    Command                     cmd,
    const std::vector<uint8_t>& content
) {
    std::vector<uint8_t> frame;
    frame.reserve(content.size() + 4);
    frame.push_back(device);
    frame.push_back(static_cast<uint8_t>(content.size() + 4));
    frame.push_back(static_cast<uint8_t>(cmd));
    frame.insert(frame.end(), content.begin(), content.end());

    uint32_t sum = std::accumulate(frame.begin(), frame.end(), 0u);
    frame.push_back(static_cast<uint8_t>(sum & 0xFF));
    return frame;
}

bool parseFrame(
    const std::vector<uint8_t>& raw,
    uint8_t&                    out_device,
    uint8_t&                    out_cmd,
    CmdStatus&                  out_status,
    std::vector<uint8_t>&       out_payload
) {
    if (raw.size() < 5) return false;

    uint8_t len = raw[1];
    if (len < 5 || raw.size() < len) return false;

    uint32_t sum = std::accumulate(raw.begin(), raw.begin() + (len - 1), 0u);
    if (static_cast<uint8_t>(sum & 0xFF) != raw[len - 1]) return false;

    out_device = raw[0];
    out_cmd    = raw[2];
    out_status = static_cast<CmdStatus>(raw[3]);
    out_payload.assign(raw.begin() + 4, raw.begin() + (len - 1));
    return out_status == CmdStatus::Done;
}

std::vector<uint8_t> buildDeviceInfoReq() {
    return buildFrame(0x02, Command::DeviceInfo, {});
}

std::vector<uint8_t> buildSystemInfoReq() {
    return buildFrame(0x02, Command::SystemInfo, {0x00, 0x00});
}

std::vector<uint8_t> buildVersionInfoReq() {
    return buildFrame(0x02, Command::VersionInfo, {});
}

std::vector<uint8_t> buildVerifySecurityReq(
    const BoardInfo& info
) {
    std::vector<uint8_t> content;
    content.reserve(36);

    int32_t serial = static_cast<int32_t>(info.serial);
    int32_t part   = static_cast<int32_t>(info.part);
    int32_t model  = static_cast<int32_t>(info.model);
    uint32_t key   = 8u * static_cast<uint32_t>(info.master_lib_version);

    for (int i = 0; i < 32; ++i) {
        uint8_t h = static_cast<uint8_t>(i + 1);
        int shift = i & 31;
        if ((serial >> shift) & 1) {
            if (i < 16) {
                int32_t rot = (part << 16) | (static_cast<uint32_t>(part) >> 16);
                h ^= static_cast<uint8_t>((rot >> shift) & 0xFF);
            } else {
                h ^= static_cast<uint8_t>((part >> shift) & 0xFF);
            }
        } else {
            h ^= static_cast<uint8_t>((static_cast<int32_t>(h) * (i + model)) & 0xFF);
        }
        content.push_back(h);
    }

    appendU32LE(content, key);
    return buildFrame(info.device_id, Command::VerifySecurity, content);
}

bool parseDeviceInfoReply(
    const std::vector<uint8_t>& payload,
    uint8_t                     reply_device,
    BoardInfo&                  info
) {
    if (payload.size() < 9) return false;
    info.device_id = reply_device;
    info.serial    = readU32LE(&payload[2]);
    return true;
}

bool parseSystemInfoReply(
    const std::vector<uint8_t>& payload,
    BoardInfo&                  info
) {
    if (payload.size() < 11) return false;
    info.model = readU32LE(&payload[3]);
    info.part  = readU32LE(&payload[7]);
    return true;
}

bool parseVersionInfoReply(
    const std::vector<uint8_t>& payload,
    BoardInfo&                  info
) {
    if (payload.size() < 3) return false;
    info.master_lib_version = payload[0];
    return true;
}

uint16_t encodeResistance(
    int level,
    int max_resistance
) {
    int max_lvl = std::max(1, max_resistance);
    int clamped = std::clamp(level, 1, max_lvl);
    double step = 10000.0 / static_cast<double>(max_lvl);
    int raw = static_cast<int>(std::max(0.0, static_cast<int>(clamped * step) - 0.1 * step));
    return static_cast<uint16_t>(raw & 0xFFFF);
}

int decodeResistance(
    uint16_t raw,
    int      max_resistance
) {
    int max_lvl = std::max(1, max_resistance);
    double step = 10000.0 / static_cast<double>(max_lvl);
    int level = static_cast<int>(std::lround(static_cast<double>(raw) / step));
    return std::clamp(level, 0, max_lvl);
}

const char* workoutModeToString(
    WorkoutMode mode
) {
    switch (mode) {
        case WorkoutMode::Unknown:       return "Unknown";
        case WorkoutMode::Idle:          return "Idle";
        case WorkoutMode::Running:       return "Running";
        case WorkoutMode::Pause:         return "Pause";
        case WorkoutMode::Results:       return "Results";
        case WorkoutMode::Debug:         return "Debug";
        case WorkoutMode::Log:           return "Log";
        case WorkoutMode::Maintenance:   return "Maintenance";
        case WorkoutMode::Dmk:           return "Dmk";
        case WorkoutMode::Demo:          return "Demo";
        case WorkoutMode::WarmUp:        return "WarmUp";
        case WorkoutMode::CoolDown:      return "CoolDown";
        case WorkoutMode::Sleep:         return "Sleep";
        case WorkoutMode::Resume:        return "Resume";
        case WorkoutMode::Locked:        return "Locked";
        case WorkoutMode::PauseOverride: return "PauseOverride";
        default:                         return "Unknown";
    }
}

std::array<uint8_t, 12> getDefaultTelemetryReadReq() 
{
    return kDefaultTelemetryReadReq;
}

std::vector<uint8_t> buildPollTelemetryReq(
    uint8_t device_id
) {
    // Write section: empty (0x00)
    // Read section: bits 2 (Resistance), 3 (Watts), 4 (CurrentDistance), 5 (Rpm),
    //               11 (RunningTime), 12 (WorkoutMode), 13 (Calories),
    //               16 (ActualKph), 42 (MaxResistanceLevel)
    std::vector<uint8_t> content = {0x00};
    appendBitmapSection(content, {2, 3, 4, 5, 11, 12, 13, 16, 42});
    return buildFrame(device_id, Command::ReadWriteData, content);
}

std::vector<uint8_t> buildWriteResistanceReq(
    uint8_t device_id,
    int     level,
    int     max_resistance
) {
    uint16_t raw = encodeResistance(level, max_resistance);
    std::vector<uint8_t> content = {
        0x01, 0x04,  // Write section: 1 byte bitmap, bit 2 (Resistance)
    };
    appendU16LE(content, raw);
    content.push_back(0x00);  // Read section: empty
    return buildFrame(device_id, Command::ReadWriteData, content);
}

bool parseTelemetryReply(
    const std::vector<uint8_t>& payload,
    Telemetry&                  out
) {
    // Ascending bit order payload layout (22 bytes total):
    //   [0..1]   Bit 2:  Resistance (2B)
    //   [2..3]   Bit 3:  Watts (2B)
    //   [4..7]   Bit 4:  CurrentDistance (4B)
    //   [8..9]   Bit 5:  Rpm (2B)
    //   [10..13] Bit 11: RunningTime (4B)
    //   [14]     Bit 12: WorkoutMode (1B)
    //   [15..18] Bit 13: Calories (4B)
    //   [19..20] Bit 16: ActualKph (2B)
    //   [21]     Bit 42: MaxResistanceLevel (1B)
    if (payload.size() < 22) return false;

    uint16_t raw_res      = readU16LE(&payload[0]);
    uint16_t raw_watts    = readU16LE(&payload[2]);
    uint32_t raw_dist     = readU32LE(&payload[4]);
    uint16_t raw_rpm      = readU16LE(&payload[8]);
    uint32_t raw_time     = readU32LE(&payload[10]);
    uint8_t  raw_mode     = payload[14];
    uint32_t raw_calories = readU32LE(&payload[15]);
    uint16_t raw_kph      = readU16LE(&payload[19]);
    int      max_res      = static_cast<int>(payload[21]);

    if (max_res > 0) {
        out.max_resistance = max_res;
    }

    out.resistance_level = decodeResistance(raw_res, out.max_resistance);
    out.watts            = static_cast<int>(raw_watts);
    out.current_distance = raw_dist;
    out.rpm              = static_cast<int>(raw_rpm);
    out.running_time_sec = raw_time;
    out.workout_mode     = static_cast<WorkoutMode>(raw_mode);
    out.calories_kcal    = static_cast<double>(raw_calories) * 1024.0 / 1e8;
    out.raw_actual_kph   = raw_kph;
    out.valid            = true;
    return true;
}

std::vector<uint8_t> buildWriteWorkoutModeReq(uint8_t device_id, WorkoutMode mode) {
    // Write section: bit 12 (WorkoutMode, 1 byte) -> N = 2, byte 0 = 0x00, byte 1 = (1 << 4) = 0x10
    std::vector<uint8_t> content = {
        0x02, 0x00, 0x10,
        static_cast<uint8_t>(mode),
        0x00  // Read section: empty
    };
    return buildFrame(device_id, Command::ReadWriteData, content);
}

} 
