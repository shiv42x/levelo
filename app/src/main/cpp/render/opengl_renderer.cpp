#include "render/opengl_renderer.h"

#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define LOG_TAG "FitnessRenderer"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace fitness_app {

namespace {

// Dark purple theme palette
constexpr float kBgR = 0.071f, kBgG = 0.051f, kBgB = 0.114f;  // #120D1D
const char* kQuadVert = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec4 uRect;       // x, y, w, h in pixels
uniform vec2 uScreen;     // width, height
out vec2 vLocalPx;
void main() {
    vec2 px = uRect.xy + aPos * uRect.zw;
    vLocalPx = aPos * uRect.zw;
    vec2 ndc = (px / uScreen) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

const char* kRectFrag = R"(#version 300 es
precision mediump float;
in vec2 vLocalPx;
uniform vec2 uSize;
uniform float uRadius;
uniform float uBorderPx;
uniform vec4 uFill;
uniform vec4 uBorder;
out vec4 fragColor;

float sdRoundedBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    vec2 halfSize = uSize * 0.5;
    float d = sdRoundedBox(vLocalPx - halfSize, halfSize - 1.0, uRadius);
    float outerAlpha = 1.0 - smoothstep(-0.75, 0.75, d);
    float innerAlpha = 1.0 - smoothstep(-0.75, 0.75, d + uBorderPx);
    vec4 col = mix(uBorder, uFill, innerAlpha);
    fragColor = vec4(col.rgb, col.a * outerAlpha);
}
)";

const char* kArcFrag = R"(#version 300 es
precision mediump float;
in vec2 vLocalPx;
uniform vec2 uSize;
uniform float uOuterR;
uniform float uInnerR;
uniform float uProgress;
uniform vec4 uTrack;
uniform vec4 uFill;
out vec4 fragColor;

void main() {
    vec2 p = vLocalPx - uSize * 0.5;
    float r = length(p);
    // Angle from bottom-left (-120 deg from top) clockwise to bottom-right (+120 deg from top)
    // Top is (0, -1) in screen space
    float angle = atan(p.x, -p.y); // -pi..pi, 0 at top, +pi/2 right, -pi/2 left
    const float kHalfSweep = 2.0943951; // 120 deg -> 240 deg total sweep
    if (abs(angle) > kHalfSweep) discard;

    float ringDist = max(r - uOuterR, uInnerR - r);
    float alpha = 1.0 - smoothstep(-1.0, 1.0, ringDist);
    if (alpha <= 0.01) discard;

    float normAngle = (angle + kHalfSweep) / (2.0 * kHalfSweep);
    float filled = step(normAngle, clamp(uProgress, 0.0, 1.0));
    vec4 col = mix(uTrack, uFill, filled);
    fragColor = vec4(col.rgb, col.a * alpha);
}
)";

const char* kTextVert = R"(#version 300 es
layout(location = 0) in vec4 aVert; // x, y, u, v
uniform vec2 uScreen;
out vec2 vUv;
void main() {
    vec2 ndc = (aVert.xy / uScreen) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = aVert.zw;
}
)";

const char* kTextFrag = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uAtlas;
uniform vec4 uColor;
out vec4 fragColor;
void main() {
    float a = texture(uAtlas, vUv).r;
    fragColor = vec4(uColor.rgb, uColor.a * a);
}
)";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[512];
        glGetShaderInfoLog(s, sizeof(buf), nullptr, buf);
        LOGE("Shader error: %s", buf);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return p;
}

const char* phaseLabel(WorkoutState s) {
    switch (s) {
        case WorkoutState::IDLE:    return "IDLE";
        case WorkoutState::ACTIVE:  return "ACTIVE";
        case WorkoutState::PAUSED:  return "PAUSED";
        case WorkoutState::RESULTS: return "RESULTS";
    }
    return "UNKNOWN";
}

}  // namespace

void OpenGLRenderer::setCallbacks(Callbacks callbacks) {
    callbacks_ = std::move(callbacks);
}

void OpenGLRenderer::submitDrawPacket(const UiDrawPacket& packet) {
    std::lock_guard<std::mutex> lock(packetMutex_);
    latestPacket_ = packet;
}

void OpenGLRenderer::pushDebugLine(const std::string& line) {
    constexpr size_t kMaxChars = 44;
    constexpr size_t kMaxLines = 5;
    std::string clipped = (line.size() > kMaxChars) ? (line.substr(0, kMaxChars - 3) + "...") : line;
    std::lock_guard<std::mutex> lock(packetMutex_);
    if (debugLines_.size() >= kMaxLines) {
        debugLines_.pop_front();
    }
    debugLines_.push_back(std::move(clipped));
    debugAgeFrames_ = 0;
}

void OpenGLRenderer::initFontAtlas() {
    const char* fontPaths[] = {
        "/system/fonts/Roboto-Regular.ttf",
        "/system/fonts/DroidSans.ttf",
        "/system/fonts/NotoSans-Regular.ttf"
    };

    std::vector<uint8_t> ttfBuf;
    for (const char* path : fontPaths) {
        FILE* f = std::fopen(path, "rb");
        if (f) {
            std::fseek(f, 0, SEEK_END);
            long sz = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            if (sz > 0) {
                ttfBuf.resize(static_cast<size_t>(sz));
                std::fread(ttfBuf.data(), 1, ttfBuf.size(), f);
                std::fclose(f);
                LOGI("Loaded font: %s", path);
                break;
            }
            std::fclose(f);
        }
    }

    if (ttfBuf.empty()) {
        LOGE("No system TTF font found");
        return;
    }

    constexpr int kAtlasW = 512;
    constexpr int kAtlasH = 512;
    std::vector<uint8_t> bitmap(kAtlasW * kAtlasH, 0);
    stbtt_bakedchar cdata[96];
    stbtt_BakeFontBitmap(ttfBuf.data(), 0, 36.0f, bitmap.data(), kAtlasW, kAtlasH, 32, 96, cdata);

    for (int i = 0; i < 96; ++i) {
        float gw = static_cast<float>(cdata[i].x1 - cdata[i].x0);
        float gh = static_cast<float>(cdata[i].y1 - cdata[i].y0);
        glyphs_[i] = {
            cdata[i].xoff, cdata[i].yoff, cdata[i].xoff + gw, cdata[i].yoff + gh,
            cdata[i].x0 / static_cast<float>(kAtlasW), cdata[i].y0 / static_cast<float>(kAtlasH),
            cdata[i].x1 / static_cast<float>(kAtlasW), cdata[i].y1 / static_cast<float>(kAtlasH),
            cdata[i].xadvance
        };
    }

    glGenTextures(1, &fontTex_);
    glBindTexture(GL_TEXTURE_2D, fontTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kAtlasW, kAtlasH, 0, GL_RED, GL_UNSIGNED_BYTE, bitmap.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    fontLoaded_ = true;
}

void OpenGLRenderer::onSurfaceCreated() {
    rectProgram_ = linkProgram(kQuadVert, kRectFrag);
    arcProgram_  = linkProgram(kQuadVert, kArcFrag);
    textProgram_ = linkProgram(kTextVert, kTextFrag);

    const float unitQuad[] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };
    glGenVertexArrays(1, &quadVao_);
    glGenBuffers(1, &quadVbo_);
    glBindVertexArray(quadVao_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(unitQuad), unitQuad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);

    glGenVertexArrays(1, &textVao_);
    glGenBuffers(1, &textVbo_);
    glBindVertexArray(textVao_);
    glBindBuffer(GL_ARRAY_BUFFER, textVbo_);
    glBufferData(GL_ARRAY_BUFFER, 6 * 4 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);

    initFontAtlas();

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(kBgR, kBgG, kBgB, 1.0f);
    pushDebugLine("Renderer initialized");
}

void OpenGLRenderer::onSurfaceChanged(int width, int height) {
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    glViewport(0, 0, width_, height_);
}

void OpenGLRenderer::drawRect(const Rect& r, float radius, const Color& fill, const Color& border, float borderPx) {
    glUseProgram(rectProgram_);
    glUniform4f(glGetUniformLocation(rectProgram_, "uRect"), r.x, r.y, r.w, r.h);
    glUniform2f(glGetUniformLocation(rectProgram_, "uScreen"), static_cast<float>(width_), static_cast<float>(height_));
    glUniform2f(glGetUniformLocation(rectProgram_, "uSize"), r.w, r.h);
    glUniform1f(glGetUniformLocation(rectProgram_, "uRadius"), radius);
    glUniform1f(glGetUniformLocation(rectProgram_, "uBorderPx"), borderPx);
    glUniform4f(glGetUniformLocation(rectProgram_, "uFill"), fill.r, fill.g, fill.b, fill.a);
    glUniform4f(glGetUniformLocation(rectProgram_, "uBorder"), border.r, border.g, border.b, border.a);
    glBindVertexArray(quadVao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void OpenGLRenderer::drawArcGauge(float cx, float cy, float outerR, float innerR, float progress, const Color& track, const Color& fill) {
    float size = outerR * 2.0f + 4.0f;
    Rect r{cx - size * 0.5f, cy - size * 0.5f, size, size};
    glUseProgram(arcProgram_);
    glUniform4f(glGetUniformLocation(arcProgram_, "uRect"), r.x, r.y, r.w, r.h);
    glUniform2f(glGetUniformLocation(arcProgram_, "uScreen"), static_cast<float>(width_), static_cast<float>(height_));
    glUniform2f(glGetUniformLocation(arcProgram_, "uSize"), r.w, r.h);
    glUniform1f(glGetUniformLocation(arcProgram_, "uOuterR"), outerR);
    glUniform1f(glGetUniformLocation(arcProgram_, "uInnerR"), innerR);
    glUniform1f(glGetUniformLocation(arcProgram_, "uProgress"), progress);
    glUniform4f(glGetUniformLocation(arcProgram_, "uTrack"), track.r, track.g, track.b, track.a);
    glUniform4f(glGetUniformLocation(arcProgram_, "uFill"), fill.r, fill.g, fill.b, fill.a);
    glBindVertexArray(quadVao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

float OpenGLRenderer::measureTextWidth(const std::string& text, float scale) const {
    if (!fontLoaded_) return 0.0f;
    float w = 0.0f;
    for (char c : text) {
        if (c >= 32 && c < 128) w += glyphs_[c - 32].xadvance * scale;
    }
    return w;
}

void OpenGLRenderer::drawText(const std::string& text, float x, float y, float scale, const Color& color, bool centerX) {
    if (!fontLoaded_ || text.empty()) return;
    if (centerX) x -= measureTextWidth(text, scale) * 0.5f;

    glUseProgram(textProgram_);
    glUniform2f(glGetUniformLocation(textProgram_, "uScreen"), static_cast<float>(width_), static_cast<float>(height_));
    glUniform4f(glGetUniformLocation(textProgram_, "uColor"), color.r, color.g, color.b, color.a);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, fontTex_);
    glUniform1i(glGetUniformLocation(textProgram_, "uAtlas"), 0);
    glBindVertexArray(textVao_);
    glBindBuffer(GL_ARRAY_BUFFER, textVbo_);

    float penX = x;
    for (char c : text) {
        if (c < 32 || c >= 128) continue;
        const Glyph& g = glyphs_[c - 32];
        float x0 = penX + g.x0 * scale;
        float y0 = y + g.y0 * scale;
        float x1 = penX + g.x1 * scale;
        float y1 = y + g.y1 * scale;
        float verts[24] = {
            x0, y0, g.u0, g.v0,
            x1, y0, g.u1, g.v0,
            x0, y1, g.u0, g.v1,
            x0, y1, g.u0, g.v1,
            x1, y0, g.u1, g.v0,
            x1, y1, g.u1, g.v1,
        };
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        penX += g.xadvance * scale;
    }
    glBindVertexArray(0);
}

void OpenGLRenderer::onDrawFrame() {
    UiDrawPacket pkt;
    std::deque<std::string> dbgLines;
    {
        std::lock_guard<std::mutex> lock(packetMutex_);
        pkt = latestPacket_;
        if (!debugLines_.empty()) {
            ++debugAgeFrames_;
            if (debugAgeFrames_ >= 90) {  // ~1.5s at 60 FPS: float oldest line off top
                debugLines_.pop_front();
                debugAgeFrames_ = 0;
            }
        }
        dbgLines = debugLines_;
    }

    glClear(GL_COLOR_BUFFER_BIT);

    const Color cardFill{0.114f, 0.082f, 0.180f, 1.0f};      // #1D152E
    const Color cardBorder{0.227f, 0.176f, 0.329f, 1.0f};    // #3A2D54
    const Color accent{0.616f, 0.306f, 0.867f, 1.0f};        // #9D4EDD
    const Color highlight{0.878f, 0.667f, 1.000f, 1.0f};     // #E0AAFF
    const Color textMain{0.96f, 0.94f, 1.00f, 1.0f};
    const Color textMuted{0.68f, 0.62f, 0.78f, 1.0f};
    const Color greenCol{0.29f, 0.87f, 0.50f, 1.0f};
    const Color redCol{0.97f, 0.44f, 0.44f, 1.0f};

    const float pad = 20.0f;
    const float w = static_cast<float>(width_);
    const float h = static_cast<float>(height_);

    // Left 56%: 3x3 Telemetry Grid
    Rect leftPanel{pad, pad, w * 0.56f - pad * 1.5f, h - pad * 2.0f};
    drawRect(leftPanel, 14.0f, {0.09f, 0.065f, 0.145f, 1.0f}, cardBorder, 1.5f);

    const float gridPad = 14.0f;
    const float cellW = (leftPanel.w - gridPad * 4.0f) / 3.0f;
    const float cellH = (leftPanel.h - gridPad * 4.0f) / 3.0f;

    char buf[64];
    auto drawMetricCard = [&](int col, int row, const char* label, const char* value, const Color& valCol) {
        Rect c{leftPanel.x + gridPad + col * (cellW + gridPad),
               leftPanel.y + gridPad + row * (cellH + gridPad),
               cellW, cellH};
        drawRect(c, 10.0f, cardFill, cardBorder, 1.5f);
        drawText(label, c.x + c.w * 0.5f, c.y + 30.0f, 0.52f, textMuted, true);
        drawText(value, c.x + c.w * 0.5f, c.y + c.h * 0.66f, 0.92f, valCol, true);
    };

    std::snprintf(buf, sizeof(buf), "%d", pkt.telemetry.resistance_level);
    drawMetricCard(0, 0, "RESISTANCE", buf, textMain);

    std::snprintf(buf, sizeof(buf), "%d W", pkt.telemetry.watts);
    drawMetricCard(1, 0, "WATTS", buf, textMain);

    uint32_t rt = pkt.telemetry.running_time_sec;
    std::snprintf(buf, sizeof(buf), "%02u:%02u", rt / 60, rt % 60);
    drawMetricCard(2, 0, "RUNNING TIME", buf, textMain);

    std::snprintf(buf, sizeof(buf), "%d RPM", pkt.telemetry.rpm);
    drawMetricCard(0, 1, "SPEED / RPM", buf, textMain);

    drawMetricCard(1, 1, "WORKOUT STATE", phaseLabel(pkt.phase), highlight);

    std::snprintf(buf, sizeof(buf), "%u", pkt.telemetry.current_distance);
    drawMetricCard(2, 1, "DISTANCE", buf, textMain);

    std::snprintf(buf, sizeof(buf), "%.1f", pkt.telemetry.calories_kcal);
    drawMetricCard(0, 2, "TOTAL CALORIES", buf, textMain);

    // Calories/min radial arc gauge (row 2, col 1)
    {
        Rect c{leftPanel.x + gridPad + 1 * (cellW + gridPad),
               leftPanel.y + gridPad + 2 * (cellH + gridPad),
               cellW, cellH};
        drawRect(c, 10.0f, cardFill, cardBorder, 1.5f);
        drawText("CALORIES / MIN", c.x + c.w * 0.5f, c.y + 26.0f, 0.48f, textMuted, true);
        float outerR = std::min(c.w, c.h) * 0.34f;
        float innerR = outerR * 0.68f;
        float prog = (pkt.targetCalPerMin > 0.0) ? static_cast<float>(pkt.currentCalPerMin / pkt.targetCalPerMin) : 0.0f;
        drawArcGauge(c.x + c.w * 0.5f, c.y + c.h * 0.62f, outerR, innerR, prog, cardBorder, accent);
        std::snprintf(buf, sizeof(buf), "%.1f", pkt.currentCalPerMin);
        drawText(buf, c.x + c.w * 0.5f, c.y + c.h * 0.67f, 0.70f, textMain, true);
    }

    std::snprintf(buf, sizeof(buf), "%+.2f", pkt.caloriesDelta);
    drawMetricCard(2, 2, "CALORIES DELTA", buf, pkt.caloriesDelta >= 0.0 ? greenCol : redCol);

    // Right 44%: CONTROLS panel
    Rect rightPanel{leftPanel.x + leftPanel.w + pad, pad, w - (leftPanel.x + leftPanel.w + pad * 2.0f), h - pad * 2.0f};
    drawRect(rightPanel, 14.0f, {0.09f, 0.065f, 0.145f, 1.0f}, cardBorder, 1.5f);
    drawText("CONTROLS", rightPanel.x + rightPanel.w * 0.5f, rightPanel.y + 36.0f, 0.65f, highlight, true);

    // 1-22 Resistance Grid (6 cols x 4 rows)
    const float ctrlPad = 16.0f;
    const float btnGap = 8.0f;
    const int cols = 6;
    const float btnW = (rightPanel.w - ctrlPad * 2.0f - btnGap * (cols - 1)) / cols;
    const float btnH = 48.0f;
    const float gridTop = rightPanel.y + 56.0f;

    for (int i = 0; i < 22; ++i) {
        int c = i % cols;
        int r = i / cols;
        Rect b{rightPanel.x + ctrlPad + c * (btnW + btnGap), gridTop + r * (btnH + btnGap), btnW, btnH};
        resButtons_[i] = b;
        bool selected = (pkt.selectedResistance == (i + 1));
        drawRect(b, 8.0f, selected ? accent : cardFill, selected ? highlight : cardBorder, selected ? 2.0f : 1.5f);
        std::snprintf(buf, sizeof(buf), "%d", i + 1);
        drawText(buf, b.x + b.w * 0.5f, b.y + b.h * 0.66f, 0.58f, textMain, true);
    }

    // Start / Stop Workout button
    const float actionTop = gridTop + 4 * (btnH + btnGap) + 18.0f;
    startStopButton_ = {rightPanel.x + ctrlPad, actionTop, rightPanel.w - ctrlPad * 2.0f, 64.0f};
    bool isRunning = (pkt.phase == WorkoutState::ACTIVE || pkt.phase == WorkoutState::PAUSED);
    drawRect(startStopButton_, 10.0f, isRunning ? Color{0.55f, 0.16f, 0.24f, 1.0f} : accent, highlight, 1.5f);
    drawText(isRunning ? "STOP WORKOUT" : "START WORKOUT",
             startStopButton_.x + startStopButton_.w * 0.5f,
             startStopButton_.y + startStopButton_.h * 0.64f,
             0.65f, textMain, true);

    // Target Calories/min controls
    const float calTop = actionTop + 86.0f;
    drawText("TARGET CAL/MIN", rightPanel.x + rightPanel.w * 0.5f, calTop + 16.0f, 0.50f, textMuted, true);
    calMinusButton_ = {rightPanel.x + ctrlPad, calTop + 28.0f, 72.0f, 52.0f};
    calPlusButton_  = {rightPanel.x + rightPanel.w - ctrlPad - 72.0f, calTop + 28.0f, 72.0f, 52.0f};
    drawRect(calMinusButton_, 8.0f, cardFill, cardBorder, 1.5f);
    drawRect(calPlusButton_, 8.0f, cardFill, cardBorder, 1.5f);
    drawText("-", calMinusButton_.x + 36.0f, calMinusButton_.y + 36.0f, 0.80f, textMain, true);
    drawText("+", calPlusButton_.x + 36.0f, calPlusButton_.y + 36.0f, 0.80f, textMain, true);
    std::snprintf(buf, sizeof(buf), "%.1f", pkt.targetCalPerMin);
    drawText(buf, rightPanel.x + rightPanel.w * 0.5f, calTop + 64.0f, 0.78f, highlight, true);

    // Debug window under Target Cal/min
    const float dbgTop = calTop + 96.0f;
    const float dbgH = (rightPanel.y + rightPanel.h - 16.0f) - dbgTop;
    if (dbgH > 60.0f) {
        Rect dbgBox{rightPanel.x + ctrlPad, dbgTop, rightPanel.w - ctrlPad * 2.0f, dbgH};
        drawRect(dbgBox, 10.0f, cardFill, cardBorder, 1.5f);
        drawText(pkt.usbConnected ? "USB: CONNECTED" : "USB: DISCONNECTED",
                 dbgBox.x + 12.0f, dbgBox.y + 24.0f, 0.45f,
                 pkt.usbConnected ? greenCol : redCol, false);

        Rect logBox{dbgBox.x + 8.0f, dbgBox.y + 34.0f, dbgBox.w - 16.0f, dbgBox.h - 42.0f};
        drawRect(logBox, 6.0f, {0.06f, 0.045f, 0.10f, 1.0f}, cardBorder, 1.0f);

        const float lineH = 22.0f;
        const int maxVisible = 5;
        int startSlot = maxVisible - static_cast<int>(dbgLines.size());
        for (size_t i = 0; i < dbgLines.size(); ++i) {
            float ly = logBox.y + 22.0f + static_cast<float>(startSlot + static_cast<int>(i)) * lineH;
            if (ly < logBox.y + logBox.h - 4.0f) {
                drawText(dbgLines[i], logBox.x + 8.0f, ly, 0.42f, textMuted, false);
            }
        }
    }
}

void OpenGLRenderer::onTouch(int action, float x, float y) {
    if (action != 0) return;  // ACTION_DOWN only

    for (int i = 0; i < 22; ++i) {
        if (resButtons_[i].contains(x, y)) {
            if (callbacks_.onSelectResistance) callbacks_.onSelectResistance(i + 1);
            return;
        }
    }

    if (startStopButton_.contains(x, y)) {
        UiDrawPacket pkt;
        {
            std::lock_guard<std::mutex> lock(packetMutex_);
            pkt = latestPacket_;
        }
        bool isRunning = (pkt.phase == WorkoutState::ACTIVE || pkt.phase == WorkoutState::PAUSED);
        if (isRunning) {
            if (callbacks_.onStopWorkout) callbacks_.onStopWorkout();
        } else {
            if (callbacks_.onStartWorkout) callbacks_.onStartWorkout();
        }
        return;
    }

    if (calMinusButton_.contains(x, y)) {
        if (callbacks_.onAdjustTargetCalPerMin) callbacks_.onAdjustTargetCalPerMin(-0.5);
        return;
    }

    if (calPlusButton_.contains(x, y)) {
        if (callbacks_.onAdjustTargetCalPerMin) callbacks_.onAdjustTargetCalPerMin(0.5);
        return;
    }
}

}  // namespace fitness_app
