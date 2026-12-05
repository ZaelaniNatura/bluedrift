#include "procgen.h"

#include <cmath>
#include <cstring>

#include "dlog.h"
#include "mathx.h"

namespace bd {
namespace {

ProcTextures g_tex;

uint32_t hash2(uint32_t x, uint32_t y, uint32_t s) {
    uint32_t h = x * 374761393u + y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return h;
}
float rnd01(uint32_t h) { return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f; }

float quintic(float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

// Tileable value noise. (u,v) in lattice units [0,n).
float valueNoise(float u, float v, int n, uint32_t seed) {
    int i = static_cast<int>(std::floor(u));
    int j = static_cast<int>(std::floor(v));
    float fx = quintic(u - static_cast<float>(i));
    float fy = quintic(v - static_cast<float>(j));
    int i0 = i % n, j0 = j % n, i1 = (i + 1) % n, j1 = (j + 1) % n;
    float a = rnd01(hash2(static_cast<uint32_t>(i0), static_cast<uint32_t>(j0), seed));
    float b = rnd01(hash2(static_cast<uint32_t>(i1), static_cast<uint32_t>(j0), seed));
    float c = rnd01(hash2(static_cast<uint32_t>(i0), static_cast<uint32_t>(j1), seed));
    float d = rnd01(hash2(static_cast<uint32_t>(i1), static_cast<uint32_t>(j1), seed));
    float x0 = a + (b - a) * fx;
    float x1 = c + (d - c) * fx;
    return x0 + (x1 - x0) * fy;
}

uint16_t floatToHalf(float f) {
    uint32_t x;
    std::memcpy(&x, &f, 4);
    uint32_t sign = (x >> 16) & 0x8000u;
    int32_t e = static_cast<int32_t>((x >> 23) & 0xFF) - 127 + 15;
    uint32_t mant = x & 0x7FFFFFu;
    if (e <= 0) {
        if (e < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        uint32_t shift = static_cast<uint32_t>(14 - e);
        uint32_t h = mant >> shift;
        if ((mant >> (shift - 1)) & 1u) h++;
        return static_cast<uint16_t>(sign | h);
    }
    if (e >= 31) return static_cast<uint16_t>(sign | 0x7C00u);
    uint32_t h = sign | (static_cast<uint32_t>(e) << 10) | (mant >> 13);
    if (mant & 0x1000u) h++;
    return static_cast<uint16_t>(h);
}

// Bilinear wrap sample of the CPU height texture; same convention as GL_LINEAR + GL_REPEAT.
void sampleH(float px, float pz, float scale, float out[4]) {
    const int N = kHeightTexSize;
    float fx = px * scale * static_cast<float>(N) - 0.5f;
    float fz = pz * scale * static_cast<float>(N) - 0.5f;
    float x0 = std::floor(fx), z0 = std::floor(fz);
    float tx = fx - x0, tz = fz - z0;
    int ix = static_cast<int>(x0) & (N - 1), iz = static_cast<int>(z0) & (N - 1);
    int ix1 = (ix + 1) & (N - 1), iz1 = (iz + 1) & (N - 1);
    const float* d = g_tex.heightF.data();
    for (int c = 0; c < 4; ++c) {
        float a = d[(iz * N + ix) * 4 + c];
        float b = d[(iz * N + ix1) * 4 + c];
        float cc = d[(iz1 * N + ix) * 4 + c];
        float dd = d[(iz1 * N + ix1) * 4 + c];
        float t0 = a + (b - a) * tx;
        float t1 = cc + (dd - cc) * tx;
        out[c] = t0 + (t1 - t0) * tz;
    }
}

// Worley F2-F1 edge pattern, tileable. Bright near cell borders.
float worleyEdge(float px, float py, int cells, uint32_t seed) {
    float u = px * static_cast<float>(cells);
    float v = py * static_cast<float>(cells);
    int ci = static_cast<int>(std::floor(u));
    int cj = static_cast<int>(std::floor(v));
    float f1 = 9.f, f2 = 9.f;
    for (int dj = -1; dj <= 1; ++dj) {
        for (int di = -1; di <= 1; ++di) {
            int ni = ci + di, nj = cj + dj;
            int wi = ((ni % cells) + cells) % cells;
            int wj = ((nj % cells) + cells) % cells;
            float jx = rnd01(hash2(static_cast<uint32_t>(wi), static_cast<uint32_t>(wj), seed));
            float jy = rnd01(hash2(static_cast<uint32_t>(wi), static_cast<uint32_t>(wj), seed + 77u));
            float dx = static_cast<float>(ni) + jx - u;
            float dy = static_cast<float>(nj) + jy - v;
            float d = std::sqrt(dx * dx + dy * dy);
            if (d < f1) { f2 = f1; f1 = d; }
            else if (d < f2) { f2 = d; }
        }
    }
    float t = 1.f - clampf((f2 - f1) / 0.32f, 0.f, 1.f);
    return t * std::sqrt(t);  // t^1.5
}

}  // namespace

void generateTextures() {
    if (g_tex.ready) return;
    const int HN = kHeightTexSize;
    g_tex.heightF.assign(static_cast<size_t>(HN) * HN * 4, 0.f);
    g_tex.height16.assign(static_cast<size_t>(HN) * HN * 4, 0);
    const int hCells[4] = {4, 8, 16, 32};
    for (int y = 0; y < HN; ++y) {
        for (int x = 0; x < HN; ++x) {
            for (int c = 0; c < 4; ++c) {
                float u = (static_cast<float>(x) + 0.5f) * static_cast<float>(hCells[c]) / static_cast<float>(HN);
                float v = (static_cast<float>(y) + 0.5f) * static_cast<float>(hCells[c]) / static_cast<float>(HN);
                float val = valueNoise(u, v, hCells[c], 1000u + static_cast<uint32_t>(c) * 17u);
                size_t i = (static_cast<size_t>(y) * HN + x) * 4 + c;
                g_tex.heightF[i] = val;
                g_tex.height16[i] = floatToHalf(val);
            }
        }
    }

    const int DN = kDetailTexSize;
    g_tex.detail8.assign(static_cast<size_t>(DN) * DN * 4, 255);
    const int dCells[4] = {8, 16, 32, 64};
    for (int y = 0; y < DN; ++y) {
        for (int x = 0; x < DN; ++x) {
            for (int c = 0; c < 4; ++c) {
                float u = (static_cast<float>(x) + 0.5f) * static_cast<float>(dCells[c]) / static_cast<float>(DN);
                float v = (static_cast<float>(y) + 0.5f) * static_cast<float>(dCells[c]) / static_cast<float>(DN);
                float val = valueNoise(u, v, dCells[c], 5000u + static_cast<uint32_t>(c) * 31u);
                g_tex.detail8[(static_cast<size_t>(y) * DN + x) * 4 + c] =
                    static_cast<uint8_t>(clampf(val, 0.f, 1.f) * 255.f + 0.5f);
            }
        }
    }

    const int CN = kCausticTexSize;
    g_tex.caustic8.assign(static_cast<size_t>(CN) * CN * 4, 255);
    const float shift = 1.3f / static_cast<float>(CN);  // chromatic split: R/G/B sampled at slightly shifted positions
    for (int y = 0; y < CN; ++y) {
        for (int x = 0; x < CN; ++x) {
            float px = (static_cast<float>(x) + 0.5f) / static_cast<float>(CN);
            float py = (static_cast<float>(y) + 0.5f) / static_cast<float>(CN);
            for (int c = 0; c < 3; ++c) {
                float off = static_cast<float>(c - 1) * shift;
                float val = worleyEdge(px + off, py + off * 0.6f, 8, 9100u);
                g_tex.caustic8[(static_cast<size_t>(y) * CN + x) * 4 + c] =
                    static_cast<uint8_t>(clampf(val, 0.f, 1.f) * 255.f + 0.5f);
            }
        }
    }
    g_tex.ready = true;
    logf("procedural textures generated (height %d, detail %d, caustic %d)", HN, DN, CN);
}

const ProcTextures& textures() { return g_tex; }

float terrainHeight(float x, float z) {
    if (!g_tex.ready) return -30.f;
    float wx[4], wz[4], a[4], b[4], c[4];
    sampleH(x, z, 0.0009765625f, wx);
    sampleH(x + 137.f, z - 71.f, 0.0009765625f, wz);
    float qx = x + (wx[2] - 0.5f) * 140.f;
    float qz = z + (wz[2] - 0.5f) * 140.f;
    sampleH(qx, qz, 0.00048828125f, a);
    sampleH(qx + 311.f, qz + 53.f, 0.001953125f, b);
    sampleH(qx - 57.f, qz - 29.f, 0.0078125f, c);
    float ridge = 1.f - std::fabs(a[1] * 2.f - 1.f);
    float h = -34.f + (a[0] - 0.5f) * 60.f + (a[1] - 0.5f) * 28.f + ridge * ridge * 16.f +
              (b[0] - 0.5f) * 10.f + (b[1] - 0.5f) * 4.4f + (b[2] - 0.5f) * 1.8f +
              (c[0] - 0.5f) * 1.4f + (c[1] - 0.5f) * 0.6f;
    float t = h + 14.f;
    if (t > 0.f) h = -14.f + 9.f * std::tanh(t / 9.f);
    return h;
}

std::vector<RockInstance> generateRocks(int count, float cx, float cz) {
    std::vector<RockInstance> out;
    out.reserve(static_cast<size_t>(count));
    uint32_t s = 12345u;
    auto next = [&s]() {
        s = s * 1664525u + 1013904223u;
        return static_cast<float>((s >> 8) & 0xFFFFFFu) / 16777216.0f;
    };
    for (int i = 0; i < count; ++i) {
        RockInstance r;
        float ang = next() * 6.2831853f;
        float rad = 12.f + std::sqrt(next()) * 220.f;
        r.x = cx + std::cos(ang) * rad;
        r.z = cz + std::sin(ang) * rad;
        float big = next();
        r.scale = big > 0.92f ? 7.f + next() * 8.f : 1.2f + next() * 3.8f;
        r.y = terrainHeight(r.x, r.z) + r.scale * 0.18f;
        r.seed = next() * 50.f;
        r.squash = 0.55f + next() * 0.5f;
        r.yaw = next() * 6.2831853f;
        r.pad = 0.f;
        out.push_back(r);
    }
    return out;
}

void findStartPoint(float& x, float& z) {
    x = 0.f;
    z = 0.f;
    for (int ring = 0; ring <= 60; ++ring) {
        float r = static_cast<float>(ring) * 25.f;
        int samples = ring == 0 ? 1 : 24;
        for (int i = 0; i < samples; ++i) {
            float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(samples);
            float px = std::cos(a) * r, pz = std::sin(a) * r;
            float h = terrainHeight(px, pz);
            if (h > -26.f && h < -14.f) {
                x = px;
                z = pz;
                return;
            }
        }
    }
}

void buildSphere(int rings, int sectors, std::vector<float>& verts, std::vector<uint16_t>& idx) {
    verts.clear();
    idx.clear();
    for (int r = 0; r <= rings; ++r) {
        float phi = 3.14159265f * static_cast<float>(r) / static_cast<float>(rings);
        for (int s = 0; s <= sectors; ++s) {
            float th = 6.2831853f * static_cast<float>(s) / static_cast<float>(sectors);
            verts.push_back(std::sin(phi) * std::cos(th));
            verts.push_back(std::cos(phi));
            verts.push_back(std::sin(phi) * std::sin(th));
        }
    }
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < sectors; ++s) {
            uint16_t a = static_cast<uint16_t>(r * (sectors + 1) + s);
            uint16_t b = static_cast<uint16_t>(a + sectors + 1);
            idx.push_back(a); idx.push_back(b); idx.push_back(static_cast<uint16_t>(a + 1));
            idx.push_back(static_cast<uint16_t>(a + 1)); idx.push_back(b); idx.push_back(static_cast<uint16_t>(b + 1));
        }
    }
}

}  // namespace bd
