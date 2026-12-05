#include "renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "dlog.h"
#include "procgen.h"
#include "shaders.h"

namespace bd {
namespace {

constexpr int kGridCells = 128;       // 128 x 128 quads
constexpr float kGridCellSize = 3.0f; // metres (kept in sync with Engine's snapping)

inline void u1(const Program& p, UniformId id, float v) { if (p.loc[id] >= 0) glUniform1f(p.loc[id], v); }
inline void u2(const Program& p, UniformId id, float a, float b) { if (p.loc[id] >= 0) glUniform2f(p.loc[id], a, b); }
inline void u3(const Program& p, UniformId id, const Vec3& v) { if (p.loc[id] >= 0) glUniform3f(p.loc[id], v.x, v.y, v.z); }
inline void u4(const Program& p, UniformId id, float a, float b, float c, float d) { if (p.loc[id] >= 0) glUniform4f(p.loc[id], a, b, c, d); }
inline void u1i(const Program& p, UniformId id, int v) { if (p.loc[id] >= 0) glUniform1i(p.loc[id], v); }

void texParams(GLenum minF, GLenum magF, GLenum wrap) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(minF));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(magF));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrap));
}

}  // namespace

bool Renderer::init(int outW, int outH) {
    ready_ = false;
    generateTextures();
    ShaderSet s = buildShaderSources();
    bool ok = true;
    ok &= buildProgram(terrain_, "terrain", s.terrainVS.c_str(), s.terrainFS.c_str());
    ok &= buildProgram(rock_, "rock", s.rockVS.c_str(), s.rockFS.c_str());
    ok &= buildProgram(surface_, "surface", s.surfaceVS.c_str(), s.surfaceFS.c_str());
    ok &= buildProgram(bright_, "bright", s.fullscreenVS.c_str(), s.brightFS.c_str());
    ok &= buildProgram(blur_, "blur", s.fullscreenVS.c_str(), s.blurFS.c_str());
    ok &= buildProgram(post_, "post", s.fullscreenVS.c_str(), s.postFS.c_str());
    if (!ok) {
        logf("Renderer.init: shader build failed -> safe mode (red screen). Read the log above.");
        return false;
    }
    if (!createTextures()) return false;
    if (!createMeshes()) return false;
    if (!createTargets(outW, outH)) return false;

    // Texture unit layout: scene programs use 0 height, 1 detail, 2 caustic; post programs use 0 scene, 1 bloom.
    glUseProgram(terrain_.id);
    u1i(terrain_, U_HEIGHTTEX, 0);
    u1i(terrain_, U_DETAILTEX, 1);
    u1i(terrain_, U_CAUSTICTEX, 2);
    glUseProgram(rock_.id);
    u1i(rock_, U_CAUSTICTEX, 2);
    glUseProgram(bright_.id);
    u1i(bright_, U_SCENETEX, 0);
    glUseProgram(blur_.id);
    u1i(blur_, U_SCENETEX, 0);
    glUseProgram(post_.id);
    u1i(post_, U_SCENETEX, 0);
    u1i(post_, U_BLOOMTEX, 1);
    glUseProgram(0);
    if (glCheck("Renderer.init end")) logf("warning: GL errors during init (see above)");
    ready_ = true;
    logf("Renderer ready: out %dx%d, bloom %dx%d", outW_, outH_, bloomW_, bloomH_);
    return true;
}

bool Renderer::createTextures() {
    const ProcTextures& t = textures();
    glGenTextures(1, &heightTex_);
    glBindTexture(GL_TEXTURE_2D, heightTex_);
    texParams(GL_LINEAR, GL_LINEAR, GL_REPEAT);   // half-float linear filtering is core in ES 3.0; no mips on purpose
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, kHeightTexSize, kHeightTexSize, 0, GL_RGBA, GL_HALF_FLOAT, t.height16.data());
    if (glCheck("height tex")) { logf("RGBA16F height texture failed"); return false; }

    glGenTextures(1, &detailTex_);
    glBindTexture(GL_TEXTURE_2D, detailTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kDetailTexSize, kDetailTexSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, t.detail8.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    texParams(GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR, GL_REPEAT);

    glGenTextures(1, &causticTex_);
    glBindTexture(GL_TEXTURE_2D, causticTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kCausticTexSize, kCausticTexSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, t.caustic8.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    texParams(GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return !glCheck("textures");
}

bool Renderer::createMeshes() {
    // --- terrain grid: int16 (x,z) lattice coordinates in [-N/2, N/2]
    const int N = kGridCells;
    const int V = N + 1;
    std::vector<int16_t> verts(static_cast<size_t>(V) * V * 2);
    for (int j = 0; j < V; ++j) {
        for (int i = 0; i < V; ++i) {
            verts[(static_cast<size_t>(j) * V + i) * 2 + 0] = static_cast<int16_t>(i - N / 2);
            verts[(static_cast<size_t>(j) * V + i) * 2 + 1] = static_cast<int16_t>(j - N / 2);
        }
    }
    std::vector<uint16_t> idx;
    idx.reserve(static_cast<size_t>(N) * N * 6);
    for (int j = 0; j < N; ++j) {
        for (int i = 0; i < N; ++i) {
            uint16_t a = static_cast<uint16_t>(j * V + i);
            uint16_t b = static_cast<uint16_t>(a + 1);
            uint16_t c = static_cast<uint16_t>(a + V);
            uint16_t d = static_cast<uint16_t>(c + 1);
            idx.push_back(a); idx.push_back(c); idx.push_back(b);
            idx.push_back(b); idx.push_back(c); idx.push_back(d);
        }
    }
    gridIndexCount_ = static_cast<int>(idx.size());
    glGenVertexArrays(1, &gridVao_);
    glBindVertexArray(gridVao_);
    glGenBuffers(1, &gridVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, gridVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(int16_t)), verts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_SHORT, GL_FALSE, 2 * sizeof(int16_t), nullptr);
    glGenBuffers(1, &gridIbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gridIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(uint16_t)), idx.data(), GL_STATIC_DRAW);

    // --- rock sphere + instance buffer
    float startX = 0.f, startZ = 0.f;
    findStartPoint(startX, startZ);
    std::vector<float> sv;
    std::vector<uint16_t> si;
    buildSphere(12, 16, sv, si);
    rockIndexCount_ = static_cast<int>(si.size());
    std::vector<RockInstance> rocks = generateRocks(140, startX, startZ);
    rockCount_ = static_cast<int>(rocks.size());

    glGenVertexArrays(1, &rockVao_);
    glBindVertexArray(rockVao_);
    glGenBuffers(1, &rockVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, rockVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sv.size() * sizeof(float)), sv.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glGenBuffers(1, &rockInst_);
    glBindBuffer(GL_ARRAY_BUFFER, rockInst_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(rocks.size() * sizeof(RockInstance)), rocks.data(), GL_STATIC_DRAW);
    const GLsizei stride = static_cast<GLsizei>(sizeof(RockInstance));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(0));
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(16));
    glVertexAttribDivisor(2, 1);
    glGenBuffers(1, &rockIbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, rockIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(si.size() * sizeof(uint16_t)), si.data(), GL_STATIC_DRAW);

    glGenVertexArrays(1, &emptyVao_);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return !glCheck("meshes");
}

bool Renderer::createTargets(int w, int h) {
    outW_ = std::max(w, 64);
    outH_ = std::max(h, 64);
    bloomW_ = std::max(16, outW_ / 4);
    bloomH_ = std::max(16, outH_ / 4);

    glGenTextures(1, &sceneTex_);
    glGenRenderbuffers(1, &sceneDepth_);
    glGenFramebuffers(1, &sceneFbo_);

    struct Combo { GLenum ifmt, fmt, type, depthFmt; const char* name; };
    const Combo combos[3] = {
        {GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, GL_DEPTH_COMPONENT24, "RGB10_A2 + D24"},
        {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_DEPTH_COMPONENT24, "RGBA8 + D24"},
        {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_DEPTH_COMPONENT16, "RGBA8 + D16"}};
    bool ok = false;
    for (int i = 0; i < 3 && !ok; ++i) {
        glBindTexture(GL_TEXTURE_2D, sceneTex_);
        texParams(GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(combos[i].ifmt), outW_, outH_, 0, combos[i].fmt, combos[i].type, nullptr);
        glBindRenderbuffer(GL_RENDERBUFFER, sceneDepth_);
        glRenderbufferStorage(GL_RENDERBUFFER, combos[i].depthFmt, outW_, outH_);
        glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sceneTex_, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, sceneDepth_);
        GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (st == GL_FRAMEBUFFER_COMPLETE) {
            ok = true;
            logf("scene target: %s at %dx%d", combos[i].name, outW_, outH_);
        } else {
            logf("scene target %s incomplete (0x%04X), trying next", combos[i].name, static_cast<unsigned>(st));
            glGetError();
        }
    }
    if (!ok) {
        logf("FATAL: no usable scene framebuffer format");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return false;
    }
    glGenTextures(2, bloomTex_);
    glGenFramebuffers(2, bloomFbo_);
    for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, bloomTex_[i]);
        texParams(GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bloomW_, bloomH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTex_[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            logf("FATAL: bloom framebuffer %d incomplete", i);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    return !glCheck("targets");
}

void Renderer::destroyTargets() {
    if (sceneFbo_) glDeleteFramebuffers(1, &sceneFbo_);
    if (sceneTex_) glDeleteTextures(1, &sceneTex_);
    if (sceneDepth_) glDeleteRenderbuffers(1, &sceneDepth_);
    if (bloomFbo_[0]) glDeleteFramebuffers(2, bloomFbo_);
    if (bloomTex_[0]) glDeleteTextures(2, bloomTex_);
    sceneFbo_ = sceneTex_ = sceneDepth_ = 0;
    bloomFbo_[0] = bloomFbo_[1] = 0;
    bloomTex_[0] = bloomTex_[1] = 0;
}

bool Renderer::resize(int outW, int outH) {
    if (!ready_) return false;
    if (outW == outW_ && outH == outH_) return true;
    destroyTargets();
    bool ok = createTargets(outW, outH);
    if (!ok) ready_ = false;
    return ok;
}

void Renderer::shutdown() {
    destroyTargets();
    terrain_.destroy(); rock_.destroy(); surface_.destroy();
    bright_.destroy(); blur_.destroy(); post_.destroy();
    GLuint tex[3] = {heightTex_, detailTex_, causticTex_};
    glDeleteTextures(3, tex);
    heightTex_ = detailTex_ = causticTex_ = 0;
    GLuint bufs[5] = {gridVbo_, gridIbo_, rockVbo_, rockIbo_, rockInst_};
    glDeleteBuffers(5, bufs);
    gridVbo_ = gridIbo_ = rockVbo_ = rockIbo_ = rockInst_ = 0;
    GLuint vaos[3] = {gridVao_, rockVao_, emptyVao_};
    glDeleteVertexArrays(3, vaos);
    gridVao_ = rockVao_ = emptyVao_ = 0;
    ready_ = false;
}

void Renderer::setSceneUniforms(const Program& p, const SceneParams& sp) {
    if (p.loc[U_VP] >= 0) glUniformMatrix4fv(p.loc[U_VP], 1, GL_FALSE, sp.vp.m);
    u3(p, U_CAMPOS, sp.cam);
    u1(p, U_TIME, sp.time);
    u3(p, U_SUN_AIR, sp.sunAir);
    u3(p, U_SUN_WATER, sp.sunWater);
    u3(p, U_SUN_COL, sp.sunCol);
    u3(p, U_AMB_COL, sp.ambCol);
    u3(p, U_SCATTER, sp.scatter);
    u3(p, U_SIGMA, sp.sigma);
    u3(p, U_SKY_ZEN, sp.skyZen);
    u3(p, U_SKY_HOR, sp.skyHor);
    u4(p, U_CAUSTIC_PARAMS, sp.causticGain, 0.11f, 1.0f, 0.f);
}

void Renderer::fullscreen() {
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    ++drawCalls_;
}

void Renderer::render(const SceneParams& sp, float resScale) {
    if (!ready_) return;
    drawCalls_ = 0;
    triangles_ = 0;
    float sc = clampf(resScale, 0.4f, 1.0f);
    sceneW_ = std::min(outW_, std::max(64, static_cast<int>(static_cast<float>(outW_) * sc) & ~1));
    sceneH_ = std::min(outH_, std::max(64, static_cast<int>(static_cast<float>(outH_) * sc) & ~1));
    const float uvx = static_cast<float>(sceneW_) / static_cast<float>(outW_);
    const float uvy = static_cast<float>(sceneH_) / static_cast<float>(outH_);

    // ---------------- Pass 1: scene into the sub-rectangle of the scene target ----------------
    glBindFramebuffer(GL_FRAMEBUFFER, sceneFbo_);
    glViewport(0, 0, sceneW_, sceneH_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, sceneW_, sceneH_);
    {
        // Clear colour = horizontal in-scatter colour (matches applyWater at infinite distance).
        float cd = std::max(-sp.cam.y, 0.f);
        Vec3 att(std::exp(-sp.sigma.x * cd * 0.9f), std::exp(-sp.sigma.y * cd * 0.9f), std::exp(-sp.sigma.z * cd * 0.9f));
        Vec3 lw = sp.scatter * att * 0.82f;
        glClearColor(std::sqrt(lw.x * 0.5f), std::sqrt(lw.y * 0.5f), std::sqrt(lw.z * 0.5f), 1.f);
    }
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);   // TODO(M2): enable back-face culling once chunk winding is verified on device

    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, heightTex_);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, detailTex_);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, causticTex_);

    glUseProgram(terrain_.id);
    setSceneUniforms(terrain_, sp);
    u4(terrain_, U_GRID, sp.gridX, sp.gridZ, kGridCellSize, 0.f);
    glBindVertexArray(gridVao_);
    glDrawElements(GL_TRIANGLES, gridIndexCount_, GL_UNSIGNED_SHORT, nullptr);
    ++drawCalls_;
    triangles_ += gridIndexCount_ / 3;

    glUseProgram(rock_.id);
    setSceneUniforms(rock_, sp);
    glBindVertexArray(rockVao_);
    glDrawElementsInstanced(GL_TRIANGLES, rockIndexCount_, GL_UNSIGNED_SHORT, nullptr, rockCount_);
    ++drawCalls_;
    triangles_ += (rockIndexCount_ / 3) * rockCount_;

    glUseProgram(surface_.id);
    setSceneUniforms(surface_, sp);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    ++drawCalls_;
    triangles_ += 2;

    // Tile-based GPUs: tell the driver the depth buffer never needs to be written back to memory.
    const GLenum discard[1] = {GL_DEPTH_ATTACHMENT};
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, discard);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);

    // ---------------- Pass 2: bright-pass + 4x downsample, then separable blur at 1/4 res ----------------
    glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[0]);
    glViewport(0, 0, bloomW_, bloomH_);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, sceneTex_);
    glUseProgram(bright_.id);
    u4(bright_, U_TEXEL, 1.f / static_cast<float>(outW_), 1.f / static_cast<float>(outH_), uvx, uvy);
    fullscreen();

    glUseProgram(blur_.id);
    glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[1]);
    glBindTexture(GL_TEXTURE_2D, bloomTex_[0]);
    u2(blur_, U_BLURDIR, 1.f / static_cast<float>(bloomW_), 0.f);
    fullscreen();
    glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[0]);
    glBindTexture(GL_TEXTURE_2D, bloomTex_[1]);
    u2(blur_, U_BLURDIR, 0.f, 1.f / static_cast<float>(bloomH_));
    fullscreen();

    // ---------------- Pass 3: combined post to the window ----------------
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    const GLenum discardDefault[3] = {GL_COLOR, GL_DEPTH, GL_STENCIL};
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 3, discardDefault);
    glViewport(0, 0, outW_, outH_);
    glUseProgram(post_.id);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, sceneTex_);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloomTex_[0]);
    u4(post_, U_TEXEL, 1.f / static_cast<float>(outW_), 1.f / static_cast<float>(outH_), uvx, uvy);
    u4(post_, U_POST, (sc < 0.99f ? sp.sharpen : 0.f), sp.exposure, sp.bloomStrength, sp.camDepth);
    u4(post_, U_RES, static_cast<float>(outW_), static_cast<float>(outH_), sp.time, 0.f);
    fullscreen();

    // Leave no render target bound as a texture.
    glBindTexture(GL_TEXTURE_2D, 0);          // unit 1 (bloom)
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);          // unit 0 (scene)
}

}  // namespace bd
