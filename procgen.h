// procgen.h - CPU-side procedural data: noise textures, terrain height (mirrors the GLSL), rock instances, sphere mesh.
#pragma once
#include <cstdint>
#include <vector>

namespace bd {

constexpr int kHeightTexSize = 256;   // RGBA16F, 4 value-noise lattices (4/8/16/32 cells) per texture period
constexpr int kDetailTexSize = 256;   // RGBA8 + mips, lattices 8/16/32/64
constexpr int kCausticTexSize = 128;  // RGBA8 + mips, Worley edge pattern, RGB = chromatic split

struct ProcTextures {
    std::vector<float> heightF;        // kHeightTexSize^2 * 4 (CPU copy used for collision)
    std::vector<uint16_t> height16;    // same data as half floats for upload
    std::vector<uint8_t> detail8;      // kDetailTexSize^2 * 4
    std::vector<uint8_t> caustic8;     // kCausticTexSize^2 * 4
    bool ready = false;
};

// Generates once (idempotent). Takes a few tens of ms.
void generateTextures();
const ProcTextures& textures();

// Seabed height in metres at world (x, z). MUST stay identical to terrainH() in shaders.cpp.
float terrainHeight(float x, float z);

struct RockInstance {
    float x, y, z, scale;      // aI0
    float seed, squash, yaw, pad;  // aI1
};
std::vector<RockInstance> generateRocks(int count, float cx, float cz);

// Finds the closest point to the origin whose seabed lies at -14..-26 m (a nice shallow start). Deterministic.
void findStartPoint(float& x, float& z);

// Unit sphere: interleaved xyz floats, ushort indices.
void buildSphere(int rings, int sectors, std::vector<float>& verts, std::vector<uint16_t>& idx);

}  // namespace bd
