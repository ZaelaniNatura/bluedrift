#include "gl_util.h"

#include <cstdio>
#include <vector>

#include "dlog.h"

namespace bd {

const char* const kUniformNames[U_COUNT] = {
    "uVP", "uCamPos", "uTime", "uSunAir", "uSunWater", "uSunCol", "uAmbCol", "uScatter", "uSigma",
    "uSkyZen", "uSkyHor", "uGrid", "uHeightTex", "uDetailTex", "uCausticTex", "uCausticParams",
    "uSceneTex", "uBloomTex", "uTexel", "uBlurDir", "uPost", "uRes"};

void Program::destroy() {
    if (id) glDeleteProgram(id);
    id = 0;
    for (int i = 0; i < U_COUNT; ++i) loc[i] = -1;
}

static void printInfoLog(GLuint obj, bool isProgram, const char* what) {
    GLint len = 0;
    if (isProgram) glGetProgramiv(obj, GL_INFO_LOG_LENGTH, &len);
    else glGetShaderiv(obj, GL_INFO_LOG_LENGTH, &len);
    if (len > 1) {
        std::vector<char> buf(static_cast<size_t>(len) + 1, 0);
        GLsizei n = 0;
        if (isProgram) glGetProgramInfoLog(obj, len, &n, buf.data());
        else glGetShaderInfoLog(obj, len, &n, buf.data());
        logf("%s info log:\n%s", what, buf.data());
    }
}

static GLuint compile(GLenum type, const char* src, const char* name) {
    GLuint s = glCreateShader(type);
    if (!s) {
        logf("glCreateShader failed for %s", name);
        return 0;
    }
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    printInfoLog(s, false, name);
    if (!ok) {
        logf("SHADER COMPILE FAILED: %s", name);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

bool buildProgram(Program& p, const char* name, const char* vsSrc, const char* fsSrc) {
    p.destroy();
    char tag[96];
    std::snprintf(tag, sizeof(tag), "%s.vert", name);
    GLuint vs = compile(GL_VERTEX_SHADER, vsSrc, tag);
    std::snprintf(tag, sizeof(tag), "%s.frag", name);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc, tag);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    printInfoLog(prog, true, name);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        logf("PROGRAM LINK FAILED: %s", name);
        glDeleteProgram(prog);
        return false;
    }
    p.id = prog;
    for (int i = 0; i < U_COUNT; ++i) p.loc[i] = glGetUniformLocation(prog, kUniformNames[i]);
    logf("program %s OK", name);
    return true;
}

bool glCheck(const char* where) {
    bool any = false;
    for (int i = 0; i < 8; ++i) {
        GLenum e = glGetError();
        if (e == GL_NO_ERROR) break;
        logf("GL ERROR 0x%04X at %s", static_cast<unsigned>(e), where);
        any = true;
    }
    return any;
}

}  // namespace bd
