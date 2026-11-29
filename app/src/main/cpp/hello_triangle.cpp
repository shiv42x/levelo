#include <GLES3/gl31.h>
#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

#include "fitpro_codec.hpp"
#include "usb_transport.hpp"

// Print to Android logcat (view with: adb logcat -s "NordicTrackNative").
#define LOG_TAG "NordicTrackNative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

fitpro::UsbTransport gUsb;
fitpro::BoardInfo gBoardInfo;

// gStateMutex protects gTelemetry and gPendingTargetLevel because two threads
// touch them: the USB background thread (writes) and the GL render thread (reads).
std::mutex gStateMutex;
fitpro::Telemetry gTelemetry;
int gPendingTargetLevel = -1;  // > 0 when a resistance write is queued.

// std::atomic<bool> lets one thread set gRunning=false and the other thread see it safely.
std::atomic<bool> gRunning{false};
std::thread gPollThread;

void stopPollThread() {
    gRunning = false;
    if (gPollThread.joinable()) {
        gPollThread.join();  // Wait until pollLoop() actually exits.
    }
    gUsb.close();
}

void pollLoop() {
    // Initialize last_write in the past so the very first write isn't delayed.
    auto last_write = std::chrono::steady_clock::now() - std::chrono::seconds(1);

    while (gRunning) {
        int target_to_write = -1;
        int max_res = 22;

        // Lock briefly just to copy out any pending write, then unlock before doing USB I/O.
        {
            std::lock_guard<std::mutex> lock(gStateMutex);
            max_res = gTelemetry.max_resistance;
            if (gPendingTargetLevel > 0) {
                auto now = std::chrono::steady_clock::now();
                // Rate-limit writes to at most once every 250 ms.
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
        fitpro::CmdStatus status = fitpro::CmdStatus::UnknownFailure;

        // 1. Send resistance write if one was queued.
        if (target_to_write > 0) {
            auto req = fitpro::buildWriteResistanceReq(gBoardInfo.device_id, target_to_write, max_res);
            if (gUsb.exchange(req, reply, err)) {
                if (!fitpro::parseFrame(reply, dev, cmd, status, payload)) {
                    LOGE("WriteResistance reply error: status=%d", static_cast<int>(status));
                }
            }
        }

        // 2. Poll live telemetry (Resistance, RPM, MaxResistanceLevel).
        auto poll_req = fitpro::buildPollTelemetryReq(gBoardInfo.device_id);
        if (gUsb.exchange(poll_req, reply, err)) {
            if (fitpro::parseFrame(reply, dev, cmd, status, payload)) {
                fitpro::Telemetry t;
                {
                    std::lock_guard<std::mutex> lock(gStateMutex);
                    t = gTelemetry;  // Start from previous values (keeps max_resistance).
                }
                if (fitpro::parseTelemetryReply(payload, t)) {
                    std::lock_guard<std::mutex> lock(gStateMutex);
                    gTelemetry = t;  // Publish updated telemetry.
                }
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
}

}  // namespace

/*
 * `extern "C"` disables C++ name mangling.
 * C++ normally encodes parameter types into function symbol names (for overloading).
 * Java's JNI expects exact unmangled C names: Java_<package>_<Class>_<methodName>.
 */
extern "C" {

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnSurfaceCreated(JNIEnv*, jclass) {
    LOGI("GL_VENDOR: %s", glGetString(GL_VENDOR));
    LOGI("GL_RENDERER: %s", glGetString(GL_RENDERER));
    LOGI("GL_VERSION: %s", glGetString(GL_VERSION));
    glClearColor(0.06f, 0.07f, 0.10f, 1.0f);  // RGBA dark slate background.
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnSurfaceChanged(JNIEnv*, jclass, jint width, jint height) {
    glViewport(0, 0, width, height);  // Tell OpenGL the drawable pixel dimensions.
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnDrawFrame(JNIEnv*, jclass) {
    glClear(GL_COLOR_BUFFER_BIT);  // Clear the screen each frame.
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnTouch(JNIEnv*, jclass, jint action, jfloat x, jfloat y) {
    (void)action;  // Silence unused-parameter warnings until UI hit-testing is added.
    (void)x;
    (void)y;
}

JNIEXPORT jboolean JNICALL
Java_com_ifit_dashboard_MainActivity_nativeInitUsb(JNIEnv*, jclass, jint fd, jint vid, jint pid) {
    stopPollThread();  // Clean up any previous session first.

    std::string err;
    if (!gUsb.openFromFd(fd, vid, pid, err)) {
        return JNI_FALSE;
    }

    if (!gUsb.handshake(gBoardInfo, err)) {
        gUsb.close();
        return JNI_FALSE;
    }

    gRunning = true;
    gPollThread = std::thread(pollLoop);  // Launch background USB polling thread.
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeShutdownUsb(JNIEnv*, jclass) {
    stopPollThread();
}

}  // extern "C"
