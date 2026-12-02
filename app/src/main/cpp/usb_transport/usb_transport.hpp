#pragma once

#include "board_codec/board_codec.hpp"
#include <cstdint>
#include <string>
#include <vector>

struct libusb_context;
struct libusb_device_handle;

namespace fitness_app {

class UsbTransport {
public:
    UsbTransport() = default;
    ~UsbTransport();

    UsbTransport(
        const UsbTransport&
    ) = delete;
    UsbTransport& operator=(
        const UsbTransport&
    ) = delete;

    bool openFromFd(
        int          fd,
        int          vid,
        int          pid,
        std::string& out_error
    );
    void close();
    bool isOpen() const { return handle_ != nullptr; }

    bool handshake(
        BoardInfo&   out_info,
        std::string& out_error
    );
    bool exchange(
    const std::array<uint8_t, 12>& req,
    std::vector<uint8_t>&       reply,
    std::string&                out_error
    );
    bool exchange(
        const std::vector<uint8_t>& req,
        std::vector<uint8_t>&       reply,
        std::string&                out_error
    );

private:
    libusb_context*       ctx_    = nullptr;
    libusb_device_handle* handle_ = nullptr;
};

}  // namespace fitness_app
