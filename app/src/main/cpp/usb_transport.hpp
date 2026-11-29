#pragma once

#include "fitpro_codec.hpp"
#include <cstdint>
#include <string>
#include <vector>

struct libusb_context;
struct libusb_device_handle;

namespace fitpro {

/**
 * Wraps libusb to talk to the BrainBoard over an Android-granted file descriptor.
 */
class UsbTransport {
public:
    UsbTransport() = default;
    ~UsbTransport();

    UsbTransport(const UsbTransport&) = delete;
    UsbTransport& operator=(const UsbTransport&) = delete;

    // Attaches libusb to the file descriptor opened by Java's UsbManager.
    bool openFromFd(int fd, int vid, int pid, std::string& out_error);
    void close();
    bool isOpen() const { return handle_ != nullptr; }

    // Runs DeviceInfo -> SystemInfo -> VersionInfo -> VerifySecurity.
    bool handshake(BoardInfo& out_info, std::string& out_error);

    // Sends one 64-byte interrupt OUT packet and reads one 64-byte interrupt IN reply.
    bool exchange(const std::vector<uint8_t>& req, std::vector<uint8_t>& reply, std::string& out_error);

private:
    libusb_context* ctx_ = nullptr;
    libusb_device_handle* handle_ = nullptr;
};

}  // namespace fitpro
