#include "engine.h"

#include <GLES3/gl3.h>
#include <android/native_window.h>

#include <chrono>
#include <cmath>
#include <cstdio>

#include "dlog.h"
#include "procgen.h"

namespace bd {
namespace {

constexpr float kStep = 1.0f / 60.0f;       // fixed simulation step
constexpr float kSwimSpeed = 4.2f;          // m/s at full joystick
constexpr float kVertSpeed = 2.6f;          // m/s ascend / descend
constexpr float kLookSens = 0.0042f;        // radians per pixel of drag
constexpr float kPi = 3.14159265f;

double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Day/night cycle -> all water-colour inputs. tod in [0,1): 0.5 = noon, 0.0 = midnight.
void computeAtmosphere(float tod, SceneParams& sp) {
    float ang = (tod - 0.25f) * 2.0f * kPi;
    float elev = std::sin(ang);
    Vec3 sunDir = normalize(Vec3(std::cos(ang) * 0.85f, elev, std::cos(ang) * 0.35f));
    float dayF = smoothstepf(-0.08f, 0.22f, elev);
    Vec3 moonDir = normalize(Vec3(-0.3f, 0.8f, 0.25f));
    Vec3 light = normalize(lerp3(moonDir, sunDir, dayF));
    sp.sunAir = light;

    // Snell refraction of the light direction into the water (n = 1.33).
    float ay = std::fmax(light.y, 0.05f);
    float sinA = std::sqrt(1.f - ay * ay);
    float sinW = sinA / 1.33f;
    float cosW = std::sqrt(1.f - sinW * sinW);
    Vec3 horiz(light.x, 0.f, light.z);
    horiz = (length(horiz) > 1e-4f) ? normalize(horiz) : Vec3(1.f, 0.f, 0.f);
    sp.sunWater = normalize(horiz * sinW + Vec3(0.f, cosW, 0.f));

    Vec3 warm = lerp3(Vec3(1.0f, 0.50f, 0.25f), Vec3(1.0f, 0.95f, 0.86f), smoothstepf(0.f, 0.35f, elev));
    sp.sunCol = warm * (2.4f * dayF) + Vec3(0.12f, 0.17f, 0.30f) * (0.5f * (1.f - dayF));
    sp.ambCol = lerp3(Vec3(0.015f, 0.025f, 0.07f), Vec3(0.27f, 0.47f, 0.86f), dayF);
    float sunHeight = clampf(elev, 0.f, 1.f);
    Vec3 dayScatter = Vec3(0.04f, 0.52f, 0.60f) * (0.55f + 0.45f * sunHeight);
    sp.scatter = lerp3(Vec3(0.002f, 0.010f, 0.030f), dayScatter, dayF);
    sp.sigma = Vec3(0.30f, 0.070f, 0.045f);   // 1/m per channel: red dies fast, blue survives
    sp.skyZen = lerp3(Vec3(0.006f, 0.010f, 0.030f), Vec3(0.24f, 0.55f, 1.10f), dayF);
    Vec3 hor = lerp3(Vec3(0.010f, 0.015f, 0.040f), Vec3(0.85f, 1.00f, 1.20f), dayF);
    float sunset = (1.f - smoothstepf(0.05f, 0.40f, elev)) * dayF;
    sp.skyHor = lerp3(hor, Vec3(1.2f, 0.55f, 0.30f), sunset * 0.7f);
    sp.exposure = lerpf(1.9f, 1.0f, dayF);
}

}  // namespace

Engine& engine() {
    static Engine e;
    return e;
}

void Engine::init(const std::string& filesDir) {
    logInit(filesDir.c_str());
    logf("BlueDrift engine init (M1 + M3 build)");
    generateTextures();
    if (!started_) {
        float sx = 0.f, sz = 0.f;
        findStartPoint(sx, sz);
        float h = terrainHeight(sx, sz);
        pos_ = Vec3(sx, std::fmin(h + 7.f, -4.f), sz);
        prevPos_ = pos_;
        started_ = true;
        logf("start pos y=%.1f (seabed %.1f)", pos_.y, h);
    }
}

void Engine::setWindow(ANativeWindow* w) {
    ANativeWindow* old = window_.exchange(w);
    if (old && old != w) ANativeWindow_release(old);
}

bool Engine::createEgl() {
    ANativeWindow* win = window_.load();
    if (!win) {
        logf("createEgl: no window");
        return false;
    }
    dpy_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy_ == EGL_NO_DISPLAY) {
        logf("eglGetDisplay failed");
        return false;
    }
    EGLint maj = 0, min = 0;
    if (!eglInitialize(dpy_, &maj, &min)) {
        logf("eglInitialize failed 0x%X", eglGetError());
        return false;
    }
    logf("EGL %d.%d", maj, min);
    const EGLint attr[] = {EGL_RENDERABLE_TYPE, 0x0040 /* EGL_OPENGL_ES3_BIT */,
                           EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                           EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                           EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0,
                           EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(dpy_, attr, &cfg_, 1, &n) || n < 1) {
        logf("eglChooseConfig found no ES3 config (0x%X)", eglGetError());
        return false;
    }
    EGLint visual = 0;
    eglGetConfigAttrib(dpy_, cfg_, EGL_NATIVE_VISUAL_ID, &visual);
    ANativeWindow_setBuffersGeometry(win, 0, 0, visual);
    surf_ = eglCreateWindowSurface(dpy_, cfg_, win, nullptr);
    if (surf_ == EGL_NO_SURFACE) {
        logf("eglCreateWindowSurface failed 0x%X", eglGetError());
        return false;
    }
    const EGLint ctxAttr[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    ctx_ = eglCreateContext(dpy_, cfg_, EGL_NO_CONTEXT, ctxAttr);
    if (ctx_ == EGL_NO_CONTEXT) {
        logf("eglCreateContext (ES 3.0) failed 0x%X", eglGetError());
        return false;
    }
    if (!eglMakeCurrent(dpy_, surf_, surf_, ctx_)) {
        logf("eglMakeCurrent failed 0x%X", eglGetError());
        return false;
    }
    eglSwapInterval(dpy_, 1);
    EGLint w = 0, h = 0;
    eglQuerySurface(dpy_, surf_, EGL_WIDTH, &w);
    eglQuerySurface(dpy_, surf_, EGL_HEIGHT, &h);
    outW_ = w;
    outH_ = h;
    eglReady_ = true;
    return true;
}

void Engine::destroyEgl() {
    if (dpy_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(dpy_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (ctx_ != EGL_NO_CONTEXT) eglDestroyContext(dpy_, ctx_);
        if (surf_ != EGL_NO_SURFACE) eglDestroySurface(dpy_, surf_);
    }
    ctx_ = EGL_NO_CONTEXT;
    surf_ = EGL_NO_SURFACE;
    eglReady_ = false;
}

void Engine::createGl() {
    const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    const char* ren = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* ven = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    logf("GL_VERSION  %s", ver ? ver : "?");
    logf("GL_RENDERER %s", ren ? ren : "?");
    logf("GL_VENDOR   %s", ven ? ven : "?");
    GLint maxTex = 0, maxVtx = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &maxVtx);
    logf("max texture %d, vertex texture units %d, surface %dx%d", maxTex, maxVtx, outW_, outH_);
    safeMode_ = !renderer_.init(outW_, outH_);
    if (safeMode_) logf("SAFE MODE: rendering a red screen because the renderer failed to start");
}

void Engine::destroyGl() {
    if (eglReady_) renderer_.shutdown();
}

void Engine::surfaceChanged(int w, int h) {
    logf("surfaceChanged %dx%d", w, h);
    if (!window_.load()) {
        logf("surfaceChanged without a window, ignoring");
        return;
    }
    if (!eglReady_) {
        if (!createEgl()) {
            destroyEgl();
            return;
        }
        createGl();
        lastRenderNs_ = 0;
    } else {
        EGLint ew = 0, eh = 0;
        eglQuerySurface(dpy_, surf_, EGL_WIDTH, &ew);
        eglQuerySurface(dpy_, surf_, EGL_HEIGHT, &eh);
        if (ew != outW_ || eh != outH_) {
            outW_ = ew;
            outH_ = eh;
            if (!safeMode_) renderer_.resize(outW_, outH_);
            logf("resized to %dx%d", outW_, outH_);
        }
    }
}

void Engine::surfaceDestroyed() {
    logf("surfaceDestroyed");
    destroyGl();
    destroyEgl();
    ANativeWindow* old = window_.exchange(nullptr);
    if (old) ANativeWindow_release(old);
}

void Engine::setMove(float x, float y) {
    std::lock_guard<std::mutex> lk(inMu_);
    moveX_ = x;
    moveY_ = y;
}
void Engine::setVertical(float v) {
    std::lock_guard<std::mutex> lk(inMu_);
    vert_ = v;
}
void Engine::addLook(float dx, float dy) {
    std::lock_guard<std::mutex> lk(inMu_);
    lookDx_ += dx;
    lookDy_ += dy;
}
void Engine::setOption(int id, float value) {
    switch (id) {
        case 0: optFps_.store(value >= 45.f ? 60 : 30); logf("option: target fps %d", optFps_.load()); break;
        case 1: optRes_.store(clampf(value, 0.4f, 1.0f)); logf("option: resolution scale %.2f", optRes_.load()); break;
        case 2: optTod_.store(static_cast<int>(value)); logf("option: time-of-day mode %d", optTod_.load()); break;
        default: break;
    }
}

void Engine::stepSim(float h) {
    Vec3 fwd(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_));
    Vec3 right(std::cos(yaw_), 0.f, std::sin(yaw_));
    Vec3 target = (fwd * curMoveY_ + right * curMoveX_) * kSwimSpeed;
    target.y += curVert_ * kVertSpeed;
    float k = 1.f - std::exp(-h * 1.7f);          // inertial swimming: ~0.6 s response, natural drag
    vel_ = vel_ + (target - vel_) * k;
    prevPos_ = pos_;
    pos_ = pos_ + vel_ * h;
    float ground = terrainHeight(pos_.x, pos_.z) + 1.4f;
    if (pos_.y < ground) {
        pos_.y = ground;
        if (vel_.y < 0.f) vel_.y = 0.f;
    }
    if (pos_.y > -0.8f) {
        pos_.y = -0.8f;
        if (vel_.y > 0.f) vel_.y = 0.f;
    }
}

void Engine::update(double dt) {
    float mx, my, vt, ldx, ldy;
    {
        std::lock_guard<std::mutex> lk(inMu_);
        mx = moveX_; my = moveY_; vt = vert_; ldx = lookDx_; ldy = lookDy_;
        lookDx_ = 0.f;
        lookDy_ = 0.f;
    }
    curMoveX_ = mx; curMoveY_ = my; curVert_ = vt;
    yawTarget_ += ldx * kLookSens;
    pitchTarget_ = clampf(pitchTarget_ - ldy * kLookSens, -1.35f, 1.35f);
    float k = 1.f - std::exp(-static_cast<float>(dt) * 22.f);
    yaw_ += (yawTarget_ - yaw_) * k;
    pitch_ += (pitchTarget_ - pitch_) * k;

    static const float rate[3] = {0.f, 1.f / 900.f, 1.f / 60.f};   // day length: paused / 15 min / 1 min
    int mode = optTod_.load();
    if (mode < 0 || mode > 2) mode = 0;
    tod_ += static_cast<float>(dt) * rate[mode];
    tod_ -= std::floor(tod_);

    simTime_ += dt;
    acc_ += static_cast<float>(dt);
    int steps = 0;
    while (acc_ >= kStep && steps < 5) {
        stepSim(kStep);
        acc_ -= kStep;
        ++steps;
    }
    if (steps == 5) acc_ = 0.f;   // adaptive time scale: drop the backlog instead of spiralling
}

void Engine::buildScene(SceneParams& sp, float alpha) {
    Vec3 p = lerp3(prevPos_, pos_, alpha);
    float t = static_cast<float>(simTime_);
    Vec3 eye(p.x, p.y + std::sin(t * 0.9f) * 0.05f, p.z);   // gentle bobbing
    if (eye.y > -0.45f) eye.y = -0.45f;
    Vec3 fwd(std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_));
    Vec3 right(std::cos(yaw_), 0.f, std::sin(yaw_));
    float roll = std::sin(t * 0.55f) * 0.012f;
    Vec3 up = normalize(Vec3(0.f, 1.f, 0.f) * std::cos(roll) + right * std::sin(roll));
    float speed = length(vel_);
    float depth = -eye.y;
    // Depth-aware FOV: widens a little with speed, narrows slightly in the deep for a calmer, telephoto feel.
    float fovDeg = 68.f + 5.f * clampf(speed / 5.f, 0.f, 1.f) - 4.f * clampf(depth / 60.f, 0.f, 1.f);
    float aspect = outH_ > 0 ? static_cast<float>(outW_) / static_cast<float>(outH_) : 1.78f;
    Mat4 proj = perspective(fovDeg * kPi / 180.f, aspect, 0.15f, 420.f);
    Mat4 view = lookAt(eye, fwd, up);
    sp.vp = mul(proj, view);
    sp.cam = eye;
    sp.time = static_cast<float>(std::fmod(simTime_, 3600.0));
    sp.gridX = std::floor(eye.x / 3.0f) * 3.0f;
    sp.gridZ = std::floor(eye.z / 3.0f) * 3.0f;
    sp.camDepth = depth;
    sp.bloomStrength = 0.7f;
    sp.causticGain = 1.0f;
    sp.sharpen = 0.35f;
    computeAtmosphere(tod_, sp);
}

void Engine::recordStats(double cpuMs, double swapMs, int64_t ns) {
    accCpu_ += cpuMs;
    accSwap_ += swapMs;
    if (cpuMs > maxCpu_) maxCpu_ = cpuMs;
    ++accFrames_;
    if (statsStartNs_ == 0) statsStartNs_ = ns;
    int64_t span = ns - statsStartNs_;
    if (span >= 500000000LL) {
        std::lock_guard<std::mutex> lk(statsMu_);
        fps_ = accFrames_ * 1e9 / static_cast<double>(span);
        cpuAvg_ = accCpu_ / accFrames_;
        swapAvg_ = accSwap_ / accFrames_;
        cpuMax_ = maxCpu_;
        sceneW_ = renderer_.sceneW();
        sceneH_ = renderer_.sceneH();
        draws_ = renderer_.drawCalls();
        tris_ = renderer_.triangles();
        shownPos_ = pos_;
        shownTod_ = tod_;
        accCpu_ = accSwap_ = maxCpu_ = 0;
        accFrames_ = 0;
        statsStartNs_ = ns;
    }
}

void Engine::frame(int64_t ns) {
    if (!eglReady_) return;
    const int fps = optFps_.load();
    const int64_t targetNs = static_cast<int64_t>(1.0e9 / static_cast<double>(fps));
    // Frame-rate lock: Choreographer fires every vsync (usually 60 Hz); render only when a full target interval has elapsed.
    if (lastRenderNs_ != 0 && (ns - lastRenderNs_) < (targetNs - 3000000LL)) return;
    double dt = lastRenderNs_ != 0 ? static_cast<double>(ns - lastRenderNs_) * 1e-9 : 0.0;
    lastRenderNs_ = ns;
    if (dt > 0.1) dt = 0.1;   // adaptive time scale: a long stall slows the world instead of teleporting it

    double t0 = nowMs();
    if (safeMode_) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, outW_, outH_);
        glClearColor(0.45f, 0.02f, 0.02f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
    } else {
        update(dt);
        SceneParams sp;
        buildScene(sp, acc_ / kStep);
        renderer_.render(sp, optRes_.load());
    }
    double t1 = nowMs();
    if (!eglSwapBuffers(dpy_, surf_)) {
        EGLint err = eglGetError();
        logf("eglSwapBuffers failed 0x%X", static_cast<unsigned>(err));
        if (err == EGL_CONTEXT_LOST || err == EGL_BAD_CONTEXT || err == EGL_BAD_SURFACE || err == EGL_BAD_NATIVE_WINDOW) {
            if (recreateTries_ < 3 && window_.load()) {
                ++recreateTries_;
                logf("recreating EGL/GL (attempt %d)", recreateTries_);
                destroyGl();
                destroyEgl();
                if (createEgl()) createGl();
            } else {
                logf("giving up on recreating the context");
                eglReady_ = false;
            }
        }
        return;
    }
    double t2 = nowMs();
    if (!started_) return;
    recordStats(t1 - t0, t2 - t1, ns);
}

std::string Engine::debugText() {
    char head[512];
    {
        std::lock_guard<std::mutex> lk(statsMu_);
        std::snprintf(head, sizeof(head),
                      "FPS %.1f (target %d)  cpu %.1f ms (max %.1f)  swap %.1f ms\n"
                      "out %dx%d  scene %dx%d  draws %d  tris %dk\n"
                      "depth %.1f m  pos %.0f,%.0f  time-of-day %.2f\n",
                      fps_, optFps_.load(), cpuAvg_, cpuMax_, swapAvg_, outW_, outH_, sceneW_, sceneH_, draws_,
                      tris_ / 1000, -shownPos_.y, shownPos_.x, shownPos_.z, shownTod_);
    }
    return std::string(head) + logTail(14);
}

}  // namespace bd
