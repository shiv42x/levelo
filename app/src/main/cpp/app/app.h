#pragma once

#include <cstdint>
#include <string>

#include "board_codec/board_codec.hpp"
#include "render/opengl_renderer.h"
#include "usb_transport/usb_transport.hpp"
#include "workout/workout_manager.hpp"

namespace fitness_app {

class App {
public:
    App();
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // USB & polling lifecycle
    bool initUsb(int fd, int vid, int pid);
    void shutdownUsb();

    // Workout controls
    void selectResistance(int level);
    void setPhase(WorkoutState phase);
    void setPauseTimeout(uint32_t seconds);
    std::string statusText() const;

    // OpenGL ES & touch lifecycle (called on GL/UI threads)
    void onSurfaceCreated();
    void onSurfaceChanged(int width, int height);
    void onDrawFrame();
    void onTouch(int action, float x, float y);

private:
    UsbTransport usb_;
    BoardInfo boardInfo_{};
    WorkoutManager workout_;
    OpenGLRenderer renderer_;
};

}  // namespace fitness_app
