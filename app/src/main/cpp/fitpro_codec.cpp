#include "fitpro_codec.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace fitpro {

namespace {

// Read 16-bit and 32-bit unsigned little-endian integers (least-significant byte first).
inline uint16_t readU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void appendU16LE(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

inline void appendU32LE(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

}  // namespace

std::vector<uint8_t> buildFrame(uint8_t device, Command cmd, const std::vector<uint8_t>& content) {
    std::vector<uint8_t> frame;
    frame.reserve(content.size() + 4);
    frame.push_back(device);                                    // Byte 0: target device (0x02 or 0x07)
    frame.push_back(static_cast<uint8_t>(content.size() + 4));  // Byte 1: total packet length
    frame.push_back(static_cast<uint8_t>(cmd));                 // Byte 2: command ID
    frame.insert(frame.end(), content.begin(), content.end());  // Bytes 3..N-2: payload

    // Final byte: sum of all previous bytes & 0xFF.
    uint32_t sum = std::accumulate(frame.begin(), frame.end(), 0u);
    frame.push_back(static_cast<uint8_t>(sum & 0xFF));
    return frame;
}

bool parseFrame(const std::vector<uint8_t>& raw, uint8_t& out_device, uint8_t& out_cmd,
                CmdStatus& out_status, std::vector<uint8_t>& out_payload) {
    if (raw.size() < 5) return false;  // Minimum reply: [dev][len][cmd][status][checksum].

    uint8_t len = raw[1];
    if (len < 5 || raw.size() < len) return false;

    uint32_t sum = std::accumulate(raw.begin(), raw.begin() + (len - 1), 0u);
    if (static_cast<uint8_t>(sum & 0xFF) != raw[len - 1]) return false;  // Bad checksum.

    out_device = raw[0];
    out_cmd    = raw[2];
    out_status = static_cast<CmdStatus>(raw[3]);
    out_payload.assign(raw.begin() + 4, raw.begin() + (len - 1));
    return out_status == CmdStatus::Done;  // Only treat CmdStatus::Done (0x02) as valid.
}

std::vector<uint8_t> buildDeviceInfoReq() {
    return buildFrame(0x02, Command::DeviceInfo, {});
}

std::vector<uint8_t> buildSystemInfoReq() {
    return buildFrame(0x02, Command::SystemInfo, {0x00, 0x00});  // 0x00 = Home market type.
}

std::vector<uint8_t> buildVersionInfoReq() {
    return buildFrame(0x02, Command::VersionInfo, {});
}

std::vector<uint8_t> buildVerifySecurityReq(const BoardInfo& info) {
    std::vector<uint8_t> content;
    content.reserve(36);  // 32-byte hash + 4-byte key.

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

bool parseDeviceInfoReply(const std::vector<uint8_t>& payload, uint8_t reply_device, BoardInfo& info) {
    if (payload.size() < 9) return false;
    info.device_id = reply_device;  // Responder ID (0x07 = FitnessBike) used for later commands.
    info.serial    = readU32LE(&payload[2]);
    return true;
}

bool parseSystemInfoReply(const std::vector<uint8_t>& payload, BoardInfo& info) {
    if (payload.size() < 11) return false;
    info.model = readU32LE(&payload[3]);
    info.part  = readU32LE(&payload[7]);
    return true;
}

bool parseVersionInfoReply(const std::vector<uint8_t>& payload, BoardInfo& info) {
    if (payload.size() < 3) return false;
    info.master_lib_version = payload[0];
    return true;
}

uint16_t encodeResistance(int level, int max_resistance) {
    int max_lvl = std::max(1, max_resistance);
    int clamped = std::clamp(level, 1, max_lvl);  // Safety: never write below 1 or above max.
    double step = 10000.0 / static_cast<double>(max_lvl);
    int raw = static_cast<int>(std::max(0.0, static_cast<int>(clamped * step) - 0.1 * step));
    return static_cast<uint16_t>(raw & 0xFFFF);
}

int decodeResistance(uint16_t raw, int max_resistance) {
    int max_lvl = std::max(1, max_resistance);
    double step = 10000.0 / static_cast<double>(max_lvl);
    int level = static_cast<int>(std::lround(static_cast<double>(raw) / step));
    return std::clamp(level, 0, max_lvl);
}

std::vector<uint8_t> buildPollTelemetryReq(uint8_t device_id) {
    // ReadWriteData content = [write_section][read_section]
    // 0x00 = empty write section
    // 0x06 = 6-byte read bitmap: byte 0 = 0x24 (bits 2 & 5), byte 5 = 0x04 (bit 42)
    std::vector<uint8_t> content = {
        0x00,
        0x06, 0x24, 0x00, 0x00, 0x00, 0x00, 0x04
    };
    return buildFrame(device_id, Command::ReadWriteData, content);
}

std::vector<uint8_t> buildWriteResistanceReq(uint8_t device_id, int level, int max_resistance) {
    uint16_t raw = encodeResistance(level, max_resistance);
    std::vector<uint8_t> content = {
        0x01, 0x04,  // Write section: 1-byte bitmap, bit 2 (Resistance) set.
    };
    appendU16LE(content, raw);
    content.push_back(0x00);  // Read section: empty.
    return buildFrame(device_id, Command::ReadWriteData, content);
}

bool parseTelemetryReply(const std::vector<uint8_t>& payload, Telemetry& out) {
    // Reply fields arrive in ascending bit order: Resistance (2B), Rpm (2B), MaxResistanceLevel (1B).
    if (payload.size() < 5) return false;
    uint16_t raw_res = readU16LE(&payload[0]);
    uint16_t raw_rpm = readU16LE(&payload[2]);
    int max_res      = static_cast<int>(payload[4]);
    if (max_res > 0) {
        out.max_resistance = max_res;
    }
    out.resistance_level = decodeResistance(raw_res, out.max_resistance);
    out.rpm              = static_cast<int>(raw_rpm);
    out.valid            = true;
    return true;
}

}  // namespace fitpro
