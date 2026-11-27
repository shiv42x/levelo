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

#define LOG_TAG "NordicTrackNative"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

// OpenGL ES state
GLuint gProgram = 0;
GLuint gVao = 0;
GLuint gVbo = 0;

const char* kVertexShader = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec3 aColor;
out vec3 vColor;
void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
    vColor = aColor;
}
)";

const char* kFragmentShader = R"(#version 300 es
precision mediump float;
in vec3 vColor;
out vec4 fragColor;
void main() {
    fragColor = vec4(vColor, 1.0);
}
)";

GLuint compileShader(GLenum type, const char* src) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char buf[512];
        glGetShaderInfoLog(shader, sizeof(buf), nullptr, buf);
        LOGE("Shader compile error: %s", buf);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

// USB & Telemetry state
fitpro::UsbTransport gUsb;
fitpro::BoardInfo gBoardInfo;
std::mutex gStateMutex;
fitpro::Telemetry gTelemetry;
std::string gStatusText = "Waiting for USB...";
int gPendingTargetLevel = -1;
std::atomic<bool> gRunning{false};
std::thread gPollThread;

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
        fitpro::CmdStatus status = fitpro::CmdStatus::UnknownFailure;

        if (target_to_write > 0) {
            auto req = fitpro::buildWriteResistanceReq(gBoardInfo.device_id, target_to_write, max_res);
            if (gUsb.exchange(req, reply, err)) {
                if (!fitpro::parseFrame(reply, dev, cmd, status, payload)) {
                    LOGE("WriteResistance reply error: status=%d", static_cast<int>(status));
                }
            } else {
                std::lock_guard<std::mutex> lock(gStateMutex);
                gStatusText = "Write err: " + err;
            }
        }

        auto poll_req = fitpro::buildPollTelemetryReq(gBoardInfo.device_id);
        if (gUsb.exchange(poll_req, reply, err)) {
            if (fitpro::parseFrame(reply, dev, cmd, status, payload)) {
                fitpro::Telemetry t;
                {
                    std::lock_guard<std::mutex> lock(gStateMutex);
                    t = gTelemetry;
                }
                if (fitpro::parseTelemetryReply(payload, t)) {
                    std::lock_guard<std::mutex> lock(gStateMutex);
                    gTelemetry = t;
                    gStatusText = "Connected (dev 0x07)";
                }
            }
        } else {
            std::lock_guard<std::mutex> lock(gStateMutex);
            gStatusText = "Poll err: " + err;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnSurfaceCreated(JNIEnv*, jclass) {
    LOGI("GL_VENDOR: %s", glGetString(GL_VENDOR));
    LOGI("GL_RENDERER: %s", glGetString(GL_RENDERER));
    LOGI("GL_VERSION: %s", glGetString(GL_VERSION));

    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragmentShader);

    gProgram = glCreateProgram();
    glAttachShader(gProgram, vs);
    glAttachShader(gProgram, fs);
    glLinkProgram(gProgram);
    glDeleteShader(vs);
    glDeleteShader(fs);

    const float vertices[] = {
         0.0f,  0.6f, 1.0f, 0.25f, 0.25f,
        -0.6f, -0.5f, 0.25f, 1.0f, 0.35f,
         0.6f, -0.5f, 0.25f, 0.55f, 1.0f,
    };

    glGenVertexArrays(1, &gVao);
    glGenBuffers(1, &gVbo);
    glBindVertexArray(gVao);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(2 * sizeof(float)));
    glEnableVertexAttribArray(1);

    glBindVertexArray(0);
    glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnSurfaceChanged(JNIEnv*, jclass, jint width, jint height) {
    glViewport(0, 0, width, height);
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeOnDrawFrame(JNIEnv*, jclass) {
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(gProgram);
    glBindVertexArray(gVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

JNIEXPORT jboolean JNICALL
Java_com_ifit_dashboard_MainActivity_nativeInitUsb(JNIEnv*, jclass, jint fd, jint vid, jint pid) {
    stopPollThread();

    std::string err;
    if (!gUsb.openFromFd(fd, vid, pid, err)) {
        std::lock_guard<std::mutex> lock(gStateMutex);
        gStatusText = "USB open failed: " + err;
        return JNI_FALSE;
    }

    if (!gUsb.handshake(gBoardInfo, err)) {
        std::lock_guard<std::mutex> lock(gStateMutex);
        gStatusText = "Handshake failed: " + err;
        gUsb.close();
        return JNI_FALSE;
    }

    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        gStatusText = "Connected (dev 0x07)";
    }

    gRunning = true;
    gPollThread = std::thread(pollLoop);
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeAdjustResistance(JNIEnv*, jclass, jint delta) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    int base = (gPendingTargetLevel > 0) ? gPendingTargetLevel : gTelemetry.resistance_level;
    int next = std::clamp(base + delta, 1, std::max(1, gTelemetry.max_resistance));
    gPendingTargetLevel = next;
    LOGI("Queued resistance target: %d (delta=%d)", next, delta);
}

JNIEXPORT jint JNICALL
Java_com_ifit_dashboard_MainActivity_nativeGetResistance(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    return gTelemetry.resistance_level;
}

JNIEXPORT jint JNICALL
Java_com_ifit_dashboard_MainActivity_nativeGetRpm(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    return gTelemetry.rpm;
}

JNIEXPORT jstring JNICALL
Java_com_ifit_dashboard_MainActivity_nativeGetStatus(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    return env->NewStringUTF(gStatusText.c_str());
}

JNIEXPORT void JNICALL
Java_com_ifit_dashboard_MainActivity_nativeShutdownUsb(JNIEnv*, jclass) {
    stopPollThread();
}

}  // extern "C"
