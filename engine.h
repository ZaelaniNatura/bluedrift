// engine.h - EGL context, frame pacing, fixed-timestep simulation, camera, atmosphere, debug stats.
#pragma once
#include <EGL/egl.h>
#include <android/native_window.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

#include "mathx.h"
#include "renderer.h"

namespace bd {

class Engine {
public:
    void init(const std::string& filesDir);
    void setWindow(ANativeWindow* w);        // any thread; called from surfaceCreated
    void surfaceChanged(int w, int h);       // render thread
    void surfaceDestroyed();                 // render thread, blocks the UI thread until done
    void frame(int64_t frameTimeNs);         // render thread, once per Choreographer vsync

    void setMove(float x, float y);
    void setVertical(float v);
    void addLook(float dx, float dy);
    void setOption(int id, float value);     // 0 = target fps, 1 = resolution scale, 2 = time-of-day mode
    std::string debugText();

private:
    bool createEgl();
    void destroyEgl();
    void createGl();
    void destroyGl();
    void update(double dt);
    void stepSim(float h);
    void buildScene(SceneParams& sp, float alpha);
    void recordStats(double cpuMs, double swapMs, int64_t ns);

    // --- EGL / GL
    std::atomic<ANativeWindow*> window_{nullptr};
    EGLDisplay dpy_ = EGL_NO_DISPLAY;
    EGLSurface surf_ = EGL_NO_SURFACE;
    EGLContext ctx_ = EGL_NO_CONTEXT;
    EGLConfig cfg_ = nullptr;
    bool eglReady_ = false;
    bool safeMode_ = false;
    int outW_ = 0, outH_ = 0;
    int recreateTries_ = 0;
    Renderer renderer_;

    // --- options (written by UI thread, read by render thread)
    std::atomic<int> optFps_{30};
    std::atomic<float> optRes_{0.75f};
    std::atomic<int> optTod_{0};

    // --- input
    std::mutex inMu_;
    float moveX_ = 0.f, moveY_ = 0.f, vert_ = 0.f, lookDx_ = 0.f, lookDy_ = 0.f;

    // --- timing
    int64_t lastRenderNs_ = 0;
    float acc_ = 0.f;
    double simTime_ = 0.0;

    // --- simulation state (fixed 60 Hz step, interpolated for rendering)
    Vec3 pos_, prevPos_, vel_;
    float yaw_ = 0.f, pitch_ = 0.f, yawTarget_ = 0.f, pitchTarget_ = 0.f;
    float curMoveX_ = 0.f, curMoveY_ = 0.f, curVert_ = 0.f;
    float tod_ = 0.40f;
    bool started_ = false;

    // --- stats (render thread writes, UI thread reads under statsMu_)
    std::mutex statsMu_;
    double accCpu_ = 0, accSwap_ = 0, maxCpu_ = 0;
    int accFrames_ = 0;
    int64_t statsStartNs_ = 0;
    double fps_ = 0, cpuAvg_ = 0, cpuMax_ = 0, swapAvg_ = 0;
    int sceneW_ = 0, sceneH_ = 0, draws_ = 0, tris_ = 0;
    Vec3 shownPos_;
    float shownTod_ = 0.f;
};

Engine& engine();

}  // namespace bd
