#pragma once

#include <cstdint>
#include <vector>

namespace fitpro {

// Allowlisted commands only (safety rule: dangerous commands are unreachable)
enum class Command : uint8_t {
    ReadWriteData  = 0x02,
    DeviceInfo     = 0x81,
    SystemInfo     = 0x82,
    VersionInfo    = 0x84,
    VerifySecurity = 0x90,
};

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

struct BoardInfo {
    uint8_t  device_id = 0x07;
    uint32_t serial = 0;
    uint32_t model = 0;
    uint32_t part = 0;
    uint8_t  master_lib_version = 0;
};

struct Telemetry {
    int resistance_level = 0;
    int rpm = 0;
    int max_resistance = 22;
    bool valid = false;
};

// Framing & validation
std::vector<uint8_t> buildFrame(uint8_t device, Command cmd, const std::vector<uint8_t>& content);
bool parseFrame(const std::vector<uint8_t>& raw, uint8_t& out_device, uint8_t& out_cmd,
                CmdStatus& out_status, std::vector<uint8_t>& out_payload);

// Handshake builders & parsers
std::vector<uint8_t> buildDeviceInfoReq();
std::vector<uint8_t> buildSystemInfoReq();
std::vector<uint8_t> buildVersionInfoReq();
std::vector<uint8_t> buildVerifySecurityReq(const BoardInfo& info);

bool parseDeviceInfoReply(const std::vector<uint8_t>& payload, uint8_t reply_device, BoardInfo& info);
bool parseSystemInfoReply(const std::vector<uint8_t>& payload, BoardInfo& info);
bool parseVersionInfoReply(const std::vector<uint8_t>& payload, BoardInfo& info);

// Resistance conversion (VERIFIED)
uint16_t encodeResistance(int level, int max_resistance);
int decodeResistance(uint16_t raw, int max_resistance);

// ReadWriteData (0x02) for Resistance (bit 2), Rpm (bit 5), MaxResistanceLevel (bit 42)
std::vector<uint8_t> buildPollTelemetryReq(uint8_t device_id);
std::vector<uint8_t> buildWriteResistanceReq(uint8_t device_id, int level, int max_resistance);
bool parseTelemetryReply(const std::vector<uint8_t>& payload, Telemetry& out);

}  // namespace fitpro
