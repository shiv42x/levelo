#include "usb_transport.hpp"

#include <android/log.h>
#include <libusb.h>
#include <cstdio>
#include <iomanip>
#include <sstream>

#define LOG_TAG "FitnessNative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace fitness_app {

namespace {

constexpr int kVendorId        = 0x213c;
constexpr int kProductId       = 0x0002;
constexpr int kBootloaderPid   = 0x0099;
constexpr uint8_t kEndpointIn  = 0x81;
constexpr uint8_t kEndpointOut = 0x02;
constexpr int kTimeoutMs       = 100;

std::string toHex(
    const uint8_t* data,
    size_t         len
) {
    std::ostringstream oss;
    for (size_t i = 0; i < len; ++i) {
        if (i > 0) oss << ' ';
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(data[i]);
    }
    return oss.str();
}

}  // namespace

UsbTransport::~UsbTransport() {
    close();
}

bool UsbTransport::openFromFd(
    int          fd,
    int          vid,
    int          pid,
    std::string& out_error
) {
    close();

    if (pid == kBootloaderPid) {
        out_error = "Refusing bootloader PID 0x0099";
        LOGE("%s", out_error.c_str());
        return false;
    }
    if (vid != kVendorId || pid != kProductId) {
        out_error = "Unexpected USB VID/PID";
        LOGE("%s: 0x%04x:0x%04x", out_error.c_str(), vid, pid);
        return false;
    }

    int rc = libusb_set_option(nullptr, LIBUSB_OPTION_NO_DEVICE_DISCOVERY);
    if (rc != LIBUSB_SUCCESS) {
        out_error = std::string("libusb_set_option failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        return false;
    }

    rc = libusb_init(&ctx_);
    if (rc != LIBUSB_SUCCESS) {
        out_error = std::string("libusb_init failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        return false;
    }

    rc = libusb_wrap_sys_device(ctx_, static_cast<intptr_t>(fd), &handle_);
    if (rc != LIBUSB_SUCCESS || !handle_) {
        out_error = std::string("libusb_wrap_sys_device failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        close();
        return false;
    }

    if (libusb_kernel_driver_active(handle_, 0) == 1) {
        libusb_detach_kernel_driver(handle_, 0);
    }

    rc = libusb_claim_interface(handle_, 0);
    if (rc != LIBUSB_SUCCESS) {
        out_error = std::string("libusb_claim_interface(0) failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        close();
        return false;
    }

    LOGI("USB opened and interface 0 claimed (fd=%d, %04x:%04x)", fd, vid, pid);
    return true;
}

void UsbTransport::close() {
    if (handle_) {
        libusb_release_interface(handle_, 0);
        libusb_close(handle_);
        handle_ = nullptr;
    }
    if (ctx_) {
        libusb_exit(ctx_);
        ctx_ = nullptr;
    }
}

bool UsbTransport::exchange(
    const std::array<uint8_t, 12>& req,
    std::vector<uint8_t>&       reply,
    std::string&                out_error
) {
    if (!handle_) {
        out_error = "USB not open";
        return false;
    }

    int transferred = 0;
    uint8_t tx[64] = {};
    size_t tx_len = std::min(req.size(), sizeof(tx));
    std::copy(req.begin(), req.begin() + tx_len, tx);

    LOGI("TX: %s", toHex(tx, tx_len).c_str());
    int rc = libusb_interrupt_transfer(handle_, kEndpointOut, tx, static_cast<int>(tx_len), &transferred, kTimeoutMs);
    if (rc != LIBUSB_SUCCESS) {
        out_error = std::string("USB write failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        return false;
    }

    uint8_t rx[64] = {};
    int rx_len = 0;
    rc = libusb_interrupt_transfer(handle_, kEndpointIn, rx, sizeof(rx), &rx_len, kTimeoutMs);
    if (rc != LIBUSB_SUCCESS || rx_len <= 0) {
        out_error = std::string("USB read failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        return false;
    }

    LOGI("RX: %s", toHex(rx, static_cast<size_t>(rx_len)).c_str());
    reply.assign(rx, rx + rx_len);
    return true;
}


bool UsbTransport::exchange(
    const std::vector<uint8_t>& req,
    std::vector<uint8_t>&       reply,
    std::string&                out_error
) {
    if (!handle_) {
        out_error = "USB not open";
        return false;
    }

    int transferred = 0;
    uint8_t tx[64] = {};
    size_t tx_len = std::min(req.size(), sizeof(tx));
    std::copy(req.begin(), req.begin() + tx_len, tx);

    LOGI("TX: %s", toHex(tx, tx_len).c_str());
    int rc = libusb_interrupt_transfer(handle_, kEndpointOut, tx, static_cast<int>(tx_len), &transferred, kTimeoutMs);
    if (rc != LIBUSB_SUCCESS) {
        out_error = std::string("USB write failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        return false;
    }

    uint8_t rx[64] = {};
    int rx_len = 0;
    rc = libusb_interrupt_transfer(handle_, kEndpointIn, rx, sizeof(rx), &rx_len, kTimeoutMs);
    if (rc != LIBUSB_SUCCESS || rx_len <= 0) {
        out_error = std::string("USB read failed: ") + libusb_error_name(rc);
        LOGE("%s", out_error.c_str());
        return false;
    }

    LOGI("RX: %s", toHex(rx, static_cast<size_t>(rx_len)).c_str());
    reply.assign(rx, rx + rx_len);
    return true;
}

bool UsbTransport::handshake(
    BoardInfo&   out_info,
    std::string& out_error
) {
    std::vector<uint8_t> reply, payload;
    uint8_t dev = 0, cmd = 0;
    CmdStatus status = CmdStatus::UnknownFailure;

    // 1. DeviceInfo (0x81)
    if (!exchange(buildDeviceInfoReq(), reply, out_error)) return false;
    if (!parseFrame(reply, dev, cmd, status, payload) || !parseDeviceInfoReply(payload, dev, out_info)) {
        out_error = "DeviceInfo parse failed";
        return false;
    }

    // 2. SystemInfo (0x82)
    if (!exchange(buildSystemInfoReq(), reply, out_error)) return false;
    if (!parseFrame(reply, dev, cmd, status, payload) || !parseSystemInfoReply(payload, out_info)) {
        out_error = "SystemInfo parse failed";
        return false;
    }

    // 3. VersionInfo (0x84)
    if (!exchange(buildVersionInfoReq(), reply, out_error)) return false;
    if (!parseFrame(reply, dev, cmd, status, payload) || !parseVersionInfoReply(payload, out_info)) {
        out_error = "VersionInfo parse failed";
        return false;
    }

    // 4. VerifySecurity (0x90)
    if (!exchange(buildVerifySecurityReq(out_info), reply, out_error)) return false;
    if (!parseFrame(reply, dev, cmd, status, payload)) {
        out_error = "VerifySecurity failed";
        return false;
    }

    LOGI("Handshake OK: dev=0x%02x serial=%u model=%u part=%u ver=%u",
         out_info.device_id, out_info.serial, out_info.model, out_info.part, out_info.master_lib_version);
    return true;
}

}  // namespace fitness_app
