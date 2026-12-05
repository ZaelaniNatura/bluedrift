// gl_util.h - shader/program helpers with cached uniform locations (no string lookups in the frame loop).
#pragma once
#include <GLES3/gl3.h>

namespace bd {

enum UniformId {
    U_VP = 0,
    U_CAMPOS,
    U_TIME,
    U_SUN_AIR,
    U_SUN_WATER,
    U_SUN_COL,
    U_AMB_COL,
    U_SCATTER,
    U_SIGMA,
    U_SKY_ZEN,
    U_SKY_HOR,
    U_GRID,
    U_HEIGHTTEX,
    U_DETAILTEX,
    U_CAUSTICTEX,
    U_CAUSTIC_PARAMS,
    U_SCENETEX,
    U_BLOOMTEX,
    U_TEXEL,
    U_BLURDIR,
    U_POST,
    U_RES,
    U_COUNT
};

extern const char* const kUniformNames[U_COUNT];

struct Program {
    GLuint id = 0;
    GLint loc[U_COUNT];
    Program() {
        for (int i = 0; i < U_COUNT; ++i) loc[i] = -1;
    }
    void destroy();
};

// Returns false (and logs the full driver log) on failure. Never throws.
bool buildProgram(Program& p, const char* name, const char* vsSrc, const char* fsSrc);

// Logs and returns true if a GL error was pending. Call only at init / debug points, not per draw.
bool glCheck(const char* where);

}  // namespace bd
