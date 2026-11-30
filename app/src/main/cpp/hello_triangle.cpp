#include <GLES3/gl31.h>
#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

#include "board_codec.hpp"
#include "usb_transport.hpp"

#define LOG_TAG "FitnessApp"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

fitness_app::UsbTransport gUsb;
fitness_app::BoardInfo gBoardInfo;
std::mutex gStateMutex;
fitness_app::Telemetry gTelemetry;
int gPendingTargetLevel = -1;
std::atomic<bool> gRunning{false};
std::thread gPollThread;
std::string gStatusText;

void stopPollThread() {
    gRunning = false;
    if (gPollThread.joinable()) {
        gPollThread.join();
    }
    gUsb.close();
}

void pollLoop() {
    auto last_write = std::chrono::steady_clock::now() - std::chrono::seconds(1);

    while (gRunning) {
        int target_to_write = -1;
        int max_res = 22;
        {
            std::lock_guard<std::mutex> lock(gStateMutex);
            max_res = gTelemetry.max_resistance;
            if (gPendingTargetLevel > 0) {
                auto now = std::chrono::steady_clock::now();
                if (now - last_write >= std::chrono::milliseconds(250)) {
                    target_to_write = gPendingTargetLevel;
                    gPendingTargetLevel = -1;
                    last_write = now;
                }
            }
        }

        std::string err;
        std::vector<uint8_t> reply, payload;
        uint8_t dev = 0, cmd = 0;
        fitness_app::CmdStatus status = fitness_app::CmdStatus::UnknownFailure;

        if (target_to_write > 0) {
            auto req = fitness_app::buildWriteResistanceReq(gBoardInfo.device_id, target_to_write, max_res);
            if (gUsb.exchange(req, reply, err)) {
                if (!fitness_app::parseFrame(reply, dev, cmd, status, payload)) {
                    LOGE("WriteResistance reply error: status=%d", static_cast<int>(status));
                }
            }
        }

        auto poll_req = fitness_app::buildPollTelemetryReq(gBoardInfo.device_id);
        if (gUsb.exchange(poll_req, reply, err)) {
            if (fitness_app::parseFrame(reply, dev, cmd, status, payload)) {
                fitness_app::Telemetry t;
                {
                    std::lock_guard<std::mutex> lock(gStateMutex);
                    t = gTelemetry;
                }
                if (fitness_app::parseTelemetryReply(payload, t)) {
                    std::lock_guard<std::mutex> lock(gStateMutex);
                    gTelemetry = t;
                }
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnSurfaceCreated(
    JNIEnv*,
    jclass
) {
    LOGI("GL_VENDOR: %s", glGetString(GL_VENDOR));
    LOGI("GL_RENDERER: %s", glGetString(GL_RENDERER));
    LOGI("GL_VERSION: %s", glGetString(GL_VERSION));
    glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnSurfaceChanged(
    JNIEnv*,
    jclass,
    jint width,
    jint height
) {
    glViewport(0, 0, width, height);
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnDrawFrame(
    JNIEnv*,
    jclass
) {
    glClear(GL_COLOR_BUFFER_BIT);
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnTouch(
    JNIEnv*,
    jclass,
    jint   action,
    jfloat x,
    jfloat y
) {
    (void)action;
    (void)x;
    (void)y;
}

JNIEXPORT jboolean JNICALL
Java_com_ifit_dashboard_MainActivity_nativeInitUsb(
    JNIEnv*,
    jclass,
    jint fd,
    jint vid,
    jint pid
) {
    stopPollThread();

    std::string err;
    if (!gUsb.openFromFd(fd, vid, pid, err)) {
        return JNI_FALSE;
    }

    if (!gUsb.handshake(gBoardInfo, err)) {
        gUsb.close();
        return JNI_FALSE;
    }

    gRunning = true;
    gPollThread = std::thread(pollLoop);
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeShutdownUsb(
    JNIEnv*,
    jclass
) {
    stopPollThread();
}

}  // extern "C"
