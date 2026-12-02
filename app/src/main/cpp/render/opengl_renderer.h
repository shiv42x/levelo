#pragma once

#include <GLES3/gl31.h>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "render/draw_packet.h"

namespace fitness_app {

class OpenGLRenderer {
public:
    struct Callbacks {
        std::function<void(int)> onSelectResistance;
        std::function<void()> onStartWorkout;
        std::function<void()> onStopWorkout;
        std::function<void(double)> onAdjustTargetCalPerMin;
    };

    OpenGLRenderer() = default;
    ~OpenGLRenderer() = default;

    OpenGLRenderer(const OpenGLRenderer&) = delete;
    OpenGLRenderer& operator=(const OpenGLRenderer&) = delete;

    void setCallbacks(Callbacks callbacks);

    // Thread-safe sink called from WorkoutManager poll thread.
    void submitDrawPacket(const UiDrawPacket& packet);
    void pushDebugLine(const std::string& line);

    // GL thread lifecycle (GLSurfaceView manages EGL context & buffer swaps).
    void onSurfaceCreated();
    void onSurfaceChanged(int width, int height);
    void onDrawFrame();
    void onTouch(int action, float x, float y);

private:
    struct Rect {
        float x = 0, y = 0, w = 0, h = 0;
        bool contains(float px, float py) const {
            return px >= x && px <= (x + w) && py >= y && py <= (y + h);
        }
    };

    struct Color {
        float r, g, b, a;
    };

    void initFontAtlas();
    void drawRect(const Rect& r, float radius, const Color& fill, const Color& border, float borderPx = 1.5f);
    void drawArcGauge(float cx, float cy, float outerR, float innerR, float progress, const Color& track, const Color& fill);
    void drawText(const std::string& text, float x, float y, float scale, const Color& color, bool centerX = false);
    float measureTextWidth(const std::string& text, float scale) const;

    std::mutex packetMutex_;
    UiDrawPacket latestPacket_{};
    std::deque<std::string> debugLines_;
    int debugAgeFrames_ = 0;
    Callbacks callbacks_;

    int width_ = 1280;
    int height_ = 720;

    GLuint rectProgram_ = 0;
    GLuint arcProgram_ = 0;
    GLuint textProgram_ = 0;
    GLuint quadVao_ = 0;
    GLuint quadVbo_ = 0;
    GLuint textVao_ = 0;
    GLuint textVbo_ = 0;
    GLuint fontTex_ = 0;
    bool fontLoaded_ = false;

    struct Glyph {
        float x0, y0, x1, y1;
        float u0, v0, u1, v1;
        float xadvance;
    };
    Glyph glyphs_[96]{};

    // Cached hit-test regions (updated each frame)
    Rect resButtons_[22]{};
    Rect startStopButton_{};
    Rect calMinusButton_{};
    Rect calPlusButton_{};
};

}  // namespace fitness_app
