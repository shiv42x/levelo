#include "app/app.h"

#include <android/log.h>
#include <string>

#define LOG_TAG "FitnessApp"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace fitness_app {

App::App() {
    workout_.setDrawPacketSink([this](const UiDrawPacket& packet) {
        renderer_.submitDrawPacket(packet);
    });

    OpenGLRenderer::Callbacks cbs;
    cbs.onSelectResistance = [this](int level) { workout_.selectResistance(level); };
    cbs.onStartWorkout = [this]() { workout_.startWorkout(); };
    cbs.onStopWorkout = [this]() { workout_.stopWorkout(); };
    cbs.onAdjustTargetCalPerMin = [this](double delta) { workout_.adjustTargetCalPerMin(delta); };
    renderer_.setCallbacks(std::move(cbs));
}

App::~App() {
    shutdownUsb();
}

bool App::initUsb(int fd, int vid, int pid) {
    shutdownUsb();

    std::string err;
    if (!usb_.openFromFd(fd, vid, pid, err)) {
        LOGE("USB open failed: %s", err.c_str());
        renderer_.pushDebugLine("USB open failed: " + err);
        return false;
    }

    if (!usb_.handshake(boardInfo_, err)) {
        LOGE("Handshake failed: %s", err.c_str());
        renderer_.pushDebugLine("Handshake failed: " + err);
        usb_.close();
        return false;
    }

    renderer_.pushDebugLine("USB connected & handshake OK");
    workout_.startPolling(usb_, boardInfo_, 250);
    return true;
}

void App::shutdownUsb() {
    workout_.stopPolling();
    usb_.close();
}

void App::selectResistance(int level) {
    workout_.selectResistance(level);
}

void App::setPhase(WorkoutState phase) {
    workout_.setPhase(phase);
}

void App::setPauseTimeout(uint32_t seconds) {
    workout_.setPauseTimeout(seconds);
}

std::string App::statusText() const {
    auto snap = workout_.snapshot();
    if (!snap.usbConnected) {
        return "USB disconnected";
    }
    return "Connected | Res: " + std::to_string(snap.telemetry.resistance_level) +
           " | RPM: " + std::to_string(snap.telemetry.rpm);
}

void App::onSurfaceCreated() {
    renderer_.onSurfaceCreated();
}

void App::onSurfaceChanged(int width, int height) {
    renderer_.onSurfaceChanged(width, height);
}

void App::onDrawFrame() {
    renderer_.onDrawFrame();
}

void App::onTouch(int action, float x, float y) {
    renderer_.onTouch(action, x, y);
}

}  // namespace fitness_app
