// shaders.cpp - every shader trick is commented with its approximate cost.
// Cost legend: ALU = arithmetic ops per vertex/fragment, TEX = texture fetches, BW = framebuffer bandwidth.
#include "shaders.h"

namespace bd {
namespace {

const char* kHeader = R"GLSL(#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
)GLSL";

// ---------------------------------------------------------------------------------------------
// COMMON: water optics shared by every scene shader.
//  Trick 1: per-channel Beer-Lambert absorption. T = exp(-sigma * distance), sigma differs per
//           colour channel (red dies in a few metres, blue survives for dozens). ~6 ALU.
//  Trick 2: sun-tinted in-scatter instead of grey fog: fog colour = water body colour that
//           itself fades with the CAMERA depth, plus a forward-scatter lobe toward the sun.
//  Output encoding: scene is stored as sqrt(c*0.5) in RGB10_A2 (or RGBA8). Gives HDR headroom of 2.0
//           and ~4x more precision in the dark blues where 8-bit banding would otherwise show.
// ---------------------------------------------------------------------------------------------
const char* kCommon = R"GLSL(
uniform vec3 uCamPos;
uniform float uTime;
uniform vec3 uSunAir;     // unit vector toward sun/moon (in air)
uniform vec3 uSunWater;   // unit vector toward light after refraction (underwater)
uniform vec3 uSunCol;     // HDR light colour at the sea surface (already scaled by day factor)
uniform vec3 uAmbCol;     // sky ambient colour at the surface
uniform vec3 uScatter;    // water body radiance at depth 0
uniform vec3 uSigma;      // extinction per metre, per channel
uniform vec3 uSkyZen;
uniform vec3 uSkyHor;

vec3 sunAtDepth(float depth) {
    float path = depth / max(uSunWater.y, 0.25);
    return uSunCol * exp(-uSigma * path);
}

// Fog + absorption between the camera and world position P.
vec3 applyWater(vec3 col, vec3 P) {
    vec3 d = P - uCamPos;
    float dist = length(d);
    vec3 V = d / max(dist, 0.001);
    vec3 T = exp(-uSigma * dist);
    float camDepth = max(-uCamPos.y, 0.0);
    vec3 att = exp(-uSigma * camDepth * 0.9);
    vec3 Lw = uScatter * att * (0.82 + 0.28 * V.y);
    float ph = pow(max(dot(V, uSunWater), 0.0), 5.0);
    Lw += uSunCol * vec3(0.03, 0.06, 0.07) * ph * att;
    return col * T + Lw * (1.0 - T);
}

// Hemispheric ambient + wrapped sun diffuse, both attenuated by depth. ~25 ALU.
vec3 shadeWater(vec3 albedo, vec3 N, vec3 P, float sunMul) {
    float depth = max(-P.y, 0.0);
    float ndl = dot(N, uSunWater);
    float wrap = clamp((ndl + 0.35) / 1.35, 0.0, 1.0);
    vec3 amb = uAmbCol * exp(-uSigma * depth) * (0.45 + 0.55 * (N.y * 0.5 + 0.5));
    return albedo * (sunAtDepth(depth) * wrap * sunMul + amb);
}

vec4 encodeOut(vec3 c) { return vec4(sqrt(max(c, vec3(0.0)) * 0.5), 1.0); }
)GLSL";

// Caustic helper for shaders that evaluate per-fragment (rocks). Terrain uses per-vertex coords instead.
const char* kCausticFn = R"GLSL(
uniform sampler2D uCausticTex;
uniform vec4 uCausticParams;   // x gain, y uv scale, z scroll speed
vec3 causticsAt(vec3 P) {
    float t = -P.y / max(uSunWater.y, 0.05);
    vec2 s = P.xz + uSunWater.xz * t;
    vec2 a = s * uCausticParams.y + vec2(0.031, 0.017) * uTime * uCausticParams.z;
    vec2 b = s * uCausticParams.y * 1.37 + vec2(-0.023, 0.029) * uTime * uCausticParams.z + vec2(0.37, 0.11);
    vec3 c = (texture(uCausticTex, a).rgb + texture(uCausticTex, b).rgb) * 0.5;
    return c * c * 2.4;
}
)GLSL";

// ---------------------------------------------------------------------------------------------
// TERRAIN (placeholder for M2 chunks): camera-snapped grid, height computed in the vertex shader
// from a 256x256 RGBA16F noise texture (3 fetches = ~12 octaves, because each texel holds 4 lattices).
// The CPU evaluates the identical function (procgen.cpp) for collision.
// Cost per vertex: 3 height evals x 5 fetches (2 warp + 3 fbm) = 15 TEX, ~120 ALU. 16.6k vertices.
// ---------------------------------------------------------------------------------------------
const char* kTerrainVS = R"GLSL(
uniform mat4 uVP;
uniform vec4 uGrid;            // xy = snapped grid centre (world xz), z = cell size
uniform sampler2D uHeightTex;
uniform vec4 uCausticParams;
layout(location = 0) in vec2 aXZ;
out vec3 vPos;
out vec3 vNormal;
out vec2 vCa1;
out vec2 vCa2;

vec4 nz(vec2 p, float s) { return textureLod(uHeightTex, p * s, 0.0); }

float terrainH(vec2 p) {
    vec2 w = vec2(nz(p, 0.0009765625).b, nz(p + vec2(137.0, -71.0), 0.0009765625).b) - 0.5;
    vec2 q = p + w * 140.0;                       // domain warp
    vec4 a = nz(q, 0.00048828125);                // 512 / 256 / 128 / 64 m features
    vec4 b = nz(q + vec2(311.0, 53.0), 0.001953125);   // 128 / 64 / 32 / 16 m
    vec4 c = nz(q - vec2(57.0, 29.0), 0.0078125);      // 32 / 16 / 8 / 4 m
    float ridge = 1.0 - abs(a.g * 2.0 - 1.0);     // ridged noise
    float h = -34.0 + (a.r - 0.5) * 60.0 + (a.g - 0.5) * 28.0 + ridge * ridge * 16.0
            + (b.r - 0.5) * 10.0 + (b.g - 0.5) * 4.4 + (b.b - 0.5) * 1.8
            + (c.r - 0.5) * 1.4 + (c.g - 0.5) * 0.6;
    float t = h + 14.0;
    if (t > 0.0) h = -14.0 + 9.0 * tanh(t / 9.0); // soft ceiling so banks never reach the surface
    return h;
}

void main() {
    vec2 p = uGrid.xy + aXZ * uGrid.z;
    float h = terrainH(p);
    float e = uGrid.z * 0.5;
    float hx = terrainH(p + vec2(e, 0.0));
    float hz = terrainH(p + vec2(0.0, e));
    vNormal = normalize(vec3(-(hx - h) / e, 1.0, -(hz - h) / e));
    vec3 P = vec3(p.x, h, p.y);
    vPos = P;
    // Trick 2: caustics projected along the refracted sun direction onto the surface plane.
    // Coordinates are linear in P so they are computed per vertex (keeps fragment fetches non-dependent).
    float t = -P.y / max(uSunWater.y, 0.05);
    vec2 s = P.xz + uSunWater.xz * t;
    vCa1 = s * uCausticParams.y + vec2(0.031, 0.017) * uTime * uCausticParams.z;
    vCa2 = s * uCausticParams.y * 1.37 + vec2(-0.023, 0.029) * uTime * uCausticParams.z + vec2(0.37, 0.11);
    gl_Position = uVP * vec4(P, 1.0);
}
)GLSL";

// Cost per fragment: 4 TEX detail + 2 TEX caustic, ~90 ALU.
const char* kTerrainFS = R"GLSL(
in vec3 vPos;
in vec3 vNormal;
in vec2 vCa1;
in vec2 vCa2;
uniform sampler2D uDetailTex;
uniform sampler2D uCausticTex;
uniform vec4 uCausticParams;
out vec4 fragColor;

void main() {
    vec3 N = normalize(vNormal);
    // Triplanar detail (Trick 7): three fetches blended by normal.
    vec3 w = pow(abs(N), vec3(4.0));
    w /= (w.x + w.y + w.z);
    vec4 dxy = texture(uDetailTex, vPos.xy * 0.22);
    vec4 dyz = texture(uDetailTex, vPos.zy * 0.22);
    vec4 dxz = texture(uDetailTex, vPos.xz * 0.22);
    vec4 d = dxy * w.z + dyz * w.x + dxz * w.y;
    vec4 big = texture(uDetailTex, vPos.xz * 0.013);

    vec3 sandCol = vec3(0.80, 0.72, 0.54) * (0.72 + 0.55 * big.r) * (0.88 + 0.24 * d.r);
    vec3 rockCol = vec3(0.36, 0.33, 0.30) * (0.70 + 0.60 * d.a);
    float rockAmt = smoothstep(0.78, 0.55, N.y);
    vec3 albedo = mix(sandCol, rockCol, rockAmt);

    // Cheap bump: tilt the normal with two detail channels (fake sand ripples).
    vec3 Nb = normalize(N + vec3(d.g - 0.5, 0.0, d.b - 0.5) * 0.55 * w.y);

    vec3 lit = shadeWater(albedo, Nb, vPos, 0.6);

    // Caustics: two scrolling Voronoi-edge layers, RGB already chromatically split in the texture.
    float depth = max(-vPos.y, 0.0);
    vec3 c1 = texture(uCausticTex, vCa1).rgb;
    vec3 c2 = texture(uCausticTex, vCa2).rgb;
    vec3 caus = (c1 + c2) * 0.5;
    caus = caus * caus * 2.4;
    float ndl = max(dot(N, uSunWater), 0.0);
    lit += albedo * sunAtDepth(depth) * caus * ndl * uCausticParams.x / (1.0 + depth * 0.05);

    fragColor = encodeOut(applyWater(lit, vPos));
}
)GLSL";

// ---------------------------------------------------------------------------------------------
// ROCKS: instanced lumpy spheres, 1 draw call. Displacement is analytic sin products (no textures).
// Cost per vertex ~45 ALU; per fragment 2 TEX (caustics) + ~70 ALU.
// ---------------------------------------------------------------------------------------------
const char* kRockVS = R"GLSL(
uniform mat4 uVP;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aI0;   // xyz centre, w scale
layout(location = 2) in vec4 aI1;   // x seed, y vertical squash, z yaw
out vec3 vPos;
out vec3 vNormal;
out float vH;
out float vSeed;

void main() {
    vec3 p = aPos;
    float s = aI1.x;
    float lump = 0.16 * sin(p.x * 3.1 + s) * sin(p.y * 2.6 + s * 1.7) * sin(p.z * 3.4 + s * 0.6)
               + 0.07 * sin(p.x * 7.3 + p.z * 6.1 + s * 2.3);
    vec3 q = p * (1.0 + lump);
    q.y *= aI1.y;
    float c = cos(aI1.z);
    float sn = sin(aI1.z);
    vec3 r = vec3(c * q.x + sn * q.z, q.y, -sn * q.x + c * q.z);
    vec3 P = aI0.xyz + r * aI0.w;
    vec3 n = normalize(vec3(p.x, p.y / aI1.y, p.z));
    vNormal = vec3(c * n.x + sn * n.z, n.y, -sn * n.x + c * n.z);
    vPos = P;
    vH = p.y;
    vSeed = s;
    gl_Position = uVP * vec4(P, 1.0);
}
)GLSL";

const char* kRockFS = R"GLSL(
in vec3 vPos;
in vec3 vNormal;
in float vH;
in float vSeed;
out vec4 fragColor;

void main() {
    vec3 N = normalize(vNormal);
    float v = 0.5 + 0.5 * sin(vPos.x * 1.7 + vSeed) * sin(vPos.z * 1.3 + vSeed * 2.0);
    vec3 alb = mix(vec3(0.27, 0.25, 0.23), vec3(0.50, 0.46, 0.38), v);
    alb = mix(alb, vec3(0.20, 0.34, 0.20), smoothstep(0.1, 0.9, vH) * 0.35);   // algae on top
    float ao = 0.40 + 0.60 * smoothstep(-0.9, 0.5, vH);                        // fake AO: darker toward the base
    vec3 lit = shadeWater(alb, N, vPos, 0.7) * ao;
    float depth = max(-vPos.y, 0.0);
    lit += alb * sunAtDepth(depth) * causticsAt(vPos) * max(dot(N, uSunWater), 0.0) * uCausticParams.x * 0.8 / (1.0 + depth * 0.05);
    fragColor = encodeOut(applyWater(lit, vPos));
}
)GLSL";

// ---------------------------------------------------------------------------------------------
// SEA SURFACE seen from below, Trick 4: Snell's window.
//   refract() from water (n=1.33) to air. Inside the 48.6 degree cone we see the sky, squeezed
//   into the circle; outside it k < 0 = total internal reflection, so we show the dark water body.
//   Schlick Fresnel (using the transmitted angle) fades the window edge. 2 quad triangles, ~110 ALU,
//   no textures. Waves are 3 analytic sines whose strength fades with distance (anti-alias).
// ---------------------------------------------------------------------------------------------
const char* kSurfaceVS = R"GLSL(
uniform mat4 uVP;
out vec3 vPos;
void main() {
    vec2 q = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;   // triangle strip, 4 verts
    vec3 P = vec3(uCamPos.x + q.x * 320.0, 0.0, uCamPos.z + q.y * 320.0);
    vPos = P;
    gl_Position = uVP * vec4(P, 1.0);
}
)GLSL";

const char* kSurfaceFS = R"GLSL(
in vec3 vPos;
out vec4 fragColor;

vec2 waveGrad(vec2 p, vec2 dir, float k, float w, float a) {
    return dir * (a * k * cos(k * dot(p, dir) + w * uTime));
}

vec3 skyColor(vec3 R) {
    float h = clamp(R.y, 0.0, 1.0);
    vec3 c = mix(uSkyHor, uSkyZen, pow(h, 0.6));
    float s = max(dot(R, uSunAir), 0.0);
    c += uSunCol * (pow(s, 600.0) * 3.0 + pow(s, 12.0) * 0.12);   // sun disc + glow, seen through the window
    return c;
}

void main() {
    vec3 d = vPos - uCamPos;
    float dist = length(d);
    vec3 I = d / dist;
    vec2 p = vPos.xz;
    vec2 g = waveGrad(p, vec2(0.8, 0.6), 0.9, 1.1, 0.050)
           + waveGrad(p, vec2(-0.6, 0.8), 1.7, 1.6, 0.026)
           + waveGrad(p, vec2(0.3, -0.95), 3.1, 2.3, 0.012);
    g *= 1.0 / (1.0 + dist * 0.035);
    vec3 N = -normalize(vec3(-g.x, 1.0, -g.y));        // normal pointing down into the water
    float cosi = clamp(-dot(I, N), 0.0, 1.0);
    const float eta = 1.33;
    float k = 1.0 - eta * eta * (1.0 - cosi * cosi);
    float camDepth = max(-uCamPos.y, 0.0);
    vec3 att = exp(-uSigma * camDepth * 0.9);
    vec3 col = uScatter * att * 0.55;                  // total internal reflection: mirror of the dark water body
    if (k > 0.0) {
        float st = sqrt(k);                            // cos of the transmitted angle
        vec3 R = eta * I + (eta * cosi - st) * N;      // refracted ray = direction toward the sky
        float F = 0.02 + 0.98 * pow(1.0 - st, 5.0);    // Schlick
        col = mix(col, skyColor(normalize(R)), 1.0 - F);
    }
    fragColor = encodeOut(applyWater(col, vPos));
}
)GLSL";

// ---------------------------------------------------------------------------------------------
// POST CHAIN. Fullscreen triangle from gl_VertexID (no vertex buffer).
// The scene lives in the top-left sub-rectangle of a full-size target (dynamic resolution needs
// no reallocation), so every sample coordinate is scaled by uTexel.zw and clamped inside it.
// ---------------------------------------------------------------------------------------------
const char* kFullscreenVS = R"GLSL(
out vec2 vUV;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

const char* kPostCommon = R"GLSL(
in vec2 vUV;
uniform sampler2D uSceneTex;
uniform vec4 uTexel;      // xy = 1/scene texture size, zw = used uv fraction of the scene texture
out vec4 fragColor;
vec3 decodeScene(vec3 s) { return 2.0 * s * s; }
vec2 sceneUV(vec2 uv) { return clamp(uv * uTexel.zw, uTexel.xy * 0.5, uTexel.zw - uTexel.xy * 0.5); }
vec3 fetchScene(vec2 suv) { return decodeScene(texture(uSceneTex, suv).rgb); }
)GLSL";

// Bright-pass + 4x4 box downsample in one go. 4 bilinear TEX. Output 1/4 resolution RGBA8.
const char* kBrightFS = R"GLSL(
void main() {
    vec2 suv = sceneUV(vUV);
    vec2 o = uTexel.xy;
    vec3 c = fetchScene(suv + vec2(-o.x, -o.y)) + fetchScene(suv + vec2(o.x, -o.y))
           + fetchScene(suv + vec2(-o.x, o.y)) + fetchScene(suv + vec2(o.x, o.y));
    c *= 0.25;
    float lum = dot(c, vec3(0.3, 0.5, 0.2));
    c *= smoothstep(0.55, 1.4, lum);
    fragColor = vec4(min(c, vec3(4.0)) * 0.25, 1.0);
}
)GLSL";

// 5-tap gaussian (9 taps equivalent thanks to bilinear filtering).
const char* kBlurFS = R"GLSL(
in vec2 vUV;
uniform sampler2D uSceneTex;     // here: the bloom texture being blurred
uniform vec2 uBlurDir;           // texel step along the blur axis
out vec4 fragColor;
void main() {
    vec2 o1 = uBlurDir * 1.3846153846;
    vec2 o2 = uBlurDir * 3.2307692308;
    vec3 c = texture(uSceneTex, vUV).rgb * 0.2270270270;
    c += (texture(uSceneTex, vUV + o1).rgb + texture(uSceneTex, vUV - o1).rgb) * 0.3162162162;
    c += (texture(uSceneTex, vUV + o2).rgb + texture(uSceneTex, vUV - o2).rgb) * 0.0702702703;
    fragColor = vec4(c, 1.0);
}
)GLSL";

// Trick 9: ONE combined pass: sharpen-upscale, bloom add, depth-tinted grade, ACES tone map, vignette,
// grain/dither. 5 scene TEX (2 when sharpen = 0 is not branched out) + 1 bloom TEX, ~70 ALU at output res.
const char* kPostFS = R"GLSL(
uniform sampler2D uBloomTex;
uniform vec4 uPost;       // x sharpen, y exposure, z bloom strength, w camera depth (m)
uniform vec4 uRes;        // z = time
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
    vec2 suv = sceneUV(vUV);
    vec3 c = fetchScene(suv);
    if (uPost.x > 0.001) {
        vec2 o = uTexel.xy;
        vec3 avg = fetchScene(suv + vec2(o.x, 0.0)) + fetchScene(suv - vec2(o.x, 0.0))
                 + fetchScene(suv + vec2(0.0, o.y)) + fetchScene(suv - vec2(0.0, o.y));
        c = max(c + (c - avg * 0.25) * uPost.x, vec3(0.0));       // cheap unsharp mask for the upscale
    }
    c += texture(uBloomTex, vUV).rgb * 4.0 * uPost.z;
    float d = clamp(uPost.w / 90.0, 0.0, 1.0);
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(lum), c, 1.12 - 0.35 * d);                        // deeper = slightly muted
    c *= mix(vec3(1.0), vec3(0.88, 0.97, 1.08), d);                // deeper = cooler
    c = aces(c * uPost.y);
    vec2 q = vUV - 0.5;
    c *= 1.0 - 1.1 * dot(q, q);                                    // vignette
    c = pow(c, vec3(1.0 / 2.2));
    float n = fract(sin(dot(gl_FragCoord.xy + fract(uRes.z) * vec2(113.0, 271.0), vec2(12.9898, 78.233))) * 43758.5453) - 0.5;
    c += n * 0.018;                                                // grain + dither (hides 8-bit banding)
    fragColor = vec4(c, 1.0);
}
)GLSL";

std::string join(const char* a, const char* b = "", const char* c = "", const char* d = "") {
    std::string s(a);
    s += b;
    s += c;
    s += d;
    return s;
}

}  // namespace

ShaderSet buildShaderSources() {
    ShaderSet s;
    s.terrainVS = join(kHeader, kCommon, kTerrainVS);
    s.terrainFS = join(kHeader, kCommon, kTerrainFS);
    s.rockVS = join(kHeader, kCommon, kRockVS);
    s.rockFS = join(kHeader, kCommon, kCausticFn, kRockFS);
    s.surfaceVS = join(kHeader, kCommon, kSurfaceVS);
    s.surfaceFS = join(kHeader, kCommon, kSurfaceFS);
    s.fullscreenVS = join(kHeader, kFullscreenVS);
    s.brightFS = join(kHeader, kPostCommon, kBrightFS);
    s.blurFS = join(kHeader, kBlurFS);
    s.postFS = join(kHeader, kPostCommon, kPostFS);
    return s;
}

}  // namespace bd
