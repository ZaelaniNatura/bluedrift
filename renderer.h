// renderer.h - all GL resources and the per-frame draw sequence (scene -> bloom -> combined post).
#pragma once
#include "gl_util.h"
#include "mathx.h"

namespace bd {

struct SceneParams {
    Mat4 vp;
    Vec3 cam;
    float time = 0.f;                 // wrapped seconds for shader animation
    float gridX = 0.f, gridZ = 0.f;   // snapped terrain grid centre
    Vec3 sunAir, sunWater, sunCol, ambCol, scatter, sigma, skyZen, skyHor;
    float exposure = 1.0f;
    float bloomStrength = 0.6f;
    float camDepth = 0.f;
    float causticGain = 1.0f;
    float sharpen = 0.35f;
};

class Renderer {
public:
    bool init(int outW, int outH);   // false = some shader/FBO failed (see log); caller shows safe mode
    void shutdown();
    bool resize(int outW, int outH);
    void render(const SceneParams& sp, float resScale);
    int sceneW() const { return sceneW_; }
    int sceneH() const { return sceneH_; }
    int drawCalls() const { return drawCalls_; }
    int triangles() const { return triangles_; }

private:
    bool createTargets(int w, int h);
    void destroyTargets();
    bool createTextures();
    bool createMeshes();
    void setSceneUniforms(const Program& p, const SceneParams& sp);
    void fullscreen();

    Program terrain_, rock_, surface_, bright_, blur_, post_;
    GLuint heightTex_ = 0, detailTex_ = 0, causticTex_ = 0;
    GLuint gridVao_ = 0, gridVbo_ = 0, gridIbo_ = 0;
    GLuint rockVao_ = 0, rockVbo_ = 0, rockIbo_ = 0, rockInst_ = 0;
    GLuint emptyVao_ = 0;
    GLuint sceneTex_ = 0, sceneFbo_ = 0, sceneDepth_ = 0;
    GLuint bloomTex_[2] = {0, 0}, bloomFbo_[2] = {0, 0};
    int outW_ = 0, outH_ = 0, sceneW_ = 0, sceneH_ = 0, bloomW_ = 0, bloomH_ = 0;
    int gridIndexCount_ = 0, rockIndexCount_ = 0, rockCount_ = 0;
    int drawCalls_ = 0, triangles_ = 0;
    bool ready_ = false;
};

}  // namespace bd
