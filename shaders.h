// shaders.h - GLSL ES 3.00 sources, assembled at runtime from shared chunks.
#pragma once
#include <string>

namespace bd {
struct ShaderSet {
    std::string terrainVS, terrainFS;
    std::string rockVS, rockFS;
    std::string surfaceVS, surfaceFS;
    std::string fullscreenVS, brightFS, blurFS, postFS;
};
ShaderSet buildShaderSources();
}  // namespace bd
