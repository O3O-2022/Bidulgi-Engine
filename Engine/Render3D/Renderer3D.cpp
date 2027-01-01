#include "Render3D/Renderer3D.h"
#include "Render3D/RtReflect.h"
#include "Render3D/GpuShadowCull.h"
#ifndef __EMSCRIPTEN__
#include "RT/RtDraws.h"
#endif
#include "Render3D/DynamicGI.h"
#include "Core/DDS.h"
#include "Assets/GltfImport.h"
#include "Render3D/Culling.h"
#include "Render3D/Lightmap.h"
#include "Render3D/RayScene.h"
#include <chrono>
#include "Core/Log.h"
#include <algorithm>
#ifndef __EMSCRIPTEN__
#include <execution>
#endif
#include <numeric>
#include <chrono>
#include <unordered_set>
#include <cmath>
#include <cstring>
#include <numeric>
#include <string>
#include <format>
#include <functional>
#include <tuple>
#include <utility>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace bdg {
namespace {
// Frame constants shared by every 3D shader (std140; FrameData below matches it).
//   uSun = (cos of half the sun disk angle, 1 = no disk, -, -); uShadow = (on, depth bias, normal offset, map size)
const char* kFrameUBO = R"(layout(std140, binding = 1) uniform Frame3D {
  mat4 uViewProj; mat4 uInvViewProj; mat4 uLightViewProj;
  vec4 uCamPos; vec4 uToLight; vec4 uLight; vec4 uSky; vec4 uGround; vec4 uZenith; vec4 uHorizon; vec4 uSun; vec4 uShadow; vec4 uCounts;
  vec4 uCamFwd;                                  // camera forward (cascade choice by view depth)
  mat4 uCascadeVP[4]; vec4 uCascadeSplit;        // cascaded shadows (3-5b): matrices, far view depth of each
  vec4 uCascadeInfo[4];                          // per cascade: depth bias, normal offset, texels per metre, -
  vec4 uShadow2;                                 // cascades, softness (m), blend band (share of a split), -
  vec4 uScreen;                                  // target w, h, 1 / w, 1 / h
  vec4 uFlags;                                   // x: SSAO on (3-5b)
  vec4 uCluster;                                 // tiles x, y, depth slices, per-pixel lights (Forward+, 3-5b)
  vec4 uCluster2;                                // near, slices / log(far / near), clustered on, -
  vec4 uFog;                                     // fog colour (linear), density per metre (0 = off) (2-6)
  vec4 uFog2;                                    // fog start (m), -, -, -
  vec4 uLocalShadow;                             // point / spot shadow atlas (3-4b): tiles across, tiles up, tile size (px), -
  mat4 uPrevViewProj;                            // the previous frame's camera (round 6: SSR reads that frame's colour)
  vec4 uSsr;                                     // SSR (round 6): on (previous frame there), max distance m, thickness m, steps
  vec4 uCloud; vec4 uCloud2;                     // clouds (GFX-1): wind offset x, z, coverage, steps; base, thickness, density, -
  vec4 uRt;                                      // reflections from rays (GFX-10): x = on
  vec4 uRtSun;                                   // the sun by ray (GFX-13): x = on; y: GFX-11 comes from the GPU
  vec4 uDecal;                                   // decals (GFX-14): x = the decal images are there
};
)";
// Sky colour along a direction; blur widens the horizon (rough reflections). Used by the sky pass and shading.
const char* kSkyFn = R"(vec3 SkyColor(vec3 d, float blur) {
  vec3 up = mix(uHorizon.rgb, uZenith.rgb, pow(clamp(d.y, 0.0, 1.0), 0.5));
  float b = 0.03 + blur * 0.5;
  vec3 c = mix(uGround.rgb, up, smoothstep(-b, b, d.y));
  if (uSun.y > 0.5) { // GFX-1: a glow round the sun (or moon), widest low over the horizon
    float k = max(dot(d, normalize(uToLight.xyz)), 0.0);
    c += uLight.rgb * (0.012 * pow(k, 8.0) + 0.05 * pow(k, 64.0)) * (1.0 - 0.6 * clamp(uToLight.y, 0.0, 1.0));
  }
  return c;
}

// Clouds (GFX-1): one slab of cloud above the camera, uCloud2 = (base height m, thickness m, density, -), uCloud = (wind offset x,
// z in metres, coverage 0..1 (0 = none), steps of the sky march (0 = no clouds drawn)). The same density function shades the
// ground (CloudShadow) and is marched by the sky pass (Clouds).
float CloudHash(vec3 p) {
  p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3));
  p *= 17.0;
  return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float CloudNoise(vec3 x) {
  vec3 i = floor(x), f = fract(x);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(mix(CloudHash(i), CloudHash(i + vec3(1, 0, 0)), f.x), mix(CloudHash(i + vec3(0, 1, 0)), CloudHash(i + vec3(1, 1, 0)), f.x), f.y),
             mix(mix(CloudHash(i + vec3(0, 0, 1)), CloudHash(i + vec3(1, 0, 1)), f.x), mix(CloudHash(i + vec3(0, 1, 1)), CloudHash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
float CloudNoise2(vec2 x) {
  vec2 i = floor(x), f = fract(x);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(CloudHash(vec3(i, 7.0)), CloudHash(vec3(i + vec2(1, 0), 7.0)), f.x), mix(CloudHash(vec3(i + vec2(0, 1), 7.0)), CloudHash(vec3(i + vec2(1, 1), 7.0)), f.x), f.y);
}
// Round lumps with sharp creases between them, the cauliflower look of a cumulus: the fold of a noise, 0 in a crease, 1 on a lump.
float CloudBillow(vec3 x) { return abs(2.0 * CloudNoise(x) - 1.0); }
// How deep a point is inside a cloud, in slab thicknesses (negative outside, then roughly the distance to it). A map of the
// ground plan says where a cloud stands and how tall it grows from its flat base; lumps of three sizes shape its surface.
// `detail`: 0 = the large lumps only (light march, shade on the ground), 1 = middle ones too, 2 = also the small ones.
float CloudField(vec3 p, int detail) {
  float h = (p.y - uCloud2.x) / uCloud2.y;
  vec3 w = vec3(p.x + uCloud.x, p.y, p.z + uCloud.y);
  vec2 q = w.xz / 3400.0;
  float n = 0.58 * CloudNoise2(q) + 0.28 * CloudNoise2(q * 2.17 + vec2(5.1, 1.7)) + 0.14 * CloudNoise2(q * 4.6 + vec2(2.2, 7.4));
  float c = (n - (mix(0.80, 0.24, uCloud.z) - 0.34 * smoothstep(0.75, 1.0, uCloud.z))) / 0.24;
  float tall = c > 0.0 ? 0.92 * sqrt(min(c, 1.0)) : c; // steep sides, a domed top, taller in the middle of a wide cloud
  float d = tall - h;
  if (d < -0.45) return d;
  float rough = 0.45 + 0.55 * smoothstep(0.0, 0.3, h); // the base stays flatter
  float l1 = CloudBillow(w / 620.0), under = 0.13 * (1.0 - l1); // and hangs down a little under the lumps
  d += (l1 - 0.42) * 0.62 * rough;
  if (detail > 0) {
    float l2 = CloudBillow(w / 235.0 + vec3(3.7, 8.1, 2.9));
    d += (l2 - 0.42) * 0.26 * rough;
    under += 0.08 * (1.0 - l2);
  }
  if (detail > 1) {
    float l3 = CloudBillow(w / 88.0 + vec3(1.3, 4.4, 6.2));
    d += (l3 - 0.42) * 0.12 * rough;
    under += 0.035 * (1.0 - l3);
  }
  return min(d, (h - under) * 4.0);
}
float CloudDensity(vec3 p, int detail) {
  float h = (p.y - uCloud2.x) / uCloud2.y;
  if (h <= 0.0 || h >= 1.0) return 0.0;
  return smoothstep(0.0, 0.11, CloudField(p, detail)) * smoothstep(1.0, 0.9, h) * uCloud2.z;
}
// How much of the sun's light the clouds let through to a point on the ground (1 = all).
float CloudShadow(vec3 w) {
  if (uCloud.w < 0.5 || uCloud.z <= 0.0) return 1.0;
  vec3 L = normalize(uToLight.xyz);
  if (L.y < 0.08) return 1.0;
  float tm = (uCloud2.x + 0.4 * uCloud2.y - w.y) / L.y;
  if (tm <= 0.0) return 1.0;
  return exp(-CloudDensity(w + L * tm, 0) * 2.2);
}
)";
// Object constants (queue 3-9): one std430 array for the whole frame, indexed per instance, so a run of alike
// objects is one instanced draw. The old uniform names stay as macros.
const char* kObjectsCommon = R"(struct Object3D { mat4 model; vec4 baseColor; vec4 params; vec4 emissive; vec4 maps; vec4 extra; vec4 lightmap; vec4 kindA; vec4 kindB; vec4 kindC; vec4 height; };
layout(std430, binding = 0) readonly buffer Objects3D { Object3D uObjects[]; };
)";
const char* kObjectsVS = R"(layout(location = 4) in float aObject; // this instance's index into uObjects
flat out int vObject;
#define uModel uObjects[int(aObject + 0.5)].model
)";
const char* kObjectsFS = R"(flat in int vObject;
#define uModel uObjects[vObject].model
#define uBaseColor uObjects[vObject].baseColor
#define uParams uObjects[vObject].params
#define uEmissive uObjects[vObject].emissive
#define uMaps uObjects[vObject].maps
#define uExtra uObjects[vObject].extra
#define uKindA uObjects[vObject].kindA
#define uHeight uObjects[vObject].height
#define uKindB uObjects[vObject].kindB
#define uKindC uObjects[vObject].kindC
)";
// Reflection probes (GI Tier 0): boxes, positions (w = intensity), SH9 irradiance / pi per probe. Probe 0 = sky.
// Probe volume (GI Tier 0-B): box min (w = 1 when baked), box max, probe counts (w = intensity); SH9 per grid probe.
const char* kProbesFn = R"(layout(std140, binding = 5) uniform Probes3D {
  vec4 uProbeMin[8]; vec4 uProbeMax[8]; vec4 uProbePos[8]; vec4 uSH[72]; vec4 uProbeInfo; // info.x = last mip level
  vec4 uVolMin; vec4 uVolMax; vec4 uVolCount;
};
layout(std430, binding = 1) readonly buffer Volume3D { vec4 uVolSH[]; };
// GI Tier 1 (round 6): per probe (36 vec4, see Render3D/DynamicGI.h) an 8 x 8 octahedral map of the mean and mean
// square of its ray distances (2 texels per vec4), then a 512-bit mask of the small boxes around it it sees (4 vec4,
// bits in the floats); uVolMax.w = 1 when present. A point further than the probe sees that way gets little light.
layout(std430, binding = 7) readonly buffer VolumeVis3D { vec4 uVolVis[]; };
vec2 VisTexel(int probe, int tx, int ty) {
  int t = ty * 8 + tx;
  vec4 pair = uVolVis[probe * 36 + (t >> 1)];
  return (t & 1) == 0 ? pair.xy : pair.zw;
}
bool VisMask(int probe, int bit) {
  uint word = floatBitsToUint(uVolVis[probe * 36 + 32 + (bit >> 7)][(bit >> 5) & 3]);
  return ((word >> uint(bit & 31)) & 1u) != 0u;
}
vec2 OctUV(vec3 d) {
  vec3 p = d / max(abs(d.x) + abs(d.y) + abs(d.z), 1e-8);
  vec2 s = vec2(p.x >= 0.0 ? 1.0 : -1.0, p.z >= 0.0 ? 1.0 : -1.0);
  vec2 e = p.y >= 0.0 ? p.xz : vec2((1.0 - abs(p.z)) * s.x, (1.0 - abs(p.x)) * s.y);
  return e * 0.5 + 0.5;
}
void SHBasis(vec3 n, out float b[9]) {
  b[0] = 0.282095; b[1] = 0.488603 * n.y; b[2] = 0.488603 * n.z; b[3] = 0.488603 * n.x;
  b[4] = 1.092548 * n.x * n.y; b[5] = 1.092548 * n.y * n.z; b[6] = 0.315392 * (3.0 * n.z * n.z - 1.0);
  b[7] = 1.092548 * n.x * n.z; b[8] = 0.546274 * (n.x * n.x - n.y * n.y);
}
vec3 ProbeIrradiance(int p, vec3 n) { // ambient light from all directions around n (already divided by pi)
  float b[9];
  SHBasis(n, b);
  vec3 e = vec3(0.0);
  for (int k = 0; k < 9; ++k) e += uSH[p * 9 + k].rgb * b[k];
  return max(e, vec3(0.0)) * uProbePos[p].w;
}
bool InVolume(vec3 p) {
  return uVolMin.w > 0.5 && all(greaterThanEqual(p, uVolMin.xyz - 0.02)) && all(lessThanEqual(p, uVolMax.xyz + 0.02));
}
vec3 VolumeIrradiance(vec3 p, vec3 n) { // the 8 nearest grid probes, blended by distance (probes at cell centres)
  ivec3 cnt = ivec3(uVolCount.xyz + 0.5);
  vec3 g = clamp((p - uVolMin.xyz) / (uVolMax.xyz - uVolMin.xyz) * vec3(cnt) - 0.5, vec3(0.0), vec3(cnt - 1));
  ivec3 i0 = min(ivec3(floor(g)), cnt - 1), i1 = min(i0 + 1, cnt - 1);
  vec3 f = g - vec3(i0);
  float b[9];
  SHBasis(n, b);
  vec3 e = vec3(0.0);
  float wsum = 0.0;
  for (int c = 0; c < 8; ++c) {
    bvec3 hi = bvec3((c & 1) != 0, (c & 2) != 0, (c & 4) != 0);
    ivec3 q = ivec3(hi.x ? i1.x : i0.x, hi.y ? i1.y : i0.y, hi.z ? i1.z : i0.z);
    vec3 w3 = mix(1.0 - f, f, vec3(hi));
    int base = ((q.z * cnt.y + q.y) * cnt.x + q.x) * 9;
    vec3 s = vec3(0.0);
    for (int k = 0; k < 9; ++k) s += uVolSH[base + k].rgb * b[k];
    float w = w3.x * w3.y * w3.z * max(uVolSH[base].w, 1e-4); // probes inside objects are switched off (w = 0)
    if (uVolMax.w > 0.5) { // visibility (GI Tier 1): no light through walls; probes behind the surface count less
      vec3 cellSize = (uVolMax.xyz - uVolMin.xyz) / vec3(cnt);
      vec3 to = p - (uVolMin.xyz + (vec3(q) + 0.5) * cellSize);
      float dist = length(to);
      vec3 dir = dist > 1e-5 ? to / dist : vec3(0.0, 1.0, 0.0);
      float facing = dot(-dir, n) * 0.5 + 0.5;
      w *= facing * facing + 0.05;
      int probeIndex = (q.z * cnt.y + q.y) * cnt.x + q.x;
      // p was pushed a quarter cell off the surface by the caller (normal bias, like DDGI): a probe just behind a thin
      // wall then sees the wall clearly in front of it (Render3D/DynamicGI.cpp Irradiance does the same)
      vec2 st = OctUV(dir) * 8.0 - 0.5;
      ivec2 t0 = clamp(ivec2(floor(st)), ivec2(0), ivec2(7)), t1 = min(t0 + 1, ivec2(7));
      vec2 fr = clamp(st - vec2(t0), vec2(0.0), vec2(1.0));
      vec2 mm = mix(mix(VisTexel(probeIndex, t0.x, t0.y), VisTexel(probeIndex, t1.x, t0.y), fr.x),
                    mix(VisTexel(probeIndex, t0.x, t1.y), VisTexel(probeIndex, t1.x, t1.y), fr.x), fr.y);
      float mean = mm.x, mom2 = mm.y;
      // the mask first: the small box around the pushed-off point hidden from the probe gets (almost) nothing
      ivec3 sub = clamp(ivec3(floor((to / cellSize + 1.0) * 4.0)), ivec3(0), ivec3(7));
      if (!VisMask(probeIndex, (sub.z * 8 + sub.y) * 8 + sub.x)) w *= 1e-3;
      else if (dist > mean) {
        float var = max(mom2 - mean * mean, 1e-4), dd = dist - mean, pr = var / (var + dd * dd);
        pr = max((pr - 0.2) / 0.8, 0.0); // light-bleed reduction: the soft tail of the test counts as hidden
        w *= max(pr * pr * pr, 1e-3);
      }
    }
    e += s * w;
    wsum += w;
  }
  return max(e / max(wsum, 1e-8), vec3(0.0)) * uVolCount.w;
}
)";
// Direction of a cube face texel: st in 0..1 with t = 0 the first row (OpenGL cube map face layout).
const char* kFaceDir = R"(vec3 FaceDir(int f, vec2 st) {
  vec2 c = st * 2.0 - 1.0;
  if (f == 0) return vec3(1.0, -c.y, -c.x);
  if (f == 1) return vec3(-1.0, -c.y, c.x);
  if (f == 2) return vec3(c.x, 1.0, c.y);
  if (f == 3) return vec3(c.x, -1.0, -c.y);
  if (f == 4) return vec3(c.x, -c.y, 1.0);
  return vec3(-c.x, -c.y, -1.0);
}
)";
// View modes (round 7, DebugView): texel density on a UV checker, LOD colours. Display colours; the caller undoes the
// display curve post applies.
const char* kViewFn = R"(
vec3 TexelDensityColor(vec2 texSize, bool hasMap, vec3 dpx, vec3 dpy, vec2 duvx, vec2 duvy, vec2 uv) {
  float lw = max(length(dpx) + length(dpy), 1e-6), lu = length(duvx * texSize) + length(duvy * texSize);
  float stops = clamp(log2(max(lu / lw, 1e-3) / 512.0) / 2.0, -1.0, 1.0); // 128 .. 512 .. 2048 texels per metre
  vec3 c = !hasMap ? vec3(0.45) : stops < 0.0 ? mix(vec3(0.1, 0.9, 0.2), vec3(0.15, 0.3, 1.0), -stops)
                                             : mix(vec3(0.1, 0.9, 0.2), vec3(1.0, 0.15, 0.1), stops);
  vec2 ck = floor(uv * 8.0);
  return c * (mod(ck.x + ck.y, 2.0) < 0.5 ? 1.0 : 0.7);
}
vec3 LodColor(int lod, float light) { // white 0, green 1, blue 2, yellow 3, red 4+, lightly shaded
  vec3 c = vec3[](vec3(1.0), vec3(0.2, 1.0, 0.2), vec3(0.25, 0.45, 1.0), vec3(1.0, 0.9, 0.2), vec3(1.0, 0.2, 0.15))[min(lod, 4)];
  return c * (0.45 + 0.55 * light);
}
)";
const char* kSsrFn = R"(// Screen-space reflection (round 6): march the reflected ray in world space, projecting each step onto this frame's
// depth (the prepass); a hit is a step just behind the visible surface (within a thickness growing with distance),
// refined by bisection. Its colour comes from the previous frame's picture, reprojected with that frame's camera.
// Weight fades with roughness, at the picture's edges, with distance and for rays towards the camera; what is left
// is the probe / sky reflection (fallback).
float gSsrJitter = 1.0, gSsrThick = 1.0; // water asks for no jitter and a thicker surface: its ripples already break the picture up
vec4 TraceSSR(vec3 P, vec3 N, vec3 R, float rough) {
  if (uSsr.x < 0.5 || rough > 0.6) return vec4(0.0);
  int steps = int(uSsr.w);
  float maxD = uSsr.y;
  float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
  vec3 start = P + N * 0.03;
  // Steps spaced quadratically: short near the surface, where most reflected things are, longer far away. With equal
  // steps of maxD / steps (0.5 m on high) a ray often landed more than the thickness behind a near object's face and
  // missed it: striped reflections.
  float prev = 0.0, prevBehind = -1.0, hi = -1.0, trust = 0.0;
  // the jitter hides the steps in a blurred reflection; in a sharp one it is the noise itself (stripes on a mirror ball)
  float jitter = gSsrJitter * smoothstep(0.1, 0.35, rough);
  int tries = 0;
  vec3 hit = start;
  for (int i = 1; i <= steps && trust <= 0.0; ++i) {
    float s = (float(i) - 0.5 + (noise - 0.5) * jitter) / float(steps), t = maxD * s * s;
    vec3 p = start + R * t;
    vec4 c = uViewProj * vec4(p, 1.0);
    if (c.w <= 0.0) break;
    vec2 uv = c.xy / c.w * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
    float behind = dot(p - uCamPos.xyz, uCamFwd.xyz) - textureLod(uGeoSSR, uv, 0.0).w;
    // worth a look: just behind the surface, or a ray that went from in front of something to behind it since the last step
    if (behind > 0.0 && tries < 4 && (behind < (uSsr.z + t * 0.02) * gSsrThick || prevBehind <= 0.0)) {
      ++tries;
      float lo = prev;
      hi = t; // bisection between the last step and this one
      for (int k = 0; k < 6; ++k) {
        float mid = 0.5 * (lo + hi);
        vec3 q = start + R * mid;
        vec4 m = uViewProj * vec4(q, 1.0);
        if (dot(q - uCamPos.xyz, uCamFwd.xyz) - textureLod(uGeoSSR, m.xy / m.w * 0.5 + 0.5, 0.0).w > 0.0) hi = mid; else lo = mid;
      }
      // Trust only a hit the bisection landed on: where the ray went behind a silhouette instead of through a surface,
      // the depth jumps and the point stays well behind what the picture shows there. The march goes on past those.
      hit = start + R * hi;
      // The nearest texel, not a blend: at an outline a blend is a depth no surface has. And a surface seen from behind
      // the ray (it faces along R) is not what the ray would have struck.
      vec4 hc = uViewProj * vec4(hit, 1.0);
      ivec2 size = textureSize(uGeoSSR, 0);
      vec4 seen = texelFetch(uGeoSSR, clamp(ivec2((hc.xy / hc.w * 0.5 + 0.5) * vec2(size)), ivec2(0), size - 1), 0);
      float off = abs(dot(hit - uCamPos.xyz, uCamFwd.xyz) - seen.w);
      trust = 1.0 - smoothstep(0.02 + hi * 0.005, 0.08 + hi * 0.02, off / gSsrThick);
      trust *= smoothstep(0.0, 0.15, -dot(R, normalize(seen.xyz)));
    }
    prevBehind = behind;
    prev = t;
  }
  if (trust <= 0.0) return vec4(0.0);
  vec4 pc = uPrevViewProj * vec4(hit, 1.0);
  if (pc.w <= 0.0) return vec4(0.0);
  vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
  vec2 edge = min(puv, 1.0 - puv);
  float fade = trust * smoothstep(0.0, 0.08, min(edge.x, edge.y));
  fade *= 1.0 - smoothstep(0.6 * maxD, maxD, hi);
  fade *= 1.0 - smoothstep(0.25, 0.6, rough);
  fade *= smoothstep(-0.6, -0.1, -dot(R, -uCamFwd.xyz)); // rays coming back to the camera find little
  return vec4(textureLod(uPrevColor, puv, 0.0).rgb, clamp(fade, 0.0, 1.0));
}
)";
const char* kFogCommon = R"(
float SliceDepth(float z) { return uFogA.x * pow(uFogA.y / uFogA.x, z / uGrid.z); }
vec3 RayAt(vec2 uv) {
  vec4 p = uFogInvVP * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
  return normalize(p.xyz / p.w - uCamPos.xyz);
}
)";
// Light, shadow and reflection helpers shared by the scene and water shaders (the including shader declares vWorld).
const char* kLightFns = R"(const float PI = 3.14159265;
vec3 Fog(vec3 c) { // distance fog (World Settings, 2-6)
  if (uFog.w <= 0.0) return c;
  float d = max(length(vWorld - uCamPos.xyz) - uFog2.x, 0.0);
  return mix(uFog.rgb, c, exp(-d * uFog.w));
}
vec3 ToSrgb(vec3 c) {
  c = clamp(c, 0.0, 1.0);
  return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}
float D_GGX(float NoH, float a) { float a2 = a * a; float d = NoH * NoH * (a2 - 1.0) + 1.0; return a2 / (PI * d * d); }
float V_SmithGGX(float NoV, float NoL, float a) { // height-correlated Smith visibility (Filament)
  float a2 = a * a;
  float gv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2), gl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
  return 0.5 / max(gv + gl, 1e-5);
}
// (max: a dot product of two unit vectors can come out a hair above 1, and pow of a negative number is NaN - one white
// pixel where the view lines up with the light, spread into a blob by bloom.)
vec3 F_Schlick(float VoH, vec3 f0) { return f0 + (1.0 - f0) * pow(max(1.0 - VoH, 0.0), 5.0); }
vec2 EnvBRDFApprox(float NoV, float rough) { // Karis, mobile split-sum approximation
  const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
  vec4 r = rough * c0 + c1;
  float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
  return vec2(-1.04, 1.04) * a004 + r.zw;
}
layout(std140, binding = 3) uniform Lights3D { vec4 uLPos[16]; vec4 uLColor[16]; vec4 uLDir[16]; vec4 uLCone[16]; };
layout(binding = 5) uniform sampler2DShadow uShadowMap;
layout(binding = 6) uniform samplerCubeArray uEnv;
#SKY_FN
#PROBES_FN
vec3 ProbeSpecular(int p, vec3 R, vec3 world, float rough) { // prefiltered environment, box-projected in rooms
  vec3 dir = R;
  if (uProbeMin[p].w > 0.5) {
    vec3 r = mix(R, vec3(1e-6), lessThan(abs(R), vec3(1e-6))); // no 0/0 for a surface on the box with R along it
    vec3 t1 = (uProbeMax[p].xyz - world) / r, t2 = (uProbeMin[p].xyz - world) / r, tf = max(t1, t2);
    float t = min(min(tf.x, tf.y), tf.z);
    if (t > 0.0) dir = world + R * t - uProbePos[p].xyz;
  }
  return textureLod(uEnv, vec4(dir, float(p)), rough * uProbeInfo.x).rgb * uProbePos[p].w;
}
vec3 Brdf(vec3 N, vec3 V, vec3 L, vec3 diffuse, vec3 f0, float a) {
  vec3 H = normalize(V + L);
  float NoL = max(dot(N, L), 0.0), NoV = max(dot(N, V), 1e-4), NoH = max(dot(N, H), 0.0), VoH = max(dot(V, H), 0.0);
  vec3 F = F_Schlick(VoH, f0);
  return (diffuse / PI * (1.0 - F) + D_GGX(NoH, a) * V_SmithGGX(NoV, NoL, a) * F) * NoL;
}
vec3 Irradiance(vec3 n) { // light from the whole sky hemisphere above n (ground below)
  return mix(uGround.rgb, mix(uHorizon.rgb, uZenith.rgb, 0.6), clamp(n.y * 0.5 + 0.5, 0.0, 1.0));
}
// Cascaded shadow map (3-5b): the cascades sit side by side in one depth atlas. Taps stay inside their tile.
const vec2 kPoisson[12] = vec2[](vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
                                 vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893),
                                 vec2(0.507, 0.064), vec2(0.896, 0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));
float ShadowTap(int c, vec2 uv, float depth) {
  float tiles = uShadow2.x, t = 1.0 / uShadow.w;
  uv = clamp(uv, vec2(t * 0.5), vec2(1.0 - t * 0.5));
  return textureLod(uShadowMap, vec3((float(c) + uv.x) / tiles, uv.y, depth), 0.0);
}
float CascadeShadow(int c, vec3 world, vec3 n, bool last) {
  vec4 p = uCascadeVP[c] * vec4(world + n * uCascadeInfo[c].y, 1.0); // normal offset against acne
  vec3 s = p.xyz / p.w * 0.5 + 0.5;
  if (s.z >= 1.0) return 1.0;
  float t = 1.0 / uShadow.w, depth = s.z - uCascadeInfo[c].x, sum = 0.0;
  if (uShadow2.y <= 0.0) { // 3x3 taps of 2x2 hardware PCF
    for (int y = -1; y <= 1; ++y)
      for (int x = -1; x <= 1; ++x) sum += ShadowTap(c, s.xy + vec2(x, y) * t, depth);
    sum /= 9.0;
  } else { // soft: 12 Poisson taps, turned per pixel, radius in metres -> texels of this cascade
    float a = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
    float r = clamp(uShadow2.y * uCascadeInfo[c].z, 1.0, 8.0) * t;
    for (int i = 0; i < 12; ++i) sum += ShadowTap(c, s.xy + rot * kPoisson[i] * r, depth);
    sum /= 12.0;
  }
  if (!last) return sum;
  float edge = smoothstep(0.85, 1.0, max(abs(s.x * 2.0 - 1.0), abs(s.y * 2.0 - 1.0))); // fade at the last map's edge
  return mix(sum, 1.0, edge);
}
float CascadeSplit(int c) { return c == 0 ? uCascadeSplit.x : c == 1 ? uCascadeSplit.y : c == 2 ? uCascadeSplit.z : uCascadeSplit.w; }
int ShadowCascade(vec3 world) {
  float z = dot(world - uCamPos.xyz, uCamFwd.xyz);
  int count = int(uShadow2.x + 0.5), c = 0;
  for (int i = 0; i < 3; ++i)
    if (i < count - 1 && z > CascadeSplit(i)) c = i + 1;
  return c;
}
float MapShadow(vec3 world, vec3 n) { // 1 = lit
  if (uShadow.x < 0.5) return 1.0;
  int count = int(uShadow2.x + 0.5), c = ShadowCascade(world);
  float s = CascadeShadow(c, world, n, c == count - 1);
  if (c < count - 1) { // blend into the next cascade over the last part of this one (no visible seam)
    float z = dot(world - uCamPos.xyz, uCamFwd.xyz), split = CascadeSplit(c), band = split * uShadow2.z;
    float f = smoothstep(split - band, split, z);
    if (f > 0.0) s = mix(s, CascadeShadow(c + 1, world, n, c + 1 == count - 1), f);
  }
  return s;
}
float ShadowFactor(vec3 world, vec3 n) { return MapShadow(world, n) * CloudShadow(world); } // the shadow map and the clouds
)";
// Water (graphics upgrades GFX-2, Render3D/Water.h has the CPU twin of the waves): a grid laid over the rectangle,
// denser near the camera, moved by four Gerstner waves. uW: x the wave's direction, y its direction z, z wave number,
// w amplitude; uWs: speed, steepness.
const char* kWaterCommon = R"(layout(std140, binding = 9) uniform Water3D {
  vec4 uWRect;    // centre x, level, centre z, -
  vec4 uWSize;    // half size x, half size z, clarity (m), foam depth (m)
  vec4 uW[4]; vec4 uWs[4];
  vec4 uWShallow; vec4 uWDeep;
  vec4 uWMisc;    // time, roughness, depth of the water, quality (1 = full)
};
)";
const char* kSurfaceStructText();
const char* kSurfaceDefaultText();
std::string Src(const char* text, const std::string* surface = nullptr, const std::string* vertex = nullptr); // (kSurfaceStruct / kSurfaceDefault are defined below)
std::string Src(const char* text, const std::string* surface, const std::string* vertex) { // MAT-1: #VERTEX_FN / #VERTEX_OFFSET (a material graph's WorldOffset; empty without one, the text is then as before); expands #LIGHT_FN, #FRAME_UBO, #SKY_FN, #OBJECTS_VS, #OBJECTS_FS, #PROBES_FN, #FACE_DIR, #SURFACE_FN
  std::string s = text;
  if (size_t at = s.find("#VERTEX_FN"); at != std::string::npos) s.replace(at, std::strlen("#VERTEX_FN"), vertex && !vertex->empty() ? "\n" + *vertex : std::string());
  if (size_t at = s.find("#VERTEX_OFFSET"); at != std::string::npos)
    s.replace(at, std::strlen("#VERTEX_OFFSET"), vertex && !vertex->empty() ? " w.xyz += EvalWorldOffset(w.xyz, normalize(mat3(uModel) * aNormal), aUV);" : std::string());
  if (size_t at = s.find("#SURFACE_FN"); at != std::string::npos) // the surface hook: the default PBR surface, or a material graph's
    s.replace(at, std::strlen("#SURFACE_FN"), std::string(kSurfaceStructText()) + (surface ? *surface : std::string(kSurfaceDefaultText())));
  const std::string vsObjects = std::string(kObjectsCommon) + kObjectsVS, fsObjects = std::string(kObjectsCommon) + kObjectsFS;
  for (auto [token, body] : {std::pair{"#LIGHT_FN", kLightFns}, std::pair{"#FRAME_UBO", kFrameUBO}, std::pair{"#SKY_FN", kSkyFn}, std::pair{"#OBJECTS_VS", vsObjects.c_str()},
                             std::pair{"#OBJECTS_FS", fsObjects.c_str()}, std::pair{"#PROBES_FN", kProbesFn}, std::pair{"#FACE_DIR", kFaceDir}, std::pair{"#WATER_COMMON", kWaterCommon}, std::pair{"#SSR_FN", kSsrFn}, std::pair{"#VIEW_FN", kViewFn}, std::pair{"#FOG_COMMON", kFogCommon}})
    for (size_t at; (at = s.find(token)) != std::string::npos;) s.replace(at, std::strlen(token), body);
  return s;
}

const char* kVS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_VS
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
layout(location = 3) in vec4 aTangent;
layout(location = 5) in vec2 aLightUV; // lightmap atlas coordinates (GI Tier 0-C)
layout(std140, binding = 3) uniform Lights3D { vec4 uLPos[16]; vec4 uLColor[16]; vec4 uLDir[16]; vec4 uLCone[16]; };
layout(binding = 7) uniform sampler2D uLightmap;#VERTEX_FN
#PROBES_FN
out vec3 vWorld; out vec3 vNormal; out vec2 vUV; out vec4 vTangent; out vec3 vLit; out vec2 vLightUV;
void main() {
  vObject = int(aObject + 0.5);
  vec4 w = uModel * vec4(aPos, 1.0);#VERTEX_OFFSET
  vWorld = w.xyz;
  vNormal = transpose(inverse(mat3(uModel))) * aNormal;
  vTangent = vec4(mat3(uModel) * aTangent.xyz, aTangent.w);
  vUV = aUV;
  vLightUV = aLightUV;
  vLit = vec3(0.0);
  if (uCounts.y > 0.5 && uCounts.y < 1.5) { // low tier: diffuse light per vertex (sun, sky, local lights)
    vec3 n = normalize(vNormal);
    vLit = uLight.rgb * max(dot(n, normalize(uToLight.xyz)), 0.0) / 3.14159265 +
           (uObjects[int(aObject + 0.5)].lightmap.x > 0.5 ? textureLod(uLightmap, aLightUV, 0.0).rgb
                                                          : ProbeIrradiance(int(uObjects[int(aObject + 0.5)].extra.w + 0.5), n));
    for (int i = 0; i < int(uCounts.x); ++i) {
      vec3 toL = uLPos[i].xyz - vWorld;
      float d2 = max(dot(toL, toL), 1e-4), range = max(uLPos[i].w, 1e-3);
      vec3 L = toL * inversesqrt(d2);
      float win = clamp(1.0 - pow(d2 / (range * range), 2.0), 0.0, 1.0);
      float atten = win * win / (d2 + 1.0);
      if (uLCone[i].y > 0.5) atten *= smoothstep(uLDir[i].w, uLCone[i].x, dot(-L, uLDir[i].xyz));
      vLit += uLColor[i].rgb * atten * max(dot(n, L), 0.0) / 3.14159265;
    }
  }
  gl_Position = uViewProj * w;
}
)";
// Object3D: params = (metallic, roughness, unlit, alpha mode 0 opaque / 1 mask / 2 blend),
// emissive = (rgb, normal scale), maps = has (base, metal-rough, normal, occlusion), extra = (has emissive,
// occlusion strength, alpha cutoff, -).
// The surface hook (material graph, Docs/features/materials-and-textures.md §2): what the material says about one pixel. The lighting
// in main() (lights, shadows, GI, reflections, decals, fog) only reads this struct; #SURFACE_FN is replaced by the default below or by
// the code a material graph generates (Render3D/MaterialGraph). EvalSurface() is called once at the top of main(), in uniform control
// flow, so any texture() inside it keeps implicit derivatives. A replacement must define `Surface EvalSurface()` and read only
// vUV, vWorld, vNormal, vTangent, vObject (uObjects[vObject]) and the uniforms above it; it may add samplers at binding >= 12.
//   base.rgb  linear albedo (or the colour of an unlit surface); base.a  opacity (alpha mask / blend read it)
//   metallic, rough   before the clamp;   emissive   linear, may exceed 1
//   hasNormal, normalTS   tangent-space normal (z up) when the material has one
//   occlusion   1 = none; dims indirect light only
const char* kSurfaceStruct = R"(struct Surface { vec4 base; float metallic; float rough; vec3 emissive; bool hasNormal; vec3 normalTS; float occlusion; };
// Material kinds (GFX-3): set from the material's values before EvalSurface(), which may override them (graph outputs).
struct Kinds { float coat; float coatRough; float skin; vec3 skinColor; float sheen; vec3 sheenColor; float sheenRough; float aniso; float anisoAngle; };
Kinds gKind;
bool gParallax = false; // (GFX-6) vUV was moved to where the view ray meets the height surface
vec2 gDuvx, gDuvy;      // the mesh UV's derivatives, so mip choice does not break at the height's own edges
)";
const char* kSurfaceDefault = R"(Surface EvalSurface() { // the standard PBR material: parameters x maps
  float bias = uCounts.z; // lower tiers read smaller mips (texture resolution setting)
  vec4 baseTex = texture(uBaseMap, vUV, bias), mr = texture(uMetalRoughMap, vUV, bias), nTex = texture(uNormalMap, vUV, bias);
  vec4 occ = texture(uOcclusionMap, vUV, bias), emTex = texture(uEmissiveMap, vUV, bias);
  if (gParallax) {
    vec2 gx = gDuvx * exp2(bias), gy = gDuvy * exp2(bias);
    baseTex = textureGrad(uBaseMap, vUV, gx, gy); mr = textureGrad(uMetalRoughMap, vUV, gx, gy); nTex = textureGrad(uNormalMap, vUV, gx, gy);
    occ = textureGrad(uOcclusionMap, vUV, gx, gy); emTex = textureGrad(uEmissiveMap, vUV, gx, gy);
  }
  Surface s;
  s.base = uBaseColor * (uMaps.x > 0.5 ? baseTex : vec4(1.0));
  s.emissive = uEmissive.rgb * (uExtra.x > 0.5 ? emTex.rgb : vec3(1.0));
  s.metallic = uParams.x;
  s.rough = uParams.y;
  if (uMaps.y > 0.5) { s.rough *= mr.g; s.metallic *= mr.b; }
  s.hasNormal = uMaps.z > 0.5;
  s.normalTS.xy = nTex.xy * 2.0 - 1.0; // X and Y from the map; Z rebuilt so BC5 (two channel) maps work too
  s.normalTS.z = sqrt(max(1.0 - dot(s.normalTS.xy, s.normalTS.xy), 0.0));
  s.normalTS.xy *= uEmissive.w;
  s.occlusion = uMaps.w > 0.5 ? 1.0 + uExtra.y * (occ.r - 1.0) : 1.0;
  return s;
}
)";
const char* kSurfaceStructText() { return kSurfaceStruct; }
const char* kSurfaceDefaultText() { return kSurfaceDefault; }
const char* kFS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_FS
layout(binding = 0) uniform sampler2D uBaseMap;
layout(binding = 1) uniform sampler2D uMetalRoughMap;
layout(binding = 2) uniform sampler2D uNormalMap;
layout(binding = 3) uniform sampler2D uOcclusionMap;
layout(binding = 4) uniform sampler2D uEmissiveMap;
layout(binding = 7) uniform sampler2D uLightmap;
layout(binding = 8) uniform sampler2D uSSAO; // screen-space ambient occlusion, half resolution (3-5b)
layout(binding = 10) uniform sampler2D uGeoSSR;   // SSR (round 6): this frame's prepass (normal, view depth)
layout(binding = 11) uniform sampler2D uPrevColor; // SSR: the previous frame's resolved HDR picture
layout(binding = 23) uniform sampler2D uDecalA;    // GFX-14: decal albedo (rgb) and coverage (a), full size
layout(binding = 24) uniform sampler2D uDecalN;    // GFX-14: decal normal (rgb * 0.5 + 0.5) where a decal has a normal map
layout(binding = 22) uniform sampler2D uRtGi;      // GFX-11: indirect light from rays, half size (rgb, a = how much to trust it)
layout(binding = 21) uniform sampler2D uRtRefl;    // GFX-10: reflections from rays, half size (rgb, a = how much to trust it)
#ifndef GL_ES
layout(binding = 25) uniform sampler2D uRtSunLit;  // GFX-13: the sun seen by ray (a = the share that sees it)
layout(binding = 26) uniform sampler2D uRtSunInfo; // ... and (y) the depth of the surface each ray looked at
layout(binding = 27) uniform sampler2D uRtGiInfo;  // GFX-11 from the GPU: the depths of its half-size texels
#endif
#SSR_FN
#VIEW_FN
layout(std430, binding = 2) readonly buffer LightList3D { vec4 uLL[]; }; // per light: pos + range, colour, dir + cos outer, cos inner + spot
layout(std430, binding = 3) readonly buffer Clusters3D { uint uCl[]; };  // per cluster: first, count; then light indices
in vec3 vWorld; in vec3 vNormal; in vec2 vUV; in vec4 vTangent; in vec3 vLit; in vec2 vLightUV;
out vec4 oColor;
#LIGHT_FN
vec3 Shade(vec3 N, vec3 V, vec3 L, vec3 diffuse, vec3 f0, float a); // after the surface hook (GFX-3)
vec3 AreaLight(vec4 lp, vec4 lc, vec4 ld, vec4 lk, vec3 world, vec3 ng, vec3 N, vec3 V, vec3 diffuse, vec3 f0, float a);
// Contact shadows (GFX-4): a short march toward the light over this frame's depth, for the small shadows where things
// touch that a shadow map is too coarse to hold. 1 = lit.
float ContactShadow(vec3 world, vec3 ng, vec3 L, float len) {
  int steps = int(uFlags.w + 0.5);
  if (steps <= 0 || dot(ng, L) <= 0.0) return 1.0;
  float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
  float dist = length(world - uCamPos.xyz);
  vec3 start = world + ng * (0.002 + dist * 0.0008);
  for (int i = 0; i < steps; ++i) {
    float t = len * (float(i) + 0.5 + noise * 0.5) / float(steps);
    vec3 p = start + L * t;
    vec4 c = uViewProj * vec4(p, 1.0);
    if (c.w <= 0.0) break;
    vec2 uv = c.xy / c.w * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
    float behind = dot(p - uCamPos.xyz, uCamFwd.xyz) - textureLod(uGeoSSR, uv, 0.0).w;
    if (behind > 0.004 + dist * 0.0008 && behind < len * 0.6) return smoothstep(0.6, 1.0, t / len); // softer at the far end
  }
  return 1.0;
}
// point and spot lights (storage buffers: the scene shader only)
layout(binding = 9) uniform sampler2DShadow uLocalShadowMap;                  // point / spot shadow atlas (3-4b)
layout(std430, binding = 4) readonly buffer LocalShadow3D { mat4 uLSM[]; }; // light-space matrix per atlas tile
// Point / spot shadow (3-4b): a spot light has one tile (its cone), a point light six (cube faces +x -x +y -y +z -z,
// picked by the largest axis toward the pixel). 3x3 taps of 2x2 hardware PCF inside the tile; the normal offset grows
// with the distance like the tile's texels do.
float LocalShadow(int first, bool spot, vec3 lightPos, vec3 world, vec3 ng, float offsetPerMetre) {
  vec3 d = world - lightPos;
  int tile = first;
  if (!spot) {
    vec3 a = abs(d);
    tile += a.x >= a.y && a.x >= a.z ? (d.x > 0.0 ? 0 : 1) : a.y >= a.z ? (d.y > 0.0 ? 2 : 3) : (d.z > 0.0 ? 4 : 5);
  }
  vec4 p = uLSM[tile] * vec4(world + ng * (offsetPerMetre * length(d)), 1.0);
  if (p.w <= 0.0) return 1.0;
  vec3 s = p.xyz / p.w * 0.5 + 0.5;
  if (s.z >= 1.0 || s.x < 0.0 || s.y < 0.0 || s.x > 1.0 || s.y > 1.0) return 1.0;
  int cols = int(uLocalShadow.x + 0.5);
  vec2 cell = vec2(float(tile % cols), float(tile / cols)), grid = uLocalShadow.xy;
  float t = 1.0 / uLocalShadow.z, sum = 0.0;
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      vec2 uv = clamp(s.xy + vec2(x, y) * t, vec2(t * 0.5), vec2(1.0 - t * 0.5));
      sum += textureLod(uLocalShadowMap, vec3((cell + uv) / grid, s.z), 0.0);
    }
  return sum / 9.0;
}
vec3 LocalLight(int i, vec3 world, vec3 ng, vec3 N, vec3 V, vec3 diffuse, vec3 f0, float a) { // light i of the light list
  vec4 lp = uLL[i * 4], lc = uLL[i * 4 + 1], ld = uLL[i * 4 + 2], lk = uLL[i * 4 + 3];
  if (lk.y > 1.5) return AreaLight(lp, lc, ld, lk, world, ng, N, V, diffuse, f0, a); // rect or tube (GFX-4)
  vec3 toL = lp.xyz - world;
  float d2 = max(dot(toL, toL), 1e-4);
  float range = max(lp.w, 1e-3);
  if (d2 >= range * range) return vec3(0.0);
  vec3 L = toL * inversesqrt(d2);
  float win = clamp(1.0 - pow(d2 / (range * range), 2.0), 0.0, 1.0);
  float atten = win * win / (d2 + 1.0); // windowed inverse square (no hard cut at the range)
  if (lk.y > 0.5) atten *= smoothstep(ld.w, lk.x, dot(-L, ld.xyz)); // spot cone
  if (atten <= 0.0) return vec3(0.0);
  if (lk.z > -0.5) atten *= LocalShadow(int(lk.z + 0.5), lk.y > 0.5, lp.xyz, world, ng, lk.w); // lk.z = first atlas tile
  if (fract(lk.y) > 0.2) atten *= ContactShadow(world, ng, L, min(uFlags.z, sqrt(d2)));
  return Shade(N, V, L, diffuse, f0, a) * lc.rgb * atten;
}
void ClusterLights(vec3 world, out uint first, out uint count) { // this pixel's cluster (Forward+, 3-5b)
  ivec2 tile = clamp(ivec2(gl_FragCoord.xy * uScreen.zw * uCluster.xy), ivec2(0), ivec2(uCluster.xy) - 1);
  float z = max(dot(world - uCamPos.xyz, uCamFwd.xyz), uCluster2.x);
  int slice = clamp(int(log(z / uCluster2.x) * uCluster2.y), 0, int(uCluster.z) - 1);
  int c = (slice * int(uCluster.y) + tile.y) * int(uCluster.x) + tile.x;
  first = uCl[c * 2];
  count = uCl[c * 2 + 1];
}
// Parallax (GFX-6): the material reads its textures where the view ray meets the height surface, not at the mesh's own
// UV, so from here on vUV is that point.
layout(binding = 20) uniform sampler2D uHeightMap;
vec2 gUV;
vec2 MeshUV() { return vUV; }
#define vUV gUV
#SURFACE_FN
// Walks the view ray down into the height field (linear steps, more at grazing angles, then halving), and from the point
// it meets, walks toward the sun to see whether the surface's own relief is in the way. The depth shrinks to nothing as
// it gets close to a pixel in size, leaving the normal map.
vec3 gParN; // the height field's own normal (used when there is no normal map)
float gParSun = 1.0;
void Parallax(vec2 uv0, vec3 dpx, vec3 dpy, vec2 duvx, vec2 duvy) {
  float det = duvx.x * duvy.y - duvy.x * duvx.y;
  if (abs(det) < 1e-14) return;
  vec3 Pu = (dpx * duvy.y - dpy * duvx.y) / det, Pv = (dpy * duvx.x - dpx * duvy.x) / det; // metres per unit of UV
  float footprint = max(min(length(dpx), length(dpy)), 1e-6);
  float depth = uHeight.x * smoothstep(1.0, 3.0, uHeight.x / footprint);
  if (depth <= 0.0) return;
  vec3 n = normalize(vNormal) * (gl_FrontFacing ? 1.0 : -1.0);
  Pu -= n * dot(n, Pu);
  Pv -= n * dot(n, Pv);
  float uu = dot(Pu, Pu), uv = dot(Pu, Pv), vv = dot(Pv, Pv), g = uu * vv - uv * uv;
  if (g <= 1e-20) return;
  // UV moved per metre gone down, along a direction that points out of the surface
  #define UV_PER_DEPTH(D) (vec2(vv * dot(D, Pu) - uv * dot(D, Pv), uu * dot(D, Pv) - uv * dot(D, Pu)) / (g * max(dot(D, n), 0.06)))
  #define DEPTH_AT(X) ((1.0 - textureGrad(uHeightMap, X, duvx, duvy).r) * depth)
  vec3 V = normalize(uCamPos.xyz - vWorld);
  vec2 rate = -UV_PER_DEPTH(V);
  int steps = int(mix(uFog2.y, max(uFog2.y * 0.25, 8.0), clamp(dot(V, n), 0.0, 1.0)) + 0.5);
  float dz = depth / float(steps), z = 0.0, d = DEPTH_AT(uv0);
  for (int i = 0; i < steps && z < d; ++i) {
    z += dz;
    d = DEPTH_AT(uv0 + rate * z);
  }
  float lo = max(z - dz, 0.0), hi = z; // the ray is above the field at lo, in it at hi
  for (int i = 0; i < 6 && hi > 0.0; ++i) {
    float mid = 0.5 * (lo + hi);
    if (mid < DEPTH_AT(uv0 + rate * mid)) lo = mid;
    else hi = mid;
  }
  gUV = uv0 + rate * hi;
  gParallax = true;
  vec2 e = max(abs(duvx) + abs(duvy), 1.0 / vec2(textureSize(uHeightMap, 0)));
  float hu = (DEPTH_AT(gUV - vec2(e.x, 0.0)) - DEPTH_AT(gUV + vec2(e.x, 0.0))) / (2.0 * e.x);
  float hv = (DEPTH_AT(gUV - vec2(0.0, e.y)) - DEPTH_AT(gUV + vec2(0.0, e.y))) / (2.0 * e.y);
  gParN = normalize(n - (Pu * (vv * hu - uv * hv) + Pv * (uu * hv - uv * hu)) / g);
  vec3 L = normalize(uToLight.xyz);
  if (dot(L, n) > 0.0 && hi > 0.0) {
    vec2 sun = UV_PER_DEPTH(L);
    float blocked = 0.0;
    for (int i = 0; i < 16; ++i) {
      float up = (float(i) + 0.5) / 16.0, zr = hi * (1.0 - up); // the ray's depth
      float over = (zr - DEPTH_AT(gUV + sun * (hi - zr))) / depth; // the field stands this far above the ray
      blocked = max(blocked, over * (1.0 - up));
    }
    gParSun = 1.0 - clamp(blocked * 8.0, 0.0, 1.0);
  }
  #undef UV_PER_DEPTH
  #undef DEPTH_AT
}
// (another literal: MSVC limits one to 16380 bytes)
)" R"(// Material kinds (GFX-3): clear coat, skin, cloth sheen and anisotropy on top of Brdf. A surface with none of them
// takes Brdf itself, so its picture is unchanged.
bool gKinds = false;
vec3 gT = vec3(1.0, 0.0, 0.0), gB = vec3(0.0, 0.0, 1.0), gNg = vec3(0.0, 1.0, 0.0); // tangent frame (turned), surface normal
// How much of a white environment the sheen lobe returns (fitted to the Charlie / Neubelt integral for roughness 0.4
// to 1, never below it): the layer under it keeps only the rest, so no energy is added.
float SheenAlbedo(float v, float r) {
  float s = sqrt(v);
  float e = 0.6354 - 0.5464 * r - 0.6051 * r * r + s * (-0.4674 - 8.9877 * r + 9.3372 * r * r) + v * (-2.5752 + 16.228 * r - 15.023 * r * r) +
            v * v * (-5.6476 + 5.67 * r);
  return min(exp(e) + 0.025, 1.0);
}
vec3 Shade(vec3 N, vec3 V, vec3 L, vec3 diffuse, vec3 f0, float a) {
  if (!gKinds) return Brdf(N, V, L, diffuse, f0, a);
  vec3 H = normalize(V + L);
  float NoL = max(dot(N, L), 0.0), NoV = max(dot(N, V), 1e-4), NoH = max(dot(N, H), 0.0), VoH = max(dot(V, H), 0.0);
  vec3 F = F_Schlick(VoH, f0);
  vec3 wrapped = vec3(NoL); // skin: light reaches past the terminator, more so in the colour that travels under it
  if (gKind.skin > 0.0) {
    vec3 w = gKind.skin * gKind.skinColor * 0.5;
    wrapped = clamp((vec3(dot(N, L)) + w) / ((1.0 + w) * (1.0 + w)), 0.0, 1.0);
  }
  float spec;
  if (gKind.aniso != 0.0) { // Burley's anisotropic GGX with its height-correlated visibility
    float at = max(a * (1.0 + gKind.aniso), 0.001), ab = max(a * (1.0 - gKind.aniso), 0.001), a2 = at * ab;
    vec3 d = vec3(ab * dot(gT, H), at * dot(gB, H), a2 * NoH);
    float w2 = a2 / max(dot(d, d), 1e-12);
    float lv = NoL * length(vec3(at * dot(gT, V), ab * dot(gB, V), NoV)), ll = NoV * length(vec3(at * dot(gT, L), ab * dot(gB, L), NoL));
    spec = a2 * w2 * w2 / PI * 0.5 / max(lv + ll, 1e-5);
  } else
    spec = D_GGX(NoH, a) * V_SmithGGX(NoV, NoL, a);
  vec3 c = diffuse / PI * (1.0 - F) * wrapped + spec * F * NoL;
  if (gKind.sheen > 0.0) {
    float r = gKind.sheenRough, ia = 1.0 / (r * r);
    float D = (2.0 + ia) * pow(max(1.0 - NoH * NoH, 0.0078125), ia * 0.5) / (2.0 * PI);
    float Vs = 1.0 / max(4.0 * (NoL + NoV - NoL * NoV), 1e-4);
    float peak = max(gKind.sheenColor.r, max(gKind.sheenColor.g, gKind.sheenColor.b));
    c = c * (1.0 - gKind.sheen * peak * SheenAlbedo(NoV, r)) + gKind.sheenColor * (gKind.sheen * D * Vs * NoL);
  }
  if (gKind.coat > 0.0) { // a clear layer over everything, lit on the surface's own normal (not the normal map's)
    float ac = gKind.coatRough * gKind.coatRough;
    float Fc = (0.04 + 0.96 * pow(max(1.0 - VoH, 0.0), 5.0)) * gKind.coat;
    float NoLg = max(dot(gNg, L), 0.0);
    c = c * (1.0 - Fc) + D_GGX(max(dot(gNg, H), 0.0), ac) * min(0.25 / max(VoH * VoH, 1e-4), 1.0) * Fc * NoLg;
  }
  return c;
}
// (the shader text continues in a second literal: MSVC limits one to 16380 bytes)
)" R"(// Area lights (GFX-4). `lc` is the whole emitter's intensity x colour. Diffuse light is integrated exactly (the part
// of the emitter above the surface's horizon); the highlight is integrated numerically, with the few samples gathered
// around the point of the emitter nearest the mirror direction (a Cauchy warp, about as wide as the lobe there). Far
// away both are a point light of the same intensity, and like one the light ends smoothly at its range.
vec3 RectIrradiance(vec3 n, vec3 corner[4]) { // x: polygon form factor of the clipped rectangle (projected solid angle)
  vec3 poly[5];
  int count = 0;
  for (int i = 0; i < 4; ++i) {
    vec3 p = corner[i], q = corner[(i + 1) % 4];
    float dp = dot(p, n), dq = dot(q, n);
    if (dp >= 0.0) poly[count++] = p;
    if ((dp >= 0.0) != (dq >= 0.0)) poly[count++] = mix(p, q, dp / (dp - dq));
  }
  vec3 F = vec3(0.0);
  for (int i = 0; i < count; ++i) {
    vec3 p = normalize(poly[i]), q = normalize(poly[(i + 1) % count]);
    vec3 cr = cross(p, q);
    float len = length(cr);
    if (len > 1e-6) F += cr / len * atan(len, dot(p, q));
  }
  return F * 0.5;
}
float LineIrradiance(vec3 n, vec3 p0, vec3 p1) { // integral of cos / r^2 along the segment, per metre of it
  float h0 = dot(n, p0), h1 = dot(n, p1);
  if (h0 <= 0.0 && h1 <= 0.0) return 0.0;
  float len = max(length(p1 - p0), 1e-4);
  vec3 u = (p1 - p0) / len;
  float s0 = dot(p0, u), s1 = s0 + len, h2 = max(dot(p0, p0) - s0 * s0, 1e-4);
  vec3 perp = p0 - u * s0;
  float a0 = s0, b0 = s1; // the part above the surface's horizon
  if (h0 < 0.0) a0 = s0 + len * h0 / (h0 - h1);
  if (h1 < 0.0) b0 = s0 + len * h0 / (h0 - h1);
  float ra = sqrt(h2 + a0 * a0), rb = sqrt(h2 + b0 * b0);
  return (dot(n, perp) * (b0 / (h2 * rb) - a0 / (h2 * ra)) - dot(n, u) * (1.0 / rb - 1.0 / ra)) / len;
}
// Sample i of n on [-half, half], crowded around x0 with width w: x = position, y = its share of the length.
vec2 LobeSample(int i, int n, float halfLen, float x0, float w) {
  float u0 = atan((-halfLen - x0) / w), u1 = atan((halfLen - x0) / w);
  float t = w * tan(mix(u0, u1, (float(i) + 0.5) / float(n)));
  return vec2(x0 + t, (t * t + w * w) / w * (u1 - u0) / float(n));
}
// Highlight of one direction: GGX with the coat over it, per unit of intensity / distance^2.
vec3 AreaSpec(vec3 N, vec3 V, vec3 L, vec3 f0, float a) {
  float NoL = max(dot(N, L), 0.0);
  vec3 H = normalize(V + L);
  float VoH = max(dot(V, H), 0.0);
  vec3 spec = D_GGX(max(dot(N, H), 0.0), a) * V_SmithGGX(max(dot(N, V), 1e-4), NoL, a) * F_Schlick(VoH, f0) * NoL;
  if (gKinds && gKind.coat > 0.0) { // a softbox in car paint is the coat's highlight
    float ac = max(gKind.coatRough * gKind.coatRough, 0.002), Fc = (0.04 + 0.96 * pow(max(1.0 - VoH, 0.0), 5.0)) * gKind.coat;
    spec = spec * (1.0 - Fc) + vec3(D_GGX(max(dot(gNg, H), 0.0), ac) * min(0.25 / max(VoH * VoH, 1e-4), 1.0) * Fc * max(dot(gNg, L), 0.0));
  }
  return spec;
}
vec3 AreaLight(vec4 lp, vec4 lc, vec4 ld, vec4 lk, vec3 world, vec3 ng, vec3 N, vec3 V, vec3 diffuse, vec3 f0, float a) {
  float code = lk.y >= 8.0 ? lk.y - 8.0 : lk.y; // 2 rect, 3 tube, +2 reference; the fraction is the rect's turn
  int kind = int(code);
  bool rect = kind == 2 || kind == 4;
  vec3 c = lp.xyz - world;
  float dc2 = max(dot(c, c), 1e-4), range = max(lp.w, 1e-3);
  if (dc2 >= range * range) return vec3(0.0);
  float win = clamp(1.0 - pow(dc2 / (range * range), 2.0), 0.0, 1.0);
  float window = win * win; // the 1 / (d^2 + 1) falloff is applied per point of the emitter, never by its centre
  vec3 axis = ld.xyz, right = vec3(0.0), up = vec3(0.0);
  float hw = ld.w, hh = lk.x;
  if (rect) {
    vec3 t = normalize(cross(abs(axis.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0), axis)), b = cross(axis, t);
    float turn = fract(code) / 0.9 * 6.2831853;
    right = t * cos(turn) + b * sin(turn);
    up = cross(axis, right);
    if (dot(-c, axis) <= 0.0) return vec3(0.0); // behind the panel
  }
  float shadow = lk.z > -0.5 ? LocalShadow(int(lk.z + 0.5), true, lp.xyz, world, ng, lk.w) : 1.0;
  if (lk.y >= 8.0 && shadow > 0.0) shadow *= ContactShadow(world, ng, c * inversesqrt(dc2), min(uFlags.z, sqrt(dc2)));
  if (kind >= 4) { // reference: the emitter as many small ones
    vec3 sum = vec3(0.0);
    int nx = rect ? 24 : 128, ny = rect ? 24 : 1;
    for (int j = 0; j < ny; ++j)
      for (int i = 0; i < nx; ++i) {
        vec2 s = (vec2(i, j) + 0.5) / vec2(nx, ny) * 2.0 - 1.0;
        vec3 p = rect ? c + right * (s.x * hw) + up * (s.y * hh) : c + axis * (s.x * hw);
        float d2 = max(dot(p, p), 1e-4);
        vec3 Ls = p * inversesqrt(d2);
        float emit = rect ? max(dot(-Ls, axis), 0.0) : 1.0;
        sum += Shade(N, V, Ls, diffuse, f0, a) * emit / (d2 + 1.0); // each sample is a point light
      }
    return sum / float(nx * ny) * lc.rgb * window * shadow;
  }
  vec3 R = reflect(-V, N);
  if (gKinds && gKind.coat > 0.5) R = reflect(-V, gNg); // the coat's mirror is what one sees
  float lobe = gKinds && gKind.coat > 0.5 ? gKind.coatRough * gKind.coatRough : a;
  float irradiance; // per unit intensity
  vec3 spec = vec3(0.0);
  if (rect) {
    vec3 corner[4] = vec3[](c - right * hw - up * hh, c + right * hw - up * hh, c + right * hw + up * hh, c - right * hw + up * hh);
    irradiance = abs(dot(RectIrradiance(N, corner), N)) / max(4.0 * hw * hh, 1e-4);
    if (irradiance <= 0.0) return vec3(0.0); // wholly below the surface's horizon: no samples to take
    float facing = dot(R, axis);
    vec3 hit = abs(facing) > 1e-4 ? R * (dot(c, axis) / facing) : c;
    if (dot(hit, R) < 0.0) hit = R * sqrt(dc2); // the mirror direction leaves the plane behind: the nearest to where it looks
    vec3 d = hit - c;
    vec2 at = vec2(clamp(dot(d, right), -hw, hw), clamp(dot(d, up), -hh, hh));
    float dr = length(c + right * at.x + up * at.y);
    float w = max(2.0 * lobe * dr, 0.01);
    // fewer samples where the lobe is wide, fewest where the panel looks smaller than the lobe
    int n = max(hw, hh) < lobe * dr ? 2 : lobe > 0.12 ? 3 : 4;
    for (int j = 0; j < n; ++j) {
      vec2 sy = LobeSample(j, n, hh, at.y, w);
      for (int i = 0; i < n; ++i) {
        vec2 sx = LobeSample(i, n, hw, at.x, w);
        vec3 p = c + right * sx.x + up * sy.x;
        float d2 = max(dot(p, p), 1e-4);
        vec3 L = p * inversesqrt(d2);
        spec += AreaSpec(N, V, L, f0, a) * (max(dot(-L, axis), 0.0) * sx.y * sy.y / (d2 + 1.0));
      }
    }
    spec /= max(4.0 * hw * hh, 1e-4);
  } else {
    vec3 p0 = c - axis * hw, p1 = c + axis * hw;
    irradiance = LineIrradiance(N, p0, p1);
    if (irradiance <= 0.0) return vec3(0.0);
    float ra = dot(R, axis); // the point of the axis nearest the mirror ray
    float x0 = clamp((dot(R, c) * ra - dot(c, axis)) / max(1.0 - ra * ra, 1e-4), -hw, hw);
    float dn = max(length(c + axis * x0), 0.01);
    float wide = clamp(a + hh / (2.0 * dn), 0.0, 1.0); // the tube's thickness
    float w = max(2.0 * lobe * dn, 0.01);
    int n = hw < lobe * dn ? 2 : lobe > 0.12 ? 4 : 7;
    for (int i = 0; i < n; ++i) {
      vec2 sx = LobeSample(i, n, hw, x0, w);
      vec3 p = c + axis * sx.x;
      float d2 = max(dot(p, p), 1e-4);
      spec += AreaSpec(N, V, p * inversesqrt(d2), f0, wide) * (sx.y / (d2 + 1.0));
    }
    spec /= max(2.0 * hw, 1e-4);
  }
  // The exact integrals above fall off as 1 / d^2. A point light falls off as 1 / (d^2 + 1): the ratio of the two over
  // the emitter, sampled around its point nearest the pixel.
  vec2 near = vec2(clamp(-dot(c, rect ? right : axis), -hw, hw), rect ? clamp(-dot(c, up), -hh, hh) : 0.0);
  float dm = max(length(c + (rect ? right : axis) * near.x + up * near.y), 0.01);
  float hard = 0.0, soft = 0.0;
  int ny = rect ? 2 : 1, nx = rect ? 2 : 4;
  for (int j = 0; j < ny; ++j) {
    vec2 sy = rect ? LobeSample(j, ny, hh, near.y, dm) : vec2(0.0, 1.0);
    for (int i = 0; i < nx; ++i) {
      vec2 sx = LobeSample(i, nx, hw, near.x, dm);
      vec3 p = c + (rect ? right : axis) * sx.x + up * sy.x;
      float d2 = max(dot(p, p), 1e-4), q = max(dot(N, p), 0.0) * inversesqrt(d2) * sx.y * sy.y;
      if (rect) q *= max(dot(-p, axis), 0.0) * inversesqrt(d2);
      hard += q / d2;
      soft += q / (d2 + 1.0);
    }
  }
  irradiance *= hard > 0.0 ? soft / hard : dm * dm / (dm * dm + 1.0);
  vec3 Fd = F_Schlick(max(dot(N, V), 0.0), f0);
  vec3 color = diffuse / PI * (1.0 - Fd) * irradiance + spec;
  return color * lc.rgb * window * shadow;
}
#ifndef GL_ES
// GFX-13: the ray traced sun. What the rays did not look at (glass, water over the surface) keeps the shadow map.
float RaySun(float mapped) {
  float z = dot(vWorld - uCamPos.xyz, uCamFwd.xyz);
  // the four texels around this pixel that looked at this surface (a result of half the size does not bleed over edges)
  ivec2 size = textureSize(uRtSunLit, 0);
  vec2 at = gl_FragCoord.xy * uScreen.zw * vec2(size) - 0.5;
  ivec2 first = ivec2(floor(at));
  vec2 f = at - vec2(first);
  float sum = 0.0, weight = 0.0;
  for (int k = 0; k < 4; ++k) {
    ivec2 q = clamp(first + ivec2(k & 1, k >> 1), ivec2(0), size - 1);
    float seen = texelFetch(uRtSunInfo, q, 0).y;
    if (seen < 0.0 || abs(z - seen) > 0.04 * z + 0.04) continue;
    float w = ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y) + 1e-4;
    vec4 lit = texelFetch(uRtSunLit, q, 0);
    sum += lit.r * lit.a * w; // (rgb 1 = a hit of the sun; a = the share of them)
    weight += w;
  }
  return weight > 0.0 ? sum / weight * CloudShadow(vWorld) : mapped;
}
// GFX-11 from the GPU: the half-size light of the four texels around that looked at this surface (no bleeding over edges)
vec4 RayIndirect() {
  float z = dot(vWorld - uCamPos.xyz, uCamFwd.xyz);
  ivec2 size = textureSize(uRtGi, 0);
  vec2 at = gl_FragCoord.xy * uScreen.zw * vec2(size) - 0.5;
  ivec2 first = ivec2(floor(at));
  vec2 f = at - vec2(first);
  vec3 sum = vec3(0.0);
  float weight = 0.0;
  for (int k = 0; k < 4; ++k) {
    ivec2 q = clamp(first + ivec2(k & 1, k >> 1), ivec2(0), size - 1);
    float seen = texelFetch(uRtGiInfo, q, 0).y;
    if (seen < 0.0 || abs(z - seen) > 0.04 * z + 0.04) continue;
    float w = ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y) + 1e-4;
    sum += texelFetch(uRtGi, q, 0).rgb * w;
    weight += w;
  }
  return weight > 0.0 ? vec4(sum / weight, 1.0) : vec4(0.0);
}
#endif
)" R"(void main() {
  gKind = Kinds(uKindA.x, uKindA.y, uKindA.z, uKindC.rgb, uKindA.w, uKindB.rgb, uKindB.w, uKindC.w, uObjects[vObject].lightmap.w);
  // The surface and every derivative are taken before any branch (implicit LOD needs uniform control flow).
  vec2 uv0 = MeshUV();
  vec3 dpx = dFdx(vWorld), dpy = dFdy(vWorld);
  vec2 duvx = dFdx(uv0), duvy = dFdy(uv0);
  gUV = uv0;
  gDuvx = duvx;
  gDuvy = duvy;
  if (uHeight.x > 0.0 && uFog2.y > 0.5) Parallax(uv0, dpx, dpy, duvx, duvy);
  Surface surf = EvalSurface();

  vec4 base = surf.base;
  if (uParams.w > 0.5 && uParams.w < 1.5 && base.a < uExtra.z) discard; // alpha mask
  float alpha = uParams.w > 1.5 ? base.a : 1.0;
  vec3 emissive = surf.emissive;
  // debug view (queue 3-8, DebugView): 0 lit, 1 albedo, 2 normal, 3 rough, 4 metal, 5 depth, 6 shadow, 7 indirect,
  // 8 cascades, 9 ao, 10 lights, 11 unlit, 12 lighting only, 13 detail lighting, 14 reflections, 15 emissive,
  // 16 wireframe, 17 overdraw, 18 texel density, 19 LOD, 20 motion (16, 17, 20: drawn by their own passes)
  int view = int(uCounts.w + 0.5);
  if (view == 1) { oColor = vec4(base.rgb, 1.0); return; }
  if (view == 11) { oColor = vec4(base.rgb + emissive, 1.0); return; }
  if (view == 15) { oColor = vec4(emissive, 1.0); return; }
  if (view == 16 || view == 17 || view == 20) { oColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
  if (view == 18) { // base map texels per metre: blue too few, green ~512, red too many
    vec3 c = TexelDensityColor(vec2(textureSize(uBaseMap, 0)), uMaps.x > 0.5, dpx, dpy, duvx, duvy, vUV);
    oColor = vec4(pow(c, vec3(2.2)), 1.0);
    return;
  }
  if (uParams.z > 0.5 && view == 0) { oColor = vec4(Fog(base.rgb), alpha); return; }        // unlit material
  if (uCounts.y < 0.5 && view == 0) { oColor = vec4(Fog(base.rgb + emissive), alpha); return; }          // potato tier: no lighting
  if (uCounts.y < 1.5 && view == 0) { oColor = vec4(Fog(base.rgb * vLit + emissive), alpha); return; }   // low tier: per vertex

  vec3 ng = normalize(vNormal);
  // Tangent frame: from the mesh when it has tangents, otherwise from screen-space UV derivatives
  // (the glTF sample viewer's approach); bitangent = cross(N, T) * w.
  float det = duvx.x * duvy.y - duvy.x * duvx.y;
  vec3 t = (duvy.y * dpx - duvx.y * dpy) / (abs(det) > 1e-12 ? det : 1e-12);
  float w = 1.0;
  if (vTangent.w != 0.0) { t = vTangent.xyz; w = vTangent.w; }
  t = t - ng * dot(ng, t);
  t = dot(t, t) > 1e-16 ? normalize(t) : vec3(1.0, 0.0, 0.0);
  vec3 b = cross(ng, t) * w;
  if (!gl_FrontFacing) { t = -t; b = -b; ng = -ng; }
  vec3 N = ng;
  if (surf.hasNormal && view != 12) { // lighting only: the bare surface
    N = normalize(mat3(t, b, ng) * surf.normalTS);
  } else if (gParallax && view != 12)
    N = gParN;

  if (uDecal.x > 0.5 && view == 0 && uParams.w < 1.5) { // GFX-14: what the decals painted here (opaque surfaces)
    vec2 dUV = gl_FragCoord.xy * uScreen.zw;
    vec4 da = textureLod(uDecalA, dUV, 0.0);
    if (da.a > 0.0) {
      base.rgb = mix(base.rgb, da.rgb, da.a);
      vec4 dn = textureLod(uDecalN, dUV, 0.0); // rg: the tilted normal (octahedral) when a normal map painted it; b: roughness; a: 0.1 + 0.4 metallic, or 0.55 + 0.45 metallic with a normal
      if (dn.a > 0.0) {
        bool withN = dn.a > 0.52;
        if (withN) {
          vec2 e = dn.rg * 2.0 - 1.0;
          vec3 dnv = vec3(e, 1.0 - abs(e.x) - abs(e.y));
          if (dnv.z < 0.0) dnv.xy = (1.0 - abs(dnv.yx)) * vec2(dnv.x >= 0.0 ? 1.0 : -1.0, dnv.y >= 0.0 ? 1.0 : -1.0);
          N = normalize(mix(N, normalize(dnv), da.a));
        }
        surf.rough = mix(surf.rough, dn.b, da.a);
        surf.metallic = mix(surf.metallic, withN ? (dn.a - 0.55) / 0.45 : (dn.a - 0.1) / 0.4, da.a);
      }
    }
  }
  vec3 V = normalize(uCamPos.xyz - vWorld), L = normalize(uToLight.xyz), H = normalize(V + L);
  float NoV = max(dot(N, V), 1e-4), NoL = max(dot(N, L), 0.0), NoH = max(dot(N, H), 0.0), VoH = max(dot(V, H), 0.0);
  float metallic = surf.metallic, rough = surf.rough;
  metallic = clamp(metallic, 0.0, 1.0);
  rough = clamp(rough, 0.045, 1.0);
  if (view == 12 || view == 13) { base.rgb = vec3(0.5); metallic = 0.0; emissive = vec3(0.0); } // grey: the light alone
  if (view == 19) {
    vec3 c = LodColor(int(uObjects[vObject].lightmap.y + 0.5), max(dot(ng, normalize(uToLight.xyz)), 0.0));
    oColor = vec4(pow(c, vec3(2.2)), 1.0);
    return;
  }
  float a = rough * rough;
  gNg = ng;
  gKind.coat = clamp(gKind.coat, 0.0, 1.0);
  gKind.coatRough = clamp(gKind.coatRough, 0.045, 1.0);
  gKind.skin = clamp(gKind.skin, 0.0, 1.0);
  gKind.sheen = clamp(gKind.sheen, 0.0, 1.0);
  gKind.sheenColor = clamp(gKind.sheenColor, 0.0, 1.0);
  gKind.sheenRough = clamp(gKind.sheenRough, 0.4, 1.0);
  gKind.aniso = clamp(gKind.aniso, -0.98, 0.98);
  gKinds = view != 12 && (gKind.coat > 0.0 || gKind.skin > 0.0 || gKind.sheen > 0.0 || gKind.aniso != 0.0);
  if (gKinds && gKind.aniso != 0.0) {
    vec3 turned = t * cos(gKind.anisoAngle) + b * sin(gKind.anisoAngle);
    gT = normalize(turned - N * dot(N, turned));
    gB = cross(N, gT) * w;
  }
  int probe = int(uExtra.w + 0.5);
  vec3 ambient = ProbeIrradiance(probe, N);             // GI Tier 0: probe (or sky) light from every direction
  if (InVolume(vWorld)) {                               // inside a probe volume: blended per pixel, nudged off the surface
    vec3 cell = (uVolMax.xyz - uVolMin.xyz) / max(uVolCount.xyz, vec3(1.0));
    ambient = VolumeIrradiance(vWorld + ng * 0.25 * min(cell.x, min(cell.y, cell.z)), N);
  }
  if (uObjects[vObject].lightmap.x > 0.5) ambient = textureLod(uLightmap, vLightUV, 0.0).rgb; // baked (GI Tier 0-C)
  else if (uRt.z > 0.5) {
    vec4 gi = textureLod(uRtGi, gl_FragCoord.xy * uScreen.zw, 0.0);
#ifndef GL_ES
    if (uRtSun.y > 0.5) gi = RayIndirect();
#endif
    ambient = uRt.w > 1.5 ? gi.rgb : uRt.w > 0.5 ? vec3(gi.a) : mix(ambient, gi.rgb, gi.a); } // GFX-11: near light by rays, the rest is the probe's
  float ssao = uFlags.x > 0.5 ? textureLod(uSSAO, gl_FragCoord.xy * uScreen.zw, 0.0).r : 1.0;
  uint lightFirst = 0u, lightCount = uint(uCluster.w + 0.5);
  if (uCluster2.z > 0.5) ClusterLights(vWorld, lightFirst, lightCount);
  if (view >= 2 && view <= 10) {
    float heat = clamp(float(lightCount) / 16.0, 0.0, 1.0); // lights this pixel evaluates: blue 0, green 8, red 16+
    vec3 d = view == 10 ? (lightCount == 0u ? vec3(0.05) : mix(mix(vec3(0.1, 0.2, 1.0), vec3(0.1, 1.0, 0.2), min(heat * 2.0, 1.0)),
                                                              vec3(1.0, 0.15, 0.1), max(heat * 2.0 - 1.0, 0.0)))
           : view == 2 ? N * 0.5 + 0.5 : view == 3 ? vec3(rough) : view == 4 ? vec3(metallic)
           : view == 5 ? vec3(clamp(log2(1.0 + length(vWorld - uCamPos.xyz)) / log2(201.0), 0.0, 1.0)) // 0..200 m, log
           : view == 7 ? ambient / (1.0 + ambient)                                                   // indirect light, compressed
           : view == 9 ? vec3(ssao)                                                                 // ambient occlusion
           : view == 8 ? (uShadow.x < 0.5 ? vec3(0.3)
                          : vec3[](vec3(1.0, 0.35, 0.3), vec3(0.35, 1.0, 0.35), vec3(0.35, 0.5, 1.0), vec3(1.0, 0.9, 0.3))[ShadowCascade(vWorld)]
                            * (0.4 + 0.6 * ShadowFactor(vWorld, ng)))                              // shadow cascades, darkened in shadow
           :
#ifndef GL_ES
             uRtSun.x > 0.5 ? vec3(RaySun(ShadowFactor(vWorld, ng))) :
#endif
             vec3(ShadowFactor(vWorld, ng));
    oColor = vec4(pow(d, vec3(2.2)), 1.0); // data, not colour: undo the display curve applied in post
    return;
  }
  vec3 f0 = mix(vec3(0.04), base.rgb, metallic), diffuse = base.rgb * (1.0 - metallic);
  float sunlit = ShadowFactor(vWorld, ng);
#ifndef GL_ES
  if (uRtSun.x > 0.5) sunlit = RaySun(sunlit);
#endif
  if (gKinds && gKind.skin > 0.0) // where skin turns away from the sun the shadow map would only cut off the wrapped light
    sunlit = mix(sunlit, 1.0, gKind.skin * (1.0 - smoothstep(-0.1, 0.35, dot(ng, L))));
  sunlit *= gParSun; // the relief shadows itself (GFX-6)
  if (uFlags.y > 0.5 && sunlit > 0.0) sunlit *= ContactShadow(vWorld, ng, L, uFlags.z);
  vec3 color = Shade(N, V, L, diffuse, f0, a) * uLight.rgb * sunlit;
  if (uCluster2.z > 0.5)
    for (uint k = 0u; k < lightCount; ++k) color += LocalLight(int(uCl[lightFirst + k]), vWorld, ng, N, V, diffuse, f0, a);
  else
    for (uint k = 0u; k < lightCount; ++k) color += LocalLight(int(k), vWorld, ng, N, V, diffuse, f0, a);
  vec3 R = reflect(-V, N);
  if (view == 14) { // a mirror
    vec3 mirror = ProbeSpecular(probe, R, vWorld, 0.045);
    if (uRt.x > 0.5) { vec4 rtr = textureLod(uRtRefl, gl_FragCoord.xy * uScreen.zw, 0.0); mirror = uRt.y > 0.5 ? vec3(rtr.a) : mix(mirror, rtr.rgb, rtr.a); } // (uRt.y: BDG_RTREFLECT_ALPHA shows the confidence)
    oColor = vec4(min(mirror, vec3(60000.0)), 1.0);
    return;
  }
  if (gKinds && gKind.aniso != 0.0) { // brushed metal and hair mirror the world stretched across the grain
    vec3 grain = gKind.aniso >= 0.0 ? gB : gT;
    vec3 across = cross(cross(grain, V), grain);
    R = reflect(-V, normalize(mix(N, normalize(across), abs(gKind.aniso) * clamp(1.5 * sqrt(rough), 0.0, 1.0))));
  }
  vec3 env = ProbeSpecular(probe, R, vWorld, rough);   // and what the surface mirrors, blurred by roughness
  if (uRt.x > 0.5 && view == 0 && !(gKinds && gKind.coat > 0.5)) { // GFX-10: what rays found off screen, under the SSR below (where the picture has it, SSR wins; at its fading edge both mix)
    vec4 rtr = textureLod(uRtRefl, gl_FragCoord.xy * uScreen.zw, 0.0);
    env = mix(env, rtr.rgb, rtr.a * (1.0 - smoothstep(0.55, 0.65, rough)));
  }
  if (uSsr.x > 0.5 && view == 0 && !(gKinds && gKind.coat > 0.5)) { // (under a coat the march is the coat's) // screen-space reflection where the ray finds the picture; the probe elsewhere
    if (uRt.x > 0.5 && rough < 0.1) gSsrJitter = 0.0; // the march's noise would speckle the sharp reflection the rays laid under it
    vec4 ssr = TraceSSR(vWorld, ng, R, rough);
    if (uRt.x > 0.5 && view == 0) { // a march that "hit" something behind an object shows a colour the rays know is not there
      vec4 rtr = textureLod(uRtRefl, gl_FragCoord.xy * uScreen.zw, 0.0);
      float seen = dot(ssr.rgb, vec3(0.2126, 0.7152, 0.0722)), known = dot(rtr.rgb, vec3(0.2126, 0.7152, 0.0722));
      ssr.a *= 1.0 - rtr.a * smoothstep(0.35, 0.7, abs(seen - known) / (max(seen, known) + 0.01)) * (1.0 - smoothstep(0.15, 0.4, rough));
    }
    env = mix(env, ssr.rgb, ssr.a);
  }
  vec2 ab = EnvBRDFApprox(NoV, rough);
  float ao = surf.occlusion * ssao; // occlusion dims indirect light only
  if (!gKinds)
    color += (diffuse * ambient + env * (f0 * ab.x + ab.y)) * ao;
  else {
    vec3 indirect = diffuse * ambient + env * (f0 * ab.x + ab.y);
    if (gKind.sheen > 0.0) {
      float k = gKind.sheen * SheenAlbedo(NoV, gKind.sheenRough);
      indirect = indirect * (1.0 - k * max(gKind.sheenColor.r, max(gKind.sheenColor.g, gKind.sheenColor.b))) + gKind.sheenColor * ambient * k;
    }
    if (gKind.coat > 0.0) {
      vec3 Rc = reflect(-V, ng);
      vec3 mirrored = ProbeSpecular(probe, Rc, vWorld, gKind.coatRough);
      if (uSsr.x > 0.5 && view == 0 && gKind.coat > 0.5) {
        float jitter = gSsrJitter, thick = gSsrThick;
        gSsrJitter = 0.0, gSsrThick = 3.0; // a sharp mirror shows the march's noise: none, and a thicker surface
        vec4 ssr = TraceSSR(vWorld, ng, Rc, gKind.coatRough);
        gSsrJitter = jitter, gSsrThick = thick;
        mirrored = mix(mirrored, ssr.rgb, ssr.a);
      }
      float Fc = (0.04 + 0.96 * pow(max(1.0 - max(dot(ng, V), 0.0), 0.0), 5.0)) * gKind.coat;
      indirect = indirect * (1.0 - Fc) + mirrored * Fc;
    }
    color += indirect * ao;
  }
  color += emissive;
  // Linear light; tone mapping and display encoding happen in post. Capped below the half-float maximum: a sharp
  // highlight of a point light (GGX on a mirror) would otherwise turn into inf in the RGBA16F target and its mips.
  oColor = vec4(min(Fog(color), vec3(60000.0)), alpha);
}
)";

const char* kWaterVS = R"(#version 450 core
#FRAME_UBO
#WATER_COMMON
layout(location = 0) in vec3 aPos; // x, z in -1..1
out vec3 vWorld; out vec2 vRest;
void main() {
  // vertices crowd where the camera is (squared spacing), and never leave the rectangle
  vec2 eye = clamp(uCamPos.xz - uWRect.xz, -uWSize.xy, uWSize.xy);
  vec2 q = aPos.xz * abs(aPos.xz);
  vec2 local = mix(eye, sign(aPos.xz) * uWSize.xy, abs(q));
  vec2 p = uWRect.xz + local;
  vec3 d = vec3(0.0);
  for (int i = 0; i < 4; ++i) {
    float phase = uW[i].z * (dot(uW[i].xy, p) - uWs[i].x * uWMisc.x);
    d.xz += uWs[i].y * uW[i].w * uW[i].xy * cos(phase);
    d.y += uW[i].w * sin(phase);
  }
  // the rim stays put so the sheet keeps its outline
  vec2 rim = smoothstep(vec2(0.0), vec2(0.5), uWSize.xy - abs(local));
  d.xz *= rim;
  vRest = p;
  vWorld = vec3(p.x + d.x, uWRect.y + d.y, p.y + d.z);
  gl_Position = uViewProj * vec4(vWorld, 1.0);
}
)";
const char* kWaterFS = R"(#version 450 core
#FRAME_UBO
#WATER_COMMON
in vec3 vWorld; in vec2 vRest;
out vec4 oColor;
layout(binding = 0) uniform sampler2D uRefraction; // the opaque picture behind the water
layout(binding = 8) uniform sampler2D uSSAO;
layout(binding = 10) uniform sampler2D uGeoSSR;
layout(binding = 11) uniform sampler2D uPrevColor;
#SSR_FN
#LIGHT_FN
float Hash(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
vec3 Noise(vec2 p) { // value noise and its gradient
  vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
  float a = Hash(i), b = Hash(i + vec2(1, 0)), c = Hash(i + vec2(0, 1)), d = Hash(i + vec2(1, 1));
  return vec3(a + (b - a) * u.x + (c - a) * u.y + (a - b - c + d) * u.x * u.y, du * (vec2(b - a, c - a) + (a - b - c + d) * u.yx));
}
void main() {
  float t = uWMisc.x, dist = length(vWorld - uCamPos.xyz);
  // wave slope from the same four waves, then two sheets of small ripples that fade with distance
  vec2 slope = vec2(0.0);
  float crest = 0.0, height = 0.0;
  for (int i = 0; i < 4; ++i) {
    float phase = uW[i].z * (dot(uW[i].xy, vRest) - uWs[i].x * t);
    slope += uW[i].xy * (uW[i].z * uW[i].w) * cos(phase);
    crest += uW[i].w * sin(phase);
    height += uW[i].w;
  }
  float fine = 1.0 / (1.0 + dist * 0.04);
  vec3 n1 = Noise(vRest * 1.3 + vec2(t * 0.55, t * 0.31)), n2 = Noise(vRest * 3.7 - vec2(t * 0.72, -t * 0.93));
  slope += (n1.yz * 0.09 + n2.yz * 0.045) * fine;
  vec3 N = normalize(vec3(-slope.x, 1.0, -slope.y));
  vec3 V = normalize(uCamPos.xyz - vWorld), L = normalize(uToLight.xyz);
  bool below = uCamPos.y < uWRect.y + crest; // looking at the surface from inside the water
  if (below) N = -N;
  float NoV = max(dot(N, V), 1e-3);
  vec2 screen = gl_FragCoord.xy * uScreen.zw;
  float viewZ = dot(vWorld - uCamPos.xyz, uCamFwd.xyz), perZ = dist / max(viewZ, 1e-3);
  // refraction: what is behind, bent by the slope (never something in front of the surface)
  vec2 bent = screen + N.xz * 0.035 / (1.0 + dist * 0.12);
  float behind = textureLod(uGeoSSR, bent, 0.0).w;
  if (behind < viewZ) { bent = screen; behind = textureLod(uGeoSSR, screen, 0.0).w; }
  vec3 refracted = textureLod(uRefraction, bent, 0.0).rgb;
  float thick = max(behind - viewZ, 0.0) * perZ;  // metres of water along the view
  float straight = max(textureLod(uGeoSSR, screen, 0.0).w - viewZ, 0.0) * perZ * abs(V.y); // metres under this point
  float sun = ShadowFactor(vWorld, vec3(0.0, 1.0, 0.0));
  vec3 skyLight = ProbeIrradiance(0, vec3(0.0, 1.0, 0.0));
  vec3 lit = skyLight + uLight.rgb * max(L.y, 0.0) * sun / PI;
  // absorption: red goes first, on the way down to what is seen and on the way back to the eye
  vec3 absorb = vec3(1.6, 0.9, 0.75) / max(uWSize.z, 0.05);
  vec3 keep = exp(-thick * absorb);
  float sunk = thick * abs(V.y); // metres the seen point lies under the surface
  vec3 down = exp(-sunk * absorb);
  vec3 body = mix(uWShallow.rgb, uWDeep.rgb, 1.0 - keep.g) * lit * 2.0;
  // little water above scatters little: things just under the surface stay clear, deeper water keeps its full colour
  float veil = mix(0.2, 1.0, smoothstep(0.0, uWSize.z * 0.75, sunk));
  vec3 color = refracted * keep * down + body * (1.0 - keep) * veil;
  // light through the crests toward the sun
  float back = pow(max(dot(V, -vec3(L.x, 0.0, L.z)), 0.0), 3.0) * clamp(crest / max(height, 1e-3) * 0.5 + 0.5, 0.0, 1.0);
  color += uWShallow.rgb * uLight.rgb * back * 0.12 * sun * min(height * 4.0, 1.0);
  vec3 R = reflect(-V, N);
  if (R.y < 0.02 && !below) R = normalize(vec3(R.x, 0.02, R.z)); // never mirror what is under the surface
  float rough = clamp(uWMisc.y + (1.0 - fine) * 0.15, 0.02, 1.0);
  vec3 mirror = ProbeSpecular(0, R, vWorld, rough);
  if (uSsr.x > 0.5 && !below) {
    gSsrJitter = 0.0;
    gSsrThick = 3.0;
    vec3 calm = reflect(-V, normalize(mix(vec3(0.0, 1.0, 0.0), N, 0.45))); // the march follows the swell, less the ripples
    vec4 ssr = TraceSSR(vWorld, vec3(0.0, 1.0, 0.0), vec3(calm.x, max(calm.y, 0.02), calm.z), rough);
    mirror = mix(mirror, ssr.rgb, ssr.a);
  }
  float F = 0.02 + 0.98 * pow(max(1.0 - NoV, 0.0), 5.0);
  if (below) { // from inside: past the critical angle it mirrors the water, else the world above shows through
    float tir = smoothstep(0.62, 0.72, 1.0 - NoV * NoV);
    color = mix(refracted, uWDeep.rgb * lit * 2.0, max(tir, F));
  } else {
    color = mix(color, mirror, F);
    vec3 H = normalize(V + L);
    float a = rough * rough, NoL = max(dot(N, L), 0.0);
    color += uLight.rgb * sun * D_GGX(max(dot(N, H), 0.0), max(a, 0.012)) * V_SmithGGX(NoV, NoL, a) *
             (0.02 + 0.98 * pow(max(1.0 - max(dot(V, H), 0.0), 0.0), 5.0)) * NoL;
  }
  // shore foam where the water is thin, broken up by noise; a little on the highest crests of big waves
  if (uWSize.w > 0.0 && !below) {
    float shore = 1.0 - smoothstep(0.0, uWSize.w, straight);
    float lace = Noise(vRest * 2.6 + vec2(t * 0.2, -t * 0.15)).x * 0.65 + Noise(vRest * 7.0 - vec2(t * 0.3)).x * 0.35;
    float line = shore * (0.6 + 0.4 * sin(straight / uWSize.w * 14.0 - t * 1.8));
    float f = smoothstep(1.0 - line, 1.25 - line, lace) * shore + smoothstep(0.55, 0.95, crest / max(height, 1e-3)) * smoothstep(0.15, 0.6, height) * lace * 0.6;
    color = mix(color, lit * 0.75, clamp(f, 0.0, 1.0));
  }
  if (!below) color = mix(refracted, color, smoothstep(0.0, 0.06, straight)); // no hard edge where water meets ground
  oColor = vec4(min(Fog(color), vec3(60000.0)), 1.0);
}
)";
// The camera inside the water: what it sees fades into the water's colour with the distance.
const char* kUnderwaterFS = R"(#version 450 core
#FRAME_UBO
#WATER_COMMON
layout(binding = 0) uniform sampler2D uScene;
layout(binding = 1) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
void main() {
  vec4 p = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
  vec3 ray = normalize(p.xyz / p.w - uCamPos.xyz);
  float dist = textureLod(uGeo, vUV, 0.0).w / max(dot(ray, uCamFwd.xyz), 1e-3);
  if (ray.y > 1e-4) dist = min(dist, (uWRect.y - uCamPos.y) / ray.y); // water ends at the surface
  vec3 keep = exp(-max(dist, 0.0) * vec3(1.6, 0.9, 0.75) / max(uWSize.z * 2.0, 0.05));
  float sink = exp(-max(uWRect.y - uCamPos.y, 0.0) / max(uWSize.z * 3.0, 0.05)); // darker further down
  vec3 light = (mix(uGround.rgb, uZenith.rgb, 0.8) + uLight.rgb * max(normalize(uToLight.xyz).y, 0.0) / 3.14159265) * sink;
  vec3 body = mix(uWShallow.rgb, uWDeep.rgb, 0.65) * light * 2.0;
  oColor = vec4(textureLod(uScene, vUV, 0.0).rgb * keep + body * (1.0 - keep), 1.0);
}
)";
// Low tiers: a flat tinted sheet, no copy of the picture and no prepass.
const char* kWaterSimpleFS = R"(#version 450 core
#FRAME_UBO
#WATER_COMMON
in vec3 vWorld; in vec2 vRest;
out vec4 oColor;
void main() {
  vec3 V = normalize(uCamPos.xyz - vWorld);
  float F = 0.02 + 0.98 * pow(1.0 - clamp(abs(V.y), 0.0, 1.0), 5.0);
  vec3 light = mix(uGround.rgb, uZenith.rgb, 0.8) + uLight.rgb * max(normalize(uToLight.xyz).y, 0.0) / 3.14159265;
  vec3 c = mix(mix(uWShallow.rgb, uWDeep.rgb, 0.5) * light * 2.0, uHorizon.rgb, F);
  if (uFog.w > 0.0) c = mix(uFog.rgb, c, exp(-max(length(vWorld - uCamPos.xyz) - uFog2.x, 0.0) * uFog.w));
  oColor = vec4(c, 0.8);
}
)";

// Editor grid on y = 0 around the camera. Colours are display values (the target holds display-encoded colour).
const char* kGridVS = R"(#version 450 core
#FRAME_UBO
layout(location = 0) in vec3 aPos;
out vec3 vWorld;
void main() {
  float r = clamp(abs(uCamPos.y) * 40.0, 60.0, 1500.0);
  vWorld = vec3(uCamPos.x + aPos.x * r, 0.0, uCamPos.z + aPos.z * r);
  // Lifted a hair above y = 0 so it stays visible on a ground plane at the same height (no z-fighting).
  float lift = 0.0015 * clamp(abs(uCamPos.y), 1.0, 1000.0);
  gl_Position = uViewProj * vec4(vWorld + vec3(0.0, lift, 0.0), 1.0);
}
)";
const char* kGridFS = R"(#version 450 core
#FRAME_UBO
in vec3 vWorld;
out vec4 oColor;
float Lines(vec2 p, float spacing, float width) {
  vec2 c = p / spacing, d = fwidth(c);
  vec2 g = abs(fract(c - 0.5) - 0.5) / max(d, vec2(1e-6));
  return 1.0 - min(min(g.x, g.y) / width, 1.0);
}
void main() {
  vec2 p = vWorld.xz, d = fwidth(p);
  float density = max(d.x, d.y);                                       // metres per pixel here
  float minor = Lines(p, 1.0, 1.0) * (1.0 - smoothstep(0.08, 0.3, density));
  float major = Lines(p, 10.0, 1.2) * (1.0 - smoothstep(0.8, 3.0, density));
  float ax = 1.0 - min(abs(p.y) / max(d.y * 1.5, 1e-6), 1.0);          // X axis: the line z = 0
  float az = 1.0 - min(abs(p.x) / max(d.x * 1.5, 1e-6), 1.0);          // Z axis: the line x = 0
  float fadeEnd = clamp(abs(uCamPos.y) * 30.0, 40.0, 1200.0);
  float fade = 1.0 - smoothstep(fadeEnd * 0.35, fadeEnd, length(vWorld - uCamPos.xyz));
  vec3 col = vec3(0.62);
  float a = max(minor * 0.28, major * 0.5);
  col = mix(col, vec3(0.88, 0.27, 0.27), ax);
  col = mix(col, vec3(0.3, 0.5, 0.95), az * (1.0 - ax));
  a = max(a, max(ax, az) * 0.85);
  if (a * fade < 0.004) discard;
  oColor = vec4(col, a * fade);
}
)";
// Sky behind everything: a fullscreen triangle at the far plane, drawn after the opaque surfaces.
const char* kSkyVS = R"(#version 450 core
layout(location = 0) in vec3 aPos;
out vec2 vNdc;
void main() { vNdc = aPos.xy; gl_Position = vec4(aPos.xy, 1.0, 1.0); }
)";
const char* kSkyFS = R"(#version 450 core
#FRAME_UBO
in vec2 vNdc;
out vec4 oColor;
#ifndef CLOUD_PASS
layout(binding = 0) uniform sampler2D uClouds;
#endif
#SKY_FN
vec3 ToSrgb(vec3 c) {
  c = clamp(c, 0.0, 1.0);
  return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}
// The clouds seen from the camera: light scattered towards the eye (rgb) and how much of what is behind still shows (a).
vec4 Clouds(vec3 d, float jitter) {
  if (uCloud.w < 0.5 || uCloud.z <= 0.0 || d.y < 0.02) return vec4(0.0, 0.0, 0.0, 1.0);
  float base = uCloud2.x, top = uCloud2.x + uCloud2.y, camY = uCamPos.y;
  if (camY >= top) return vec4(0.0, 0.0, 0.0, 1.0);
  float t0 = max((base - camY) / d.y, 0.0), t1 = min((top - camY) / d.y, t0 + 12000.0);
  float seen = exp(-pow(t0 / 17000.0, 1.6)); // far clouds melt into the sky behind them: no line where they end
  if (seen < 0.01) return vec4(0.0, 0.0, 0.0, 1.0);
  vec3 L = normalize(uToLight.xyz);
  float dt = max((t1 - t0) / uCloud.w, 24.0), trans = 1.0;
  vec3 col = vec3(0.0);
  float cosT = dot(d, L);
  vec3 sunC = uLight.rgb * (L.y > -0.05 ? 1.0 : 0.0), skyC = mix(uHorizon.rgb, uZenith.rgb, 0.5);
  const float sigma = 0.030; // extinction per metre at density 1
  int fine = t0 < 5000.0 ? 2 : t0 < 14000.0 ? 1 : 0; // lumps smaller than the steps would only be noise
  float t = t0 + jitter * dt;
  for (int i = 0; i < 96; ++i) {
    if (t > t1 || trans < 0.02) break;
    vec3 p = uCamPos.xyz + d * t;
    float f = CloudField(p, fine);
    if (f <= 0.0) { t += clamp(-f * 0.45 * uCloud2.y, dt, dt * 4.0); continue; } // empty air: on by about the distance to the cloud
    float h = clamp((p.y - base) / uCloud2.y, 0.0, 1.0);
    float dens = smoothstep(0.0, 0.11, f) * smoothstep(1.0, 0.9, h) * uCloud2.z;
    if (dens > 0.004) {
      // the cloud between here and the sun, in growing steps
      float od = 0.0, s0 = 0.0, len = 45.0, spread = CloudHash(vec3(gl_FragCoord.xy * 0.37, float(i) + jitter)); // no bands from the few steps, no pattern either
      for (int k = 0; k < 4; ++k) {
        od += CloudDensity(p + L * (s0 + spread * len), k < 2 ? 1 : 0) * len;
        s0 += len;
        len *= 2.1;
      }
      // light scattered once, and twice more that lost its way: weaker, but it reaches deeper and goes in every direction
      float a = 1.0, b = 1.0, g = 0.72, sun = 0.0;
      for (int o = 0; o < 3; ++o) {
        float hg = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * cosT, 1.5);
        sun += a * exp(-od * sigma * b) * mix(1.0, hg, 0.35);
        a *= 0.55; b *= 0.22; g *= 0.4;
      }
      sun *= 0.62 + 0.38 * (1.0 - exp(-dens * 5.0 * (0.25 + h))); // creases and thin edges catch less light
      vec3 scatter = sunC * 0.36 * sun + skyC * (0.34 + 0.42 * h);
      float stepT = exp(-dens * dt * sigma);
      col += scatter * trans * (1.0 - stepT);
      trans *= stepT;
    }
    t += dt;
  }
  return vec4(col * seen, mix(1.0, trans, seen));
}
void main() {
  vec4 p = uInvViewProj * vec4(vNdc, 1.0, 1.0);
  vec3 d = normalize(p.xyz / p.w - uCamPos.xyz);
  // the sky in Lit and in the lighting modes (unlit, lighting only, detail lighting, reflections); data views: black
  bool sky = uCounts.w < 0.5 || (uCounts.w > 10.5 && uCounts.w < 14.5);
#ifdef CLOUD_PASS // the clouds alone, at half size; the start of the march differs per pixel and per frame (TAA averages it)
  oColor = sky ? Clouds(d, fract(uCloud2.w + 52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))))) : vec4(0.0, 0.0, 0.0, 1.0);
  return;
#else
  vec3 c = sky ? SkyColor(d, 0.0) : vec3(0.0);
  vec4 cl = vec4(0.0, 0.0, 0.0, 1.0);
  if (sky && uCloud.w > 0.5) { // a small tent over the half size picture: no blocks, and no pattern from the start of the march
    vec2 uv = vNdc * 0.5 + 0.5, px = 1.0 / vec2(textureSize(uClouds, 0));
    cl = 0.25 * (texture(uClouds, uv + px * vec2(-1.1, -0.4)) + texture(uClouds, uv + px * vec2(0.4, -1.1)) + texture(uClouds, uv + px * vec2(1.1, 0.4)) + texture(uClouds, uv + px * vec2(-0.4, 1.1)));
  }
  if (uSun.x < 1.0 && uCounts.w < 0.5) { // sun disk with a soft rim
    float k = smoothstep(uSun.x - 0.00008, uSun.x + 0.00008, dot(d, normalize(uToLight.xyz)));
    c += uLight.rgb * 4.0 * k;
  }
  c = c * cl.a + cl.rgb;
  oColor = vec4(c, 1.0);
#endif
}
)";
// Image-based lighting (GI Tier 0): the sky into a cube face, then GGX prefiltering (Karis, filtered importance
// sampling) of a cube into one roughness level of the probe array.
const char* kSkyCubeFS = R"(#version 450 core
#FRAME_UBO
layout(std140, binding = 6) uniform Prefilter3D { vec4 uP; }; // face, roughness, source size, target size
out vec4 oColor;
#SKY_FN
#FACE_DIR
void main() { oColor = vec4(SkyColor(normalize(FaceDir(int(uP.x + 0.5), gl_FragCoord.xy / uP.w)), 0.0), 1.0); }
)";
const char* kPrefilterFS = R"(#version 450 core
layout(binding = 0) uniform samplerCube uSrc;
layout(std140, binding = 6) uniform Prefilter3D { vec4 uP; };
out vec4 oColor;
#FACE_DIR
const float PI = 3.14159265;
float RadicalInverse(uint b) {
  b = (b << 16u) | (b >> 16u);
  b = ((b & 0x55555555u) << 1u) | ((b & 0xAAAAAAAAu) >> 1u);
  b = ((b & 0x33333333u) << 2u) | ((b & 0xCCCCCCCCu) >> 2u);
  b = ((b & 0x0F0F0F0Fu) << 4u) | ((b & 0xF0F0F0F0u) >> 4u);
  b = ((b & 0x00FF00FFu) << 8u) | ((b & 0xFF00FF00u) >> 8u);
  return float(b) * 2.3283064365386963e-10;
}
void main() {
  vec3 N = normalize(FaceDir(int(uP.x + 0.5), gl_FragCoord.xy / uP.w));
  float rough = uP.y;
  if (rough < 0.01) { oColor = vec4(textureLod(uSrc, N, 0.0).rgb, 1.0); return; } // mirror level
  float a = rough * rough;
  vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
  vec3 T = normalize(cross(up, N)), B = cross(N, T);
  const uint COUNT = 128u;
  float saTexel = 4.0 * PI / (6.0 * uP.z * uP.z);
  vec3 sum = vec3(0.0);
  float w = 0.0;
  for (uint i = 0u; i < COUNT; ++i) {
    vec2 xi = vec2(float(i) / float(COUNT), RadicalInverse(i));
    float phi = 2.0 * PI * xi.x;
    float cosT = sqrt((1.0 - xi.y) / (1.0 + (a * a - 1.0) * xi.y)), sinT = sqrt(1.0 - cosT * cosT);
    vec3 H = normalize(T * (sinT * cos(phi)) + B * (sinT * sin(phi)) + N * cosT);
    vec3 L = normalize(2.0 * dot(N, H) * H - N);
    float NoL = dot(N, L);
    if (NoL <= 0.0) continue;
    float NoH = max(dot(N, H), 0.0), d = NoH * NoH * (a * a - 1.0) + 1.0;
    float pdf = a * a / (PI * d * d) * 0.25; // V = N
    float mip = 0.5 * log2((1.0 / (float(COUNT) * pdf + 1e-4)) / saTexel) + 1.0;
    sum += textureLod(uSrc, L, max(mip, 0.0)).rgb * NoL;
    w += NoL;
  }
  oColor = vec4(sum / max(w, 1e-4), 1.0);
}
)";

// Shadow casters: depth only; alpha-masked materials cut their holes.
const char* kShadowVS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_VS
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUV;
out vec2 vUV;
layout(std140, binding = 2) uniform ShadowPass3D { mat4 uShadowVP; }; // the cascade being drawn
void main() { vObject = int(aObject + 0.5); vUV = aUV; gl_Position = uShadowVP * (uModel * vec4(aPos, 1.0)); }
)";
const char* kShadowFS = R"(#version 450 core
#OBJECTS_FS
layout(binding = 0) uniform sampler2D uBaseMap;
in vec2 vUV;
void main() {
  float alpha = uBaseColor.a * (uMaps.x > 0.5 ? texture(uBaseMap, vUV).a : 1.0);
  if (uParams.w > 0.5 && uParams.w < 1.5 && alpha < uExtra.z) discard;
}
)";

// ---- Post-processing (queue 3-5) ----
// SSAO (3-5b). Prepass: opaque objects' world normal and view depth (no geometry: depth 65000).
// Occlusion culling (GFX-7): the prepass's view depth (alpha), shrunk to a small picture that keeps the FARTHEST depth of each cell
// (a box counts as hidden only when it is behind everything in the cells it covers). uAO.xy = the small picture's size.
const char* kOccReduceFS = R"(#version 450 core
layout(std140, binding = 8) uniform Ssao3D { vec4 uAO; vec4 uAO2; };
layout(binding = 0) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
void main() {
  ivec2 sz = textureSize(uGeo, 0);
  vec2 cell = vec2(sz) / uAO.xy;
  vec2 lo = floor(gl_FragCoord.xy) * cell;
  float far = 0.0;
  for (int y = 0; y < 5; ++y)
    for (int x = 0; x < 5; ++x) {
      ivec2 p = clamp(ivec2(lo + (vec2(x, y) + 0.5) * cell / 5.0), ivec2(0), sz - 1);
      far = max(far, texelFetch(uGeo, p, 0).a);
    }
  oColor = vec4(far, 0.0, 0.0, 1.0);
}
)";
const char* kPrepassFS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_FS
layout(binding = 0) uniform sampler2D uBaseMap;
in vec3 vWorld; in vec3 vNormal; in vec2 vUV;
out vec4 oColor;
void main() {
  if (uParams.w > 0.5 && uParams.w < 1.5 && uBaseColor.a * (uMaps.x > 0.5 ? texture(uBaseMap, vUV).a : 1.0) < uExtra.z) discard;
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  oColor = vec4(n, dot(vWorld - uCamPos.xyz, uCamFwd.xyz));
}
)";
// GPU culling (GFX-15): one thread per item. Boxes outside the camera's frustum are dropped; the others take a slot in their run's stretch
// of the instance stream (an atomic on the run's instance count, which the indirect draw reads).
const char* kGpuCullCS = R"(#version 450 core
layout(local_size_x = 64) in;
layout(std430, binding = 0) readonly buffer Bounds { vec4 uBound[]; };   // per item, three vec4: lo.xyz + first run of its group (-1 = not drawn here); hi.xyz + 1 when it has a box; scale
layout(std430, binding = 1) buffer Commands { uint uCmd[]; };           // per run: indexCount, instanceCount, firstIndex, baseVertex, baseInstance
layout(std430, binding = 2) writeonly buffer Ids { float uIds[]; };     // the instance stream: object indices
layout(std430, binding = 4) readonly buffer Groups { vec4 uGroup[]; };  // per run (the first of a group): levels, then the error of each (two vec4)
layout(std430, binding = 5) buffer State { uint uState[]; };            // per item: the level of detail it had last frame (0xFFFFFFFF = none yet)
layout(binding = 0) uniform sampler2D uOccDepth;
layout(std140, binding = 3) uniform Cull {
  vec4 uPlane[6];  // inside when dot(n, p) + w >= 0
  vec4 uInfo;      // x items, y culling on
  vec4 uCam;       // xyz camera, w near
  vec4 uLod;       // x pixels per unit at 1 m, y pixel budget (0 = no levels of detail), z occlusion on, w occlusion margin
  mat4 uOccVP;
  vec4 uOccInfo;   // x, y: the depth picture's size
};
bool Occluded(vec3 lo, vec3 hi) { // the CPU test of the occlusion culling (GFX-7), on the newest depth picture that has arrived
  lo -= vec3(uLod.w);
  hi += vec3(uLod.w);
  float nearZ = 1e30, minX = 1e30, minY = 1e30, maxX = -1e30, maxY = -1e30;
  for (int k = 0; k < 8; ++k) {
    vec4 c = uOccVP * vec4((k & 1) != 0 ? hi.x : lo.x, (k & 2) != 0 ? hi.y : lo.y, (k & 4) != 0 ? hi.z : lo.z, 1.0);
    if (c.w <= 0.1) return false;
    nearZ = min(nearZ, c.w);
    minX = min(minX, c.x / c.w); maxX = max(maxX, c.x / c.w);
    minY = min(minY, c.y / c.w); maxY = max(maxY, c.y / c.w);
  }
  if (maxX < -1.0 || minX > 1.0 || maxY < -1.0 || minY > 1.0) return false;
  int W = int(uOccInfo.x), H = int(uOccInfo.y);
  int x0 = clamp(int(floor((minX * 0.5 + 0.5) * float(W))) - 1, 0, W - 1), x1 = clamp(int(ceil((maxX * 0.5 + 0.5) * float(W))) + 1, 0, W - 1);
  int y0 = clamp(int(floor((minY * 0.5 + 0.5) * float(H))) - 1, 0, H - 1), y1 = clamp(int(ceil((maxY * 0.5 + 0.5) * float(H))) + 1, 0, H - 1);
  float farthest = 0.0;
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) farthest = max(farthest, texelFetch(uOccDepth, ivec2(x, y), 0).r);
  return nearZ > farthest * 1.03 + 0.5;
}
int Coarsest(uint g, float pxScale, float budget) {
  int best = 0;
  int n = int(uGroup[g * 2u].x);
  for (int k = 0; k < n; ++k) {
    float err = k < 3 ? uGroup[g * 2u].yzw[k] : uGroup[g * 2u + 1u][k - 3];
    if (err * pxScale <= budget) best = k + 1;
  }
  return best;
}
void main() {
  uint i = gl_GlobalInvocationID.x;
  if (i >= uint(uInfo.x)) return;
  vec4 a = uBound[3u * i], b = uBound[3u * i + 1u], c2 = uBound[3u * i + 2u];
  int base = int(a.w);
  if (base < 0) return;
  bool box = b.w > 0.5;
  if (box && uInfo.y > 0.5) {
    vec3 c = (a.xyz + b.xyz) * 0.5, e = (b.xyz - a.xyz) * 0.5;
    for (int k = 0; k < 6; ++k) {
      float r = dot(e, abs(uPlane[k].xyz));
      if (dot(uPlane[k].xyz, c) + uPlane[k].w < -r) return;
    }
    if (uLod.z > 0.5 && Occluded(a.xyz, b.xyz)) return;
  }
  int level = 0;
  if (uLod.y > 0.0 && box && uGroup[uint(base) * 2u].x > 0.5) { // the coarsest level whose error stays under the pixel budget, with hysteresis
    vec3 c = (a.xyz + b.xyz) * 0.5;
    float dist = max(length(c - uCam.xyz) - length(b.xyz - a.xyz) * 0.5, uCam.w);
    float pxScale = c2.x * uLod.x / dist;
    level = Coarsest(uint(base), pxScale, uLod.y);
    uint was = uState[i];
    if (was != 0xFFFFFFFFu && uint(level) > was) level = int(max(was, uint(Coarsest(uint(base), pxScale, uLod.y * 0.7))));
    level = min(level, 7);
    uState[i] = uint(level);
  }
  uint run = uint(base + level);
  uint slot = atomicAdd(uCmd[run * 5u + 1u], 1u);
  uIds[uCmd[run * 5u + 4u] + slot] = float(i);
}
)";
// Decals (GFX-14). One box per decal, 36 vertices pulled by gl_VertexID (decal = id / 36). The fragment reads the prepass (world normal,
// view depth), puts the surface point into the decal's space and paints it when it is inside the box and not turned too far from the decal's
// face. The albedo pass writes colour + coverage, the normal pass the tilted normal; a later decal replaces an earlier one where it paints.
constexpr int kDecalBlock = 96, kMaxDecals = 4032; // decals per uniform block (15 360 bytes, a multiple of the 256-byte offset alignment), and the most drawn
const char* kDecalVS = R"(#version 450 core
layout(std140, binding = 8) uniform DecalFrame { mat4 uViewProj; mat4 uInvVP; vec4 uPos; vec4 uFwd; };
struct Decal { mat4 model; mat4 inv; vec4 color; vec4 params; }; // params: cos of the fade angle, base map, normal map, normal scale
layout(std140, binding = 9) uniform DecalData { Decal uD[96]; };
flat out int vId;
const vec3 kCorner[8] = vec3[](vec3(-0.5, -0.5, -0.5), vec3(0.5, -0.5, -0.5), vec3(0.5, 0.5, -0.5), vec3(-0.5, 0.5, -0.5),
                               vec3(-0.5, -0.5, 0.5), vec3(0.5, -0.5, 0.5), vec3(0.5, 0.5, 0.5), vec3(-0.5, 0.5, 0.5));
const int kIdx[36] = int[](0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 3, 6, 2, 3, 7, 6, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5);
void main() {
  int d = (gl_VertexID / 36) % 96;
  vId = d;
  gl_Position = uViewProj * uD[d].model * vec4(kCorner[kIdx[gl_VertexID % 36]], 1.0);
}
)";
const char* kDecalFS = R"(#version 450 core
layout(std140, binding = 8) uniform DecalFrame { mat4 uViewProj; mat4 uInvVP; vec4 uPos; vec4 uFwd; };
struct Decal { mat4 model; mat4 inv; vec4 color; vec4 params; };
layout(std140, binding = 9) uniform DecalData { Decal uD[96]; };
layout(binding = 0) uniform sampler2D uBase;
layout(binding = 1) uniform sampler2D uNormalMap;
layout(binding = 2) uniform sampler2D uGeo;
flat in int vId;
out vec4 oColor;
void main() {
  Decal D = uD[vId];
  vec2 uv = gl_FragCoord.xy / vec2(textureSize(uGeo, 0));
  vec4 g = textureLod(uGeo, uv, 0.0);
  if (g.w > 60000.0) discard;
  vec4 wp = uInvVP * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
  vec3 ray = normalize(wp.xyz / wp.w - uPos.xyz);
  vec3 P = uPos.xyz + ray * (g.w / dot(ray, uFwd.xyz));
  vec3 lp = (D.inv * vec4(P, 1.0)).xyz;
  if (any(greaterThan(abs(lp), vec3(0.5)))) discard;
  vec3 n = normalize(g.xyz);
  float facing = dot(n, -normalize(D.model[2].xyz)); // 1 when the surface faces the decal squarely
  float angle = smoothstep(D.params.x, D.params.x + 0.12, facing);
  float edge = smoothstep(0.5, 0.38, abs(lp.z));      // soft where the box ends in depth
  vec2 tuv = vec2(lp.x + 0.5, 0.5 - lp.y);
  vec4 tex = D.params.y > 0.5 ? texture(uBase, tuv) : vec4(1.0);
  float a = D.color.a * tex.a * angle * edge;
#ifdef DECAL_NORMAL
  if (a <= 0.003 || D.params.z < 0.5) discard;
  int kind = int(D.params.z + 0.5); // 1: a normal map, 2: the material's roughness and metallic, 3: both
  float metal = clamp(D.inv[1].w, 0.0, 1.0), rough = clamp(D.inv[0].w, 0.045, 1.0);
  if ((kind & 1) != 0) {
    vec3 X = normalize(D.model[0].xyz), Y = normalize(D.model[1].xyz);
    vec3 T = normalize(X - n * dot(n, X)), B = normalize(Y - n * dot(n, Y));
    vec3 nt = texture(uNormalMap, tuv).xyz * 2.0 - 1.0;
    nt.xy *= D.params.w;
    vec3 nw = normalize(T * nt.x + B * nt.y + n * max(nt.z, 0.05));
    vec2 o = nw.xy / (abs(nw.x) + abs(nw.y) + abs(nw.z)); // octahedral
    if (nw.z < 0.0) o = (1.0 - abs(o.yx)) * vec2(o.x >= 0.0 ? 1.0 : -1.0, o.y >= 0.0 ? 1.0 : -1.0);
    oColor = vec4(o * 0.5 + 0.5, (kind & 2) != 0 ? rough : 0.5, 0.55 + 0.45 * ((kind & 2) != 0 ? metal : 0.0));
  } else {
    oColor = vec4(0.5, 0.5, rough, 0.1 + 0.4 * metal);
  }
#else
  if (a <= 0.003) discard;
  oColor = vec4(tex.rgb * D.color.rgb, a);
#endif
}
)";
// Reflections from rays (GFX-10): the accumulation of the half-size ray image. A pixel the tracer wrote this frame (|alpha| = the
// frame's stamp; + a hit, - nothing there) joins the history that moves with the surface (reprojected by its depth), the rest keeps it.
const char* kRtAccumFS = R"(#version 450 core
layout(std140, binding = 8) uniform Rt3D { mat4 uInvVP; mat4 uPrevVP; vec4 uPos; vec4 uFwd; vec4 uP; vec4 uQ; }; // uP: size, new weight, stamp; uQ.x: history valid
layout(binding = 0) uniform sampler2D uRays;
layout(binding = 1) uniform sampler2D uHist;
layout(binding = 2) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy);
  vec4 g = textureLod(uGeo, vUV, 0.0);
  if (g.w > 60000.0) { oColor = vec4(0.0); return; }
  vec4 fresh = texelFetch(uRays, p, 0);
  vec4 hist = vec4(0.0);
  if (uQ.x > 0.5) {
    vec4 wp = uInvVP * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 ray = normalize(wp.xyz / wp.w - uPos.xyz);
    vec3 P = uPos.xyz + ray * (g.w / dot(ray, uFwd.xyz));
    vec4 pc = uPrevVP * vec4(P, 1.0);
    if (pc.w > 0.0) {
      vec2 puv = pc.xy / pc.w * 0.5 + 0.5;
      if (all(greaterThanEqual(puv, vec2(0.0))) && all(lessThanEqual(puv, vec2(1.0)))) hist = textureLod(uHist, puv, 0.0);
    }
  }
  if (abs(abs(fresh.a) - uP.w) < 0.5) {
    if (fresh.a > 0.0) oColor = vec4(mix(hist.rgb, fresh.rgb, hist.a > 0.01 ? uP.z : 1.0), 1.0);
    else oColor = vec4(hist.rgb, hist.a * 0.5);
  } else {
    oColor = hist;
  }
}
)";
// The small blur after it: 3 x 3 taps weighted by depth and normal (a reflection stays inside the surface it belongs to).
const char* kRtBlurFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uSrc;
layout(binding = 2) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy), sz = textureSize(uSrc, 0);
  vec4 g0 = textureLod(uGeo, vUV, 0.0);
  if (g0.w > 60000.0) { oColor = vec4(0.0); return; }
  vec3 n0 = normalize(g0.xyz);
  vec3 sum = vec3(0.0);
  float csum = 0.0, wsum = 0.0;
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      ivec2 q = clamp(p + ivec2(x, y), ivec2(0), sz - 1);
      vec4 gq = textureLod(uGeo, (vec2(q) + 0.5) / vec2(sz), 0.0);
      if (gq.w > 60000.0) continue;
      float wg = exp(-abs(gq.w - g0.w) / max(0.05 * g0.w, 0.05)) * pow(max(dot(normalize(gq.xyz), n0), 0.0), 8.0);
      float wk = (x == 0 && y == 0 ? 4.0 : (x == 0 || y == 0 ? 2.0 : 1.0)) * wg;
      vec4 t = texelFetch(uSrc, q, 0);
      sum += t.rgb * t.a * wk;
      csum += t.a * wk;
      wsum += wk;
    }
  oColor = vec4(csum > 1e-4 ? sum / csum : vec3(0.0), wsum > 1e-4 ? csum / wsum : 0.0);
}
)";
// Graph materials with an alpha mask (material graph): the same depth passes with the graph's opacity in place of the base map's alpha.
const char* kShadowGraphVS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_VS
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;
out vec2 vUV; out vec3 vWorld; out vec3 vNormal; out vec4 vTangent;
layout(std140, binding = 2) uniform ShadowPass3D { mat4 uShadowVP; }; // the cascade being drawn#VERTEX_FN
void main() {
  vObject = int(aObject + 0.5); vUV = aUV;
  vec4 w = uModel * vec4(aPos, 1.0);#VERTEX_OFFSET
  vWorld = w.xyz; vNormal = mat3(uModel) * aNormal; vTangent = vec4(1.0, 0.0, 0.0, 1.0);
  gl_Position = uShadowVP * w;
}
)";
const char* kShadowGraphFS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_FS
in vec2 vUV; in vec3 vWorld; in vec3 vNormal; in vec4 vTangent;
#SURFACE_FN
void main() {
  Surface s = EvalSurface();
  if (uParams.w > 0.5 && uParams.w < 1.5 && s.base.a < uExtra.z) discard;
}
)";
const char* kPrepassGraphFS = R"(#version 450 core
#FRAME_UBO
#OBJECTS_FS
in vec3 vWorld; in vec3 vNormal; in vec2 vUV; in vec4 vTangent;
out vec4 oColor;
#SURFACE_FN
void main() {
  Surface s = EvalSurface();
  if (uParams.w > 0.5 && uParams.w < 1.5 && s.base.a < uExtra.z) discard;
  vec3 n = normalize(vNormal);
  if (!gl_FrontFacing) n = -n;
  oColor = vec4(n, dot(vWorld - uCamPos.xyz, uCamFwd.xyz));
}
)";
// Occlusion: 12 cosine-weighted samples in the normal's hemisphere within uAO.x metres, turned per pixel; a sample
// counts when the visible surface at its pixel is in front of it, by no more than the radius (range check).
// uAO = (radius, intensity, -, -); uAO2 = (blur step x, y in texels, -, -)
const char* kSsaoFS = R"(#version 450 core
#FRAME_UBO
layout(std140, binding = 8) uniform Ssao3D { vec4 uAO; vec4 uAO2; };
layout(binding = 0) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
vec3 WorldAt(vec2 uv, float depth) {
  vec4 p = uInvViewProj * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
  vec3 ray = normalize(p.xyz / p.w - uCamPos.xyz);
  return uCamPos.xyz + ray * (depth / dot(ray, uCamFwd.xyz));
}
void main() {
  vec4 g = textureLod(uGeo, vUV, 0.0);
  if (g.w > 60000.0) { oColor = vec4(1.0); return; }
  vec3 n = normalize(g.xyz), p = WorldAt(vUV, g.w);
  float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
  vec3 helper = abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
  vec3 t = normalize(cross(helper, n)), b = cross(n, t);
  float radius = uAO.x, bias = 0.01 + g.w * 0.002, occ = 0.0;
  const int N = 12;
  for (int i = 0; i < N; ++i) {
    float u = fract((float(i) + 0.5) / float(N) + noise), phi = 6.2831853 * fract(float(i) * 0.618034 + noise * 3.1);
    float rr = sqrt(u), z = sqrt(1.0 - u), len = mix(0.15, 1.0, fract(float(i) * 0.37 + noise * 1.7));
    vec3 s = p + n * 0.02 + (t * (rr * cos(phi)) + b * (rr * sin(phi)) + n * z) * radius * len;
    vec4 c = uViewProj * vec4(s, 1.0);
    vec2 suv = c.xy / c.w * 0.5 + 0.5;
    if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
    float scene = textureLod(uGeo, suv, 0.0).w;
    occ += step(bias, c.w - scene) * smoothstep(0.0, 1.0, radius / max(abs(g.w - scene), 1e-3));
  }
  float ao = pow(clamp(1.0 - occ / float(N), 0.0, 1.0), uAO.y);
  oColor = vec4(mix(ao, 1.0, smoothstep(60.0, 100.0, g.w)), 0.0, 0.0, 1.0); // fades out far away (depth precision)
}
)";
// Depth-aware blur of the occlusion (one direction per pass): neighbours at another depth do not bleed in.
const char* kAoBlurFS = R"(#version 450 core
layout(std140, binding = 8) uniform Ssao3D { vec4 uAO; vec4 uAO2; };
layout(binding = 0) uniform sampler2D uSrc;
layout(binding = 1) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
void main() {
  vec2 step = uAO2.xy / vec2(textureSize(uSrc, 0));
  float d0 = textureLod(uGeo, vUV, 0.0).w, sum = 0.0, wsum = 0.0;
  for (int i = -4; i <= 4; ++i) {
    vec2 uv = vUV + step * float(i);
    float d = textureLod(uGeo, uv, 0.0).w;
    float w = exp(-float(i * i) / 8.0) * exp(-abs(d - d0) / (0.03 * d0 + 0.01) * 4.0);
    sum += textureLod(uSrc, uv, 0.0).r * w;
    wsum += w;
  }
  oColor = vec4(sum / max(wsum, 1e-5), 0.0, 0.0, 1.0);
}
)";
const char* kPostVS = R"(#version 450 core
layout(location = 0) in vec3 aPos;
out vec2 vUV;
void main() { vUV = aPos.xy * 0.5 + 0.5; gl_Position = vec4(aPos.xy, 0.0, 1.0); }
)";
// uPost = (exposure, bloom intensity, tone map on, bloom on)
// uPost3 = (vignette, vignette smoothness, chromatic aberration, film grain), uPost4 = (auto exposure on, min EV,
// max EV, grain seed), uPost5 = (adaptation step 0..1, first frame, aspect w/h, -)   (post-process volumes, E-6)
// uPost6 = (focus distance m, in-focus range m, widest blur px, depth of field on), uPost7 = (lens flare, -, -, -)
// uPost8 = (sun u, sun v, shaft strength incl. fade, shafts on), uPost9 = sun colour x intensity (linear)   (E-7)
#define POST_UBO "layout(std140, binding = 4) uniform Post3D { vec4 uPost; vec4 uPost2; vec4 uPost3; vec4 uPost4; vec4 uPost5; vec4 uPost6; vec4 uPost7; vec4 uPost8; vec4 uPost9; };\n"
const char* kToneMapFS = "#version 450 core\n" POST_UBO R"(
layout(binding = 0) uniform sampler2D uHdr;
layout(binding = 1) uniform sampler2D uBloom;
layout(binding = 2) uniform sampler3D uGrading; // 32^3 colour grading table (3-5b), uPost2.y = on
layout(binding = 3) uniform sampler2D uAdapted; // 1x1: average log2 luminance the eye has adapted to (E-6)
layout(binding = 4) uniform sampler2D uShafts;  // half-size light shafts (E-7)
in vec2 vUV;
out vec4 oColor;
float Hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
vec3 ACES(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); } // Narkowicz fit
vec3 ToSrgb(vec3 c) {
  c = clamp(c, 0.0, 1.0);
  return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}
void main() {
  vec3 c;
  if (uPost3.z > 0.0) { // chromatic aberration: red and blue pulled apart toward the edges
    vec2 off = (vUV - 0.5) * uPost3.z * 0.012;
    c = vec3(texture(uHdr, vUV + off).r, texture(uHdr, vUV).g, texture(uHdr, vUV - off).b);
  } else c = texture(uHdr, vUV).rgb;
  if (uPost.w > 0.5) c += texture(uBloom, vUV).rgb * (uPost.y / 5.0); // the chain sums 5 levels: average them
  if (uPost8.w > 0.5) c += texture(uShafts, vUV).r * uPost9.rgb * uPost8.z * 0.5; // god rays (E-7)
  float exposure = uPost.x;
  if (uPost4.x > 0.5) { // eye adaptation: bring the adapted average to middle grey, within the volume's range
    float avgLog = texelFetch(uAdapted, ivec2(0), 0).r;
    exposure *= exp2(clamp(log2(0.18) - avgLog, uPost4.y, uPost4.z));
  }
  c *= exposure;
  if (uPost.w > 0.5 && uPost7.x > 0.0) { // lens flare (E-6b): ghosts of what is brighter than white (after exposure), mirrored through the centre, and a halo
    vec2 toCentre = (vec2(0.5) - vUV) * 0.55;
    vec3 flare = vec3(0.0);
    for (int i = 1; i <= 4; ++i) {
      vec2 g = fract(vUV + toCentre * float(i));
      float fade = pow(1.0 - clamp(length(vec2(0.5) - g) / 0.7071, 0.0, 1.0), 6.0);
      vec3 tint = vec3(1.0, 0.85, 0.7) * (i % 2 == 0 ? vec3(0.7, 0.9, 1.2) : vec3(1.0));
      flare += max(texture(uBloom, g).rgb / 5.0 * exposure - 1.0, 0.0) * fade * tint;
    }
    vec2 halo = fract(vUV + normalize(toCentre + 1e-5) * 0.45);
    flare += max(texture(uBloom, halo).rgb / 5.0 * exposure - 1.0, 0.0) * pow(1.0 - clamp(length(vec2(0.5) - halo) / 0.7071, 0.0, 1.0), 4.0) * 0.5;
    c += flare * uPost7.x;
  }
  if (uPost.z > 0.5) c = ACES(c);
  if (uPost2.x > 0.5) { oColor = vec4(c, 1.0); return; } // linear capture: no display curve, no grading
  c = ToSrgb(c);
  if (uPost2.y > 0.5) c = textureLod(uGrading, c * (31.0 / 32.0) + 0.5 / 32.0, 0.0).rgb;
  if (uPost3.x > 0.0) { // vignette: darker toward the corners, round whatever the aspect (r = 1 at a corner)
    vec2 d = (vUV - 0.5) * vec2(uPost5.z, 1.0);
    float r = length(d) / length(vec2(uPost5.z, 1.0) * 0.5);
    c *= 1.0 - uPost3.x * smoothstep(mix(0.8, 0.15, uPost3.y), 1.05, r);
  }
  if (uPost3.w > 0.0) c += (Hash(gl_FragCoord.xy + vec2(uPost4.w * 7.13, uPost4.w * 3.71)) - 0.5) * uPost3.w * 0.16; // film grain
  oColor = vec4(c, 1.0); // opaque: the UI draws this picture with alpha blending
}
)";
// Depth of field (E-6b): a disc gather around each pixel, as wide as its circle of confusion (from the view depth of
// the depth/normal prepass); samples count only if their own circle reaches this pixel, so sharp objects do not
// smear into a blurred background. The sky (cleared depth) is as blurred as far ground.
const char* kDofFS = "#version 450 core\n" POST_UBO R"(
layout(binding = 0) uniform sampler2D uHdr;
layout(binding = 1) uniform sampler2D uGeo; // .w = view depth
in vec2 vUV;
out vec4 oColor;
float CoC(float z) {
  float d = abs(min(z, 10000.0) - uPost6.x) - uPost6.y * 0.5;
  return clamp(d / max(uPost6.x * 0.5, 0.05), 0.0, 1.0) * uPost6.z; // pixels
}
void main() {
  vec2 texel = 1.0 / vec2(textureSize(uHdr, 0));
  float c0 = CoC(texture(uGeo, vUV).w);
  vec3 sum = texture(uHdr, vUV).rgb;
  float wsum = 1.0;
  if (c0 > 0.5) {
    const float golden = 2.39996323;
    for (int i = 1; i < 48; ++i) {
      float r = sqrt(float(i) / 48.0) * c0, a = float(i) * golden;
      vec2 uv = vUV + vec2(cos(a), sin(a)) * r * texel;
      float ci = CoC(texture(uGeo, uv).w);
      float w = clamp(ci - r + 1.0, 0.0, 1.0); // its own blur must reach this far
      sum += texture(uHdr, uv).rgb * w;
      wsum += w;
    }
  }
  oColor = vec4(sum / wsum, 1.0);
}
)";
// Light shafts (E-7, Unreal's occlusion shafts): march from each pixel toward the sun on the screen; every step that
// lands on sky (no geometry in the depth prepass) near the sun adds light, decaying along the way. Half size.
const char* kShaftsFS = "#version 450 core\n" POST_UBO R"(
layout(binding = 0) uniform sampler2D uGeo; // .w = view depth (65000 = nothing drawn: sky)
in vec2 vUV;
out vec4 oColor;
void main() {
  const int kSteps = 64;
  vec2 sun = uPost8.xy;
  vec2 stepUV = (sun - vUV) / float(kSteps) * 0.95;
  vec2 uv = vUV;
  float light = 0.0, decay = 1.0;
  for (int i = 0; i < kSteps; ++i) {
    uv += stepUV;
    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) { decay *= 0.96; continue; }
    float sky = texture(uGeo, uv).w > 60000.0 ? 1.0 : 0.0;
    float near = 1.0 - smoothstep(0.0, 0.25, length((uv - sun) * vec2(uPost5.z, 1.0))); // the sky close to the sun
    light += sky * near * near * decay;
    decay *= 0.96;
  }
  oColor = vec4(light / float(kSteps), 0.0, 0.0, 1.0);
}
)";
// Auto exposure, pass 1: log2 luminance of the HDR picture on a 32x32 target (16 samples per texel).
const char* kLumFS = "#version 450 core\n" POST_UBO R"(
layout(binding = 0) uniform sampler2D uHdr;
in vec2 vUV;
out vec4 oColor;
void main() {
  float sum = 0.0;
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x) {
      vec2 uv = (floor(gl_FragCoord.xy) + (vec2(x, y) + 0.5) / 4.0) / 32.0;
      vec3 c = textureLod(uHdr, uv, 0.0).rgb;
      sum += log2(max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4));
    }
  oColor = vec4(sum / 16.0, 0.0, 0.0, 1.0);
}
)";
// Auto exposure, pass 2 (1x1): the picture's average, approached from last frame's at the adaptation speed.
const char* kAdaptFS = "#version 450 core\n" POST_UBO R"(
layout(binding = 0) uniform sampler2D uLum;  // 32x32 log luminance
layout(binding = 1) uniform sampler2D uPrev; // 1x1 last adapted value
out vec4 oColor;
void main() {
  float sum = 0.0;
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 32; ++x) sum += texelFetch(uLum, ivec2(x, y), 0).r;
  float avg = sum / 1024.0;
  float prev = texelFetch(uPrev, ivec2(0), 0).r;
  oColor = vec4(uPost5.y > 0.5 ? avg : mix(prev, avg, uPost5.x), 0.0, 0.0, 1.0);
}
)";
// FXAA (the compact NVIDIA FXAA 2 kernel): blends along the local edge direction where contrast is high.
const char* kFxaaFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uLdr;
in vec2 vUV;
out vec4 oColor;
float Luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
void main() {
  vec2 px = 1.0 / vec2(textureSize(uLdr, 0));
  float lM = Luma(texture(uLdr, vUV).rgb);
  float lNW = Luma(textureOffset(uLdr, vUV, ivec2(-1, 1)).rgb), lNE = Luma(textureOffset(uLdr, vUV, ivec2(1, 1)).rgb);
  float lSW = Luma(textureOffset(uLdr, vUV, ivec2(-1, -1)).rgb), lSE = Luma(textureOffset(uLdr, vUV, ivec2(1, -1)).rgb);
  float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE))), lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
  vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
  float reduce = max((lNW + lNE + lSW + lSE) * 0.25 * 0.125, 1.0 / 128.0);
  float rcp = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
  dir = clamp(dir * rcp, -8.0, 8.0) * px;
  vec3 a = 0.5 * (texture(uLdr, vUV + dir * (1.0 / 3.0 - 0.5)).rgb + texture(uLdr, vUV + dir * (2.0 / 3.0 - 0.5)).rgb);
  vec3 b = a * 0.5 + 0.25 * (texture(uLdr, vUV - dir * 0.5).rgb + texture(uLdr, vUV + dir * 0.5).rgb);
  float lB = dot(b, vec3(0.299, 0.587, 0.114));
  oColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
)";
// Bloom (Jimenez, Call of Duty 2014): 13-tap downsample, 3x3 tent upsample added into the next larger level.
// ---- Volumetric fog (round 6) ----
// A froxel grid: uGrid.x by uGrid.y screen tiles, uGrid.z depth slices spaced exponentially from uFogA.x to uFogA.y
// metres of view depth. uFogA = (near, far, density, fog height), uFogB = (height falloff, anisotropy, local light
// scale, slice jitter 0..1), uFogC = (albedo rgb, -), uGrid.w = local lights; uFogInvVP = unjittered inverse view-proj.
#define FOG_UBO "layout(std140, binding = 10) uniform Fog3D { vec4 uGrid; vec4 uFogA; vec4 uFogB; vec4 uFogC; mat4 uFogInvVP; };\n"
// 1. Each froxel: density (height fog) and the light it scatters toward the camera: the sun through its shadow map
// (Henyey-Greenstein phase), the sky, and point / spot lights (even phase, no shadows).
const char* kFogLightCS = "#version 450 core\nlayout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n#FRAME_UBO\n" FOG_UBO R"(
#FOG_COMMON
layout(binding = 5) uniform sampler2DShadow uShadowMap;
layout(std430, binding = 2) readonly buffer LightList3D { vec4 uLL[]; };
layout(std430, binding = 12) writeonly buffer FogMedia { vec4 uMedia[]; };
const float PI = 3.14159265;
float SunShadow(vec3 w) {
  if (uShadow.x < 0.5) return 1.0;
  float z = dot(w - uCamPos.xyz, uCamFwd.xyz);
  int count = int(uShadow2.x + 0.5), c = 0;
  for (int i = 0; i < 3; ++i)
    if (i < count - 1 && z > (i == 0 ? uCascadeSplit.x : i == 1 ? uCascadeSplit.y : uCascadeSplit.z)) c = i + 1;
  vec4 p = uCascadeVP[c] * vec4(w, 1.0);
  vec3 s = p.xyz / p.w * 0.5 + 0.5;
  if (s.z >= 1.0 || any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0)))) return 1.0;
  return textureLod(uShadowMap, vec3((float(c) + s.x) / uShadow2.x, s.y, s.z - uCascadeInfo[c].x), 0.0);
}
float Phase(float cosT, float g) { float g2 = g * g; return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * cosT, 1e-4), 1.5)); }
void main() {
  uvec3 id = gl_GlobalInvocationID;
  if (any(greaterThanEqual(id, uvec3(uGrid.xyz)))) return;
  vec2 uv = (vec2(id.xy) + 0.5) / uGrid.xy;
  vec3 ray = RayAt(uv);
  vec3 w = uCamPos.xyz + ray * (SliceDepth(float(id.z) + uFogB.w) / dot(ray, uCamFwd.xyz));
  float dens = uFogA.z * (uFogB.x > 0.0 ? exp(-uFogB.x * clamp(w.y - uFogA.w, -20.0, 200.0)) : 1.0);
  vec3 L = normalize(uToLight.xyz);
  vec3 light = uLight.rgb * SunShadow(w) * Phase(dot(ray, L), uFogB.y);
  light += mix(uHorizon.rgb, uZenith.rgb, 0.5) * (1.0 / (4.0 * PI)) * 0.5; // the sky, all around
  for (int i = 0; i < int(uGrid.w); ++i) {
    vec4 lp = uLL[i * 4], lc = uLL[i * 4 + 1], ld = uLL[i * 4 + 2], lk = uLL[i * 4 + 3];
    vec3 toL = lp.xyz - w;
    float d2 = max(dot(toL, toL), 1e-4), range = max(lp.w, 1e-3);
    if (d2 >= range * range) continue;
    float win = clamp(1.0 - pow(d2 / (range * range), 2.0), 0.0, 1.0);
    float atten = win * win / (d2 + 1.0);
    if (lk.y > 1.5) { // area lights (GFX-4): a panel lights what is in front of it
      float code = lk.y >= 8.0 ? lk.y - 8.0 : lk.y;
      if (int(code) == 2 || int(code) == 4) atten *= max(dot(-toL * inversesqrt(d2), ld.xyz), 0.0);
    } else if (lk.y > 0.5)
      atten *= smoothstep(ld.w, lk.x, dot(-toL * inversesqrt(d2), ld.xyz));
    light += lc.rgb * lc.w * atten * uFogB.z / (4.0 * PI);
  }
  uMedia[(id.z * uint(uGrid.y) + id.y) * uint(uGrid.x) + id.x] = vec4(uFogC.rgb * dens * light, dens);
}
)";
// 2. Front to back along each column: light gathered so far and what still gets through (transmittance), at the far
// edge of each slice.
const char* kFogIntegrateCS = "#version 450 core\nlayout(local_size_x = 8, local_size_y = 8) in;\n#FRAME_UBO\n" FOG_UBO R"(
#FOG_COMMON
layout(std430, binding = 12) readonly buffer FogMedia { vec4 uMedia[]; };
layout(std430, binding = 13) writeonly buffer FogAccum { vec4 uAccum[]; };
void main() {
  uvec2 id = gl_GlobalInvocationID.xy;
  if (any(greaterThanEqual(id, uvec2(uGrid.xy)))) return;
  float stretch = 1.0 / max(dot(RayAt((vec2(id) + 0.5) / uGrid.xy), uCamFwd.xyz), 0.05); // view depth -> distance
  vec3 S = vec3(0.0);
  float T = 1.0;
  for (uint z = 0u; z < uint(uGrid.z); ++z) {
    uint i = (z * uint(uGrid.y) + id.y) * uint(uGrid.x) + id.x;
    vec4 m = uMedia[i];
    float ds = (SliceDepth(float(z) + 1.0) - SliceDepth(float(z))) * stretch;
    float ext = max(m.a, 1e-6), tr = exp(-ext * ds);
    S += T * m.rgb * (1.0 - tr) / ext;
    T *= tr;
    uAccum[i] = vec4(S, T);
  }
}
)";
// 3. Each pixel: the fog between the camera and its surface (sky: the whole simulated distance), trilinear.
const char* kFogApplyFS = "#version 450 core\n#FRAME_UBO\n" FOG_UBO R"(
#FOG_COMMON
layout(binding = 0) uniform sampler2D uHdr;
layout(binding = 1) uniform sampler2D uGeo;
layout(std430, binding = 13) readonly buffer FogAccum { vec4 uAccum[]; };
in vec2 vUV;
out vec4 oColor;
vec4 At(int x, int y, int z) {
  if (z < 0) return vec4(0.0, 0.0, 0.0, 1.0);
  ivec3 g = ivec3(uGrid.xyz);
  x = clamp(x, 0, g.x - 1); y = clamp(y, 0, g.y - 1); z = min(z, g.z - 1);
  return uAccum[(z * g.y + y) * g.x + x];
}
void main() {
  vec3 c = textureLod(uHdr, vUV, 0.0).rgb;
  float d = min(textureLod(uGeo, vUV, 0.0).w, uFogA.y);
  float s = log(max(d, uFogA.x) / uFogA.x) / log(uFogA.y / uFogA.x) * uGrid.z - 1.0; // slice coordinate (far edges)
  vec2 xy = vUV * uGrid.xy - 0.5;
  ivec2 b = ivec2(floor(xy));
  vec2 f = xy - vec2(b);
  int z0 = int(floor(s));
  float fz = s - float(z0);
  vec4 r = vec4(0.0);
  for (int k = 0; k < 2; ++k) {
    vec4 a = mix(mix(At(b.x, b.y, z0 + k), At(b.x + 1, b.y, z0 + k), f.x), mix(At(b.x, b.y + 1, z0 + k), At(b.x + 1, b.y + 1, z0 + k), f.x), f.y);
    r += a * (k == 0 ? 1.0 - fz : fz);
  }
  oColor = vec4(c * r.a + r.rgb, 1.0);
}
)";
// ---- Temporal anti-aliasing (round 6) ----
// uCurVP / uInvCurVP: this frame without jitter; uPrevVP: the previous frame's (no jitter); uJitVP: what the scene
// pass used. uTaa = (-, -, feedback, history valid), uTaa2 = (sharpen, -, -, -)
#define TEMPORAL_UBO "layout(std140, binding = 9) uniform Temporal3D { mat4 uCurVP; mat4 uPrevVP; mat4 uJitVP; mat4 uInvCurVP; vec4 uTaa; vec4 uTaa2; vec4 uMotion; vec4 uSize; vec4 uUp; mat4 uReproj; };\n"
// A pixel's motion (xy, as a UV offset), the keep-sharp flag (z) and whether it is a surface (a). Only what moved since
// the last frame is drawn into the velocity target (alpha 1); everything else moved by the camera alone and is found
// from the scene depth, which the target's depth holds. uReproj: from this frame's jittered clip space to the previous
// frame's.
#define MOTION_FN(DEPTH) "layout(binding = " #DEPTH ") uniform sampler2D uDepth;\n" \
  "vec4 MotionAt(ivec2 px) {\n" \
  "  ivec2 size = textureSize(uVel, 0);\n" \
  "  px = clamp(px, ivec2(0), size - 1);\n" \
  "  vec4 v = texelFetch(uVel, px, 0);\n" \
  "  if (v.a > 0.5) return v;\n" \
  "  float d = texelFetch(uDepth, px, 0).r;\n" \
  "  vec2 ndc = (vec2(px) + 0.5) / vec2(size) * 2.0 - 1.0;\n" \
  "  vec4 pp = uReproj * vec4(ndc, d * 2.0 - 1.0, 1.0);\n" \
  "  vec2 cur = ndc - uUp.xy * 2.0 / vec2(size);\n" \
  "  return vec4((cur - pp.xy / pp.w) * 0.5, 0.0, d < 1.0 ? 1.0 : 0.0);\n" \
  "}\n"
// Motion vectors: where each opaque surface point was on the previous frame's picture (its object's previous
// placement, the previous camera), as a UV offset; alpha 1 marks surfaces (0: background, the camera alone).
const char* kVelocityVS = "#version 450 core\n#OBJECTS_VS\n" TEMPORAL_UBO R"(
layout(location = 0) in vec3 aPos;
layout(std430, binding = 6) readonly buffer PrevModels { mat4 uPrevModel[]; };
#ifdef SKINNED
layout(std430, binding = 14) readonly buffer PrevPose { float uPrevPose[]; }; // 14 floats per vertex (GFX-5)
#endif
out vec4 vCur; out vec4 vPrev; flat out float vSharp;
void main() {
  vObject = int(aObject + 0.5);
  vec4 w = uModel * vec4(aPos, 1.0);
  vCur = uCurVP * w;
#ifdef SKINNED
  uint i = uint(gl_VertexID) * 14u;
  vec3 before = vec3(uPrevPose[i], uPrevPose[i + 1u], uPrevPose[i + 2u]);
#else
  vec3 before = aPos;
#endif
  vPrev = uPrevVP * (uPrevModel[vObject] * vec4(before, 1.0));
  vSharp = uObjects[vObject].height.y;
  gl_Position = uJitVP * w;
}
)";
const char* kVelocityFS = R"(#version 450 core
in vec4 vCur; in vec4 vPrev; flat in float vSharp;
out vec4 oColor;
void main() { oColor = vec4((vCur.xy / vCur.w - vPrev.xy / vPrev.w) * 0.5, vSharp, 1.0); }
)";
// Resolve: this frame's pixel mixed with the history found through the motion vector; the history is clamped to the
// colour range of the pixel's 3x3 neighbourhood (YCoCg, in a tone-mapped space so bright pixels do not dominate),
// which removes ghosts of things that moved or appeared. No history (first frame, camera cut, off screen): this frame.
const char* kTaaFS = "#version 450 core\n" TEMPORAL_UBO R"(
layout(binding = 0) uniform sampler2D uCur;
layout(binding = 1) uniform sampler2D uHist;
layout(binding = 2) uniform sampler2D uVel;
)" MOTION_FN(3) R"(in vec2 vUV;
out vec4 oColor;
vec3 ToYCoCg(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }
vec3 FromYCoCg(vec3 c) { return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }
vec3 Squash(vec3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }
vec3 Unsquash(vec3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-4); }
vec3 Fetch(vec2 uv) { return ToYCoCg(Squash(max(textureLod(uCur, uv, 0.0).rgb, vec3(0.0)))); }
void main() {
  vec2 texel = 1.0 / vec2(textureSize(uCur, 0));
  vec3 cur = Fetch(vUV), lo = cur, hi = cur;
  // velocity of the nearest surface in the neighbourhood (edges keep their object's motion)
  ivec2 here = ivec2(vUV * vec2(textureSize(uVel, 0)));
  vec4 vel = MotionAt(here);
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      if (x == 0 && y == 0) continue;
      vec3 c = Fetch(vUV + vec2(x, y) * texel);
      lo = min(lo, c);
      hi = max(hi, c);
      vec4 v = MotionAt(here + ivec2(x, y));
      if (v.a > vel.a || (v.a > 0.5 && dot(v.xy, v.xy) > dot(vel.xy, vel.xy))) vel = v;
    }
  vec2 motion = vel.xy;
  vec2 huv = vUV - motion;
  if (uTaa.w < 0.5 || any(lessThan(huv, vec2(0.0))) || any(greaterThan(huv, vec2(1.0)))) {
    oColor = vec4(max(textureLod(uCur, vUV, 0.0).rgb, vec3(0.0)), 1.0);
    return;
  }
  vec3 hist = clamp(ToYCoCg(Squash(max(textureLod(uHist, huv, 0.0).rgb, vec3(0.0)))), lo, hi);
  // faster motion keeps less history (less blur), still enough to smooth edges
  float speed = length(motion / texel);
  float fb = mix(uTaa.z, uTaa.z * 0.8, clamp(speed / 8.0, 0.0, 1.0));
  oColor = vec4(Unsquash(FromYCoCg(mix(cur, hist, fb))), 1.0);
}
)";
// Temporal upscaling (GFX-8): the scene was drawn smaller and jittered; each output pixel takes this frame's samples by
// how near they fall to it, over a history kept at the output size (Catmull-Rom, clipped to the neighbourhood's colour
// box in YCoCg). Where water, glass or particles changed the picture (no motion vectors), the history counts less.
const char* kTaaUpFS = "#version 450 core\n" TEMPORAL_UBO R"(
layout(binding = 0) uniform sampler2D uCur;
layout(binding = 1) uniform sampler2D uHist;
layout(binding = 2) uniform sampler2D uVel;
layout(binding = 3) uniform sampler2D uScene;
layout(binding = 4) uniform sampler2D uOpaque;
)" MOTION_FN(5) R"(in vec2 vUV;
out vec4 oColor;
vec3 ToYCoCg(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }
vec3 FromYCoCg(vec3 c) { return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }
vec3 Squash(vec3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }
vec3 Unsquash(vec3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-4); }
vec3 History(vec2 uv) { // Catmull-Rom in five bilinear taps
  vec2 size = vec2(textureSize(uHist, 0)), p = uv * size, c = floor(p - 0.5) + 0.5, f = p - c;
  vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
  vec2 w12 = w1 + w2, a = (c - 1.0) / size, b = (c + w2 / w12) / size, d = (c + 2.0) / size;
  vec4 sum = vec4(textureLod(uHist, vec2(b.x, a.y), 0.0).rgb, 1.0) * (w12.x * w0.y) + vec4(textureLod(uHist, vec2(a.x, b.y), 0.0).rgb, 1.0) * (w0.x * w12.y) +
             vec4(textureLod(uHist, b, 0.0).rgb, 1.0) * (w12.x * w12.y) + vec4(textureLod(uHist, vec2(d.x, b.y), 0.0).rgb, 1.0) * (w3.x * w12.y) +
             vec4(textureLod(uHist, vec2(b.x, d.y), 0.0).rgb, 1.0) * (w12.x * w3.y);
  // the weights of the taps above sit in the fourth channel
  float total = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
  return max(sum.rgb / total, vec3(0.0));
}
void main() {
  vec2 rsize = uSize.xy, ratio = uSize.zw / uSize.xy, jitter = uUp.xy;
  ivec2 last = ivec2(rsize) - 1;
  vec2 p = vUV * rsize; // this output pixel in render pixels; render texel i holds the point i + 0.5 - jitter
  ivec2 at = ivec2(floor(p + jitter));
  vec3 sum = vec3(0.0), m1 = vec3(0.0), m2 = vec3(0.0), lo = vec3(1e4), hi = vec3(-1e4);
  float total = 0.0, nearest = 0.0, react = 0.0;
  vec4 vel = vec4(0.0);
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      ivec2 i = clamp(at + ivec2(x, y), ivec2(0), last);
      vec3 c = ToYCoCg(Squash(max(texelFetch(uCur, i, 0).rgb, vec3(0.0))));
      vec2 d = (vec2(at + ivec2(x, y)) + 0.5 - jitter - p) * ratio;
      float w = exp(-2.29 * dot(d, d));
      sum += c * w;
      total += w;
      nearest = max(nearest, w);
      m1 += c;
      m2 += c * c;
      lo = min(lo, c);
      hi = max(hi, c);
      vec4 v = MotionAt(i);
      if (v.a > vel.a || (v.a > 0.5 && dot(v.xy, v.xy) > dot(vel.xy, vel.xy))) vel = v;
      if (uUp.z > 0.5) {
        vec3 s = Squash(max(texelFetch(uScene, i, 0).rgb, vec3(0.0))), o = Squash(max(texelFetch(uOpaque, i, 0).rgb, vec3(0.0)));
        react = max(react, clamp(length(s - o) * 3.0, 0.0, 1.0));
      }
    }
  vec3 cur = total > 1e-4 ? sum / total : ToYCoCg(Squash(max(textureLod(uCur, vUV, 0.0).rgb, vec3(0.0))));
  vec2 motion = vel.xy;
  vec2 huv = vUV - motion;
  if (uTaa.w < 0.5 || any(lessThan(huv, vec2(0.0))) || any(greaterThan(huv, vec2(1.0)))) {
    oColor = vec4(Unsquash(FromYCoCg(cur)), 1.0);
    return;
  }
  vec3 mean = m1 / 9.0, dev = sqrt(max(m2 / 9.0 - mean * mean, vec3(0.0)));
  vec3 bl = max(lo, mean - dev * 1.25), bh = min(hi, mean + dev * 1.25);
  vec3 hist = ToYCoCg(Squash(History(huv)));
  vec3 center = 0.5 * (bl + bh), half_ = 0.5 * (bh - bl) + 1e-4, off = hist - center; // clip toward the box's middle
  vec3 over = abs(off) / half_;
  float most = max(over.x, max(over.y, over.z));
  if (most > 1.0) hist = center + off / most;
  // a sample close to the pixel counts for more; motion and surfaces without motion vectors shorten the history
  float alpha = mix(0.025, 1.0 - uTaa.z, nearest);
  alpha = max(alpha, 0.2 * clamp(length(motion * uSize.zw) / 16.0, 0.0, 1.0) * nearest);
  alpha = max(alpha, 0.35 * react);
  oColor = vec4(Unsquash(FromYCoCg(mix(hist, cur, alpha))), 1.0);
}
)";
// Motion blur (GFX-5). 1. Per pixel: the half length of the blur in pixels (the frame's motion x the shutter's share of
// it, capped), the keep-sharp flag, and the view depth.
const char* kBlurPrepFS = "#version 450 core\n" TEMPORAL_UBO R"(
layout(binding = 0) uniform sampler2D uVel;
layout(binding = 1) uniform sampler2D uGeo;
)" MOTION_FN(2) R"(in vec2 vUV;
out vec4 oColor;
void main() {
  ivec2 px = ivec2(vUV * vec2(textureSize(uVel, 0))); // drawn smaller than this picture when upscaling (GFX-8)
  vec4 vel = MotionAt(px);
  vec2 motion = vel.xy;
  vec2 h = motion * uSize.zw * uMotion.x * 0.5;
  float len = length(h);
  if (len > uMotion.z) h *= uMotion.z / len;
  float depth = texelFetch(uGeo, px, 0).w;
  oColor = vec4(h, vel.a > 0.5 ? vel.z : 0.0, depth > 0.0 ? depth : 1e5);
}
)";
// 2. The longest motion in each 20x20 tile; 3. the longest of the tile and its eight neighbours, so that a moving
// thing's blur reaches over what stands still beside it.
const char* kBlurTileFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uPrep;
out vec4 oColor;
void main() {
  ivec2 first = ivec2(gl_FragCoord.xy) * 20, size = textureSize(uPrep, 0);
  vec2 best = vec2(0.0);
  for (int y = 0; y < 20; ++y)
    for (int x = 0; x < 20; ++x) {
      vec4 v = texelFetch(uPrep, min(first + ivec2(x, y), size - 1), 0);
      if (v.z < 0.5 && dot(v.xy, v.xy) > dot(best, best)) best = v.xy;
    }
  oColor = vec4(best, 0.0, 1.0);
}
)";
const char* kBlurNeighborFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uTiles;
out vec4 oColor;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy), size = textureSize(uTiles, 0);
  vec2 best = vec2(0.0);
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      vec2 v = texelFetch(uTiles, clamp(at + ivec2(x, y), ivec2(0), size - 1), 0).xy;
      if (dot(v, v) > dot(best, best)) best = v;
    }
  oColor = vec4(best, 0.0, 1.0);
}
)";
// 4. Gather along the neighbourhood's motion (McGuire et al. 2012): a sample counts when it moves far enough to cover
// this pixel and lies in front, or lies behind a pixel that moves. Where nothing nearby moves a pixel is untouched.
const char* kBlurGatherFS = "#version 450 core\n" TEMPORAL_UBO R"(
layout(binding = 0) uniform sampler2D uColor;
layout(binding = 1) uniform sampler2D uPrep;
layout(binding = 2) uniform sampler2D uNear;
out vec4 oColor;
float Cone(float d, float v) { return clamp(1.0 - d / v, 0.0, 1.0); }
float Cylinder(float d, float v) { return 1.0 - smoothstep(0.95 * v, 1.05 * v, d); }
void main() {
  ivec2 px = ivec2(gl_FragCoord.xy), size = textureSize(uColor, 0);
  vec4 center = texelFetch(uColor, px, 0), v = texelFetch(uPrep, px, 0);
  vec2 reach = texelFetch(uNear, min(px / 20, textureSize(uNear, 0) - 1), 0).xy;
  float len = length(reach);
  if (len < 0.5 || v.z > 0.5) { oColor = center; return; }
  float mine = max(length(v.xy), 0.5), weight = 1.0 / mine, soft = max(0.05 * v.w, 0.05);
  vec3 sum = center.rgb * weight;
  float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
  int n = int(uMotion.y + 0.5);
  for (int i = 0; i < n; ++i) {
    float t = (float(i) + 0.5 + jitter * 0.95) / float(n) * 2.0 - 1.0;
    ivec2 at = clamp(ivec2(gl_FragCoord.xy + reach * t), ivec2(0), size - 1);
    vec4 s = texelFetch(uPrep, at, 0);
    if (s.z > 0.5) continue; // a sharp thing never smears outward
    float theirs = max(length(s.xy), 0.5), d = abs(t) * len;
    float front = clamp(1.0 - (s.w - v.w) / soft, 0.0, 1.0), behind = clamp(1.0 - (v.w - s.w) / soft, 0.0, 1.0);
    float w = front * Cone(d, theirs) + behind * Cone(d, mine) + Cylinder(d, theirs) * Cylinder(d, mine) * 2.0;
    sum += texelFetch(uColor, at, 0).rgb * w;
    weight += w;
  }
  oColor = vec4(sum / weight, center.a);
}
)";
// A plain copy (SSR without TAA keeps the previous frame's picture this way).
const char* kCopyFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uSrc;
in vec2 vUV;
out vec4 oColor;
void main() { oColor = vec4(textureLod(uSrc, vUV, 0.0).rgb, 1.0); }
)";
// Sharpen after the resolve (the blend softens a little): unsharp mask on the 4 neighbours, in the squashed space.
const char* kSharpenFS = "#version 450 core\n" TEMPORAL_UBO R"(
layout(binding = 0) uniform sampler2D uSrc;
in vec2 vUV;
out vec4 oColor;
vec3 Squash(vec3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }
vec3 Unsquash(vec3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 1e-4); }
void main() {
  vec2 t = 1.0 / vec2(textureSize(uSrc, 0));
  vec3 c = Squash(textureLod(uSrc, vUV, 0.0).rgb);
  vec3 n = Squash(textureLod(uSrc, vUV + vec2(0, t.y), 0.0).rgb) + Squash(textureLod(uSrc, vUV - vec2(0, t.y), 0.0).rgb) +
           Squash(textureLod(uSrc, vUV + vec2(t.x, 0), 0.0).rgb) + Squash(textureLod(uSrc, vUV - vec2(t.x, 0), 0.0).rgb);
  vec3 s = clamp(c + (c * 4.0 - n) * uTaa2.x * 0.25, vec3(0.0), vec3(0.999));
  oColor = vec4(Unsquash(s), 1.0);
}
)";
const char* kBloomDownFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uSrc;
in vec2 vUV;
out vec4 oColor;
void main() {
  vec2 t = 1.0 / vec2(textureSize(uSrc, 0));
  vec3 a = texture(uSrc, vUV + t * vec2(-2, 2)).rgb, b = texture(uSrc, vUV + t * vec2(0, 2)).rgb, c = texture(uSrc, vUV + t * vec2(2, 2)).rgb;
  vec3 d = texture(uSrc, vUV + t * vec2(-2, 0)).rgb, e = texture(uSrc, vUV).rgb, f = texture(uSrc, vUV + t * vec2(2, 0)).rgb;
  vec3 g = texture(uSrc, vUV + t * vec2(-2, -2)).rgb, h = texture(uSrc, vUV + t * vec2(0, -2)).rgb, i = texture(uSrc, vUV + t * vec2(2, -2)).rgb;
  vec3 j = texture(uSrc, vUV + t * vec2(-1, 1)).rgb, k = texture(uSrc, vUV + t * vec2(1, 1)).rgb;
  vec3 l = texture(uSrc, vUV + t * vec2(-1, -1)).rgb, m = texture(uSrc, vUV + t * vec2(1, -1)).rgb;
  vec3 o = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
  oColor = vec4(min(o, vec3(64.0)), 1.0); // no fireflies from single very bright pixels
}
)";
const char* kBloomUpFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uSrc;
in vec2 vUV;
out vec4 oColor;
void main() {
  vec2 t = 1.0 / vec2(textureSize(uSrc, 0));
  vec3 s = texture(uSrc, vUV + t * vec2(-1, 1)).rgb + 2.0 * texture(uSrc, vUV + t * vec2(0, 1)).rgb + texture(uSrc, vUV + t * vec2(1, 1)).rgb
         + 2.0 * texture(uSrc, vUV + t * vec2(-1, 0)).rgb + 4.0 * texture(uSrc, vUV).rgb + 2.0 * texture(uSrc, vUV + t * vec2(1, 0)).rgb
         + texture(uSrc, vUV + t * vec2(-1, -1)).rgb + 2.0 * texture(uSrc, vUV + t * vec2(0, -1)).rgb + texture(uSrc, vUV + t * vec2(1, -1)).rgb;
  oColor = vec4(s / 16.0, 1.0);
}
)";

const char* kWireFS = R"(#version 450 core
out vec4 oColor;
void main() { oColor = vec4(0.25, 0.9, 1.0, 0.55); }
)";

// View modes (round 7). Overdraw: every surface adds 1 (no depth test); the heat pass colours the count. Motion:
// TAA's motion vectors coloured by direction (hue) and length (brightness).
const char* kOverdrawFS = R"(#version 450 core
out vec4 oColor;
void main() { oColor = vec4(1.0, 0.0, 0.0, 1.0); }
)";
const char* kOverdrawHeatFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uCount;
in vec2 vUV;
out vec4 oColor;
void main() {
  float n = texture(uCount, vUV).r; // black 0, blue 1, green 2, yellow 4, red 8, white 16+
  vec3 c = n < 0.5 ? vec3(0.0) : n < 2.0 ? mix(vec3(0.05, 0.1, 0.6), vec3(0.1, 0.8, 0.2), n - 1.0)
         : n < 4.0 ? mix(vec3(0.1, 0.8, 0.2), vec3(1.0, 0.9, 0.1), (n - 2.0) / 2.0)
         : n < 8.0 ? mix(vec3(1.0, 0.9, 0.1), vec3(1.0, 0.15, 0.1), (n - 4.0) / 4.0)
         : mix(vec3(1.0, 0.15, 0.1), vec3(1.0), clamp((n - 8.0) / 8.0, 0.0, 1.0));
  oColor = vec4(pow(c, vec3(2.2)), 1.0);
}
)";
const char* kMotionVizFS = "#version 450 core\n" TEMPORAL_UBO R"(
layout(binding = 0) uniform sampler2D uVel;
)" MOTION_FN(1) R"(in vec2 vUV;
out vec4 oColor;
void main() {
  vec4 v = MotionAt(ivec2(vUV * vec2(textureSize(uVel, 0))));
  vec2 px = v.xy * vec2(textureSize(uVel, 0)); // pixels moved since the last frame
  float len = length(px);
  vec3 c = vec3(0.12) * (v.a > 0.5 ? 1.0 : 0.5);
  if (len > 0.05) {
    float h = atan(px.y, px.x) / 6.2831853 + 0.5;
    vec3 hue = clamp(abs(fract(h + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
    c = mix(c, hue, clamp(0.25 + len / 16.0, 0.0, 1.0));
  }
  oColor = vec4(pow(c, vec3(2.2)), 1.0);
}
)";

// Selection: selected items are drawn white into a mask; the outline pass marks pixels within 2 px of the mask.
const char* kMaskFS = R"(#version 450 core
out vec4 oColor;
void main() { oColor = vec4(1.0); }
)";
const char* kFullscreenVS = R"(#version 450 core
layout(location = 0) in vec3 aPos;
void main() { gl_Position = vec4(aPos.xy, 0.0, 1.0); }
)";
const char* kOutlineFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uMask;
out vec4 oColor;
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy), last = textureSize(uMask, 0) - 1;
  if (texelFetch(uMask, clamp(p, ivec2(0), last), 0).r > 0.5) discard;
  float m = 0.0;
  for (int y = -2; y <= 2; ++y)
    for (int x = -2; x <= 2; ++x)
      if (x * x + y * y <= 5) m = max(m, texelFetch(uMask, clamp(p + ivec2(x, y), ivec2(0), last), 0).r);
  if (m < 0.5) discard;
  oColor = vec4(1.0, 0.58, 0.12, 1.0);
}
)";

struct FrameData {
  float viewProj[16], invViewProj[16], lightViewProj[16];
  float camPos[4], toLight[4], light[4], sky[4], ground[4], zenith[4], horizon[4], sun[4], shadow[4], counts[4];
  float camFwd[4];
  float cascadeVP[4][16], cascadeSplit[4], cascadeInfo[4][4], shadow2[4];
  float screen[4], flags[4];
  float cluster[4], cluster2[4];
  float fog[4], fog2[4];
  float localShadow[4];
  float prevViewProj[16];
  float ssr[4];
  float cloud[4], cloud2[4];
  float rt[4];
  float rtSun[4];
  float decal[4];
};
struct SsaoData { float ao[4], ao2[4]; };
struct WaterData { float rect[4], size[4], w[4][4], ws[4][4], shallow[4], deep[4], misc[4]; };
struct LightsData { float pos[16][4], color[16][4], dir[16][4], cone[16][4]; };
struct PostData { float post[4]; float post2[4]; float post3[4]; float post4[4]; float post5[4]; float post6[4]; float post7[4]; float post8[4]; float post9[4]; };
struct ProbesData { float min[8][4], max[8][4], pos[8][4], sh[72][4], info[4], volMin[4], volMax[4], volCount[4]; };
struct PrefilterData { float p[4]; };

void Put(float* dst, const glm::vec3& v, float w = 0) { dst[0] = v.x; dst[1] = v.y; dst[2] = v.z; dst[3] = w; }
void Put(float* dst, Color c, float scale = 1) { dst[0] = c.r * scale; dst[1] = c.g * scale; dst[2] = c.b * scale; dst[3] = c.a; }

constexpr float kStaggerPad = 1.15f; // far cascades (stagger on): the light box is this much wider than the slice
// Orthographic light camera around the bounding sphere of the view slice [near, distance]; the centre snaps to
// whole shadow texels so the map does not shimmer while the camera moves.
glm::mat4 FitShadow(const Camera3D& cam, float aspect, const glm::vec3& toLight, float sliceNear, float distance, int mapSize,
                    float& texelWorld, float& depthRange, float pad = 1.f) {
  float nearZ = std::max(cam.nearZ, sliceNear), farZ = std::min(cam.farZ, distance);
  const bool ortho = cam.orthoSize > 0.f; // an orthographic view has the same width at every depth
  float ty = ortho ? cam.orthoSize : std::tan(glm::radians(cam.fovY * 0.5f)), tx = ty * aspect;
  glm::vec3 f = glm::normalize(cam.target - cam.position), r = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0)));
  if (!std::isfinite(r.x)) r = {1, 0, 0};
  glm::vec3 u = glm::cross(r, f), corners[8];
  for (int i = 0; i < 8; ++i) {
    float z = i < 4 ? nearZ : farZ;
    const float k = ortho ? 1.f : z;
    corners[i] = cam.position + f * z + r * (k * tx * ((i & 1) ? 1.f : -1.f)) + u * (k * ty * ((i & 2) ? 1.f : -1.f));
  }
  glm::vec3 center{0};
  for (const glm::vec3& c : corners) center += c / 8.f;
  float radius = 0;
  for (const glm::vec3& c : corners) radius = std::max(radius, glm::distance(c, center));
  radius = std::ceil(radius * pad * 16.f) / 16.f; // steady size (pad: room around the slice, so an older picture still covers a slightly moved one): no flicker from tiny changes
  glm::vec3 L = glm::normalize(toLight), up = std::fabs(L.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
  texelWorld = 2.f * radius / (float)mapSize;
  glm::mat4 rot = glm::lookAt(glm::vec3(0), -L, up);
  glm::vec3 ls = glm::vec3(rot * glm::vec4(center, 1));
  ls.x = std::floor(ls.x / texelWorld) * texelWorld;
  ls.y = std::floor(ls.y / texelWorld) * texelWorld;
  center = glm::vec3(glm::inverse(rot) * glm::vec4(ls, 1));
  const float casterReach = 100.f; // casters this far toward the light still throw shadows into the slice
  depthRange = 2.f * radius + casterReach;
  glm::mat4 view = glm::lookAt(center + L * (radius + casterReach), center, up);
  return glm::ortho(-radius, radius, -radius, radius, 0.f, depthRange) * view;
}
struct ObjectData { float model[16]; float baseColor[4], params[4], emissive[4], maps[4], extra[4], lightmap[4], kindA[4], kindB[4], kindC[4], height[4]; };
struct TemporalData { float curVP[16], prevVP[16], jitVP[16], invCurVP[16], taa[4], taa2[4], motion[4], size[4], up[4], reproj[16]; };
struct FogData { float grid[4], a[4], b[4], c[4], invVP[16]; };
float Halton(uint32_t i, uint32_t base) {
  float f = 1, r = 0;
  for (; i > 0; i /= base) {
    f /= (float)base;
    r += f * (float)(i % base);
  }
  return r;
}
}

glm::mat4 Camera3D::View() const { return glm::lookAt(position, target, up); }
glm::mat4 Camera3D::Projection(float aspect) const {
  if (orthoSize > 0.f) return glm::ortho(-orthoSize * aspect, orthoSize * aspect, -orthoSize, orthoSize, nearZ, farZ);
  return glm::perspective(glm::radians(fovY), aspect, nearZ, farZ);
}

Color SrgbToLinear(uint8_t r, uint8_t g, uint8_t b) {
  auto f = [](uint8_t v) {
    float c = v / 255.f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
  };
  return {f(r), f(g), f(b), 1};
}

bool ProjectToPixel(const Camera3D& cam, int32_t w, int32_t h, const glm::vec3& p, float& px, float& py) {
  glm::vec4 c = cam.Projection((float)w / (float)std::max(h, 1)) * cam.View() * glm::vec4(p, 1.f);
  if (c.w <= 0.f) return false;
  px = (c.x / c.w * 0.5f + 0.5f) * w;
  py = (c.y / c.w * 0.5f + 0.5f) * h;
  return true;
}

namespace {
PipelineDesc ScenePD(const std::string& vs, const std::string& fs) {
  PipelineDesc pd;
  pd.vertexSource = vs.c_str();
  pd.fragmentSource = fs.c_str();
  pd.attrs[0] = {0, 3, offsetof(Vertex3D, px)};
  pd.attrs[1] = {1, 3, offsetof(Vertex3D, nx)};
  pd.attrs[2] = {2, 2, offsetof(Vertex3D, u)};
  pd.attrs[3] = {3, 4, offsetof(Vertex3D, tx)};
  pd.attrs[4] = {4, 1, 0, 1};
  pd.attrs[5] = {5, 2, offsetof(Vertex3D, lu)};
  pd.attrCount = 6;
  pd.stride = sizeof(Vertex3D);
  pd.instanceStride = sizeof(float);
  pd.depthTest = true;
  return pd;
}
} // namespace

// One graph's pipelines: the three scene variants, and the masked depth variants (shadow, SSAO prepass). All or nothing: a graph the
// driver refuses stays at state 2 and its objects keep drawing with the standard surface.
void Renderer3D::BuildGraphPipes(GraphPipes& gp) {
  const std::string vs = Src(kVS, nullptr, &gp.vertexFn), fs = FragmentSource(gp.surfaceFn);
  PipelineDesc pd = ScenePD(vs, fs);
  pd.cull = CullMode::Back;
  pd.debugName = "graph3d";
  gp.opaque = rhi_->CreatePipeline(pd);
  pd.cull = CullMode::None;
  gp.twoSided = rhi_->CreatePipeline(pd);
  pd.alphaBlend = true;
  pd.depthWrite = false;
  gp.blend = rhi_->CreatePipeline(pd);
  const std::string svs = Src(kShadowGraphVS, nullptr, &gp.vertexFn), sfs = Src(kShadowGraphFS, &gp.surfaceFn), pfs = Src(kPrepassGraphFS, &gp.surfaceFn);
  PipelineDesc sd = ScenePD(svs, sfs);
  sd.cull = CullMode::None;
  sd.depthBiasConstant = 2.f;
  sd.depthBiasSlope = 2.5f;
  sd.depthWrite = true;
  sd.debugName = "graph3d.shadow";
  gp.shadow = rhi_->CreatePipeline(sd);
  PipelineDesc pre = ScenePD(vs, pfs);
  pre.depthWrite = true;
  pre.cull = CullMode::Back;
  pre.debugName = "graph3d.prepass";
  gp.prepass = rhi_->CreatePipeline(pre);
  pre.cull = CullMode::None;
  gp.prepassTwo = rhi_->CreatePipeline(pre);
  const bool ok = gp.opaque.Valid() && gp.twoSided.Valid() && gp.blend.Valid() && gp.shadow.Valid() && gp.prepass.Valid() && gp.prepassTwo.Valid();
  if (!ok)
    for (PipelineHandle* h : {&gp.opaque, &gp.twoSided, &gp.blend, &gp.shadow, &gp.prepass, &gp.prepassTwo}) {
      if (h->Valid()) rhi_->DestroyPipeline(*h);
      *h = {};
    }
  gp.state = ok ? 1 : 2;
}

std::string Renderer3D::FragmentSource(const std::string& surfaceFn) { return surfaceFn.empty() ? Src(kFS) : Src(kFS, &surfaceFn); }
std::string Renderer3D::VertexSource(const std::string& vertexFn) { return Src(kVS, nullptr, &vertexFn); }
std::string Renderer3D::DefaultSurfaceFn() { return kSurfaceDefaultText(); }

bool Renderer3D::CompileSurface(const std::string& surfaceFn, std::string* log, const std::string& vertexFn) {
  if (!rhi_) return false;
  const std::string vs = Src(kVS, nullptr, &vertexFn), fs = FragmentSource(surfaceFn);
  PipelineDesc pd;
  pd.vertexSource = vs.c_str();
  pd.fragmentSource = fs.c_str();
  pd.attrs[0] = {0, 3, offsetof(Vertex3D, px)};
  pd.attrs[1] = {1, 3, offsetof(Vertex3D, nx)};
  pd.attrs[2] = {2, 2, offsetof(Vertex3D, u)};
  pd.attrs[3] = {3, 4, offsetof(Vertex3D, tx)};
  pd.attrs[4] = {4, 1, 0, 1};
  pd.attrs[5] = {5, 2, offsetof(Vertex3D, lu)};
  pd.attrCount = 6;
  pd.stride = sizeof(Vertex3D);
  pd.instanceStride = sizeof(float);
  pd.depthTest = true;
  pd.debugName = "material.check";
  PipelineHandle h = rhi_->CreatePipeline(pd);
  const bool ok = h.Valid();
  if (!ok && log) *log = "the driver refused the shader (see the log above)";
  if (ok) rhi_->DestroyPipeline(h);
  if (ok && !vertexFn.empty()) { // the movement also has to build in the shadow vertex shader (the same function, its own main)
    const std::string svs = Src(kShadowGraphVS, nullptr, &vertexFn), sfs = Src(kShadowGraphFS, &surfaceFn);
    PipelineDesc sd = pd;
    sd.vertexSource = svs.c_str();
    sd.fragmentSource = sfs.c_str();
    sd.debugName = "material.check.shadow";
    PipelineHandle sh = rhi_->CreatePipeline(sd);
    if (!sh.Valid() && log) *log = "the driver refused the shadow shader with the vertex movement";
    const bool sok = sh.Valid();
    if (sok) rhi_->DestroyPipeline(sh);
    return sok;
  }
  return ok;
}

bool Renderer3D::Init(RHI& rhi) {
  rhi_ = &rhi;
  const std::string vs = Src(kVS), fs = Src(kFS), gridVS = Src(kGridVS), gridFS = Src(kGridFS), skyFS = Src(kSkyFS),
                    shadowVS = Src(kShadowVS), shadowFS = Src(kShadowFS);
  PipelineDesc pd;
  pd.vertexSource = vs.c_str();
  pd.fragmentSource = fs.c_str();
  pd.attrs[0] = {0, 3, offsetof(Vertex3D, px)};
  pd.attrs[1] = {1, 3, offsetof(Vertex3D, nx)};
  pd.attrs[2] = {2, 2, offsetof(Vertex3D, u)};
  pd.attrs[3] = {3, 4, offsetof(Vertex3D, tx)};
  pd.attrs[4] = {4, 1, 0, 1}; // instance stream: object index
  pd.attrs[5] = {5, 2, offsetof(Vertex3D, lu)};
  pd.attrCount = 6;
  pd.stride = sizeof(Vertex3D);
  pd.instanceStride = sizeof(float);
  pd.depthTest = true;
  pd.cull = CullMode::Back;
  pd.debugName = "forward3d";
  opaque_ = rhi.CreatePipeline(pd);
  pd.cull = CullMode::None;
  pd.debugName = "forward3d.twosided";
  twoSided_ = rhi.CreatePipeline(pd);
  pd.alphaBlend = true;
  pd.depthWrite = false;
  pd.debugName = "forward3d.blend";
  blend_ = rhi.CreatePipeline(pd);
  if (!opaque_.Valid() || !twoSided_.Valid() || !blend_.Valid()) return false;
  { // water (GFX-2): its own grid, -1..1 in x and z
    const std::string wvs = Src(kWaterVS), wfs = Src(kWaterFS), wsimple = Src(kWaterSimpleFS), under = Src(kUnderwaterFS);
    PipelineDesc wd;
    wd.vertexSource = wvs.c_str();
    wd.fragmentSource = wfs.c_str();
    wd.attrs[0] = {0, 3, 0};
    wd.attrCount = 1;
    wd.stride = 12;
    wd.depthTest = true;
    wd.debugName = "water";
    water_ = rhi.CreatePipeline(wd);
    wd.fragmentSource = wsimple.c_str();
    wd.alphaBlend = true;
    wd.depthWrite = false;
    wd.debugName = "water.simple";
    waterSimple_ = rhi.CreatePipeline(wd);
    PipelineDesc ud;
    ud.vertexSource = kPostVS;
    ud.fragmentSource = under.c_str();
    ud.attrs[0] = {0, 3, 0};
    ud.attrCount = 1;
    ud.stride = 12;
    ud.debugName = "water.under";
    underwater_ = rhi.CreatePipeline(ud);
    if (!water_.Valid() || !waterSimple_.Valid() || !underwater_.Valid()) return false;
    constexpr int kGrid = 160;
    std::vector<float> grid;
    grid.reserve((size_t)kGrid * kGrid * 18);
    for (int z = 0; z < kGrid; ++z)
      for (int x = 0; x < kGrid; ++x) {
        const float x0 = x * 2.f / kGrid - 1, x1 = (x + 1) * 2.f / kGrid - 1, z0 = z * 2.f / kGrid - 1, z1 = (z + 1) * 2.f / kGrid - 1;
        for (float v : {x0, 0.f, z0, x0, 0.f, z1, x1, 0.f, z1, x0, 0.f, z0, x1, 0.f, z1, x1, 0.f, z0}) grid.push_back(v);
      }
    waterVerts_ = (uint32_t)(grid.size() / 3);
    waterGrid_ = rhi.CreateBuffer(BufferUsage::Vertex, grid.data(), grid.size() * sizeof(float));
    waterUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(WaterData), true);
  }
  {
    const std::string prepassFS = Src(kPrepassFS);
    PipelineDesc pre = pd;
    pre.fragmentSource = prepassFS.c_str();
    pre.alphaBlend = false;
    pre.depthWrite = true;
    pre.cull = CullMode::Back;
    pre.debugName = "ssao.prepass";
    prepass_ = rhi.CreatePipeline(pre);
    pre.cull = CullMode::None;
    pre.debugName = "ssao.prepass.twosided";
    prepassTwo_ = rhi.CreatePipeline(pre);
    if (!prepass_.Valid() || !prepassTwo_.Valid()) return false;
  }
  pd.fragmentSource = kMaskFS; // same vertex stage and layout as the scene
  pd.alphaBlend = false;
  pd.depthTest = false;
  pd.debugName = "editor.mask";
  mask_ = rhi.CreatePipeline(pd);
  PipelineDesc gp;
  gp.vertexSource = gridVS.c_str();
  gp.fragmentSource = gridFS.c_str();
  gp.attrs[0] = {0, 3, 0};
  gp.attrCount = 1;
  gp.stride = 12;
  gp.alphaBlend = true;
  gp.depthTest = true;
  gp.depthWrite = false;
  gp.depthBiasConstant = -4.f; // pulled toward the camera, more on slopes: an MSAA depth copy keeps one sample
  gp.depthBiasSlope = -4.f;    // (off the pixel centre), which a fixed lift misses at grazing angles
  gp.debugName = "editor.grid";
  grid_ = rhi.CreatePipeline(gp);
  gp.vertexSource = kFullscreenVS;
  gp.fragmentSource = kOutlineFS;
  gp.depthTest = false;
  gp.depthBiasConstant = gp.depthBiasSlope = 0;
  gp.debugName = "editor.outline";
  outline_ = rhi.CreatePipeline(gp);
  gp.vertexSource = kSkyVS;
  gp.fragmentSource = skyFS.c_str();
  gp.alphaBlend = false;
  gp.depthTest = true; // only where nothing was drawn (depth still at the far plane)
  gp.depthWrite = false;
  gp.debugName = "sky";
  sky_ = rhi.CreatePipeline(gp);
  std::string cloudFS = skyFS;
  if (const size_t eol = cloudFS.find('\n'); eol != std::string::npos) cloudFS.insert(eol + 1, "#define CLOUD_PASS 1\n");
  {
    PipelineDesc cp = gp;
    cp.fragmentSource = cloudFS.c_str();
    cp.depthTest = cp.depthWrite = false;
    clouds_ = rhi.CreatePipeline(cp);
  }
  pd.vertexSource = shadowVS.c_str();
  pd.fragmentSource = shadowFS.c_str();
  pd.depthTest = true;
  pd.depthWrite = true;
  pd.alphaBlend = false;
  pd.cull = CullMode::None;      // thin and open meshes cast from both sides
  pd.depthBiasConstant = 2.f;    // with the normal offset in the lit pass: no acne, little peter-panning
  pd.depthBiasSlope = 2.5f;
  pd.debugName = "shadow";
  shadowPipe_ = rhi.CreatePipeline(pd);
  if (!mask_.Valid() || !grid_.Valid() || !outline_.Valid() || !sky_.Valid() || !clouds_.Valid() || !shadowPipe_.Valid()) return false;
  {
    PipelineDesc wd;
    wd.vertexSource = vs.c_str();
    wd.fragmentSource = kWireFS;
    wd.attrs[0] = {0, 3, offsetof(Vertex3D, px)};
    wd.attrs[1] = {1, 3, offsetof(Vertex3D, nx)};
    wd.attrs[2] = {2, 2, offsetof(Vertex3D, u)};
    wd.attrs[3] = {3, 4, offsetof(Vertex3D, tx)};
    wd.attrs[4] = {4, 1, 0, 1};
    wd.attrs[5] = {5, 2, offsetof(Vertex3D, lu)};
    wd.attrCount = 6;
    wd.stride = sizeof(Vertex3D);
    wd.instanceStride = sizeof(float);
    wd.alphaBlend = true;
    wd.wireframe = true;
    wd.depthTest = true;
    wd.depthWrite = false;
    wd.depthBiasConstant = -2.f; // lines win over their own faces
    wd.depthBiasSlope = -1.f;
    wd.debugName = "editor.wireframe";
    wire_ = rhi.CreatePipeline(wd);
    if (!wire_.Valid()) return false;
    wd.depthTest = false; // the wireframe view: every edge, also the hidden ones
    wd.debugName = "view.wireframe";
    wireXray_ = rhi.CreatePipeline(wd);
    wd.wireframe = false;
    wd.alphaBlend = false;
    wd.additive = true;
    wd.depthBiasConstant = wd.depthBiasSlope = 0;
    wd.fragmentSource = kOverdrawFS;
    wd.debugName = "view.overdraw";
    overdraw_ = rhi.CreatePipeline(wd);
    if (!wireXray_.Valid() || !overdraw_.Valid()) return false;
  }
  for (TimerFrame& t : timers_)
    for (uint32_t& q : t.q) q = rhi.CreateQuery();
  lightsUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(LightsData), true);
  shadowPassUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(float) * 16, true);
  postUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(PostData), true);
  probesUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(ProbesData), true);
  prefilterUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(PrefilterData), true);
  envArray_ = rhi.CreateCubemap(kEnvSize, kEnvLevels, kMaxProbes + 1);
  int scratchLevels = 1;
  for (int sz = kEnvSize; sz > 1; sz >>= 1) ++scratchLevels;
  scratchCube_ = rhi.CreateCubemap(kEnvSize, scratchLevels);
  volumeCapacity_ = 9;
  volumeBuffer_ = rhi.CreateBuffer(BufferUsage::Storage, nullptr, volumeCapacity_ * 16, true); // bound even when empty
  PipelineDesc pp; // fullscreen post passes
  pp.vertexSource = kPostVS;
  pp.attrs[0] = {0, 3, 0};
  pp.attrCount = 1;
  pp.stride = 12;
  pp.fragmentSource = kToneMapFS;
  pp.debugName = "post.tonemap";
  toneMap_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kFxaaFS;
  pp.debugName = "post.fxaa";
  fxaa_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kBloomDownFS;
  pp.debugName = "post.bloom.down";
  bloomDown_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kLumFS;
  pp.debugName = "post.lum";
  lum_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kDofFS;
  pp.debugName = "post.dof";
  dof_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kShaftsFS;
  pp.debugName = "post.shafts";
  shafts_ = rhi.CreatePipeline(pp);
  if (!dof_.Valid() || !shafts_.Valid()) return false;
  pp.fragmentSource = kAdaptFS;
  pp.debugName = "post.adapt";
  adapt_ = rhi.CreatePipeline(pp);
  if (!lum_.Valid() || !adapt_.Valid()) return false;
  const std::string ssaoFS = Src(kSsaoFS);
  pp.fragmentSource = ssaoFS.c_str();
  pp.debugName = "ssao";
  ssao_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kAoBlurFS;
  pp.debugName = "ssao.blur";
  aoBlur_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kOccReduceFS;
  pp.debugName = "occlusion.reduce";
  occReduce_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kRtAccumFS;
  pp.debugName = "rtreflect.accum";
  rtAccum_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = kRtBlurFS;
  pp.debugName = "rtreflect.blur";
  rtBlur_ = rhi.CreatePipeline(pp);
  rtUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(float) * (16 * 2 + 4 * 4), true);
  { // a software rasteriser draws on the CPU inside the calls: the automatic GPU culling is for real GPUs
    std::string n = rhi.gpuName;
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    softwareGl_ = n.find("llvmpipe") != std::string::npos || n.find("softpipe") != std::string::npos || n.find("swrast") != std::string::npos || n.find("software") != std::string::npos ||
                  n.find("warp") != std::string::npos || n.find("basic render") != std::string::npos;
  }
  if (rhi.SupportsCompute()) { // GPU culling (GFX-15)
    gpuShadowCull_ = std::make_shared<GpuShadowCull>();
    if (!gpuShadowCull_->Create(rhi)) gpuShadowCull_.reset();
    gpuCull_ = rhi.CreateComputePipeline(kGpuCullCS, "cull.camera");
    gpuCullUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, 256, true);
  }
  { // decals (GFX-14): boxes pulled by vertex id, no depth test (the prepass is read), written over what is there
    PipelineDesc dd;
    dd.vertexSource = kDecalVS;
    dd.attrCount = 0;
    dd.stride = 4;
    dd.depthTest = false;
    dd.depthWrite = false;
    dd.alphaBlend = false;
    dd.cull = CullMode::None;
    const std::string albedoFS = kDecalFS, normalFS = std::string(kDecalFS).insert(std::strlen("#version 450 core\n"), "#define DECAL_NORMAL\n");
    dd.fragmentSource = albedoFS.c_str();
    dd.debugName = "decal.albedo";
    decalA_ = rhi.CreatePipeline(dd);
    dd.fragmentSource = normalFS.c_str();
    dd.debugName = "decal.normal";
    decalN_ = rhi.CreatePipeline(dd);
    decalFrame_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(float) * (16 * 2 + 4 * 2), true);
    decalData_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, (size_t)kDecalBlock * 40 * sizeof(float) * (kMaxDecals / kDecalBlock), true);
  }
  if (!rtDenoise_.Init(rhi, pp)) return false;
  if (!ssao_.Valid() || !aoBlur_.Valid() || !occReduce_.Valid() || !rtAccum_.Valid() || !rtBlur_.Valid()) return false;
  ssaoUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(SsaoData), true);
  { // temporal anti-aliasing (round 6)
    const std::string velVS = Src(kVelocityVS);
    PipelineDesc vd = pd; // the scene's vertex layout
    vd.vertexSource = velVS.c_str();
    vd.fragmentSource = kVelocityFS;
    vd.alphaBlend = vd.additive = vd.wireframe = false;
    vd.depthTest = true;
    vd.depthWrite = true;
    vd.cull = CullMode::None;
    vd.depthBiasConstant = vd.depthBiasSlope = -2.f; // drawn over the copied scene depth: its own surface passes
    vd.debugName = "taa.velocity";
    velocity_ = rhi.CreatePipeline(vd);
    std::string skinVS = velVS; // the same with the pose before (GFX-5)
    skinVS.insert(skinVS.find('\n') + 1, "#define SKINNED 1\n");
    vd.vertexSource = skinVS.c_str();
    vd.debugName = "motion.skinned";
    velocitySkin_ = rhi.CreatePipeline(vd);
    pp.fragmentSource = kTaaFS;
    pp.debugName = "taa.resolve";
    taa_ = rhi.CreatePipeline(pp);
    pp.fragmentSource = kTaaUpFS;
    pp.debugName = "taa.upscale";
    taaUp_ = rhi.CreatePipeline(pp);
    pp.fragmentSource = kSharpenFS;
    pp.debugName = "taa.sharpen";
    sharpen_ = rhi.CreatePipeline(pp);
    pp.fragmentSource = kCopyFS;
    pp.debugName = "post.copy";
    copy_ = rhi.CreatePipeline(pp);
    for (auto [handle, source, name] : {std::tuple{&blurPrep_, kBlurPrepFS, "motion.prep"}, std::tuple{&blurTile_, kBlurTileFS, "motion.tiles"},
                                        std::tuple{&blurNeighbor_, kBlurNeighborFS, "motion.neighbours"}, std::tuple{&blurGather_, kBlurGatherFS, "motion.blur"}}) {
      pp.fragmentSource = source; // GFX-5
      pp.debugName = name;
      *handle = rhi.CreatePipeline(pp);
    }
    pp.fragmentSource = kOverdrawHeatFS;
    pp.debugName = "view.overdraw_heat";
    overdrawHeat_ = rhi.CreatePipeline(pp);
    pp.fragmentSource = kMotionVizFS;
    pp.debugName = "view.motion";
    motionViz_ = rhi.CreatePipeline(pp);
    if (!overdrawHeat_.Valid() || !motionViz_.Valid()) return false;
    const std::string fogLight = Src(kFogLightCS), fogIntegrate = Src(kFogIntegrateCS), fogApply = Src(kFogApplyFS);
    fogLight_ = rhi.CreateComputePipeline(fogLight.c_str(), "fog.light");
    fogIntegrate_ = rhi.CreateComputePipeline(fogIntegrate.c_str(), "fog.integrate");
    pp.fragmentSource = fogApply.c_str();
    pp.debugName = "fog.apply";
    fogApply_ = rhi.CreatePipeline(pp);
    if (!fogApply_.Valid()) return false; // the froxel passes are compute: without them (web, ES 3.0) volumetric fog stays off
    if (rhi.SupportsCompute() && (!fogLight_.Valid() || !fogIntegrate_.Valid())) return false;
    fogUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(FogData), true);
    if (!velocity_.Valid() || !velocitySkin_.Valid() || !blurPrep_.Valid() || !blurTile_.Valid() || !blurNeighbor_.Valid() || !blurGather_.Valid() ||
        !taa_.Valid() || !taaUp_.Valid() || !sharpen_.Valid() || !copy_.Valid()) return false;
    temporalUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(TemporalData), true);
  }
  pp.fragmentSource = kBloomUpFS;
  pp.additive = true;
  pp.debugName = "post.bloom.up";
  bloomUp_ = rhi.CreatePipeline(pp);
  const std::string skyCubeFS = Src(kSkyCubeFS), prefilterFS = Src(kPrefilterFS);
  pp.additive = false;
  pp.fragmentSource = skyCubeFS.c_str();
  pp.debugName = "ibl.skycube";
  skyCube_ = rhi.CreatePipeline(pp);
  pp.fragmentSource = prefilterFS.c_str();
  pp.debugName = "ibl.prefilter";
  prefilter_ = rhi.CreatePipeline(pp);
  if (!toneMap_.Valid() || !fxaa_.Valid() || !bloomDown_.Valid() || !bloomUp_.Valid() || !skyCube_.Valid() || !prefilter_.Valid())
    return false;
  noShadowRT_ = rhi.CreateDepthTarget(1);
  rhi.BeginRenderTarget(noShadowRT_, {0, 0, 0, 0});
  rhi.EndRenderTarget();
  const float quad[18] = {-1, 0, -1, -1, 0, 1, 1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0, -1};
  gridQuad_ = rhi.CreateBuffer(BufferUsage::Vertex, quad, sizeof(quad));
  const float tri[9] = {-1, -1, 0, 3, -1, 0, -1, 3, 0};
  fullscreen_ = rhi.CreateBuffer(BufferUsage::Vertex, tri, sizeof(tri));
  frameUbo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(FrameData), true);
  const uint8_t white[4] = {255, 255, 255, 255};
  white_ = rhi.CreateTexture2D(1, 1, TextureFormat::SRGBA8, white);
  { // blob shadow spot (3-5b): white, alpha falling off smoothly from the centre
    std::vector<uint8_t> spot(64 * 64 * 4, 255);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 64; ++x) {
        const float d = std::min(glm::length(glm::vec2(x + 0.5f, y + 0.5f) / 32.f - 1.f), 1.f);
        // full under the object (its footprint is 1 / 1.6 of the spot), fading out over the rest
        const float t = std::clamp((d - 0.6f) / 0.4f, 0.f, 1.f);
        spot[(y * 64 + x) * 4 + 3] = (uint8_t)std::lround(255 * (1 - t * t * (3 - 2 * t)));
      }
    TextureDesc sd;
    sd.w = sd.h = 64;
    sd.mipmaps = true;
    blobTex_ = rhi.CreateTexture(sd, spot.data());
    blobQuad_ = CreateMesh(MakePlaneXZ(1, 1));
  }

  return true;
}

void Renderer3D::ReleaseTemporal(Temporal& t) {
  for (RenderTargetHandle& r : t.hist) { rhi_->DestroyRenderTarget(r); r = {}; }
  rhi_->DestroyRenderTarget(t.out);
  rhi_->DestroyRenderTarget(t.velocity);
  rhi_->DestroyRenderTarget(t.prevColor);
  t.out = t.velocity = t.prevColor = {};
  t.w = t.h = t.ow = t.oh = 0;
  t.valid = false;
}

const DynamicGI* Renderer3D::TracedGI() const {
  if (dynGI_) dynGI_->Sync();
  return dynGI_.get();
}

void Renderer3D::StartGiJob() {
  if (!giJobLight_ || !dynGI_) return;
  DynamicGI::Settings gs; // trace the next probes on a worker: it runs while the frame is drawn and presented and the next one's game logic runs
  gs.probesPerUpdate = giJobProbes_;
  gs.raysPerProbe = giJobRays_;
  gs.hysteresis = giJobHysteresis_;
  dynGI_->StartUpdate(*giJobLight_, gs);
  giJobLight_ = nullptr;
}

void Renderer3D::FinishGiJob() {
  if (!dynGI_ || !dynGI_->Pending()) return;
  double us = 0;
  const int traced = dynGI_->Finish(&us);
  if (traced > 0) { // what one ray cost (microseconds of wall time, smoothed), as for the rays traced on this thread
    const float perRay = (float)(us / ((double)traced * giJobRays_));
    giRayUs_ = giRayUs_ <= 0.f ? perRay : giRayUs_ * 0.8f + perRay * 0.2f;
  }
  if (std::getenv("BDG_GI_PROFILE")) LogInfo("gi: traced {} probes, {} rays each, in {:.2f} ms on a worker", traced, giJobRays_, us / 1000.0);
}

void Renderer3D::Shutdown() {
  if (!rhi_) return;
  FinishGiJob();
  LodBuilder::Instance().Cancel();
  for (auto& [id, t] : temporal_) ReleaseTemporal(t);
  temporal_.clear();
  rhi_->DestroyBuffer(temporalUbo_);
  rhi_->DestroyBuffer(prevModelBuffer_);
  rhi_->DestroyBuffer(visBuffer_);
  rhi_->DestroyBuffer(fogUbo_);
  rhi_->DestroyBuffer(fogMedia_);
  rhi_->DestroyBuffer(fogAccum_);
  rhi_->DestroyRenderTarget(fogRT_);
  rhi_->DestroyRenderTarget(overdrawRT_);
  rhi_->DestroyRenderTarget(debugRT_);
  for (PipelineHandle p : {wireXray_, overdraw_, overdrawHeat_, motionViz_})
    if (p.Valid()) rhi_->DestroyPipeline(p);
  for (PipelineHandle p : {fogLight_, fogIntegrate_, fogApply_})
    if (p.Valid()) rhi_->DestroyPipeline(p);
  for (RenderTargetHandle& t : blurRT_) {
    rhi_->DestroyRenderTarget(t);
    t = {};
  }
  blurW_ = blurH_ = 0;
  rhi_->DestroyRenderTarget(opaqueRT_);
  opaqueRT_ = {};
  opaqueW_ = opaqueH_ = 0;
  for (PipelineHandle p : {taaUp_, velocity_, velocitySkin_, blurPrep_, blurTile_, blurNeighbor_, blurGather_, taa_, sharpen_, copy_})
    if (p.Valid()) rhi_->DestroyPipeline(p);
  rhi_->DestroyBuffer(frameUbo_);
  rhi_->DestroyBuffer(objectBuffer_);
  rhi_->DestroyBuffer(instanceIds_);
  rhi_->DestroyTexture(white_);
  for (auto& [id, a] : adapt_s)
    for (RenderTargetHandle r : a.rt) rhi_->DestroyRenderTarget(r);
  adapt_s.clear();
  if (lumRT_.Valid()) rhi_->DestroyRenderTarget(lumRT_);
  if (dofRT_.Valid()) rhi_->DestroyRenderTarget(dofRT_);
  if (shaftRT_.Valid()) rhi_->DestroyRenderTarget(shaftRT_);
  for (PipelineHandle p : {lum_, adapt_, dof_, shafts_, skin_})
    if (p.Valid()) rhi_->DestroyPipeline(p);
  skin_ = {};
  for (PipelineHandle p : {opaque_, twoSided_, blend_, grid_, mask_, outline_, sky_, clouds_, shadowPipe_, toneMap_, fxaa_, bloomDown_, bloomUp_, wire_})
    rhi_->DestroyPipeline(p);
  for (TimerFrame& t : timers_)
    for (uint32_t& q : t.q) rhi_->DestroyQuery(q);
  rhi_->DestroyBuffer(postUbo_);
  rhi_->DestroyBuffer(shadowPassUbo_);
  rhi_->DestroyBuffer(ssaoUbo_);
  for (PipelineHandle wp : {water_, waterSimple_, underwater_})
    if (wp.Valid()) rhi_->DestroyPipeline(wp);
  if (waterGrid_.Valid()) rhi_->DestroyBuffer(waterGrid_);
  if (waterUbo_.Valid()) rhi_->DestroyBuffer(waterUbo_);
  if (waterRT_.Valid()) rhi_->DestroyRenderTarget(waterRT_);
  water_ = waterSimple_ = underwater_ = {};
  waterGrid_ = waterUbo_ = {};
  waterRT_ = {};
  rhi_->DestroyBuffer(lightBuffer_);
  rhi_->DestroyTexture(gradingLut_);
  rhi_->DestroyTexture(blobTex_);
  DestroyMesh(blobQuad_);
  rhi_->DestroyBuffer(clusterBuffer_);
  for (PipelineHandle p : {prepass_, prepassTwo_, ssao_, aoBlur_, occReduce_, rtAccum_, rtBlur_}) rhi_->DestroyPipeline(p);
  rhi_->DestroyBuffer(rtUbo_);
  if (gpuShadowCull_) gpuShadowCull_->Destroy(*rhi_);
  gpuShadowCull_.reset();
  for (PipelineHandle p : {decalA_, decalN_, gpuCull_}) rhi_->DestroyPipeline(p);
  for (BufferHandle b : {gpuCam_.bounds, gpuCam_.commands, gpuCam_.ids, gpuCam_.table, gpuCam_.state, gpuCullUbo_}) rhi_->DestroyBuffer(b);
  rhi_->DestroyTexture(gpuCam_.occTex);
  for (uint32_t slot : gpuCam_.reads) rhi_->DestroyBufferReadback(slot);
  gpuCam_ = {};
  for (RenderTargetHandle t : {decalAlbedo_, decalNormal_}) rhi_->DestroyRenderTarget(t);
  rhi_->DestroyBuffer(decalFrame_);
  rhi_->DestroyBuffer(decalData_);
  for (auto* stages : {&rtRefl_, &rtGi_}) for (auto& [id, st] : *stages) {
    rhi_->DestroyTexture(st.rays);
#ifndef __EMSCRIPTEN__
    if (st.sharedId) {
      rt::SharedImage old{st.shared, st.w, st.h, st.sharedId};
      vk_->DestroyImage(old);
    }
#endif
    for (RenderTargetHandle t : {st.acc[0], st.acc[1], st.blur}) rhi_->DestroyRenderTarget(t);
    rtDenoise_.Destroy(st.denoise);
  }
  for (auto& [id, st] : rtShadows_) {
#ifndef __EMSCRIPTEN__
    if (st.sharedId) {
      rt::SharedImage old{st.shared, st.w, st.h, st.sharedId}, seen{st.surface, st.w, st.h, st.surfaceId};
      vk_->DestroyImage(old);
      vk_->DestroyImage(seen);
    }
#endif
    rtDenoise_.Destroy(st.denoise);
  }
  rtShadows_.clear();
  rtDenoise_.Shutdown();
  rtRefl_.clear();
  rtGi_.clear();
  vk_.reset(); // before the RHI it shares with goes
  vkTried_ = false;
  for (auto& [id, st] : occlusion_) {
    rhi_->DestroyRenderTarget(st.rt);
    for (uint32_t slot : st.slots) rhi_->DestroyReadback(slot);
  }
  occlusion_.clear();
  for (auto& [hash, gp] : graphPipes_)
    for (PipelineHandle p : {gp.opaque, gp.twoSided, gp.blend, gp.shadow, gp.prepass, gp.prepassTwo})
      if (p.Valid()) rhi_->DestroyPipeline(p);
  graphPipes_.clear();
  rhi_->DestroyBuffer(matParamBuffer_);
  for (RenderTargetHandle t : {geoRT_, aoRT_[0], aoRT_[1], cloudRT_}) rhi_->DestroyRenderTarget(t);
  rhi_->DestroyBuffer(probesUbo_);
  rhi_->DestroyBuffer(prefilterUbo_);
  rhi_->DestroyTexture(envArray_);
  rhi_->DestroyTexture(scratchCube_);
  rhi_->DestroyRenderTarget(captureRT_);
  rhi_->DestroyBuffer(volumeBuffer_);
  ClearLightmaps();
  rhi_->DestroyTexture(smallCube_);
  rhi_->DestroyRenderTarget(smallCaptureRT_);
  rhi_->DestroyPipeline(skyCube_);
  rhi_->DestroyPipeline(prefilter_);
  for (RenderTargetHandle t : bloom_) rhi_->DestroyRenderTarget(t);
  rhi_->DestroyRenderTarget(hdrRT_);
  rhi_->DestroyRenderTarget(ldrRT_);
  rhi_->DestroyBuffer(lightsUbo_);
  rhi_->DestroyRenderTarget(shadowRT_);
  rhi_->DestroyRenderTarget(noShadowRT_);
  rhi_->DestroyRenderTarget(localShadowRT_);
  rhi_->DestroyBuffer(localShadowBuffer_);
  rhi_->DestroyBuffer(gridQuad_);
  rhi_->DestroyBuffer(fullscreen_);
  rhi_->DestroyRenderTarget(maskRT_);
  rhi_ = nullptr;
}

Mesh3D Renderer3D::CreateMesh(const MeshData& d, bool autoLods) {
  Mesh3D m;
  m.vertices = rhi_->CreateBuffer(BufferUsage::Vertex, d.vertices.data(), d.vertices.size() * sizeof(Vertex3D));
  m.indices = rhi_->CreateBuffer(BufferUsage::Index, d.indices.data(), d.indices.size() * sizeof(uint32_t));
  m.indexCount = (uint32_t)d.indices.size();
  m.source = std::make_shared<const MeshData>(d);
  m.contentHash = MeshContentHash(d);
  for (size_t i = 0; i < d.vertices.size(); ++i) {
    glm::vec3 p(d.vertices[i].px, d.vertices[i].py, d.vertices[i].pz);
    m.boundsMin = i ? glm::min(m.boundsMin, p) : p;
    m.boundsMax = i ? glm::max(m.boundsMax, p) : p;
  }
  // Levels of detail (GFX-7) are made off the main thread and arrive in a later frame (LodBuilder::Pump in Render).
  if (autoLods && WantsLods(*m.source)) LodBuilder::Instance().Request(m.lods.Own(), m.source, m.contentHash);
  return m;
}

// 7-1: linear blend skinning of Vertex3D (14 floats) with 4 influences per vertex (skin: 6 uints, joints as two
// 16-bit pairs and weights as float bits). Normals and tangents use the blended matrix's upper 3x3, renormalised.
static const char* kSkinCS = R"(#version 450
layout(local_size_x = 64) in;
layout(std430, binding = 8) readonly buffer SrcV { float src[]; };
layout(std430, binding = 9) readonly buffer SkinW { uint skin[]; };
layout(std430, binding = 10) readonly buffer Joints { mat4 joints[]; };
layout(std430, binding = 11) writeonly buffer DstV { float dst[]; };
void main() {
  uint i = gl_GlobalInvocationID.x;
  if (i >= uint(skin.length()) / 6u) return;
  uint s = i * 6u, b = i * 14u;
  uint j01 = skin[s], j23 = skin[s + 1u];
  uint n = uint(joints.length());
  uint j0 = min(j01 & 0xffffu, n - 1u), j1 = min(j01 >> 16, n - 1u), j2 = min(j23 & 0xffffu, n - 1u), j3 = min(j23 >> 16, n - 1u);
  vec4 w = vec4(uintBitsToFloat(skin[s + 2u]), uintBitsToFloat(skin[s + 3u]), uintBitsToFloat(skin[s + 4u]), uintBitsToFloat(skin[s + 5u]));
  mat4 m = joints[j0] * w.x + joints[j1] * w.y + joints[j2] * w.z + joints[j3] * w.w;
  vec3 p = (m * vec4(src[b], src[b + 1u], src[b + 2u], 1.0)).xyz;
  mat3 r = mat3(m);
  vec3 nrm = r * vec3(src[b + 3u], src[b + 4u], src[b + 5u]);
  nrm = dot(nrm, nrm) > 0.0 ? normalize(nrm) : vec3(0.0, 1.0, 0.0);
  vec3 t = r * vec3(src[b + 8u], src[b + 9u], src[b + 10u]);
  t = dot(t, t) > 0.0 ? normalize(t) : t;
  dst[b] = p.x; dst[b + 1u] = p.y; dst[b + 2u] = p.z;
  dst[b + 3u] = nrm.x; dst[b + 4u] = nrm.y; dst[b + 5u] = nrm.z;
  dst[b + 6u] = src[b + 6u]; dst[b + 7u] = src[b + 7u];
  dst[b + 8u] = t.x; dst[b + 9u] = t.y; dst[b + 10u] = t.z; dst[b + 11u] = src[b + 11u];
  dst[b + 12u] = src[b + 12u]; dst[b + 13u] = src[b + 13u];
}
)";

Renderer3D::SkinSource Renderer3D::CreateSkinSource(const MeshData& bind, const std::vector<SkinVertex>& skin) {
  SkinSource s;
  if (!rhi_ || bind.vertices.empty() || skin.size() != bind.vertices.size()) return s;
  static_assert(sizeof(Vertex3D) == 14 * sizeof(float), "the skinning shader reads 14 floats per vertex");
  std::vector<uint32_t> packed(skin.size() * 6);
  for (size_t i = 0; i < skin.size(); ++i) {
    uint32_t* o = &packed[i * 6];
    o[0] = (uint32_t)skin[i].joint[0] | ((uint32_t)skin[i].joint[1] << 16);
    o[1] = (uint32_t)skin[i].joint[2] | ((uint32_t)skin[i].joint[3] << 16);
    std::memcpy(o + 2, skin[i].weight, 4 * sizeof(float));
  }
  s.vertices = rhi_->CreateBuffer(BufferUsage::Storage, bind.vertices.data(), bind.vertices.size() * sizeof(Vertex3D));
  s.skin = rhi_->CreateBuffer(BufferUsage::Storage, packed.data(), packed.size() * sizeof(uint32_t));
  s.vertexCount = (uint32_t)bind.vertices.size();
  return s;
}

void Renderer3D::DestroySkinSource(SkinSource& s) {
  if (rhi_) {
    rhi_->DestroyBuffer(s.vertices);
    rhi_->DestroyBuffer(s.skin);
  }
  s = {};
}

Mesh3D Renderer3D::CreateSkinTarget(const MeshData& bind) {
  Mesh3D m = CreateMesh(bind, false); // the bind pose's levels would not follow the pose
  m.bind = std::move(m.source); // (GFX-12: the ray tracer)
  m.source.reset();      // the pose changes every frame: no lightmap unwrap or baked-GI cache for it
  m.contentHash = 0;
  return m;
}

bool Renderer3D::Skin(const SkinSource& s, BufferHandle joints, Mesh3D& target) {
  if (!rhi_ || !s.vertices.Valid() || !joints.Valid() || !target.vertices.Valid()) return false;
  ++skinSerial_;
  if (!skin_.Valid()) {
    skin_ = rhi_->CreateComputePipeline(kSkinCS, "skinning");
    if (!skin_.Valid()) return false;
  }
  const size_t bytes = (size_t)s.vertexCount * sizeof(Vertex3D);
  if (keepPose_ && target.poseSerial) { // keep the pose this call replaces, for motion vectors (GFX-5)
    if (!target.prevVertices.Valid()) target.prevVertices = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, bytes, true);
    rhi_->CopyBuffer(target.vertices, target.prevVertices, bytes);
  }
  target.poseSerial = ++poseCounter_;
  rhi_->BindStorageBuffer(8, s.vertices);
  rhi_->BindStorageBuffer(9, s.skin);
  rhi_->BindStorageBuffer(10, joints);
  rhi_->BindStorageBuffer(11, target.vertices);
  rhi_->Dispatch(skin_, (s.vertexCount + 63) / 64);
  skinnedVertices_ += s.vertexCount;
  return true;
}

void Renderer3D::SkinBarrier() {
  if (rhi_) rhi_->ComputeBarrier();
}

void Renderer3D::DestroyMesh(Mesh3D& m) {
  if (!rhi_) return;
  rhi_->DestroyBuffer(m.vertices);
  rhi_->DestroyBuffer(m.indices);
  rhi_->DestroyBuffer(m.prevVertices);
  for (Mesh3D::Lod& l : m.lods) rhi_->DestroyBuffer(l.indices);
  m.lods.Kill(); // levels still being made for it are dropped
  m = {};
}

TextureHandle Renderer3D::UploadDDS(const DdsImage& img, bool srgb, bool repeat, bool nearest) {
  if (img.mips.empty()) return {};
  TextureDesc d;
  d.w = img.w;
  d.h = img.h;
  d.repeat = repeat;
  d.nearest = nearest;
  // the blocks as they are when the driver samples the format; the colour space comes from the use (base colour and
  // emissive sRGB, normal and data maps linear), not from the file
  TextureFormat block = TextureFormat::RGBA8;
  switch (img.format) {
    case DdsFormat::BC1: block = srgb ? TextureFormat::BC1_SRGB : TextureFormat::BC1; break;
    case DdsFormat::BC2: block = srgb ? TextureFormat::BC2_SRGB : TextureFormat::BC2; break;
    case DdsFormat::BC3: block = srgb ? TextureFormat::BC3_SRGB : TextureFormat::BC3; break;
    case DdsFormat::BC4: block = TextureFormat::BC4; break;
    case DdsFormat::BC5: block = TextureFormat::BC5; break;
    case DdsFormat::BC7: block = srgb ? TextureFormat::BC7_SRGB : TextureFormat::BC7; break;
    default: break;
  }
  std::vector<const void*> levels;
  std::vector<size_t> sizes;
  if (block != TextureFormat::RGBA8 && rhi_->SupportsTextureFormat(block)) {
    d.format = block;
    for (const std::vector<uint8_t>& m : img.mips) {
      levels.push_back(m.data());
      sizes.push_back(m.size());
    }
    ++ddsUploaded_;
    return rhi_->CreateTextureMips(d, levels, sizes);
  }
  // decoded on the CPU (no such block format on this driver, or uncompressed files): every level the file has
  d.format = srgb ? TextureFormat::SRGBA8 : TextureFormat::RGBA8;
  std::vector<std::vector<uint8_t>> decoded(img.mips.size());
  for (size_t m = 0; m < img.mips.size(); ++m) {
    int32_t w = 0, h = 0;
    if (!DecodeDDS(img, (int)m, decoded[m], w, h)) break;
    levels.push_back(decoded[m].data());
    sizes.push_back(decoded[m].size());
  }
  if (levels.empty()) return {};
  ++ddsDecoded_;
  if (levels.size() == 1) { // one level: the driver makes the mips
    d.mipmaps = true;
    return rhi_->CreateTexture(d, levels[0]);
  }
  return rhi_->CreateTextureMips(d, levels, sizes);
}

Model3D Renderer3D::UploadModel(const ImportedModel& im) {
  Model3D m = BeginModel(im);
  for (size_t i = 0; i < im.primitives.size(); ++i) AddModelPrimitive(m, im, i);
  FinishModel(m, im);
  return m;
}

Model3D Renderer3D::BeginModel(const ImportedModel& im) {
  Model3D m;
  for (const ImportedTexture& t : im.textures) {
    if (t.dds) { m.textures.push_back(UploadDDS(*t.dds, t.srgb, !t.clamp, t.nearest)); continue; }
    if (t.rgba.empty()) { m.textures.push_back({}); continue; }
    TextureDesc d;
    d.w = t.w;
    d.h = t.h;
    d.format = t.srgb ? TextureFormat::SRGBA8 : TextureFormat::RGBA8;
    d.mipmaps = true;
    d.repeat = !t.clamp;
    d.nearest = t.nearest;
    m.textures.push_back(rhi_->CreateTexture(d, t.rgba.data()));
  }
  return m;
}

void Renderer3D::AddModelPrimitive(Model3D& m, const ImportedModel& im, size_t index) {
  auto tex = [&](int i) { return i >= 0 && i < (int)m.textures.size() ? m.textures[i] : TextureHandle{}; };
  {
    const ImportedPrimitive& p = im.primitives[index];
    m.meshes.push_back(p.mesh.indices.empty() ? Mesh3D{} : CreateMesh(p.mesh));
    Material3D mat; // glTF default material: white, metallic 1, roughness 1
    mat.baseColor = {1, 1, 1, 1};
    mat.metallic = 1;
    mat.roughness = 1;
    if (p.material >= 0 && p.material < (int)im.materials.size()) {
      const ImportedMaterial& s = im.materials[p.material];
      mat.baseColor = {s.baseColor[0], s.baseColor[1], s.baseColor[2], s.baseColor[3]};
      mat.metallic = s.metallic;
      mat.roughness = s.roughness;
      mat.emissive = {s.emissive[0], s.emissive[1], s.emissive[2], 1};
      mat.unlit = s.unlit;
      mat.doubleSided = s.doubleSided;
      mat.alpha = (Material3D::Alpha)s.alpha;
      mat.alphaCutoff = s.alphaCutoff;
      mat.normalScale = s.normalScale;
      mat.occlusionStrength = s.occlusionStrength;
      mat.baseMap = tex(s.baseColorTex);
      mat.metalRoughMap = tex(s.metalRoughTex);
      mat.normalMap = tex(s.normalTex);
      mat.occlusionMap = tex(s.occlusionTex);
      mat.emissiveMap = tex(s.emissiveTex);
    }
    m.materials.push_back(mat);
  }
}

void Renderer3D::FinishModel(Model3D& m, const ImportedModel& im) {
  for (const ImportedModel::Instance& in : im.instances) m.instances.push_back({in.primitive, in.world});
  m.boundsMin = im.boundsMin;
  m.boundsMax = im.boundsMax;
}

void Renderer3D::DestroyModel(Model3D& m) {
  for (Mesh3D& mesh : m.meshes) DestroyMesh(mesh);
  if (rhi_)
    for (TextureHandle t : m.textures) rhi_->DestroyTexture(t);
  m = {};
}

void Renderer3D::AppendModel(const Model3D& m, const glm::mat4& placement, std::vector<DrawItem3D>& items) {
  for (const Model3D::Instance& in : m.instances)
    if (in.mesh >= 0 && in.mesh < (int)m.meshes.size() && m.meshes[in.mesh].indexCount)
      items.push_back({&m.meshes[in.mesh], placement * in.world, m.materials[in.mesh]});
}

uint64_t Renderer3D::LightmapKey(const Mesh3D* mesh, const glm::mat4& model) {
  uint64_t key = 1469598103934665603ull ^ (uint64_t)(uintptr_t)mesh;
  const float* f = glm::value_ptr(model);
  for (int i = 0; i < 16; ++i) {
    uint32_t bits;
    std::memcpy(&bits, &f[i], 4);
    key = (key ^ bits) * 1099511628211ull;
  }
  return key;
}

uint64_t Renderer3D::ContentKey(const Mesh3D* mesh, const glm::mat4& model) {
  uint64_t key = (1469598103934665603ull ^ (mesh ? mesh->contentHash : 0)) * 1099511628211ull;
  const float* f = glm::value_ptr(model);
  for (int i = 0; i < 16; ++i) {
    uint32_t bits;
    std::memcpy(&bits, &f[i], 4);
    key = (key ^ bits) * 1099511628211ull;
  }
  return key;
}

// Draws the water into the bound scene target. The full look needs the picture behind it, so the target is resolved,
// copied and bound again; a camera inside the water then fogs the whole picture.
void Renderer3D::DrawWater(const Light3D& light, const glm::vec3& eye, int w, int h, bool full, bool ssr) {
  auto upload = [&](const WaterSurface3D& s) {
    WaterData d{};
    Put(d.rect, s.center);
    d.size[0] = s.size.x * 0.5f, d.size[1] = s.size.y * 0.5f, d.size[2] = s.clarity, d.size[3] = s.foam;
    WaterWave waves[kWaterWaves];
    WaterWaves(s, waves);
    for (int i = 0; i < kWaterWaves; ++i) {
      d.w[i][0] = waves[i].dir.x, d.w[i][1] = waves[i].dir.y, d.w[i][2] = waves[i].k, d.w[i][3] = waves[i].amplitude;
      d.ws[i][0] = waves[i].speed, d.ws[i][1] = waves[i].steepness;
    }
    Put(d.shallow, s.shallow);
    Put(d.deep, s.deep);
    d.misc[0] = s.time, d.misc[1] = s.roughness, d.misc[2] = s.depth;
    rhi_->UpdateBuffer(waterUbo_, &d, sizeof(d));
    rhi_->BindUniformBuffer(9, waterUbo_);
  };
  if (!full) {
    for (const WaterSurface3D& s : light.waters) {
      upload(s);
      rhi_->Draw(waterSimple_, waterGrid_, waterVerts_);
      ++draws_;
    }
    return;
  }
  if (!waterRT_.Valid() || waterW_ != w || waterH_ != h) {
    if (waterRT_.Valid()) rhi_->DestroyRenderTarget(waterRT_);
    waterRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
    waterW_ = w;
    waterH_ = h;
  }
  auto copyScene = [&] { // resolve what is drawn so far into waterRT_, then go on drawing into the scene target
    rhi_->EndRenderTarget();
    rhi_->BeginRenderTarget(waterRT_, {0, 0, 0, 1});
    rhi_->BindTexture(0, rhi_->RenderTargetColor(hdrRT_));
    rhi_->Draw(copy_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    rhi_->BeginRenderTargetKeep(hdrRT_);
    ++draws_;
  };
  copyScene();
  rhi_->BindTexture(0, rhi_->RenderTargetColor(waterRT_));
  rhi_->BindTexture(10, rhi_->RenderTargetColor(geoRT_));
  for (const WaterSurface3D& s : light.waters) {
    upload(s);
    rhi_->Draw(water_, waterGrid_, waterVerts_);
    ++draws_;
    triangles_ += waterVerts_ / 3;
  }
  for (const WaterSurface3D& s : light.waters) {
    const glm::vec2 at(eye.x, eye.z);
    if (!WaterContains(s, at) || eye.y >= s.center.y + WaterHeight(s, at) || eye.y < s.center.y - s.depth) continue;
    upload(s);
    copyScene();
    rhi_->BindTexture(0, rhi_->RenderTargetColor(waterRT_));
    rhi_->BindTexture(1, rhi_->RenderTargetColor(geoRT_));
    rhi_->Draw(underwater_, fullscreen_, 3);
    ++draws_;
    break;
  }
  if (!ssr) rhi_->BindTexture(10, white_);
}

// BDG_CPU_PROFILE: where the CPU time of a Render call went (phase names with the milliseconds since the one before), for the slow-frame log.
namespace {
struct CpuPhases {
  std::chrono::steady_clock::time_point last;
  std::string text;
  void Mark(const char* name) {
    static const bool on = std::getenv("BDG_CPU_PROFILE") != nullptr;
    if (!on) return;
    const auto now = std::chrono::steady_clock::now();
    if (!std::strcmp(name, "begin")) text.clear();
    else text += std::format(" {} {:.1f};", name, std::chrono::duration<double, std::milli>(now - last).count());
    last = now;
  }
} gPhases;
}
std::string RenderCpuPhases() { return gPhases.text; }

bool Renderer3D::GpuCullSurvivors(std::vector<std::pair<uint32_t, uint8_t>>& out) {
  out.clear();
  const GpuGroup& gg = gpuCam_;
  if (!stats_.gpuCull || gg.runs.empty()) return false;
  std::vector<uint32_t> cmd, ids;
  if (!rhi_->ReadBufferBlocking(gg.commands, gg.runs.size() * 20, cmd) || !rhi_->ReadBufferBlocking(gg.ids, gg.slots * 4, ids)) return false;
  for (size_t r = 0; r < gg.runs.size(); ++r)
    for (uint32_t k = 0; k < cmd[r * 5 + 1] && gg.runs[r].first + k < ids.size(); ++k) {
      float f;
      std::memcpy(&f, &ids[gg.runs[r].first + k], 4);
      out.push_back({(uint32_t)f, (uint8_t)gg.runs[r].lod});
    }
  std::sort(out.begin(), out.end());
  return true;
}

void Renderer3D::Render(RenderTargetHandle rt, int32_t w, int32_t h, const Camera3D& camIn, const Light3D& light,
                        const std::vector<DrawItem3D>& itemsIn, Color clear, const RenderExtras* extras, const QualitySettings* quality) {
  if (!rhi_ || !rt.Valid() || w <= 0 || h <= 0) return;
  // levels of detail that workers have finished since the last frame become index buffers, a few megabytes a frame
  LodBuilder::Instance().Pump([this](const void* data, size_t bytes) { return rhi_->CreateBuffer(BufferUsage::Index, data, bytes); });
  gPhases.Mark("begin");
  // Lightmapped items draw their own mesh copy (atlas coordinates) while mesh and placement match the bake.
  std::vector<DrawItem3D> swapped;
  std::vector<uint8_t> usesLightmap;
  const QualitySettings& tierIn = quality ? *quality : ReferenceQuality();
  const bool blobs = tierIn.blobShadows && light.shadows && light.intensity > 0 && tierIn.lighting != LightingMode::Unlit &&
                     !(tierIn.shadows && tierIn.lighting == LightingMode::Pixel);
  if (!lightmaps_.empty() || blobs) {
    swapped = itemsIn;
    usesLightmap.assign(swapped.size(), 0);
    for (size_t i = 0; i < swapped.size(); ++i) {
      if (!swapped[i].lightmapped || tierIn.giOff) continue;
      auto found = lightmapIndex_.find(LightmapKey(swapped[i].mesh, swapped[i].model));
      if (found == lightmapIndex_.end()) continue;
      const LightmapInstance& li = lightmaps_[found->second];
      if (li.source != swapped[i].mesh || li.model != swapped[i].model) continue;
      swapped[i].mesh = &li.mesh;
      usesLightmap[i] = 1;
    }
  }
  size_t blobCount = 0;
  if (blobs) { // low tier (3-5b): a soft dark spot under each standing object, drawn with the blended objects
    for (const DrawItem3D& it : itemsIn) {
      if (!it.mesh || !it.mesh->indexCount || it.mesh->boundsMin == it.mesh->boundsMax || it.material.alpha == Material3D::Alpha::Blend) continue;
      glm::vec3 lo, hi;
      TransformBounds(it.model, it.mesh->boundsMin, it.mesh->boundsMax, lo, hi);
      const glm::vec3 size = hi - lo;
      const float wide = std::max(size.x, size.z);
      if (size.y < 0.1f * wide || wide > 8.f) continue; // floors and big flat things throw no blob
      DrawItem3D b;
      b.mesh = &blobQuad_;
      b.model = glm::scale(glm::translate(glm::mat4(1.f), glm::vec3((lo.x + hi.x) * 0.5f, lo.y + 0.01f, (lo.z + hi.z) * 0.5f)),
                           glm::vec3(std::max(size.x * 1.6f, 0.3f), 1, std::max(size.z * 1.6f, 0.3f)));
      b.material.unlit = true;
      b.material.alpha = Material3D::Alpha::Blend;
      b.material.baseColor = {0, 0, 0, 0.6f};
      b.material.baseMap = blobTex_;
      swapped.push_back(b);
      ++blobCount;
    }
    usesLightmap.resize(swapped.size(), 0);
  }
  const std::vector<DrawItem3D>& items = lightmaps_.empty() && !blobs ? itemsIn : swapped;
  QualitySettings q = quality ? *quality : ReferenceQuality();
  const DebugView view = extras ? extras->view : DebugView::Lit;
  if (view != DebugView::Lit) { // show the buffer itself: per-pixel shading, no tone curve or post effects
    q.lighting = LightingMode::Pixel;
    q.toneMap = q.bloom = q.fxaa = false;
    q.exposure = 1;
  }
  CollectTimers();
  // Upscaling (GFX-8): the scene is drawn at 0.4..1 of the output's size and rebuilt at full size from the TAA history.
  // Editor overlays and debug views draw at the full size, without this. Automatic resolution: from this target's last
  // finished frame, a step of 0.05 at most every 12 frames, between 0.5 and the set scale.
  const int32_t outW = w, outH = h;
  const bool upOn = (q.renderScale < 0.999f || q.autoResolutionMs > 0.f) && w >= 64 && h >= 64 && view == DebugView::Lit &&
                    !(extras && (extras->grid || extras->linearOutput || extras->wireframe || !extras->outlined.empty()));
  float scale = 1.f;
  if (upOn) {
    scale = std::clamp(q.renderScale, 0.4f, 1.f);
    if (q.autoResolutionMs > 0.f) {
      Temporal& t = temporal_[rt.id];
      if (t.scale <= 0.f) t.scale = scale;
      if (++t.since >= 12 && t.gpuMs > 0.f) {
        t.since = 0;
        if (t.gpuMs > q.autoResolutionMs * 1.05f) t.scale -= 0.05f;
        else if (t.gpuMs < q.autoResolutionMs * 0.75f) t.scale += 0.05f;
      }
      t.scale = std::clamp(t.scale, std::min(0.5f, scale), scale);
      scale = t.scale;
    }
    w = std::max(32, (int32_t)std::lround((float)outW * scale));
    h = std::max(32, (int32_t)std::lround((float)outH * scale));
    q.taa = true; // the history is what rebuilds the full size
  }
  // Temporal anti-aliasing (round 6): on the lit view of a camera only (not captures or debug views); it replaces
  // MSAA and FXAA. The state (history, previous camera and placements) belongs to the output target.
  const bool taaOn = q.taa && view == DebugView::Lit && !(extras && extras->linearOutput);
  // Screen-space reflections (round 6): per-pixel lighting on a camera's lit view; they read the previous frame.
  const bool ssrOn = q.ssr && q.lighting == LightingMode::Pixel && view == DebugView::Lit && !(extras && extras->linearOutput);
  // Reflections of what is off screen (GFX-10): rays on the ray tracing GPU (or, for checks, the CPU), per-pixel lighting on a camera's lit view.
  bool rtOn = q.rtReflect > 0 && rtAccum_.Valid() && rtBlur_.Valid() && q.lighting == LightingMode::Pixel && (view == DebugView::Lit || view == DebugView::Reflections) &&
                    !(extras && extras->linearOutput);
  if (rtOn && !q.rtReflectCpu) rtOn = GpuRays();
  bool rtShadowOn = q.rtShadow > 0 && light.shadows && light.intensity > 0 && glm::length(light.toLight) > 1e-6f && q.lighting == LightingMode::Pixel &&
                    (view == DebugView::Lit || view == DebugView::Shadow) && !(extras && extras->linearOutput);
  if (rtShadowOn) rtShadowOn = GpuRays();
  // Fine indirect light (GFX-11): a ray per pixel at half size; the probes still give what is far. It replaces SSAO where it runs.
  bool rtGiOn = q.rtGi > 0 && rtAccum_.Valid() && rtBlur_.Valid() && q.lighting == LightingMode::Pixel && (view == DebugView::Lit || view == DebugView::Indirect) && !(extras && extras->linearOutput);
  if (rtGiOn && !q.rtGiCpu) rtGiOn = GpuRays();
  // Decals (GFX-14): painted into two full-size images before the scene pass, which reads them (per-pixel lighting, a camera's lit picture).
  const bool decalOn = !light.decals.empty() && decalA_.Valid() && decalN_.Valid() && q.lighting == LightingMode::Pixel && view == DebugView::Lit && !(extras && extras->linearOutput);
  // Contact shadows (GFX-4): High and up, for the sun or lights that ask.
  bool contactOn = q.contactSteps > 0 && q.lighting == LightingMode::Pixel && view == DebugView::Lit && !(extras && extras->linearOutput);
  if (contactOn) {
    bool asked = light.contactShadows;
    for (const LocalLight3D& l : light.locals) asked = asked || l.contactShadows;
    contactOn = asked;
  }
  // Volumetric fog (round 6): where the post volumes ask for it, per-pixel tiers, not on captures or debug views.
  const bool volFogOn = q.volumetricFog && fogLight_.Valid() && fogIntegrate_.Valid() && light.post.fogDensity > 0.f && q.lighting == LightingMode::Pixel && view == DebugView::Lit &&
                        !(extras && extras->linearOutput);
  if (taaOn) {
    q.msaa = 1;
    q.fxaa = false;
  }
  lastQuality_ = q;
  stats_.shadowCasters = 0;
  TimerFrame& timer = timers_[timerFrame_];
  timerFrame_ = (timerFrame_ + 1) % kTimerFrames;
  bool timing = !timer.pending; // this slot's previous queries were read (or never used)
  if (timing) { timer.marks = 0; timer.target = rt.id; rhi_->Timestamp(timer.q[timer.marks++]); }
  Camera3D cam = camIn;
  cam.farZ *= q.viewDistance;
  FrameData f{};
  const float aspect = (float)w / (float)h;
  const glm::mat4 vp0 = cam.Projection(aspect) * cam.View(); // without jitter (motion vectors, reprojection)
  glm::mat4 vp = vp0;
  Temporal* temporal = nullptr;
  glm::vec2 jitter(0.f);
  const bool motionOn = view == DebugView::Motion && !(extras && extras->linearOutput); // the motion vector view
  // Motion blur (GFX-5): where a post-process volume sets a shutter angle; never in the editing view, captures or debug views.
  const bool blurOn = q.motionBlurSamples > 0 && light.post.motionBlur > 0.f && q.lighting == LightingMode::Pixel && view == DebugView::Lit &&
                      !(extras && (extras->linearOutput || extras->noMotionBlur));
  const bool velocityOn = taaOn || motionOn || blurOn;
  keepPose_ = velocityOn;
  if (taaOn || ssrOn || motionOn || blurOn) {
    Temporal& t = temporal_[rt.id];
    temporal = &t;
    const glm::vec3 fwd = glm::normalize(cam.target - cam.position);
    // a camera cut (a jump, a sharp turn, another size) starts again without history
    if (t.ow != outW || t.oh != outH || glm::distance(t.prevPos, cam.position) > 2.f || glm::dot(t.prevFwd, fwd) < 0.85f) {
      t.valid = false;
      t.jitterIndex = 0;
    }
    if (taaOn) {
      const int phases = std::clamp((int)std::ceil(8.f / (scale * scale)), 8, 64); // GFX-8: more where pixels are fewer
      jitter = {Halton(t.jitterIndex % phases + 1, 2) - 0.5f, Halton(t.jitterIndex % phases + 1, 3) - 0.5f}; // pixels
      glm::mat4 proj = cam.Projection(aspect);
      proj[2][0] -= jitter.x * 2.f / (float)w; // NDC offset = -proj[2][xy] (clip w = -view z)
      proj[2][1] -= jitter.y * 2.f / (float)h;
      vp = proj * cam.View();
    }
    const int targets = (taaOn ? 1 : 0) | (velocityOn ? 2 : 0);
    if (t.ow != outW || t.oh != outH || t.targets != targets) { // targets for this size and mode
      ReleaseTemporal(t);
      if (taaOn) {
        for (RenderTargetHandle& r : t.hist) r = rhi_->CreateRenderTargetEx(outW, outH, 1, true, false);
        t.out = rhi_->CreateRenderTargetEx(outW, outH, 1, true, false);
      } else
        t.prevColor = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      t.targets = targets;
      t.ow = outW;
      t.oh = outH;
    }
    if (velocityOn && (!t.velocity.Valid() || t.w != w || t.h != h)) { // at the size the scene is drawn
      rhi_->DestroyRenderTarget(t.velocity);
      t.velocity = rhi_->CreateRenderTargetEx(w, h, 1, true, true, true);
    }
    t.w = w;
    t.h = h;
  }
  const glm::mat4 ivp = glm::inverse(vp);
  std::memcpy(f.viewProj, glm::value_ptr(vp), sizeof(f.viewProj));
  std::memcpy(f.invViewProj, glm::value_ptr(ivp), sizeof(f.invViewProj));
  Put(f.camPos, cam.position);
  Put(f.toLight, light.toLight);
  Put(f.light, light.color, light.intensity);
  const SkyBackground3D& bg = light.background;
  if (bg.draw) { // the sky gives the ambient light and the reflections
    Put(f.zenith, bg.zenith, bg.intensity);
    Put(f.horizon, bg.horizon, bg.intensity);
    Put(f.ground, bg.ground, bg.intensity);
    f.sun[0] = bg.sunSize > 0 ? std::cos(glm::radians(bg.sunSize * 0.5f)) : 1.f;
    f.sun[1] = bg.atmosphere ? 1.f : 0.f;
    f.cloud[0] = bg.cloudOffsetX;
    f.cloud[1] = bg.cloudOffsetZ;
    f.cloud[2] = bg.atmosphere ? std::clamp(bg.cloudCoverage, 0.f, 1.f) : 0.f;
    f.cloud[3] = bg.atmosphere && bg.cloudCoverage > 0.f ? (float)q.cloudSteps : 0.f;
    f.cloud2[0] = bg.cloudBase;
    f.cloud2[1] = std::max(bg.cloudThickness, 50.f);
    f.cloud2[2] = std::max(bg.cloudDensity, 0.f);
    f.cloud2[3] = temporal && taaOn ? Halton(temporal->jitterIndex % 16 + 1, 5) : 0.f;
  } else { // no sky: the plain two-colour hemisphere
    Put(f.zenith, light.sky);
    Put(f.horizon, light.sky);
    Put(f.ground, light.ground);
    f.sun[0] = 1.f;
  }
  Put(f.sky, light.sky);
  // Per-pixel lights go to a storage buffer (up to the tier's limit); the first 16 also feed per-vertex lighting.
  const int locals = std::min({(int)light.locals.size(), kMaxClusteredLights, q.lighting == LightingMode::Unlit ? 0 : q.maxLights});
  const int vertexLights = std::min(locals, kMaxLocalLights);
  f.counts[0] = (float)vertexLights;
  f.counts[1] = (float)q.lighting; // 0 unlit, 1 per vertex, 2 per pixel
  f.counts[2] = q.textureBias + (upOn ? std::log2(scale) : 0.f); // GFX-8: textures as sharp as at full size
  f.counts[3] = (float)view;
  LightsData ld{};
  for (int i = 0; i < vertexLights; ++i) {
    const LocalLight3D& l = light.locals[i];
    Put(ld.pos[i], l.position, l.range);
    Put(ld.color[i], l.color, l.intensity);
    Put(ld.dir[i], glm::normalize(l.direction), std::cos(glm::radians(std::max(l.outerAngle, 0.1f) * 0.5f)));
    ld.cone[i][0] = std::cos(glm::radians(std::clamp(l.innerAngle, 0.f, l.outerAngle - 0.01f) * 0.5f));
    ld.cone[i][1] = l.spot ? 1.f : 0.f;
  }
  rhi_->UpdateBuffer(lightsUbo_, &ld, sizeof(ld));
  // Point / spot shadows (3-4b): the shadow-casting lights whose range reaches the view, nearest the camera first, up
  // to the tier's limit, get tiles in one depth atlas (spot 1, point 6 cube faces); one light-space matrix per tile.
  std::vector<glm::mat4> tileVP;
  std::vector<float> lightTile((size_t)std::max(locals, 1), -1.f), lightOffset((size_t)std::max(locals, 1), 0.f);
  int localTile = 0, localCols = 0, localRows = 0, localSkipped = 0, localShadowed = 0;
  {
    const Frustum viewFrustum = Frustum::FromMatrix(vp);
    std::vector<int> cand;
    for (int i = 0; i < locals; ++i) {
      const LocalLight3D& l = light.locals[i];
      if (!l.castShadows || l.area == 2 || l.intensity <= 0 || l.range <= 0) continue; // a tube casts none
      if (!viewFrustum.Intersects(l.position - glm::vec3(l.range), l.position + glm::vec3(l.range))) continue; // lights nothing on screen
      cand.push_back(i);
    }
    const int limit = q.lighting == LightingMode::Pixel ? std::max(q.localShadows, 0) : 0;
    auto reach = [&](int i) { return std::max(glm::distance(light.locals[i].position, cam.position) - light.locals[i].range, 0.f); };
    std::stable_sort(cand.begin(), cand.end(), [&](int a, int b) {
      const float ra = reach(a), rb = reach(b);
      return ra != rb ? ra < rb : glm::distance(light.locals[a].position, cam.position) < glm::distance(light.locals[b].position, cam.position);
    });
    if ((int)cand.size() > limit) {
      localSkipped = (int)cand.size() - limit;
      cand.resize(limit);
    }
    int tiles = 0;
    for (int i : cand) tiles += light.locals[i].spot ? 1 : 6;
    if (tiles > 0) {
      constexpr int kAtlasMax = 4096;
      localTile = std::clamp(q.localShadowSize, 64, kAtlasMax);
      while (localTile > 128 && (kAtlasMax / localTile) * (kAtlasMax / localTile) < tiles) localTile /= 2; // keep the atlas <= 4096^2
      localCols = std::min(tiles, kAtlasMax / localTile);
      localRows = (tiles + localCols - 1) / localCols;
      for (int i : cand) {
        const LocalLight3D& l = light.locals[i];
        const float nearZ = std::clamp(l.range * 0.005f, 0.02f, 0.2f);
        float fov = 0;
        lightTile[i] = (float)tileVP.size();
        if (l.spot) { // the cone plus a margin for the filter taps
          fov = l.area == 1 ? 140.f : std::min(std::max(l.outerAngle, 1.f) + 4.f, 170.f); // a panel: one wide view
          const glm::vec3 d = glm::normalize(l.direction), up = std::fabs(d.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
          tileVP.push_back(glm::perspective(glm::radians(fov), 1.f, nearZ, l.range) * glm::lookAt(l.position, l.position + d, up));
        } else { // cube faces, a little wider than 90 degrees so the taps at a face's edge stay inside its tile
          fov = 2.f * glm::degrees(std::atan(1.f + 3.f / (float)localTile));
          static const glm::vec3 kDirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
          const glm::mat4 proj = glm::perspective(glm::radians(fov), 1.f, nearZ, l.range);
          for (const glm::vec3& d : kDirs)
            tileVP.push_back(proj * glm::lookAt(l.position, l.position + d, std::fabs(d.y) > 0.5f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0)));
        }
        lightOffset[i] = 1.5f * 2.f * std::tan(glm::radians(fov * 0.5f)) / (float)localTile; // 1.5 texels per metre of distance
      }
      localShadowed = (int)cand.size();
    }
    f.localShadow[0] = (float)localCols;
    f.localShadow[1] = (float)localRows;
    f.localShadow[2] = (float)localTile;
  }
  {
    std::vector<float> list((size_t)std::max(locals, 1) * 16, 0.f);
    for (int i = 0; i < locals; ++i) {
      const LocalLight3D& l = light.locals[i];
      float* o = &list[(size_t)i * 16];
      Put(o, l.position, l.range);
      Put(o + 4, l.color, l.intensity);
      Put(o + 8, glm::normalize(l.direction), std::cos(glm::radians(std::max(l.outerAngle, 0.1f) * 0.5f)));
      o[12] = std::cos(glm::radians(std::clamp(l.innerAngle, 0.f, l.outerAngle - 0.01f) * 0.5f));
      o[13] = l.spot ? 1.f : 0.f;
      if (contactOn && l.contactShadows && !l.area) o[13] += 0.25f;
      if (l.area) { // GFX-4: direction = the panel's facing or the tube's axis, then half sizes and the panel's turn
        const glm::vec3 axis = glm::normalize(l.area == 1 ? l.direction : l.right);
        const glm::vec3 t = glm::normalize(glm::cross(std::fabs(axis.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1), axis));
        const float turn = std::atan2(glm::dot(l.right, glm::cross(axis, t)), glm::dot(l.right, t)) / 6.2831853f;
        Put(o + 8, axis, (l.area == 1 ? l.width : l.length) * 0.5f);
        o[12] = l.area == 1 ? l.height * 0.5f : l.radius;
        o[13] = (float)(l.area == 1 ? 2 : 3) + (l.reference ? 2.f : 0.f) + (l.area == 1 ? (turn - std::floor(turn)) * 0.9f : 0.f) +
                (contactOn && l.contactShadows ? 8.f : 0.f);
      }
      o[14] = lightTile[i];   // first shadow atlas tile, -1 = no shadow (3-4b)
      o[15] = lightOffset[i]; // shadow normal offset per metre of distance
    }
    if (list.size() * 4 > lightCapacity_) {
      rhi_->DestroyBuffer(lightBuffer_);
      lightCapacity_ = list.size() * 4 * 2;
      lightBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, lightCapacity_, true);
    }
    rhi_->UpdateBuffer(lightBuffer_, list.data(), list.size() * 4);
  }
  // Forward+ (3-5b): each light's sphere is projected to a range of screen tiles and depth slices; the clusters in
  // that range list it. Two passes: count, then fill (first, count per cluster; then the indices).
  const bool clustered = q.clustered && q.lighting == LightingMode::Pixel && locals > 0;
  const float clusterNear = std::max(cam.nearZ, 0.05f), clusterFar = std::max(cam.farZ, clusterNear * 2);
  const float sliceScale = kClusterZ / std::log(clusterFar / clusterNear);
  f.cluster[0] = kClusterX;
  f.cluster[1] = kClusterY;
  f.cluster[2] = kClusterZ;
  f.cluster[3] = (float)locals;
  f.cluster2[0] = clusterNear;
  f.cluster2[1] = sliceScale;
  f.cluster2[2] = clustered ? 1.f : 0.f;
  if (light.fogDensity > 0 && !(extras && extras->linearOutput)) { // distance fog (World Settings, 2-6); not in captures
    f.fog[0] = light.fogColor.r;
    f.fog[1] = light.fogColor.g;
    f.fog[2] = light.fogColor.b;
    f.fog[3] = light.fogDensity;
    f.fog2[0] = std::max(light.fogStart, 0.f);
  }
  uint32_t clusterRefs = 0, clusterMax = 0, clustersUsed = 0;
  {
    constexpr int kClusters = kClusterX * kClusterY * kClusterZ;
    std::vector<uint32_t> cl(kClusters * 2, 0);
    if (clustered) {
      struct Range { int x0, x1, y0, y1, z0, z1; };
      std::vector<Range> ranges;
      std::vector<int> owner;
      const glm::mat4 viewM = cam.View(), proj = cam.Projection(aspect);
      auto slice = [&](float z) { return std::clamp((int)std::floor(std::log(std::max(z, clusterNear) / clusterNear) * sliceScale), 0, kClusterZ - 1); };
      for (int i = 0; i < locals; ++i) {
        const LocalLight3D& l = light.locals[i];
        const glm::vec3 c = glm::vec3(viewM * glm::vec4(l.position, 1));
        const float d = -c.z, r = std::max(l.range, 1e-3f);
        if (d + r < clusterNear || d - r > clusterFar) continue;
        Range g{0, kClusterX - 1, 0, kClusterY - 1, slice(d - r), slice(d + r)};
        if (d - r > clusterNear) { // wholly in front: the screen rectangle of its box
          glm::vec2 lo(1e9f), hi(-1e9f);
          for (int k = 0; k < 8; ++k) {
            glm::vec4 p = proj * glm::vec4(c + glm::vec3((k & 1) ? r : -r, (k & 2) ? r : -r, (k & 4) ? r : -r), 1);
            glm::vec2 ndc = glm::vec2(p) / p.w;
            lo = glm::min(lo, ndc);
            hi = glm::max(hi, ndc);
          }
          if (lo.x > 1 || lo.y > 1 || hi.x < -1 || hi.y < -1) continue; // off screen
          g.x0 = std::clamp((int)std::floor((lo.x * 0.5f + 0.5f) * kClusterX), 0, kClusterX - 1);
          g.x1 = std::clamp((int)std::floor((hi.x * 0.5f + 0.5f) * kClusterX), 0, kClusterX - 1);
          g.y0 = std::clamp((int)std::floor((lo.y * 0.5f + 0.5f) * kClusterY), 0, kClusterY - 1);
          g.y1 = std::clamp((int)std::floor((hi.y * 0.5f + 0.5f) * kClusterY), 0, kClusterY - 1);
        }
        ranges.push_back(g);
        owner.push_back(i);
      }
      auto each = [&](const Range& g, auto&& fn) {
        for (int z = g.z0; z <= g.z1; ++z)
          for (int y = g.y0; y <= g.y1; ++y)
            for (int x = g.x0; x <= g.x1; ++x) fn((z * kClusterY + y) * kClusterX + x);
      };
      for (const Range& g : ranges) each(g, [&](int c) { ++cl[c * 2 + 1]; });
      uint32_t at = kClusters * 2;
      for (int c = 0; c < kClusters; ++c) {
        cl[c * 2] = at;
        at += cl[c * 2 + 1];
        clusterMax = std::max(clusterMax, cl[c * 2 + 1]);
        clustersUsed += cl[c * 2 + 1] ? 1 : 0;
      }
      clusterRefs = at - kClusters * 2;
      cl.resize(at);
      std::vector<uint32_t> fill(kClusters, 0);
      for (size_t k = 0; k < ranges.size(); ++k)
        each(ranges[k], [&](int c) { cl[cl[c * 2] + fill[c]++] = (uint32_t)owner[k]; });
    }
    if (cl.size() * 4 > clusterCapacity_) {
      rhi_->DestroyBuffer(clusterBuffer_);
      clusterCapacity_ = cl.size() * 4 * 2;
      clusterBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, clusterCapacity_, true);
    }
    rhi_->UpdateBuffer(clusterBuffer_, cl.data(), cl.size() * 4);
  }
  Put(f.camFwd, glm::normalize(cam.target - cam.position));
  std::memcpy(f.prevViewProj, glm::value_ptr(temporal && temporal->valid ? temporal->prevVP : vp0), sizeof(f.prevViewProj));
  f.rt[0] = rtOn ? 1.f : 0.f;
  f.rtSun[0] = rtShadowOn ? 1.f : 0.f;
  f.rtSun[1] = rtGiOn && !q.rtGiCpu ? 1.f : 0.f; // the indirect light comes denoised from the ray tracing GPU (GFX-11)
  f.rt[1] = std::getenv("BDG_RTREFLECT_ALPHA") ? 1.f : 0.f;
  f.rt[2] = rtGiOn ? 1.f : 0.f;
  f.decal[0] = decalOn ? 1.f : 0.f;
  f.rt[3] = rtGiOn && std::getenv("BDG_RTGI_VIEW") ? (float)std::atoi(std::getenv("BDG_RTGI_VIEW")) : 0.f; // debugging: 1 = how much the rays are trusted, 2 = the rays alone
  f.ssr[0] = ssrOn && temporal && temporal->valid ? 1.f : 0.f;
  f.ssr[1] = std::max(q.ssrDistance, 1.f);
  f.ssr[2] = 0.2f; // thickness of what the depth buffer shows (m); thicker smears reflections of small things
  f.ssr[3] = (float)std::clamp(q.ssrSteps, 8, 128);
  f.screen[0] = (float)w;
  f.screen[1] = (float)h;
  f.screen[2] = 1.f / w;
  f.screen[3] = 1.f / h;
  const bool ssaoOn = q.ssao && q.lighting == LightingMode::Pixel && !rtGiOn; // (the rays see the contact the occlusion pass would darken)
  f.flags[0] = ssaoOn ? 1.f : 0.f;
  f.fog2[1] = q.lighting == LightingMode::Pixel && view != DebugView::LightingOnly ? (float)q.parallaxSteps : 0.f;
  f.flags[1] = contactOn && light.contactShadows ? 1.f : 0.f;
  f.flags[2] = std::max(light.contactLength, 0.01f);
  f.flags[3] = contactOn ? (float)q.contactSteps : 0.f;
  // depth of field (E-6b) needs the depth / normal prepass too; only on the lit view, never on captures
  const bool dofOn = light.post.dofBlur > 0.001f && !(extras && extras->linearOutput) && (!extras || extras->view == DebugView::Lit);
  // light shafts (E-7): where the sun is on the picture; faded out as it leaves the screen, off behind the camera
  float sunU = 0, sunV = 0, shaftFade = 0;
  if (light.shafts > 0 && light.intensity > 0 && q.lighting == LightingMode::Pixel && !(extras && extras->linearOutput) &&
      (!extras || extras->view == DebugView::Lit)) {
    const glm::vec4 clip = cam.Projection((float)w / std::max(h, 1)) * cam.View() *
                           glm::vec4(cam.position + glm::normalize(light.toLight) * std::max(cam.farZ * 0.5f, 10.f), 1.f);
    if (clip.w > 0) {
      sunU = clip.x / clip.w * 0.5f + 0.5f;
      sunV = clip.y / clip.w * 0.5f + 0.5f;
      const float off = std::max(std::abs(sunU - 0.5f), std::abs(sunV - 0.5f)); // 0.5 = on the edge
      shaftFade = 1.f - std::clamp((off - 0.5f) / 0.5f, 0.f, 1.f);
    }
  }
  const bool shaftsOn = shaftFade > 0.001f;

  const int cascades = std::clamp(q.shadowCascades, 1, 4);
  bool tileReuse[4] = {};
  if (light.shadows && q.shadows && q.lighting == LightingMode::Pixel && light.intensity > 0) {
    // Cascades (3-5b): view depth split between uniform and logarithmic (practical split, lambda 0.8); more cascades
    // also reach further (2.5x). Each cascade is fitted to its slice, starting a blend band early.
    const float farZ = std::min(cam.farZ, light.shadowDistance * q.viewDistance * (cascades > 1 ? 2.5f : 1.f));
    const float nearZ = std::max(cam.nearZ, 0.05f), band = 0.1f;
    float prev = 0;
    for (int c = 0; c < cascades; ++c) {
      const float k = (float)(c + 1) / cascades;
      const float split = c == cascades - 1 ? farZ : 0.8f * nearZ * std::pow(farZ / nearZ, k) + 0.2f * (nearZ + (farZ - nearZ) * k);
      float texelWorld = 0, depthRange = 1;
      cascadeVP_[c] = FitShadow(cam, aspect, light.toLight, prev * (1.f - band), split, q.shadowMapSize, texelWorld, depthRange, q.shadowStagger && c >= 1 ? kStaggerPad : 1.f);
      tileReuse[c] = false;
      if (q.shadowStagger && c >= 1 && shadowTilesOK_ && shadowSize_ == q.shadowMapSize && shadowTiles_ == cascades && shadowTileAge_[c] < c) {
        // The far cascades change slowly: keep the last picture of this tile while the new fit is only a few texels away (and as big).
        const glm::vec4 mid = glm::inverse(cascadeVP_[c]) * glm::vec4(0, 0, 0, 1);
        const glm::vec4 inOld = shadowTileVP_[c] * glm::vec4(mid.x / mid.w, mid.y / mid.w, mid.z / mid.w, 1.f);
        const float offNdc = std::max(std::abs(inOld.x), std::abs(inOld.y));
        const float sizeRatio = cascadeVP_[c][0][0] / shadowTileVP_[c][0][0];
        if (offNdc <= 1.f - 1.f / kStaggerPad - 0.02f && std::abs(sizeRatio - 1.f) < 0.01f) tileReuse[c] = true;
      }
      if (tileReuse[c]) {
        cascadeVP_[c] = shadowTileVP_[c];
        ++shadowTileAge_[c];
      } else {
        shadowTileVP_[c] = cascadeVP_[c];
        shadowTileAge_[c] = 0;
      }
      std::memcpy(f.cascadeVP[c], glm::value_ptr(cascadeVP_[c]), sizeof(f.cascadeVP[c]));
      f.cascadeSplit[c] = split;
      f.cascadeInfo[c][0] = 0.02f / depthRange;  // 2 cm in depth
      f.cascadeInfo[c][1] = texelWorld * 1.5f;   // normal offset
      f.cascadeInfo[c][2] = 1.f / texelWorld;    // texels per metre (softness)
      prev = split;
    }
    shadowMatrix_ = cascadeVP_[0];
    std::memcpy(f.lightViewProj, glm::value_ptr(shadowMatrix_), sizeof(f.lightViewProj));
    f.shadow[0] = 1.f;
    f.shadow[1] = f.cascadeInfo[0][0];
    f.shadow[2] = f.cascadeInfo[0][1];
    f.shadow[3] = (float)q.shadowMapSize;
    f.shadow2[0] = (float)cascades;
    f.shadow2[1] = q.shadowSoftness;
    f.shadow2[2] = band;
  }
  gPhases.Mark("setup, cascades");
  giJobLight_ = nullptr;
  FinishGiJob(); // the last frame's rays (traced on a worker while the frame was drawn and presented)
  { // GI Tier 1 (round 6): the probe volume traced again, a share of probes per frame, with visibility
    if (q.giOff != giOff_) {
      giOff_ = q.giOff;
      UploadProbes();
    }
    const bool giOk = q.dynamicGI && !q.giOff && q.lighting == LightingMode::Pixel && !(extras && extras->linearOutput);
    if (giOk && q.giAutoVolume && (!hasVolume_ || autoVolume_)) {
      // no LightProbeVolume in the scene: a grid over its opaque geometry (2 m cells, at most 16 per axis); a scene
      // bigger than that gets a 32 x 16 x 32 m grid that follows the camera in whole cells (probes that stay keep their value)
      if (itemsIn.size() != autoItems_ || !autoVolume_) {
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (const DrawItem3D& it : itemsIn) {
          if (!it.mesh || !it.mesh->source || it.material.alpha == Material3D::Alpha::Blend || it.mesh->boundsMin == it.mesh->boundsMax) continue;
          for (int c = 0; c < 8; ++c) {
            const glm::vec3 corner((c & 1) ? it.mesh->boundsMax.x : it.mesh->boundsMin.x, (c & 2) ? it.mesh->boundsMax.y : it.mesh->boundsMin.y,
                                   (c & 4) ? it.mesh->boundsMax.z : it.mesh->boundsMin.z);
            const glm::vec3 wc = glm::vec3(it.model * glm::vec4(corner, 1.f));
            lo = glm::min(lo, wc);
            hi = glm::max(hi, wc);
          }
        }
        autoItems_ = itemsIn.size();
        autoLo_ = lo;
        autoHi_ = hi;
      }
      if (autoLo_.x < autoHi_.x && autoLo_.y < autoHi_.y && autoLo_.z < autoHi_.z) {
        ProbeVolume3D v;
        const glm::vec3 size = autoHi_ - autoLo_;
        if (size.x <= 32.f && size.y <= 16.f && size.z <= 32.f) {
          v.boxMin = glm::floor(autoLo_);
          v.boxMax = glm::ceil(autoHi_) + 1.f;
          v.count = glm::clamp(glm::ivec3(glm::ceil((v.boxMax - v.boxMin) / 2.f)), glm::ivec3(2), glm::ivec3(16));
        } else {
          v.count = glm::ivec3(16, 8, 16);
          v.boxMin = volume_.boxMin;
          const glm::vec3 centre = (volume_.boxMin + volume_.boxMax) * 0.5f;
          const bool moved = !autoVolume_ || std::fabs(cam.position.x - centre.x) > 6.f || std::fabs(cam.position.z - centre.z) > 6.f ||
                             cam.position.y < volume_.boxMin.y + 2.f || cam.position.y > volume_.boxMax.y - 4.f;
          if (moved) v.boxMin = glm::floor((cam.position - glm::vec3(16.f, 6.f, 16.f)) / 2.f) * 2.f;
          v.boxMax = v.boxMin + glm::vec3(v.count) * 2.f;
        }
        if (!autoVolume_ || v.boxMin != volume_.boxMin || v.boxMax != volume_.boxMax || v.count != volume_.count) {
          volume_ = v;
          hasVolume_ = autoVolume_ = true;
          volumeBaked_ = false;
          UploadProbes();
        }
      }
    } else if (autoVolume_ && !(giOk && q.giAutoVolume)) {
      hasVolume_ = autoVolume_ = false;
      volumeBaked_ = false;
      UploadProbes();
    }
    if (giOk && hasVolume_ && !autoVolume_) { // the scene's own volume, denser where the quality asks (ultra: twice the probes per axis)
      const glm::ivec3 dense = glm::clamp(volumeUser_.count * std::max(q.giDensity, 1), glm::ivec3(1), glm::ivec3(DynamicGI::kMaxCount));
      if (dense != volume_.count) {
        volume_.count = dense;
        volumeBaked_ = false;
        UploadProbes();
      }
    } else if (!autoVolume_ && hasVolume_ && volume_.count != volumeUser_.count) {
      volume_.count = volumeUser_.count;
      volumeBaked_ = false;
      UploadProbes();
    }
    const bool want = q.dynamicGI && hasVolume_ && q.lighting == LightingMode::Pixel && !(extras && extras->linearOutput);
    if (want) {
      if (!dynGI_) dynGI_ = std::make_shared<DynamicGI>();
      dynGI_->Configure(volume_);
      // the traced scene follows changes at once, moving objects at most every 30 frames (a rebuild also retraces the
      // visibility masks)
      auto textureMean = [this](TextureHandle t) { return GITextureMean(t); };
      if (++giSceneAge_ >= 30) {
        const auto ts = std::chrono::steady_clock::now();
        const bool rebuilt = dynGI_->SetScene(itemsIn, textureMean);
        if (std::getenv("BDG_GI_PROFILE")) LogInfo("gi: scene check {:.1f} ms, rebuilt {}", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts).count(), rebuilt);
        if (rebuilt) {
          ++giRebuilds_;
          giSceneAge_ = 0;
          if (dynGI_->SeededProbes() > 0) giSettle_ = 400; // something moved: refine again (a probe whose light changed much drops its history by itself)
        }
      }
      { // a sudden change of the light (a switch, the sun jumping): every probe is traced again within about half a second,
        // with little of the old value kept, instead of one share per frame over seconds
        float local = 0;
        for (const LocalLight3D& l : light.locals) local += l.intensity * (l.color.r + l.color.g + l.color.b);
        const float strength = light.intensity * (light.color.r + light.color.g + light.color.b) + local;
        const float skyNow = light.sky.r + light.sky.g + light.sky.b + (light.background.draw ? light.background.intensity : 0.f);
        const glm::vec4 key(glm::normalize(light.toLight + glm::vec3(1e-6f)) * 1.f, strength);
        const float change = glm::length(glm::vec3(key) - glm::vec3(giLightKey_)) * 2.f + std::fabs(strength - giLightKey_.w) / std::max(std::max(strength, giLightKey_.w), 0.5f) +
                             std::fabs(skyNow - giLightSky_) / std::max(std::max(skyNow, giLightSky_), 0.5f);
        if ((giLightKey_.w != 0.f || giLightSky_ != 0.f) && change > 1e-4f && change <= 0.25f && dynGI_->SeededProbes() > 0) giSettle_ = 400; // a slow change (time of day)
        if (giLightKey_.w != 0.f || giLightSky_ != 0.f)
          if (change > 0.25f && dynGI_->SeededProbes() == dynGI_->Probes()) {
            giBoost_ = 30;
            giSettle_ = 400;
            // start from the new light level: the old light times the ratio of new to old (sky and direct light together)
            const float oldTotal = 0.35f * giLightKey_.w + giLightSky_, newTotal = 0.35f * strength + skyNow; // 0.35: a typical albedo, the direct light reaches the probes only once bounced
            if (oldTotal > 1e-3f && newTotal > 1e-3f) dynGI_->Scale(std::clamp(newTotal / oldTotal, 0.05f, 20.f));
          }
        giLightKey_ = key;
        giLightSky_ = skyNow;
      }
      DynamicGI::Settings gs;
      gs.raysPerProbe = q.giRays;
      gs.probesPerUpdate = q.giProbesPerFrame;
      gs.hysteresis = q.giHysteresis;
      if (dynGI_->SeededProbes() == 0) { // a new grid starts settled: every probe traced a few times now (light bouncing in), as
        DynamicGI::Settings all = gs; // a bake would, instead of fading in over many frames
        all.probesPerUpdate = (int)dynGI_->Probes();
        all.raysPerProbe = std::max(all.raysPerProbe, 64);
        const auto t0 = std::chrono::steady_clock::now();
        int sweeps = 0;
        for (int i = 0; i < 3; ++i) { // up to three sweeps, but a big scene (slow rays) stops after about 150 ms
          dynGI_->Update(light, all);
          ++sweeps;
          if (q.giTimeBudget && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > 150.0) break; // (without the budget: always three, the same on every PC)
        }
        if (sweeps < 3) giBoost_ = 30; // cut short: the light has bounced once or twice only, so quick sweeps first (a long history would keep it too dark for seconds)
        giSettle_ = 400; // then refined for a few seconds: more rays and a longer history
      } else if (!dynGI_->Seeded()) { // a grid that moved: the new cells now, then a quicker round robin for a few frames
        DynamicGI::Settings fresh = gs;
        fresh.unseededOnly = true;
        // a moved grid has hundreds of new cells: some per frame, as many as fit in about 2.5 ms (all at once was a 150-240 ms hitch in Bistro)
        fresh.probesPerUpdate = q.giTimeBudget ? std::max(4, (int)(2500.f / std::max(giRayUs_ * (float)fresh.raysPerProbe, 1.f))) : 32; // (a fixed share without the budget)
        const auto tf = std::chrono::steady_clock::now();
        const int fr = dynGI_->Update(light, fresh);
        if (std::getenv("BDG_GI_PROFILE")) LogInfo("gi: moved grid, {} new probes in {:.1f} ms", fr, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf).count());
        giBoost_ = 8;
      } else {
        const bool boosting = giBoost_ > 0;
        bool settling = false;
        if (boosting) {
          gs.probesPerUpdate = std::max(gs.probesPerUpdate, (int)(dynGI_->Probes() / 3)); // a sweep every 3 frames
          gs.hysteresis = std::min(gs.hysteresis, 0.4f);
        } else if (giSettle_ > 0) { // after the quick sweeps: more rays and a long history until the light has been still for a while,
                                     // so neighbouring probes stop disagreeing (blotches about one cell wide)
          settling = true;
          gs.raysPerProbe = std::max(gs.raysPerProbe, 256);
          gs.probesPerUpdate = std::max(gs.probesPerUpdate, (int)(dynGI_->Probes() / 8));
          gs.hysteresis = std::max(gs.hysteresis, 0.9f);
        }
        if (!boosting && !settling) { // refined and nothing changes: the tier's rays go to fewer probes, 256 each. Few rays per probe are so
          // noisy that a probe takes the noise for a change of the light and drops its history (the blotches return)
          gs.probesPerUpdate = std::max(gs.probesPerUpdate * gs.raysPerProbe / 256, 1);
          gs.raysPerProbe = 256;
          gs.hysteresis = std::max(gs.hysteresis, 0.9f);
        }
        const double fullWork = std::max((double)std::min<size_t>(gs.probesPerUpdate, dynGI_->Probes()) * gs.raysPerProbe, 1.0);
        if (q.giTimeBudget) { // every sweep gets a time budget, not a probe count: a big scene's rays cost more (the steady state a little less than the quick and refining sweeps)
          const float budgetUs = boosting ? 4000.f : settling ? 3000.f : 1500.f; // (as before the worker: a scene with cheap rays must not get fewer probes per frame; a big scene is at the one-probe minimum either way) // (the steady state: wall time of the traced rays, which run on all cores)
          const int fits = (int)(budgetUs / std::max(giRayUs_ * (float)gs.raysPerProbe, 1.f));
          if (!boosting) gs.probesPerUpdate = std::clamp(fits, 1, gs.probesPerUpdate); // fewer probes, never fewer rays
          else if (fits < std::min(q.giProbesPerFrame, gs.probesPerUpdate)) { // a slow scene: fewer probes per frame (at least 8), and the rays shrink to the budget below that
            gs.probesPerUpdate = std::max(fits, 8);
            gs.raysPerProbe = std::clamp((int)(budgetUs / std::max(giRayUs_ * (float)gs.probesPerUpdate, 1.f)), std::min(q.giRays, 32), gs.raysPerProbe);
          } else gs.probesPerUpdate = std::min(gs.probesPerUpdate, fits);
        }
        const double done = (double)gs.probesPerUpdate * gs.raysPerProbe / fullWork; // the part of a full frame's work this frame does
        if (boosting) giBoost_ = std::max(giBoost_ - (float)std::clamp(done, 0.25, 1.0), 0.f); // a quarter at least: at most 4 times as many frames
        if (settling) {
          // counted in work, not frames; a tenth of a frame at least, so a huge scene stops refining after some time too
          giSettle_ = std::max(giSettle_ - (float)std::clamp(done, 0.1, 1.0), 0.f);
        }
        if (giAsync_) { // the rays of the settled state go to a worker, started once the frame's own work is queued (see below)
          giJobProbes_ = gs.probesPerUpdate;
          giJobRays_ = gs.raysPerProbe;
          giJobHysteresis_ = gs.hysteresis;
          giJobLight_ = &light;
        } else {
        const auto t0 = std::chrono::steady_clock::now();
        const int traced = dynGI_->Update(light, gs);
        if (traced > 0) { // what one ray cost this time (microseconds, smoothed): the shading at the hit, the shadow ray and the grid lookup included
          const float us = (float)(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / ((double)traced * gs.raysPerProbe));
          giRayUs_ = giRayUs_ <= 0.f ? us : giRayUs_ * 0.8f + us * 0.2f;
        }
        if (std::getenv("BDG_GI_PROFILE")) LogInfo("gi: traced {} probes, {} rays each, history {:.3f}, boost {:.1f} settle {:.1f}, in {:.2f} ms", traced, gs.raysPerProbe, gs.hysteresis, giBoost_, giSettle_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
      }
      const auto tUp = std::chrono::steady_clock::now();
      const std::vector<float>& sh = dynGI_->SH();
      const size_t n = dynGI_->Probes();
      if (n * 9 > volumeCapacity_) {
        rhi_->DestroyBuffer(volumeBuffer_);
        volumeCapacity_ = n * 9;
        volumeBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, volumeCapacity_ * 16, true);
      }
      rhi_->UpdateBuffer(volumeBuffer_, sh.data(), sh.size() * sizeof(float));
      if (std::getenv("BDG_GI_HASH")) { // diagnostics: the grid's checksum per frame (two runs of the same scene must print the same lines)
        uint64_t hsh = 1469598103934665603ull;
        for (float v : sh) { uint32_t b; std::memcpy(&b, &v, 4); hsh = (hsh ^ b) * 1099511628211ull; }
        LogInfo("gi hash {:016x} seeded {} rays {}", hsh, dynGI_->SeededProbes(), dynGI_->RaysTraced());
      }
      volumeSH_ = sh; // the CPU lookups (AmbientAt, tests) see the same values
      const std::vector<float>& vis = dynGI_->Visibility();
      if (vis.size() * sizeof(float) > visCapacity_) {
        rhi_->DestroyBuffer(visBuffer_);
        visCapacity_ = vis.size() * sizeof(float);
        visBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, visCapacity_, true);
      }
      rhi_->UpdateBuffer(visBuffer_, vis.data(), vis.size() * sizeof(float));
      if (std::getenv("BDG_GI_PROFILE")) LogInfo("gi: upload {:.2f} ms, {} probes, {} MB of visibility", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tUp).count(), n, vis.size() * 4 / 1048576);
      visFromTrace_ = true;
      volumeBaked_ = true;
      dynamicGIOn_ = q.giVisibility; // the shader's visibility test (off: a comparison for tests)
      UploadProbes();
    } else if (dynamicGIOn_ || visFromTrace_) { // back to the baked volume (and its own visibility data)
      dynamicGIOn_ = false;
      visFromTrace_ = false;
      if (bakedGI_ && volumeBaked_) {
        volumeSH_ = bakedGI_->SH();
        rhi_->UpdateBuffer(volumeBuffer_, volumeSH_.data(), volumeSH_.size() * sizeof(float));
        BindBakedVisibility();
      }
      UploadProbes();
    }
    dynamicGIFrame_ = want;
  }
  if (giJobLight_ && !(q.rtReflect > 0 || q.rtGi > 0)) StartGiJob(); // (the ray stages read the grid this frame: they start it at the end)
  rhi_->UpdateBuffer(frameUbo_, &f, sizeof(f));

  // Draw lists (queue 3-9, 3-10). Object constants: one storage buffer element per item, in item order. Each pass
  // lists the objects it draws (inside its frustum: the camera's, or the light's for the shadow map), sorted so alike
  // objects (same pipeline, mesh and textures) sit together; each run of alike objects is one instanced draw whose
  // instances read their object index from a per-frame index stream.
  { // material graphs (5-2b): at most one graph's pipelines are built a frame; its objects draw with the standard surface until then
    size_t graphs = 0, pending = 0;
    bool built = false;
    std::unordered_set<uint64_t> seen;
    for (const DrawItem3D& it : items) {
      const Material3D& m = it.material;
      if (!m.graph || !m.graph->ok) continue;
      GraphPipes& gp = graphPipes_[m.graph->hash];
      if (gp.surfaceFn.empty()) gp.surfaceFn = m.graph->surfaceFn, gp.vertexFn = m.graph->vertexFn;
      if (gp.state == 0 && !built) { BuildGraphPipes(gp); built = true; }
      if (seen.insert(m.graph->hash).second) { ++graphs; pending += gp.state == 0; }
    }
    stats_.graphMaterials = graphs;
    stats_.graphPending = pending;
  }
  auto graphOf = [&](const Material3D& m) -> const GraphPipes* {
    if (!m.graph || !m.graph->ok) return nullptr;
    auto it = graphPipes_.find(m.graph->hash);
    return it != graphPipes_.end() && it->second.state == 1 ? &it->second : nullptr;
  };
  auto movesOf = [&](const Material3D& m) { const GraphPipes* g = graphOf(m); return g && !g->vertexFn.empty(); }; // MAT-1: a WorldOffset: depth passes use its own pipelines
  auto graphTexKey = [&](const Material3D& m, size_t k) { // the sampler a graph uses: ids 0..3 as they are, 4.. folded into the last
    if (k < 4) return m.graphTex[k].id;
    uint32_t h = 0;
    for (size_t j = 4; j < 8; ++j) h = h * 31u + m.graphTex[j].id;
    return h;
  };
  std::vector<uint8_t> lodOf(items.size(), 0); // GFX-7: the level of detail each object draws (0 = the full mesh)
  auto pipeOf = [&](const Material3D& m) {
    if (const GraphPipes* g = graphOf(m)) return m.alpha == Material3D::Alpha::Blend ? g->blend : m.doubleSided ? g->twoSided : g->opaque;
    return m.alpha == Material3D::Alpha::Blend ? blend_ : m.doubleSided ? twoSided_ : opaque_;
  };
  auto runKey = [&](size_t i) {
    const Material3D& m = items[i].material;
    if (graphOf(m))
      return std::make_tuple(pipeOf(m).id, (uintptr_t)items[i].mesh, graphTexKey(m, 0), graphTexKey(m, 1), graphTexKey(m, 2), graphTexKey(m, 3), graphTexKey(m, 4), m.heightMap.id * 8u + lodOf[i]);
    return std::make_tuple(pipeOf(m).id, (uintptr_t)items[i].mesh, m.baseMap.id, m.metalRoughMap.id, m.normalMap.id, m.occlusionMap.id,
                           m.emissiveMap.id, m.heightMap.id * 8u + lodOf[i]);
  };
  auto shadowKey = [&](size_t i) { // depth only: the base map matters for alpha-masked holes alone (a graph's opacity: its own pipeline and textures)
    const Material3D& m = items[i].material;
    bool masked = m.alpha == Material3D::Alpha::Mask;
    if ((masked || movesOf(m)) && graphOf(m))
      return std::make_tuple(graphOf(m)->shadow.id, (uintptr_t)items[i].mesh, graphTexKey(m, 0), graphTexKey(m, 1), graphTexKey(m, 2), graphTexKey(m, 3), graphTexKey(m, 4), (uint32_t)lodOf[i]);
    return std::make_tuple((uint32_t)0, (uintptr_t)items[i].mesh, masked ? m.baseMap.id : 0u, (uint32_t)0, (uint32_t)0, (uint32_t)0,
                           (uint32_t)0, (uint32_t)lodOf[i]); // same shape as runKey
  };
  // GFX-15: the camera pass's opaque objects can be picked on the GPU (levels of detail, occlusion and motion vectors included); not with material graphs,
  // skinned or "sharp" objects while motion vectors are made, or a debug view
  bool gpuAutoOk = q.gpuCull == 1;
  if (q.gpuCull == 2) { // automatic: from 1000 objects, unless a trial found too many runs for the objects (each run costs a draw call whether or not anything in it is seen)
    gpuAutoOk = !softwareGl_ && items.size() >= 1000 && gpuAutoSkip_ <= 0;
    if (gpuAutoSkip_ > 0) --gpuAutoSkip_;
  }
  const bool gpuWant = gpuAutoOk && gpuCull_.Valid() && rhi_->SupportsCompute() && q.culling && q.instancing && view == DebugView::Lit && !(extras && extras->linearOutput) &&
                       !(extras && extras->wireframe);
  std::vector<glm::vec3> worldLo(items.size()), worldHi(items.size());
  std::vector<bool> drawable(items.size(), false);
  auto computeBounds = [&]() {
    for (size_t i = 0; i < items.size(); ++i)
      if (drawable[i]) {
        TransformBounds(items[i].model, items[i].mesh->boundsMin, items[i].mesh->boundsMax, worldLo[i], worldHi[i]);
        if (const MatCompiled* g = items[i].material.graph.get(); g && g->ok && !g->vertexFn.empty()) { // MAT-1: the box follows the movement (MaxOffset)
          worldLo[i] -= glm::vec3(g->maxOffset);
          worldHi[i] += glm::vec3(g->maxOffset);
        }
      }
  };
  for (size_t i = 0; i < items.size(); ++i) drawable[i] = items[i].mesh && items[i].mesh->indexCount;
  if (!gpuWant) computeBounds(); // (the GPU path needs the world boxes only when something moved)
  uint64_t trianglesSaved = 0;
  uint32_t lodCounts[4] = {};
  // (gpuWant: above, with the world boxes)
  auto computeLods = [&]() {
  if (q.lodPixelError > 0.f) { // levels of detail: the coarsest one whose error stays under the pixel budget, with hysteresis
    const float pxPerUnit = cam.orthoSize > 0.f ? (float)h / (2.f * cam.orthoSize) : (float)h / (2.f * std::tan(glm::radians(cam.fovY) * 0.5f));
    std::unordered_map<const Mesh3D*, uint32_t> seen;
    std::unordered_map<uint64_t, uint8_t> next;
    for (size_t i = 0; i < items.size(); ++i) {
      const Mesh3D* m = items[i].mesh;
      if (!drawable[i]) continue;
      const uint64_t nth = items[i].key ? items[i].key : (uint64_t)seen[m]++;
      const uint64_t key = ((uint64_t)(uintptr_t)m * 1099511628211ull) ^ (nth * 0x9E3779B97F4A7C15ull);
      if (m->lods.empty() || m->boundsMin == m->boundsMax) { ++lodCounts[0]; continue; } // a material graph is a surface only (same vertices), so it takes part too
      const glm::vec3 centre = (worldLo[i] + worldHi[i]) * 0.5f;
      const float dist = std::max(glm::distance(centre, cam.position) - glm::length(worldHi[i] - worldLo[i]) * 0.5f, cam.nearZ);
      const float scaleM = std::max({glm::length(glm::vec3(items[i].model[0])), glm::length(glm::vec3(items[i].model[1])), glm::length(glm::vec3(items[i].model[2]))});
      const float pxScale = scaleM * pxPerUnit / dist; // pixels per unit of the mesh's own length at this distance
      auto coarsest = [&](float budget) {
        int best = 0;
        for (size_t k = 0; k < m->lods.size(); ++k)
          if (m->lods[k].error * pxScale <= budget) best = (int)k + 1;
        return best;
      };
      int level = coarsest(q.lodPixelError);
      auto prev = lodState_.find(key);
      if (prev != lodState_.end()) { // going finer is immediate; going coarser needs a margin, so an object at the edge does not flicker
        const int was = prev->second;
        if (level > was) level = std::max(was, coarsest(q.lodPixelError * 0.7f));
      }
      level = std::min(level, 7);
      lodOf[i] = (uint8_t)level;
      next[key] = (uint8_t)level;
      ++lodCounts[std::min(level, 3)];
      if (level > 0) trianglesSaved += (m->indexCount - m->lods[(size_t)level - 1].indexCount) / 3;
    }
    lodState_.swap(next);
  } else lodState_.clear();
  };
  if (!gpuWant) computeLods();
  auto inside = [&](const Frustum& fr, size_t i) {
    const Mesh3D* m = items[i].mesh;
    return !q.culling || m->boundsMin == m->boundsMax || fr.Intersects(worldLo[i], worldHi[i]);
  };
  const Frustum camFrustum = Frustum::FromMatrix(vp);
  std::vector<float> indexStream;
  struct Run { uint32_t first, count; size_t item; };
  using Key = decltype(runKey(0));
  auto buildRuns = [&](const std::vector<size_t>& list, const std::function<Key(size_t)>& key, bool group) {
    std::vector<Run> out;
    for (size_t i : list) {
      if (group && q.instancing && !out.empty() && key(out.back().item) == key(i)) ++out.back().count;
      else out.push_back({(uint32_t)indexStream.size(), 1, i});
      indexStream.push_back((float)i);
    }
    return out;
  };
  gPhases.Mark("GI, lights, sky");
  // camera pass: opaque runs, then blended objects back to front
  std::vector<size_t> opaqueList, blendList;
  size_t culled = 0, occludedCount = 0;
  // Occlusion culling: the newest depth picture that has arrived, if the camera is still close to where it was taken.
  OcclusionState* occ = nullptr;
  bool occTest = false;
  if (q.occlusionCull && q.culling && view == DebugView::Lit && !(extras && extras->linearOutput)) {
    occ = &occlusion_[rt.id];
    ++occ->frame;
    for (auto& pd : occ->pend) {
      if (!pd.used) continue;
      const uint32_t slot = occ->slots[&pd - occ->pend];
      std::vector<float> got;
      int32_t gw = 0, gh = 0;
      if (rhi_->FetchReadback(slot, got, gw, gh)) {
        pd.used = false;
        if (pd.frame > occ->depthFrame) {
          occ->depth.swap(got);
          occ->depthW = gw;
          occ->depthH = gh;
          occ->depthVP = pd.vp;
          occ->depthPos = pd.pos;
          occ->depthFwd = pd.fwd;
          occ->depthFrame = pd.frame;
        }
      }
    }
    const float moved = glm::distance(cam.position, occ->depthPos);
    const glm::vec3 fwdNow = glm::normalize(cam.target - cam.position);
    // a camera cut or a jump: nothing is culled until a picture from the new place has arrived
    occTest = occ->depthFrame > 0 && occ->frame - occ->depthFrame <= 8 && moved < 4.f && glm::dot(fwdNow, occ->depthFwd) > 0.94f;
  }
  const float occGrow = occTest ? glm::distance(cam.position, occ->depthPos) * 1.5f + 0.15f : 0.f; // parallax: what the camera could now see behind an edge
  auto occludedBox = [&](size_t i) {
    const glm::vec3 lo = worldLo[i] - glm::vec3(occGrow), hi = worldHi[i] + glm::vec3(occGrow);
    float nearZ = 1e30f, minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (int k = 0; k < 8; ++k) {
      const glm::vec4 c = occ->depthVP * glm::vec4((k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z, 1.f);
      if (c.w <= 0.1f) return false; // reaches behind the camera
      nearZ = std::min(nearZ, c.w);
      minX = std::min(minX, c.x / c.w); maxX = std::max(maxX, c.x / c.w);
      minY = std::min(minY, c.y / c.w); maxY = std::max(maxY, c.y / c.w);
    }
    if (maxX < -1.f || minX > 1.f || maxY < -1.f || minY > 1.f) return false; // off screen in that picture: not decided here
    const int x0 = std::clamp((int)std::floor((minX * 0.5f + 0.5f) * occ->depthW) - 1, 0, occ->depthW - 1);
    const int x1 = std::clamp((int)std::ceil((maxX * 0.5f + 0.5f) * occ->depthW) + 1, 0, occ->depthW - 1);
    const int y0 = std::clamp((int)std::floor((minY * 0.5f + 0.5f) * occ->depthH) - 1, 0, occ->depthH - 1);
    const int y1 = std::clamp((int)std::ceil((maxY * 0.5f + 0.5f) * occ->depthH) + 1, 0, occ->depthH - 1);
    float farthest = 0.f;
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) farthest = std::max(farthest, occ->depth[((size_t)y * occ->depthW + x) * 4]);
    return nearZ > farthest * 1.03f + 0.5f;
  };
  bool gpuMode = gpuWant, gpuModelsSame = false; // gpuModelsSame: no object moved since last frame, nor was the list regrouped
  GpuGroup& gg = gpuCam_;
  const bool useOcc = gpuMode && occTest && occ && !occ->depth.empty();
  float pxPerUnitGpu = 0.f;
  if (gpuMode) {
    pxPerUnitGpu = cam.orthoSize > 0.f ? (float)h / (2.f * cam.orthoSize) : (float)h / (2.f * std::tan(glm::radians(cam.fovY) * 0.5f));
    constexpr uint64_t K = 1099511628211ull, S0 = 1469598103934665603ull;
    auto pf = [](float x, float y) { uint32_t a, b; std::memcpy(&a, &x, 4); std::memcpy(&b, &y, 4); return ((uint64_t)a << 32) | b; };
    // the pass over the items, in chunks on all cores: each chunk's hashes (four chains each: the multiplies overlap) and its blended objects; the chunks are folded in order
    struct Chunk { uint64_t L[4], D[4], M[4]; std::vector<size_t> blend; bool bad = false; };
    constexpr size_t kChunk = 4096;
    const size_t chunkCount = (items.size() + kChunk - 1) / kChunk;
    std::vector<Chunk> chunks(chunkCount);
    std::vector<size_t> chunkIds(chunkCount);
    std::iota(chunkIds.begin(), chunkIds.end(), size_t{0});
    auto hashChunk = [&](size_t c) {
      Chunk& ch = chunks[c];
      for (int k = 0; k < 4; ++k) ch.L[k] = ch.D[k] = ch.M[k] = S0 + (uint64_t)k;
      uint32_t ln = 0, dn = 0, mn = 0;
      auto ml = [&](uint64_t v) { ch.L[ln & 3] = (ch.L[ln & 3] ^ v) * K; ++ln; };
      auto md = [&](uint64_t v) { ch.D[dn & 3] = (ch.D[dn & 3] ^ v) * K; ++dn; };
      auto mm = [&](uint64_t v) { ch.M[mn & 3] = (ch.M[mn & 3] ^ v) * K; ++mn; };
      for (size_t i = c * kChunk, e = std::min(items.size(), (c + 1) * kChunk); i < e; ++i) {
        if (!drawable[i]) { ml(0xdeadull); continue; }
        const Material3D& m = items[i].material;
        if (m.alpha == Material3D::Alpha::Blend) { ml(0xb1e4dull); ch.blend.push_back(i); continue; }
        if (m.graph || (velocityOn && (items[i].mesh->poseSerial || items[i].sharp))) { ch.bad = true; return; }
        const Mesh3D* mesh = items[i].mesh;
        ml((uint64_t)(uintptr_t)mesh);
        ml((uint64_t)pipeOf(m).id | ((uint64_t)m.baseMap.id << 32));
        ml((uint64_t)m.metalRoughMap.id | ((uint64_t)m.normalMap.id << 32));
        ml((uint64_t)m.occlusionMap.id | ((uint64_t)m.emissiveMap.id << 32));
        ml((uint64_t)m.heightMap.id | ((uint64_t)(mesh->boundsMin != mesh->boundsMax) << 32) | ((uint64_t)mesh->lods.size() << 40));
        const uint64_t* wd = (const uint64_t*)&items[i].model;
        for (int k = 0; k < 8; ++k) md(wd[k]);
        // what the object constants are made of besides the placement
        mm(pf(m.baseColor.r, m.baseColor.g)); mm(pf(m.baseColor.b, m.baseColor.a)); mm(pf(m.metallic, m.roughness));
        mm(pf(m.emissive.r, m.emissive.g)); mm(pf(m.emissive.b, m.normalScale)); mm(pf(m.occlusionStrength, m.alphaCutoff));
        mm(pf(m.anisotropyAngle, m.heightScale)); mm(pf(m.clearCoat, m.clearCoatRoughness)); mm(pf(m.subsurface, m.sheen));
        mm(pf(m.sheenColor.r, m.sheenColor.g)); mm(pf(m.sheenColor.b, m.sheenRoughness)); mm(pf(m.subsurfaceColor.r, m.subsurfaceColor.g));
        mm(pf(m.subsurfaceColor.b, m.anisotropy));
        mm((uint64_t)m.unlit | ((uint64_t)m.alpha << 1) | ((uint64_t)items[i].sharp << 4) | ((uint64_t)items[i].lod << 8) | ((uint64_t)(usesLightmap.empty() ? 0 : usesLightmap[i]) << 16));
      }
    };
#ifdef __EMSCRIPTEN__
    std::for_each(chunkIds.begin(), chunkIds.end(), hashChunk);
#else
    std::for_each(std::execution::par, chunkIds.begin(), chunkIds.end(), hashChunk);
#endif
    uint64_t lh = S0, dh = S0, mh = S0;
    for (const Chunk& ch : chunks) {
      if (ch.bad) gpuMode = false;
      for (int k = 0; k < 4; ++k) { lh = (lh ^ ch.L[k]) * K; dh = (dh ^ ch.D[k]) * K; mh = (mh ^ ch.M[k]) * K; }
      blendList.insert(blendList.end(), ch.blend.begin(), ch.blend.end());
    }
    uint64_t objKey = (mh * K ^ (lh * K ^ dh)) * K;
    for (int pi = 0; pi < bakedProbes_; ++pi) { // the baked probe an object takes its sky from
      objKey = (objKey ^ pf(probes_[pi].boxMin.x, probes_[pi].boxMin.y)) * K;
      objKey = (objKey ^ pf(probes_[pi].boxMax.x, probes_[pi].boxMax.y)) * K;
      objKey = (objKey ^ pf(probes_[pi].boxMin.z, probes_[pi].boxMax.z)) * K;
    }
    gg.objKey = objKey;
    if (!gpuMode) {
      blendList.clear();
      computeBounds(); // the CPU lists after all
      computeLods();
    } else {
      const bool regroup = lh != gg.layoutHash || items.size() != gg.items;
      gpuModelsSame = !regroup && dh == gg.dataHash;
      const bool needBounds = regroup || dh != gg.dataHash || gg.objKey != objectsHash_ || !tileVP.empty() || (f.shadow[0] > 0.5f && !(gpuShadowCull_ && gpuShadowCull_->Ready()));
      if (needBounds) {
        computeBounds();
        gg.minY = 1e30f;
        for (size_t i = 0; i < items.size(); ++i)
          if (drawable[i] && items[i].mesh->boundsMin != items[i].mesh->boundsMax) gg.minY = std::min(gg.minY, worldLo[i].y);
      } else if (extras) {
        for (size_t i : extras->outlined) // (the selection outline tests its few objects)
          if (i < items.size() && drawable[i]) TransformBounds(items[i].model, items[i].mesh->boundsMin, items[i].mesh->boundsMax, worldLo[i], worldHi[i]);
      }
      if (regroup) { // the sort the CPU path does every frame, once; every group gets a run for each level of detail its mesh has
        std::vector<size_t> list;
        for (size_t i = 0; i < items.size(); ++i)
          if (drawable[i] && items[i].material.alpha != Material3D::Alpha::Blend) list.push_back(i);
        std::stable_sort(list.begin(), list.end(), [&](size_t x, size_t y) { return runKey(x) < runKey(y); });
        gg.runs.clear();
        gg.runOf.assign(items.size(), -1);
        std::vector<std::pair<size_t, int>> bases; // (first run, levels)
        uint32_t slot = 0;
        for (size_t k = 0; k < list.size();) {
          size_t e = k + 1;
          while (e < list.size() && runKey(list[e]) == runKey(list[k])) ++e;
          const Mesh3D* gm = items[list[k]].mesh;
          const int levels = (int)std::min<size_t>(gm->lods.size(), 7);
          const int32_t base = (int32_t)gg.runs.size();
          for (size_t j = k; j < e; ++j) gg.runOf[list[j]] = base;
          bases.push_back({(size_t)base, levels});
          for (int l = 0; l <= levels; ++l) {
            gg.runs.push_back({(uint32_t)list[k], slot, (uint32_t)(e - k), (uint32_t)l});
            slot += (uint32_t)(e - k);
          }
          k = e;
        }
        gg.slots = slot;
        gg.layoutHash = lh;
        gg.items = items.size();
        std::vector<float> table(std::max<size_t>(gg.runs.size(), 1) * 8, 0.f);
        for (const auto& [base, levels] : bases) {
          const Mesh3D* gm = items[gg.runs[base].item].mesh;
          table[base * 8] = (float)levels;
          for (int l = 0; l < levels; ++l) table[base * 8 + 1 + (size_t)l] = gm->lods[(size_t)l].error;
        }
        if (table.size() * sizeof(float) > gg.tableCap) {
          rhi_->DestroyBuffer(gg.table);
          gg.tableCap = table.size() * sizeof(float) * 2;
          gg.table = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, gg.tableCap, true);
        }
        rhi_->UpdateBuffer(gg.table, table.data(), table.size() * sizeof(float));
        if (items.size() * 4 > gg.stateCap) {
          rhi_->DestroyBuffer(gg.state);
          gg.stateCap = std::max<size_t>(items.size(), 256) * 4 * 2;
          gg.state = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, gg.stateCap, true);
        }
        const std::vector<uint32_t> none(items.size(), 0xFFFFFFFFu);
        if (!none.empty()) rhi_->UpdateBuffer(gg.state, none.data(), none.size() * 4);
      }
      if (regroup || dh != gg.dataHash) { // run ids, world boxes and scales to the GPU
        std::vector<float> bd(items.size() * 12, 0.f);
        for (size_t i = 0; i < items.size(); ++i) {
          float* o = &bd[i * 12];
          if (!drawable[i]) { o[3] = -1.f; continue; }
          o[0] = worldLo[i].x; o[1] = worldLo[i].y; o[2] = worldLo[i].z; o[3] = (float)gg.runOf[i];
          o[4] = worldHi[i].x; o[5] = worldHi[i].y; o[6] = worldHi[i].z;
          o[7] = items[i].mesh->boundsMin != items[i].mesh->boundsMax ? 1.f : 0.f;
          o[8] = std::max({glm::length(glm::vec3(items[i].model[0])), glm::length(glm::vec3(items[i].model[1])), glm::length(glm::vec3(items[i].model[2]))});
        }
        if (bd.size() * sizeof(float) > gg.boundsCap) {
          rhi_->DestroyBuffer(gg.bounds);
          gg.boundsCap = bd.size() * sizeof(float) * 2;
          gg.bounds = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, gg.boundsCap, true);
        }
        if (!bd.empty()) rhi_->UpdateBuffer(gg.bounds, bd.data(), bd.size() * sizeof(float));
        gg.dataHash = dh;
      }
      if (gg.commandsCap < gg.runs.size() * 20) {
        rhi_->DestroyBuffer(gg.commands);
        gg.commandsCap = std::max<size_t>(gg.runs.size(), 64) * 20 * 2;
        gg.commands = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, gg.commandsCap, true);
      }
      if (gg.idsCap < gg.slots * 4) {
        rhi_->DestroyBuffer(gg.ids);
        gg.idsCap = std::max<size_t>(gg.slots, 256) * 4 * 2;
        gg.ids = rhi_->CreateBuffer(BufferUsage::Vertex, nullptr, gg.idsCap, true);
      }
      if (useOcc) { // the depth picture the occlusion test reads
        if (!gg.occTex.Valid() || gg.occW != occ->depthW || gg.occH != occ->depthH) {
          rhi_->DestroyTexture(gg.occTex);
          TextureDesc td;
          td.w = occ->depthW;
          td.h = occ->depthH;
          td.format = TextureFormat::RGBA16F;
          td.nearest = true;
          gg.occTex = rhi_->CreateTexture(td, occ->depth.data());
          gg.occW = occ->depthW;
          gg.occH = occ->depthH;
          gg.occFrame = occ->depthFrame;
        } else if (gg.occFrame != occ->depthFrame) {
          rhi_->UpdateTexture2D(gg.occTex, 0, 0, occ->depthW, occ->depthH, TextureFormat::RGBA16F, occ->depth.data());
          gg.occFrame = occ->depthFrame;
        }
      }
    }
  }
  if (gpuMode && q.gpuCull == 2 && gg.runs.size() * 16 > items.size()) { // not worth it: the objects mostly differ (Bistro: 1 600 objects, 3 000 runs), so the empty draws cost more than the culling saves
    gpuMode = false;
    gpuAutoSkip_ = 120;
    gg.layoutHash = 0;
    blendList.clear();
    computeBounds();
    computeLods();
  }
  if (!gpuMode)
  for (size_t i = 0; i < items.size(); ++i) {
    if (!drawable[i]) continue;
    if (!inside(camFrustum, i)) { ++culled; continue; }
    if (occTest && items[i].material.alpha != Material3D::Alpha::Blend && items[i].mesh->boundsMin != items[i].mesh->boundsMax && occludedBox(i)) { ++occludedCount; continue; }
    (items[i].material.alpha == Material3D::Alpha::Blend ? blendList : opaqueList).push_back(i);
  }
  std::stable_sort(opaqueList.begin(), opaqueList.end(), [&](size_t x, size_t y) { return runKey(x) < runKey(y); });
  if (debugCullCapture) {
    debugCpuOpaque.clear();
    for (size_t i : opaqueList) debugCpuOpaque.push_back({(uint32_t)i, lodOf[i]});
  }
  auto dist = [&](size_t i) { return glm::distance(glm::vec3(items[i].model[3]), cam.position); };
  std::sort(blendList.begin(), blendList.end(), [&](size_t x, size_t y) { return dist(x) > dist(y); });
  std::vector<Run> runs = buildRuns(opaqueList, runKey, true);
  if (gpuMode) // the whole runs (the visible stretch of each is worked out on the GPU)
    for (const GpuGroup::GRun& r : gg.runs) runs.push_back({r.first, r.count, r.item});
  const size_t opaqueRuns = runs.size();
  for (const Run& r : buildRuns(blendList, runKey, false)) runs.push_back(r);
  gPhases.Mark("camera culling, sort, runs");
  // shadow pass: opaque and masked objects inside the light's frustum
  std::vector<Run> shadowRuns[4];
  size_t shadowCulled = 0;
  const bool gpuShadow = gpuMode && f.shadow[0] > 0.5f && gpuShadowCull_ && gpuShadowCull_->Ready(); // GFX-15: the cascades' casters are picked on the GPU
  bool gpuSweep = false;
  float gpuMinY = 0.f;
  glm::vec4 gpuCamPlanes[6] = {};
  glm::vec3 sliceLo[4], sliceHi[4]; // the camera frustum slice each cascade receives shadows on (world box)
  std::vector<glm::vec3> sweptLo, sweptHi;
  std::vector<uint8_t> shadowReaches; // GFX-7: can the caster's shadow fall on anything the camera sees? (swept down to the lowest ground)
  if (f.shadow[0] > 0.5f && q.shadowSweepCull && q.culling) {
    const glm::vec3 L = glm::normalize(light.toLight);
    if (L.y > 0.05f) {
      float minY = 1e30f;
      if (gpuShadow) minY = gg.minY;
      else
        for (size_t i = 0; i < items.size(); ++i)
          if (drawable[i] && items[i].mesh->boundsMin != items[i].mesh->boundsMax) minY = std::min(minY, worldLo[i].y);
      if (!gpuShadow) {
        shadowReaches.assign(items.size(), 1);
        sweptLo.assign(items.size(), glm::vec3(0.f));
        sweptHi.assign(items.size(), glm::vec3(0.f));
      }
      gpuSweep = true;
      gpuMinY = minY;
      const glm::mat4 invVP = glm::inverse(vp0); // without the TAA jitter: the casters kept must not change from frame to frame (the shadow cache)
      const Frustum camFrustum0 = Frustum::FromMatrix(vp0);
      for (int k = 0; k < 6; ++k) gpuCamPlanes[k] = camFrustum0.planes[k];
      const glm::vec3 fwd = glm::normalize(cam.target - cam.position);
      for (int c = 0; c < cascades; ++c) { // slice c: view depth from the last split (0 for the first) to this one
        const float d0 = c == 0 ? 0.f : f.cascadeSplit[c - 1], d1 = f.cascadeSplit[c];
        bool any = false;
        for (int k = 0; k < 4; ++k) {
          const float nx = (k & 1) ? 1.f : -1.f, ny = (k & 2) ? 1.f : -1.f;
          glm::vec4 a = invVP * glm::vec4(nx, ny, -1.f, 1.f), b = invVP * glm::vec4(nx, ny, 1.f, 1.f);
          const glm::vec3 pa = glm::vec3(a) / a.w, pb = glm::vec3(b) / b.w;
          const float za = glm::dot(pa - cam.position, fwd), zb = glm::dot(pb - cam.position, fwd);
          for (float d : {d0, d1}) {
            const glm::vec3 p = pa + (pb - pa) * std::clamp((d - za) / std::max(zb - za, 1e-4f), 0.f, 1.f);
            sliceLo[c] = any ? glm::min(sliceLo[c], p) : p;
            sliceHi[c] = any ? glm::max(sliceHi[c], p) : p;
            any = true;
          }
        }
        sliceLo[c] -= glm::vec3(1.f);
        sliceHi[c] += glm::vec3(1.f);
      }
      for (size_t i = 0; i < items.size() && !gpuShadow; ++i) {
        if (!drawable[i] || items[i].mesh->boundsMin == items[i].mesh->boundsMax) continue;
        const float len = std::clamp((worldHi[i].y - minY) / L.y, 0.f, 150.f);
        const glm::vec3 off = -L * len;
        sweptLo[i] = glm::min(worldLo[i], worldLo[i] + off) - glm::vec3(1.f);
        sweptHi[i] = glm::max(worldHi[i], worldHi[i] + off) + glm::vec3(1.f);
        shadowReaches[i] = camFrustum0.Intersects(sweptLo[i], sweptHi[i]) ? 1 : 0;
      }
    }
  }
  if (gpuShadow) { // GFX-15: the caster groups once (while the list keeps its layout), the world boxes when something moved, the picking every frame
    GpuShadowCull& gs = *gpuShadowCull_;
    if (gs.LayoutHash() != gg.layoutHash || gs.Items() != items.size()) {
      std::vector<size_t> casters, groupFirst;
      for (size_t i = 0; i < items.size(); ++i)
        if (drawable[i] && items[i].material.alpha != Material3D::Alpha::Blend) casters.push_back(i);
      std::stable_sort(casters.begin(), casters.end(), [&](size_t x, size_t y) { return shadowKey(x) < shadowKey(y); });
      for (size_t k = 0; k < casters.size(); ++k)
        if (k == 0 || !(shadowKey(casters[k]) == shadowKey(casters[k - 1]))) groupFirst.push_back(k);
      gs.Build(*rhi_, items, casters, groupFirst, worldLo, worldHi, gg.layoutHash);
    }
    if (gs.DataHash() != gg.dataHash) gs.Upload(*rhi_, items, worldLo, worldHi, gg.dataHash);
  }
  if (f.shadow[0] > 0.5f) {
    for (int c = 0; c < cascades; ++c) {
      if (tileReuse[c]) { shadowRuns[c].clear(); continue; } // this tile keeps its last picture
      if (gpuShadow) {
        GpuShadowCull::Params gp;
        const Frustum lf = Frustum::FromMatrix(cascadeVP_[c]);
        for (int k = 0; k < 6; ++k) { gp.planes[k] = lf.planes[k]; gp.camPlanes[k] = gpuCamPlanes[k]; }
        gp.culling = q.culling;
        gp.smallFactor = q.shadowSmallCull ? f.cascadeInfo[c][2] : 0.f;
        gp.sweep = gpuSweep;
        gp.toLight = glm::normalize(light.toLight);
        gp.minY = gpuMinY;
        gp.sliceLo = sliceLo[c];
        gp.sliceHi = sliceHi[c];
        gpuShadowCull_->Cull(*rhi_, c, gp);
        continue;
      }
      const Frustum lightFrustum = Frustum::FromMatrix(cascadeVP_[c]);
      std::vector<size_t> casters;
      for (size_t i = 0; i < items.size(); ++i) {
        if (!drawable[i] || items[i].material.alpha == Material3D::Alpha::Blend) continue;
        if (!inside(lightFrustum, i)) { ++shadowCulled; continue; }
        if (!shadowReaches.empty() && items[i].mesh->boundsMin != items[i].mesh->boundsMax &&
            (!shadowReaches[i] || glm::any(glm::greaterThan(sweptLo[i], sliceHi[c])) || glm::any(glm::lessThan(sweptHi[i], sliceLo[c])))) { ++shadowCulled; continue; }
        if (q.shadowSmallCull && glm::length(worldHi[i] - worldLo[i]) * f.cascadeInfo[c][2] < 1.5f && items[i].mesh->boundsMin != items[i].mesh->boundsMax) { ++shadowCulled; continue; }
        casters.push_back(i);
      }
      std::stable_sort(casters.begin(), casters.end(), [&](size_t x, size_t y) { return shadowKey(x) < shadowKey(y); });
      shadowRuns[c] = buildRuns(casters, shadowKey, true);
    }
  }
  if (gpuShadow) rhi_->ComputeBarrier();
  gPhases.Mark("cascade culling, runs");
  // point / spot shadow tiles (3-4b): opaque and masked objects inside each tile's frustum (cone or cube face)
  std::vector<std::vector<Run>> localRuns(tileVP.size());
  for (size_t t = 0; t < tileVP.size(); ++t) {
    const Frustum tileFrustum = Frustum::FromMatrix(tileVP[t]);
    std::vector<size_t> casters;
    for (size_t i = 0; i < items.size(); ++i)
      if (drawable[i] && items[i].material.alpha != Material3D::Alpha::Blend && inside(tileFrustum, i)) casters.push_back(i);
    std::stable_sort(casters.begin(), casters.end(), [&](size_t x, size_t y) { return shadowKey(x) < shadowKey(y); });
    localRuns[t] = buildRuns(casters, shadowKey, true);
  }
  // selection mask: each outlined object on its own
  std::vector<Run> maskRuns;
  if (extras)
    for (size_t i : extras->outlined)
      if (i < items.size() && drawable[i] && inside(camFrustum, i)) maskRuns.push_back(buildRuns({i}, runKey, false)[0]);
  if (items.size() > objectCapacity_) {
    rhi_->DestroyBuffer(objectBuffer_);
    objectCapacity_ = std::max<size_t>(items.size(), 256) * 2;
    objectsHash_ = 0; // (a new buffer: nothing in it)
    objectBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, objectCapacity_ * sizeof(ObjectData), true);
  }
  if (indexStream.size() > indexCapacity_) {
    rhi_->DestroyBuffer(instanceIds_);
    indexCapacity_ = std::max<size_t>(indexStream.size(), 1024) * 2;
    instanceIds_ = rhi_->CreateBuffer(BufferUsage::Vertex, nullptr, indexCapacity_ * sizeof(float), true);
  }
  if (!indexStream.empty()) rhi_->UpdateBuffer(instanceIds_, indexStream.data(), indexStream.size() * sizeof(float));
  if (gpuMode && !gg.runs.empty()) { // GFX-15: clear the counts, pick the visible objects, then the draws read the counts
    std::vector<uint32_t> cmd(gg.runs.size() * 5, 0u);
    for (size_t r = 0; r < gg.runs.size(); ++r) {
      const Mesh3D& rm = *items[gg.runs[r].item].mesh;
      const uint32_t lv = gg.runs[r].lod;
      cmd[r * 5] = lv ? rm.lods[lv - 1].indexCount : rm.indexCount;
      cmd[r * 5 + 4] = gg.runs[r].first;
    }
    rhi_->UpdateBuffer(gg.commands, cmd.data(), cmd.size() * sizeof(uint32_t));
    struct CullData { float plane[6][4]; float info[4]; float cam[4]; float lod[4]; float occVP[16]; float occInfo[4]; } cd{};
    for (int k = 0; k < 6; ++k) std::memcpy(cd.plane[k], &camFrustum.planes[k], 16);
    cd.info[0] = (float)items.size();
    cd.info[1] = q.culling ? 1.f : 0.f;
    Put(cd.cam, cam.position);
    cd.cam[3] = cam.nearZ;
    cd.lod[0] = pxPerUnitGpu;
    cd.lod[1] = q.lodPixelError;
    cd.lod[2] = useOcc ? 1.f : 0.f;
    cd.lod[3] = occGrow;
    if (useOcc) {
      std::memcpy(cd.occVP, glm::value_ptr(occ->depthVP), 64);
      cd.occInfo[0] = (float)occ->depthW;
      cd.occInfo[1] = (float)occ->depthH;
    }
    rhi_->UpdateBuffer(gpuCullUbo_, &cd, sizeof(cd));
    rhi_->BindStorageBuffer(0, gg.bounds);
    rhi_->BindStorageBuffer(1, gg.commands);
    rhi_->BindStorageBuffer(2, gg.ids);
    rhi_->BindStorageBuffer(4, gg.table);
    rhi_->BindStorageBuffer(5, gg.state);
    rhi_->BindUniformBuffer(3, gpuCullUbo_);
    rhi_->BindTexture(0, useOcc ? gg.occTex : white_);
    rhi_->Dispatch(gpuCull_, (uint32_t)((items.size() + 63) / 64));
    rhi_->ComputeBarrier();
    // the counts of the run (objects kept, triangles) read back without waiting: they arrive a frame or two late
    for (uint32_t& slot : gg.reads) if (!slot) slot = rhi_->CreateBufferReadback();
    std::vector<uint32_t> got;
    for (uint32_t k = 0; k < 3; ++k) {
      if (!rhi_->FetchBufferReadback(gg.reads[k], got) || got.size() < gg.runs.size() * 5) continue;
      uint64_t objs = 0, tris = 0;
      for (size_t r = 0; r < gg.runs.size(); ++r) { objs += got[r * 5 + 1]; tris += (uint64_t)got[r * 5] / 3 * got[r * 5 + 1]; }
      gg.shownObjects = objs;
      gg.shownTriangles = tris;
    }
    if (rhi_->StartBufferReadback(gg.reads[gg.readNext % 3], gg.commands, gg.runs.size() * 20)) ++gg.readNext;
  }
  stats_.gpuCull = gpuMode;
  gPhases.Mark("culling, runs");
  // GFX-15: the object constants (placement, material, probe) are made again only when something they come from changed; the buffer keeps them
  const bool objSkip = gpuMode && gg.objKey == objectsHash_ && objectsHash_ != 0;
  objectsHash_ = gpuMode ? gg.objKey : 0;
  std::vector<ObjectData> objects(objSkip ? 0 : items.size());
  std::vector<float> matBlock(4, 0.f); // graph materials' parameters (storage buffer 12): per object [time, parameters...] in vec4 slots
  static const auto matClock0 = std::chrono::steady_clock::now();
  const float matTime = std::chrono::duration<float>(std::chrono::steady_clock::now() - matClock0).count();
  for (size_t k = 0; k < items.size() && !objSkip; ++k) {
    if (!drawable[k]) continue;
    const DrawItem3D& it = items[k];
    ObjectData& o = objects[k];
    if (graphOf(it.material)) {
      o.lightmap[2] = (float)(matBlock.size() / 4);
      matBlock.insert(matBlock.end(), {matTime, 0.f, 0.f, 0.f});
      matBlock.insert(matBlock.end(), it.material.graphParams.begin(), it.material.graphParams.end());
      matBlock.resize((matBlock.size() + 3) / 4 * 4, 0.f);
    }
    std::memcpy(o.model, glm::value_ptr(it.model), sizeof(o.model));
    const Material3D& m = it.material;
    o.baseColor[0] = m.baseColor.r; o.baseColor[1] = m.baseColor.g; o.baseColor[2] = m.baseColor.b; o.baseColor[3] = m.baseColor.a;
    o.params[0] = m.metallic; o.params[1] = m.roughness; o.params[2] = m.unlit ? 1.f : 0.f; o.params[3] = (float)m.alpha;
    o.emissive[0] = m.emissive.r; o.emissive[1] = m.emissive.g; o.emissive[2] = m.emissive.b; o.emissive[3] = m.normalScale;
    auto has = [](TextureHandle t) { return t.Valid() ? 1.f : 0.f; };
    o.maps[0] = has(m.baseMap); o.maps[1] = has(m.metalRoughMap); o.maps[2] = has(m.normalMap); o.maps[3] = has(m.occlusionMap);
    o.extra[0] = has(m.emissiveMap); o.extra[1] = m.occlusionStrength; o.extra[2] = m.alphaCutoff;
    o.lightmap[0] = usesLightmap.empty() ? 0.f : (float)usesLightmap[k];
    o.lightmap[1] = (float)std::max<int>(items[k].lod, lodOf[k]);
    o.lightmap[3] = glm::radians(m.anisotropyAngle); // (z: the graph parameter block, above)
    o.height[1] = it.sharp ? 1.f : 0.f; // GFX-5: never motion blurred
    o.height[0] = m.heightMap.Valid() ? std::max(m.heightScale, 0.f) : 0.f;
    o.kindA[0] = m.clearCoat; o.kindA[1] = m.clearCoatRoughness; o.kindA[2] = m.subsurface; o.kindA[3] = m.sheen;
    o.kindB[0] = m.sheenColor.r; o.kindB[1] = m.sheenColor.g; o.kindB[2] = m.sheenColor.b; o.kindB[3] = m.sheenRoughness;
    o.kindC[0] = m.subsurfaceColor.r; o.kindC[1] = m.subsurfaceColor.g; o.kindC[2] = m.subsurfaceColor.b; o.kindC[3] = m.anisotropy;
    glm::vec3 c = (worldLo[k] + worldHi[k]) * 0.5f; // GI Tier 0: the baked probe whose box holds the centre, else the sky
    for (int pi = 0; pi < bakedProbes_ && o.extra[3] == 0; ++pi)
      if (glm::all(glm::greaterThanEqual(c, probes_[pi].boxMin)) && glm::all(glm::lessThanEqual(c, probes_[pi].boxMax)))
        o.extra[3] = (float)(pi + 1);
  }
  if (!objects.empty()) rhi_->UpdateBuffer(objectBuffer_, objects.data(), objects.size() * sizeof(ObjectData));
  rhi_->BindStorageBuffer(0, objectBuffer_);
  if (matBlock.size() * sizeof(float) > matParamCapacity_) {
    rhi_->DestroyBuffer(matParamBuffer_);
    matParamCapacity_ = matBlock.size() * sizeof(float) * 2;
    matParamBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, matParamCapacity_, true);
  }
  rhi_->UpdateBuffer(matParamBuffer_, matBlock.data(), matBlock.size() * sizeof(float));
  rhi_->BindStorageBuffer(12, matParamBuffer_);
  auto drawIndirect = [&](PipelineHandle p, size_t r) { // GFX-15: run r of the camera pass, as many instances as the culling found
    const Mesh3D& mesh = *items[runs[r].item].mesh;
    const uint32_t lv = gg.runs[r].lod;
    rhi_->DrawIndexedIndirect(p, mesh.vertices, lv ? mesh.lods[lv - 1].indices : mesh.indices, gg.ids, gg.commands, (uint32_t)r);
    ++draws_;
  };
  auto drawRun = [&](PipelineHandle p, const Run& r) {
    const Mesh3D& mesh = *items[r.item].mesh;
    const uint8_t lv = lodOf[r.item];
    if (lv > 0) rhi_->DrawIndexedInstanced(p, mesh.vertices, mesh.lods[lv - 1].indices, mesh.lods[lv - 1].indexCount, r.count, r.first, instanceIds_);
    else rhi_->DrawIndexedInstanced(p, mesh.vertices, mesh.indices, mesh.indexCount, r.count, r.first, instanceIds_);
    ++draws_;
  };
  // TAA: each item's placement on the previous frame (found by mesh and occurrence: the same object keeps its place in
  // the list from frame to frame), for the motion vectors; this frame's placements are kept for the next one.
  std::vector<glm::mat4> prevModels;
  std::unordered_map<uint64_t, glm::mat4> nextModels;
  bool prevSkip = false; // GFX-15: nothing moved for two frames: last frame's placements are this frame's, in the buffer and in the map already
  if (temporal && velocityOn) {
    prevSkip = gpuMode && gpuModelsSame && gg.prevIsCurrent;
    if (!prevSkip) {
    prevModels.resize(std::max<size_t>(items.size(), 1), glm::mat4(1.f));
    std::unordered_map<const Mesh3D*, uint32_t> seen;
    for (size_t i = 0; i < items.size(); ++i) {
      const uint64_t nth = items[i].key ? items[i].key : (uint64_t)seen[items[i].mesh]++;
      const uint64_t key = ((uint64_t)(uintptr_t)items[i].mesh * 1099511628211ull) ^ (nth * 0x9E3779B97F4A7C15ull);
      auto it = temporal->prevModels.find(key);
      prevModels[i] = it != temporal->prevModels.end() ? it->second : items[i].model;
      nextModels[key] = items[i].model;
    }
    if (prevModels.size() * sizeof(glm::mat4) > prevModelCapacity_) {
      rhi_->DestroyBuffer(prevModelBuffer_);
      prevModelCapacity_ = prevModels.size() * sizeof(glm::mat4) * 2;
      prevModelBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, prevModelCapacity_, true);
    }
    rhi_->UpdateBuffer(prevModelBuffer_, prevModels.data(), prevModels.size() * sizeof(glm::mat4));
    if (gpuMode) gg.prevIsCurrent = gpuModelsSame;
    }
    TemporalData td{};
    std::memcpy(td.curVP, glm::value_ptr(vp0), sizeof(td.curVP));
    std::memcpy(td.prevVP, glm::value_ptr(temporal->valid ? temporal->prevVP : vp0), sizeof(td.prevVP));
    std::memcpy(td.jitVP, glm::value_ptr(vp), sizeof(td.jitVP));
    const glm::mat4 inv0 = glm::inverse(vp0);
    std::memcpy(td.invCurVP, glm::value_ptr(inv0), sizeof(td.invCurVP));
    td.taa[2] = std::clamp(q.taaFeedback, 0.f, 0.98f);
    td.taa[3] = temporal->valid ? 1.f : 0.f;
    td.taa2[0] = std::clamp(q.taaSharpen, 0.f, 1.f);
    td.motion[0] = blurOn ? std::clamp(light.post.motionBlur / 360.f, 0.f, 1.f) : 0.f;
    td.motion[1] = (float)q.motionBlurSamples;
    td.motion[2] = 32.f * (float)outH / 1080.f; // the longest half blur, pixels
    td.size[0] = (float)w;
    td.size[1] = (float)h;
    td.size[2] = (float)outW;
    td.size[3] = (float)outH;
    td.up[0] = jitter.x;
    td.up[1] = jitter.y;
    td.up[2] = upOn ? 1.f : 0.f;
    const glm::mat4 reproj = glm::mat4(glm::dmat4(temporal->valid ? temporal->prevVP : vp0) * glm::inverse(glm::dmat4(vp)));
    std::memcpy(td.reproj, glm::value_ptr(reproj), sizeof(td.reproj));
    rhi_->UpdateBuffer(temporalUbo_, &td, sizeof(td));
  }
  const float aniso = std::min((float)std::max(q.anisotropy, 1), rhi_->MaxAnisotropy());
  auto bindGraphTex = [&](const Material3D& m) { // a graph's texture parameters: units 12 and up
    for (uint32_t i = 0; i < 8; ++i) rhi_->BindTexture(12 + i, m.graphTex[i].Valid() ? m.graphTex[i] : white_);
  };
  auto bindMaps = [&](const Material3D& m) {
    if (m.heightMap.Valid()) rhi_->SetTextureAnisotropy(m.heightMap, aniso);
    rhi_->BindTexture(20, m.heightMap.Valid() ? m.heightMap : white_); // GFX-6
    if (graphOf(m)) { bindGraphTex(m); return; }
    const TextureHandle maps[5] = {m.baseMap, m.metalRoughMap, m.normalMap, m.occlusionMap, m.emissiveMap};
    for (uint32_t slot = 0; slot < 5; ++slot) {
      if (maps[slot].Valid()) rhi_->SetTextureAnisotropy(maps[slot], aniso); // 3-5b
      rhi_->BindTexture(slot, maps[slot].Valid() ? maps[slot] : white_);
    }
  };

  rhi_->BindUniformBuffer(1, frameUbo_);
  rhi_->BindUniformBuffer(3, lightsUbo_);
  { // the sky probe follows the sky (GI Tier 0)
    uint64_t key = 1469598103934665603ull;
    for (const float* v : {f.zenith, f.horizon, f.ground})
      for (int k = 0; k < 3; ++k) { uint32_t bits; std::memcpy(&bits, &v[k], 4); key = (key ^ bits) * 1099511628211ull; }
    const bool atmosphere = f.sun[1] > 0.5f; // GFX-1: the glow round the sun is part of the probe too
    if (atmosphere)
      for (const float* v : {f.toLight, f.light})
        for (int k = 0; k < 3; ++k) { uint32_t bits; std::memcpy(&bits, &v[k], 4); key = (key ^ bits) * 1099511628211ull; }
    if (key != skyKey_) {
      if (!atmosphere || skyBakeWait_ <= 0) { // a day running: the probe follows the sun every `skyBakeInterval` frames (high: every frame, about 2 ms)
        skyKey_ = key;
        skyBakeWait_ = atmosphere ? std::max(q.skyBakeInterval - 1, 0) : 0;
        BakeSky();
      } else --skyBakeWait_;
    }
  }
  rhi_->BindUniformBuffer(5, probesUbo_);
  rhi_->BindTexture(6, envArray_);
  rhi_->BindStorageBuffer(1, volumeBuffer_);
  rhi_->BindStorageBuffer(7, visBuffer_.Valid() ? visBuffer_ : volumeBuffer_);
  rhi_->BindStorageBuffer(2, lightBuffer_);
  rhi_->BindStorageBuffer(3, clusterBuffer_);
  rhi_->BindTexture(7, lightmapTex_.Valid() ? lightmapTex_ : white_);
  bool shadowSame = false;
  if (f.shadow[0] > 0.5f && q.shadowCache) { // the same cascades and casters as the last picture: the shadow map still holds them
    uint64_t key = 1469598103934665603ull;
    auto fold = [&](const void* p, size_t n) { for (size_t b = 0; b < n; ++b) key = (key ^ ((const uint8_t*)p)[b]) * 1099511628211ull; };
    fold(cascadeVP_, sizeof(glm::mat4) * cascades);
    const uint64_t keyCascades = key;
    fold(&q.shadowMapSize, sizeof(q.shadowMapSize));
    fold(&skinSerial_, sizeof(skinSerial_));
    if (gpuShadow) { // the casters are picked on the GPU: the key is what the picking depends on
      fold(&gg.layoutHash, sizeof(gg.layoutHash));
      fold(&gg.dataHash, sizeof(gg.dataHash));
      fold(&gpuMinY, sizeof(gpuMinY));
      fold(&gpuSweep, sizeof(gpuSweep));
      fold(gpuCamPlanes, sizeof(gpuCamPlanes));
      fold(&light.toLight, sizeof(light.toLight));
      for (const GpuShadowCull::Run& r : gpuShadowCull_->Runs()) fold(&items[r.item].mesh->contentHash, sizeof(items[r.item].mesh->contentHash));
    }
    for (int c = 0; c < cascades; ++c)
      for (const Run& r : shadowRuns[c]) {
        fold(&r.count, sizeof(r.count));
        for (uint32_t k = 0; k < r.count; ++k) { // every object of an instanced run (the run's first item alone would miss the others moving)
          const DrawItem3D& it = items[(size_t)indexStream[r.first + k]];
          fold(&it.mesh, sizeof(it.mesh));
          fold(&it.mesh->contentHash, sizeof(it.mesh->contentHash));
          fold(&it.model, sizeof(it.model));
          fold(&lodOf[(size_t)indexStream[r.first + k]], sizeof(uint8_t));
          fold(&it.material.alpha, sizeof(it.material.alpha));
          fold(&it.material.baseMap.id, sizeof(it.material.baseMap.id));
        }
      }
    if (std::getenv("BDG_SHADOW_PROFILE")) {
      static uint64_t lastCascades = 0;
      LogInfo("shadow: key {} (cascades {}, same cascades {}), same {}", key, keyCascades, keyCascades == lastCascades, key == shadowKey_);
      lastCascades = keyCascades;
    }
    shadowSame = shadowRT_.Valid() && key == shadowKey_;
    shadowKey_ = key;
  } else shadowKey_ = 0;
  if (f.shadow[0] > 0.5f && !shadowSame) { // shadow map: every opaque and masked item, depth only
    if (!shadowRT_.Valid() || shadowSize_ != q.shadowMapSize || shadowTiles_ != cascades) { // one tile per cascade
      rhi_->DestroyRenderTarget(shadowRT_);
      shadowRT_ = rhi_->CreateDepthTarget(q.shadowMapSize * cascades, q.shadowMapSize);
      shadowSize_ = q.shadowMapSize;
      shadowTiles_ = cascades;
      shadowTilesOK_ = false;
    }
    const bool partial = shadowTilesOK_ && (tileReuse[0] || tileReuse[1] || tileReuse[2] || tileReuse[3]);
    if (partial) rhi_->BeginRenderTargetKeep(shadowRT_);
    else rhi_->BeginRenderTarget(shadowRT_, {0, 0, 0, 0});
    for (int c = 0; c < cascades; ++c) {
      if (tileReuse[c]) continue;
      if (partial) rhi_->ClearDepthRect(c * q.shadowMapSize, 0, q.shadowMapSize, q.shadowMapSize);
      rhi_->SetViewport(c * q.shadowMapSize, 0, q.shadowMapSize, q.shadowMapSize);
      rhi_->UpdateBuffer(shadowPassUbo_, glm::value_ptr(cascadeVP_[c]), sizeof(float) * 16);
      rhi_->BindUniformBuffer(2, shadowPassUbo_);
      if (gpuShadow) {
        const std::vector<GpuShadowCull::Run>& gr = gpuShadowCull_->Runs();
        for (size_t r = 0; r < gr.size(); ++r) {
          const Mesh3D& mesh = *items[gr[r].item].mesh;
          const Material3D& m = items[gr[r].item].material;
          rhi_->BindTexture(0, m.baseMap.Valid() ? m.baseMap : white_);
          rhi_->DrawIndexedIndirect(shadowPipe_, mesh.vertices, mesh.indices, gpuShadowCull_->Ids(c), gpuShadowCull_->Commands(c), (uint32_t)r);
          ++draws_;
        }
      } else
      for (const Run& r : shadowRuns[c]) { // alike casters in one draw too
        const Material3D& m = items[r.item].material;
        if (const GraphPipes* g = graphOf(m); g && (m.alpha == Material3D::Alpha::Mask || !g->vertexFn.empty())) { bindGraphTex(m); drawRun(g->shadow, r); }
        else { rhi_->BindTexture(0, m.baseMap.Valid() ? m.baseMap : white_); drawRun(shadowPipe_, r); }
        stats_.shadowCasters += r.count;
      }
    }
    rhi_->EndRenderTarget();
    shadowTilesOK_ = true;
  } else if (!(f.shadow[0] > 0.5f)) shadowTilesOK_ = false;
  gPhases.Mark("object data, shadow pass");
  uint32_t localCasters = 0;
  if (!tileVP.empty()) { // point / spot shadow atlas (3-4b)
    const int32_t aw = localCols * localTile, ah = localRows * localTile;
    if (!localShadowRT_.Valid() || localShadowW_ != aw || localShadowH_ != ah) {
      rhi_->DestroyRenderTarget(localShadowRT_);
      localShadowRT_ = rhi_->CreateDepthTarget(aw, ah);
      localShadowW_ = aw;
      localShadowH_ = ah;
    }
    rhi_->BeginRenderTarget(localShadowRT_, {0, 0, 0, 0});
    for (size_t t = 0; t < tileVP.size(); ++t) {
      rhi_->SetViewport((int32_t)(t % localCols) * localTile, (int32_t)(t / localCols) * localTile, localTile, localTile);
      rhi_->UpdateBuffer(shadowPassUbo_, glm::value_ptr(tileVP[t]), sizeof(float) * 16);
      rhi_->BindUniformBuffer(2, shadowPassUbo_);
      for (const Run& r : localRuns[t]) {
        const Material3D& m = items[r.item].material;
        if (const GraphPipes* g = graphOf(m); g && (m.alpha == Material3D::Alpha::Mask || !g->vertexFn.empty())) { bindGraphTex(m); drawRun(g->shadow, r); }
        else { rhi_->BindTexture(0, m.baseMap.Valid() ? m.baseMap : white_); drawRun(shadowPipe_, r); }
        localCasters += r.count;
      }
    }
    rhi_->EndRenderTarget();
  }
  {
    const size_t bytes = std::max<size_t>(tileVP.size(), 1) * sizeof(glm::mat4);
    if (bytes > localShadowCapacity_) {
      rhi_->DestroyBuffer(localShadowBuffer_);
      localShadowCapacity_ = bytes * 2;
      localShadowBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, localShadowCapacity_, true);
    }
    if (!tileVP.empty()) rhi_->UpdateBuffer(localShadowBuffer_, tileVP.data(), bytes);
    rhi_->BindStorageBuffer(4, localShadowBuffer_);
  }
  if (timing && (f.shadow[0] > 0.5f || !tileVP.empty())) Mark(timer, "shadow");
  rhi_->BindTexture(5, rhi_->RenderTargetDepth(f.shadow[0] > 0.5f ? shadowRT_ : noShadowRT_));
  rhi_->BindTexture(9, rhi_->RenderTargetDepth(!tileVP.empty() ? localShadowRT_ : noShadowRT_));
  const size_t graphCount = stats_.graphMaterials, graphWaiting = stats_.graphPending; // counted above
  stats_ = RenderStats{w, h, std::clamp(q.msaa, 1, 8), f.shadow[0] > 0.5f ? q.shadowMapSize : 0, locals, stats_.shadowCasters, 0, 0,
                       q.toneMap, q.fxaa, q.bloom, view, stats_.passes};
  stats_.graphMaterials = graphCount;
  stats_.graphPending = graphWaiting;
  stats_.gpuCull = gpuMode;
  stats_.gpuCullLag = gpuMode ? 2 : 0;
  stats_.occluded = occludedCount;
  stats_.trianglesSaved = trianglesSaved;
  std::memcpy(stats_.lodCounts, lodCounts, sizeof(lodCounts));
  stats_.shafts = shaftsOn; // light shafts (E-7)
  stats_.sunU = sunU;
  stats_.sunV = sunV;
  stats_.cascades = f.shadow[0] > 0.5f ? cascades : 0;
  stats_.clustered = clustered;
  stats_.anisotropy = (int)aniso;
  stats_.blobs = blobCount;
  stats_.shadowCasters += localCasters;
  stats_.localShadows = localShadowed;
  stats_.localShadowTiles = (int)tileVP.size();
  stats_.localShadowTile = localTile;
  stats_.localShadowSkipped = localSkipped;
  stats_.clusterRefs = clusterRefs;
  stats_.clusterMax = clusterMax;
  stats_.clustersUsed = clustersUsed;
  gPhases.Mark("local shadows");
  bool outline = extras && !extras->outlined.empty();
  if (outline) { // selection mask first (its own target, no depth: the outline shows through other objects)
    if (!maskRT_.Valid() || maskW_ != w || maskH_ != h) {
      rhi_->DestroyRenderTarget(maskRT_);
      maskRT_ = rhi_->CreateRenderTarget(w, h, 1);
      maskW_ = w;
      maskH_ = h;
    }
    rhi_->BeginRenderTarget(maskRT_, {0, 0, 0, 0});
    for (const Run& r : maskRuns) drawRun(mask_, r);
    rhi_->EndRenderTarget();
  }
  const int samples = std::clamp(q.msaa, 1, 8);
  if (!hdrRT_.Valid() || hdrW_ != w || hdrH_ != h || hdrSamples_ != samples) {
    rhi_->DestroyRenderTarget(hdrRT_);
    rhi_->DestroyRenderTarget(ldrRT_);
    hdrRT_ = rhi_->CreateRenderTargetEx(w, h, samples, true, true);
    ldrRT_ = rhi_->CreateRenderTargetEx(w, h, 1, false, false);
    hdrW_ = w;
    hdrH_ = h;
    hdrSamples_ = samples;
  }
  geoDrawn_ = false;
  // Water (GFX-2): the full look on the Medium tier and up in a camera's lit picture, a flat tinted sheet otherwise.
  const bool waterDraw = !light.waters.empty() && view == DebugView::Lit;
  const bool waterFull = waterDraw && q.water && q.lighting == LightingMode::Pixel && !(extras && extras->linearOutput);
  if (waterFull || blurOn || contactOn || ssaoOn || dofOn || shaftsOn || ssrOn || rtOn || rtGiOn || rtShadowOn || decalOn || volFogOn || (extras && extras->needDepth)) { // SSAO (3-5b): normals and depth of the opaque objects, occlusion at half size, blurred twice
    const int aw = std::max(w / 2, 1), ah = std::max(h / 2, 1);
    if (!geoRT_.Valid() || geoW_ != w || geoH_ != h) {
      for (RenderTargetHandle t : {geoRT_, aoRT_[0], aoRT_[1]}) rhi_->DestroyRenderTarget(t);
      geoRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, true);
      aoRT_[0] = rhi_->CreateRenderTargetEx(aw, ah, 1, false, false);
      aoRT_[1] = rhi_->CreateRenderTargetEx(aw, ah, 1, false, false);
      geoW_ = w;
      geoH_ = h;
    }
    rhi_->BeginRenderTarget(geoRT_, {0, 0, 0, 65000.f});
    for (size_t r = 0; r < opaqueRuns; ++r) {
      const Material3D& m = items[runs[r].item].material;
      if (const GraphPipes* g = graphOf(m); g && (m.alpha == Material3D::Alpha::Mask || !g->vertexFn.empty())) { bindGraphTex(m); drawRun(m.doubleSided ? g->prepassTwo : g->prepass, runs[r]); continue; }
      rhi_->BindTexture(0, m.baseMap.Valid() ? m.baseMap : white_);
      if (gpuMode) drawIndirect(m.doubleSided ? prepassTwo_ : prepass_, r);
      else drawRun(m.doubleSided ? prepassTwo_ : prepass_, runs[r]);
    }
    rhi_->EndRenderTarget();
    ++draws_;
    geoDrawn_ = true;
    if (occ && occReduce_.Valid()) { // shrink the depth to the farthest-per-cell picture and start reading it back (it arrives a frame or two later)
      const int32_t ow = 128, oh = std::max(1, (int32_t)std::lround(128.0 * h / std::max(w, 1)));
      if (!occ->rt.Valid() || occ->w != ow || occ->h != oh) {
        rhi_->DestroyRenderTarget(occ->rt);
        occ->rt = rhi_->CreateRenderTargetEx(ow, oh, 1, true, false);
        occ->w = ow;
        occ->h = oh;
        for (uint32_t& slot : occ->slots) if (!slot) slot = rhi_->CreateReadback();
        for (auto& pd : occ->pend) pd.used = false;
        occ->depthFrame = 0;
      }
      int free = -1;
      for (int k = 0; k < 3; ++k) if (!occ->pend[k].used) { free = k; break; }
      if (free >= 0) {
        SsaoData od{{(float)ow, (float)oh, 0, 0}, {0, 0, 0, 0}};
        rhi_->UpdateBuffer(ssaoUbo_, &od, sizeof(od));
        rhi_->BindUniformBuffer(8, ssaoUbo_);
        rhi_->BeginRenderTarget(occ->rt, {0, 0, 0, 1});
        rhi_->BindTexture(0, rhi_->RenderTargetColor(geoRT_));
        rhi_->Draw(occReduce_, fullscreen_, 3);
        rhi_->EndRenderTarget();
        if (rhi_->StartReadback(occ->slots[free], occ->rt)) {
          auto& pd = occ->pend[free];
          pd.used = true;
          pd.vp = vp;
          pd.pos = cam.position;
          pd.fwd = glm::normalize(cam.target - cam.position);
          pd.frame = occ->frame;
        }
      }
    }
  }
  gPhases.Mark("geo prepass");
  if (bg.draw && f.cloud[3] > 0.5f && view != DebugView::Wireframe) { // the clouds, at half size
    const int cw = std::max(w / 2, 1), ch = std::max(h / 2, 1);
    if (!cloudRT_.Valid() || cloudW_ != cw || cloudH_ != ch) {
      rhi_->DestroyRenderTarget(cloudRT_);
      cloudRT_ = rhi_->CreateRenderTargetEx(cw, ch, 1, true, false);
      cloudW_ = cw;
      cloudH_ = ch;
    }
    rhi_->BeginRenderTarget(cloudRT_, {0, 0, 0, 1});
    rhi_->Draw(clouds_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    ++draws_;
    if (timing) Mark(timer, "clouds");
  }
  gPhases.Mark("clouds");
  if (ssaoOn) {
    SsaoData sd{{q.ssaoRadius, q.ssaoIntensity, 0, 0}, {0, 0, 0, 0}};
    rhi_->UpdateBuffer(ssaoUbo_, &sd, sizeof(sd));
    rhi_->BindUniformBuffer(8, ssaoUbo_);
    rhi_->BeginRenderTarget(aoRT_[0], {1, 1, 1, 1});
    rhi_->BindTexture(0, rhi_->RenderTargetColor(geoRT_));
    rhi_->Draw(ssao_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    for (int pass = 0; pass < 2; ++pass) {
      SsaoData bd{{q.ssaoRadius, q.ssaoIntensity, 0, 0}, {pass == 0 ? 1.f : 0.f, pass == 0 ? 0.f : 1.f, 0, 0}};
      rhi_->UpdateBuffer(ssaoUbo_, &bd, sizeof(bd));
      rhi_->BeginRenderTarget(aoRT_[1 - pass], {1, 1, 1, 1});
      rhi_->BindTexture(0, rhi_->RenderTargetColor(aoRT_[pass]));
      rhi_->BindTexture(1, rhi_->RenderTargetColor(geoRT_));
      rhi_->Draw(aoBlur_, fullscreen_, 3);
      rhi_->EndRenderTarget();
    }
    draws_ += 4;
    if (timing) Mark(timer, "ssao");
  }
  gPhases.Mark("local shadows, fog, geo, ssao");
  gPhases.Mark("ssao");
  // GFX-10 (reflections) and GFX-11 (fine indirect light): rays from the CPU source into a half-size image, accumulated over frames with the surface's own motion,
  // blurred where depth and normal agree; the scene shader reads them at texture unit 21 (reflections) and 22 (indirect light; 20 is the height map)
#ifndef __EMSCRIPTEN__
  int traced = -1; // the traced scene is brought up to date once a frame, however many effects use it
  auto traceScene = [&] {
    if (traced < 0) {
      std::vector<rt::RtInstance> scene;
      rt::RtInstances(itemsIn, scene);
      rt::RtShading(itemsIn, scene, [this](TextureHandle t) { return GITextureMean(t); });
      traced = vk_->SetScene(scene, 4.0) ? 1 : 0; // new meshes a few milliseconds at a time
    }
    return traced == 1;
  };
#endif
  auto rtStage = [&](bool gi) {
    RtState& rs = (gi ? rtGi_ : rtRefl_)[rt.id];
    const auto rtStart = std::chrono::steady_clock::now();
    const int hw = std::max(w / 2, 1), hh = std::max(h / 2, 1);
    const glm::vec3 fwdNow = glm::normalize(cam.target - cam.position);
    const bool gpu = gi ? !q.rtGiCpu : !q.rtReflectCpu;
    if (rs.w != hw || rs.h != hh || !rs.rays.Valid()) {
      rhi_->DestroyTexture(rs.rays);
#ifndef __EMSCRIPTEN__
      if (rs.sharedId) {
        rt::SharedImage old{rs.shared, rs.w, rs.h, rs.sharedId};
        vk_->DestroyImage(old);
        rs.shared = {};
        rs.sharedId = 0;
      }
#endif
      for (RenderTargetHandle t : {rs.acc[0], rs.acc[1], rs.blur}) rhi_->DestroyRenderTarget(t);
      rtDenoise_.Destroy(rs.denoise);
      const std::vector<float> zero((size_t)hw * hh * 4, 0.f);
      TextureDesc td;
      td.w = hw;
      td.h = hh;
      td.format = TextureFormat::RGBA16F; // (CreateTexture2D makes 8-bit textures of every format but R8 and SRGBA8)
      td.nearest = true;
      rs.rays = rhi_->CreateTexture(td, zero.data());
      for (RenderTargetHandle* t : {&rs.acc[0], &rs.acc[1], &rs.blur}) *t = rhi_->CreateRenderTargetEx(hw, hh, 1, true, false);
      rs.w = hw;
      rs.h = hh;
      rs.valid = false;
    }
    if (glm::distance(rs.prevPos, cam.position) > 2.f || glm::dot(rs.prevFwd, fwdNow) < 0.85f) rs.valid = false; // a camera cut starts again
    if (!rtReflect_) rtReflect_ = std::make_shared<RtReflect>();
    DynamicGI* world = q.dynamicGI && dynGI_ && dynGI_->Triangles() > 0 ? dynGI_.get() : nullptr;
    const glm::mat4 invVP = glm::inverse(vp0);
    if (!gi) stats_.rtReflectGpu = false;
#ifndef __EMSCRIPTEN__
    if (gpu) {
      if (!rs.sharedId) {
        const rt::SharedImage made = vk_->CreateImage(hw, hh);
        rs.shared = made.texture;
        rs.sharedId = made.id;
      }
      rt::RtReflectFrame rf;
      rf.invViewProj = invVP;
      rf.camPos = cam.position;
      rf.toSun = glm::length(light.toLight) > 1e-6f ? glm::normalize(light.toLight) : glm::vec3(0, 1, 0);
      rf.sunColor = {light.color.r, light.color.g, light.color.b};
      rf.sunIntensity = light.intensity;
      rf.sunShadows = light.shadows;
      rf.sky = {light.sky.r, light.sky.g, light.sky.b};
      rf.ground = {light.ground.r, light.ground.g, light.ground.b};
      rf.mirrorBelow = RtReflect::kMirrorBelow;
      rf.offAbove = RtReflect::kOffAbove;
      for (const LocalLight3D& l : light.locals) {
        if (l.intensity <= 0 || rf.lights.size() >= 64) continue; // the first 64 reach a hit
        rt::RtLight g;
        g.positionRange = glm::vec4(l.position, std::max(l.range, 1e-3f));
        g.colorIntensity = {l.color.r, l.color.g, l.color.b, l.intensity};
        if (l.spot) {
          g.directionSpot = glm::vec4(glm::normalize(l.direction), 1.f);
          g.cone = {std::cos(glm::radians(std::max(l.outerAngle, 0.1f) * 0.5f)),
                    std::cos(glm::radians(std::clamp(l.innerAngle, 0.f, l.outerAngle - 0.01f) * 0.5f)), 0.f, 0.f};
        }
        rf.lights.push_back(g);
      }
      if (world && world->Probes() > 0 && world->Seeded()) {
        const ProbeVolume3D& v = world->Volume();
        rf.probeSH = &world->SH();
        rf.probeVisibility = &world->Visibility();
        rf.boxMin = v.boxMin;
        rf.boxMax = v.boxMax;
        rf.probeCount = v.count;
        rf.probeIntensity = v.intensity;
        rf.probeVersion = world->Version();
      }
      rf.frame = rs.frame;
      if (gi) {
        rf.pass = rt::RtReflectFrame::Pass::IndirectLight;
        rf.giRange = q.rtGiRef ? 1e9f : q.rtGiRange > 0.f ? q.rtGiRange : RtReflect::kGiRange;
      }
      rf.skyDrawn = light.background.draw;
      const SkyBackground3D& bg = light.background;
      rf.zenith = glm::vec3(bg.zenith.r, bg.zenith.g, bg.zenith.b) * bg.intensity;
      rf.horizon = glm::vec3(bg.horizon.r, bg.horizon.g, bg.horizon.b) * bg.intensity;
      rf.skyGround = glm::vec3(bg.ground.r, bg.ground.g, bg.ground.b) * bg.intensity;
      if (rs.sharedId && traceScene()) {
        const bool traced_ = vk_->Reflect({rs.shared, hw, hh, rs.sharedId}, rf);
        if (!gi) stats_.rtReflectGpu = traced_;
        else stats_.rtGiGpu = traced_;
      }
      stats_.rtReflectMs = vk_->Stats().reflectMs;
      stats_.rtPending = vk_->Stats().pending;
      const double step = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rtStart).count();
      if (stats_.rtPending) ++rs.buildFrames, rs.buildWorst = std::max(rs.buildWorst, step);
      else if (rs.buildFrames) {
        LogInfo("ray traced scene built over {} frames, longest step {:.0f} ms", rs.buildFrames + 1, std::max(rs.buildWorst, step));
        rs.buildFrames = 0;
        rs.buildWorst = 0;
      }
    } else
#endif
    {
      if (!world) { // no GI grid tracing the scene: a scene of its own, checked every few frames
        if (rs.sceneAge++ % 10 == 0 && !(rtOn && !gpu && gi)) rtReflect_->Own().SetScene(itemsIn, [this](TextureHandle t) { return GITextureMean(t); });
        world = &rtReflect_->Own();
      }
      RtReflect::Camera rc;
      rc.pos = cam.position;
      rc.invViewProj = invVP;
      RtReflect::Rows rows;
      if (gi) rtReflect_->TraceGi(*world, light, rc, hw, hh, rs.frame, q.rtGiCpu * 1000, rows);
      else rtReflect_->Trace(*world, light, rc, hw, hh, rs.frame, hw * hh, rows); // every texel: the denoiser counts each as a new sample
      if (gi && std::getenv("BDG_RTGI_LOG") && rs.frame % 30 == 0) { // debugging: what the rays bring back
        double sum = 0;
        int n = 0, none = 0;
        for (size_t k = 0; k + 3 < rows.rgba.size(); k += 4) {
          if (rows.rgba[k + 3] > 0) { sum += rows.rgba[k] + rows.rgba[k + 1] + rows.rgba[k + 2]; ++n; } else ++none;
        }
        LogInfo("rtgi: frame {} world {} triangles, probes {} seeded {}; {} rays with a surface, mean rgb sum {:.3f}; {} without", rs.frame, world->Scene().Triangles(), world->Probes(), world->Seeded(), n, n ? sum / n : 0.0, none);
      }
      for (size_t k = 0; k < rows.y.size(); ++k) rhi_->UpdateTexture2D(rs.rays, 0, rows.y[k], hw, 1, TextureFormat::RGBA16F, &rows.rgba[k * (size_t)hw * 4]);
    }
    TextureHandle denoised{};
    const bool denoised_ = !gi || gpu; // the CPU's indirect light keeps its own stages below
    if (denoised_) // GFX-12: the shared denoiser (history of the surface point, clamped to the neighbourhood, then a-trous)
      denoised = rtDenoise_.Run(rs.denoise, gpu && rs.sharedId ? rs.shared : rs.rays, rhi_->RenderTargetColor(geoRT_), hw, hh,
                                {invVP, rs.valid ? rs.prevVP : vp0, cam.position, fwdNow, rs.prevPos, rs.prevFwd}, rs.valid, fullscreen_,
                                gi ? (q.rtGiRef ? RtDenoise::Settings{0.f, 1000.f, 0} : RtDenoise::Settings{0.03f, 2.f, 5}) : q.rtReflectRef ? RtDenoise::Settings{0.f, 1000.f, 0} : RtDenoise::Settings{});
    const int prev = rs.cur, next = 1 - rs.cur;
    if (!denoised_) {
      struct RtData { float invVP[16], prevVP[16], pos[4], fwd[4], p[4], qq[4]; } rd{};
      std::memcpy(rd.invVP, glm::value_ptr(invVP), sizeof(rd.invVP));
      std::memcpy(rd.prevVP, glm::value_ptr(rs.valid ? rs.prevVP : vp0), sizeof(rd.prevVP));
      Put(rd.pos, cam.position);
      Put(rd.fwd, fwdNow);
      rd.p[0] = (float)hw;
      rd.p[1] = (float)hh;
      rd.p[2] = gi ? 0.08f : 0.3f; // weight of a new sample against the history (the light is one noisy ray a frame: it averages longer)
      rd.p[3] = RtReflect::Stamp(rs.frame);
      rd.qq[0] = rs.valid ? 1.f : 0.f;
      rhi_->UpdateBuffer(rtUbo_, &rd, sizeof(rd));
      rhi_->BindUniformBuffer(8, rtUbo_);
      rhi_->BeginRenderTarget(rs.acc[next], {0, 0, 0, 0});
      rhi_->BindTexture(0, gpu && rs.sharedId ? rs.shared : rs.rays);
      rhi_->BindTexture(1, rhi_->RenderTargetColor(rs.acc[prev]));
      rhi_->BindTexture(2, rhi_->RenderTargetColor(geoRT_));
      rhi_->Draw(rtAccum_, fullscreen_, 3);
      rhi_->EndRenderTarget();
      rhi_->BeginRenderTarget(rs.blur, {0, 0, 0, 0});
      rhi_->BindTexture(0, rhi_->RenderTargetColor(rs.acc[next]));
      rhi_->BindTexture(2, rhi_->RenderTargetColor(geoRT_));
      rhi_->Draw(rtBlur_, fullscreen_, 3);
      rhi_->EndRenderTarget();
      { // a second pass, into the target the next frame writes its accumulation to
        rhi_->BeginRenderTarget(rs.acc[prev], {0, 0, 0, 0});
        rhi_->BindTexture(0, rhi_->RenderTargetColor(rs.blur));
        rhi_->BindTexture(2, rhi_->RenderTargetColor(geoRT_));
        rhi_->Draw(rtBlur_, fullscreen_, 3);
        rhi_->EndRenderTarget();
        denoised = rhi_->RenderTargetColor(rs.acc[prev]);
        ++draws_;
      }
      draws_ += 2;
    } else draws_ += 5;
    rs.cur = next;
    rs.prevVP = vp0;
    rs.prevPos = cam.position;
    rs.prevFwd = fwdNow;
    rs.valid = true;
    ++rs.frame;
    rhi_->BindTexture(gi ? 22 : 21, denoised);
    if (gi && gpu && rs.sharedId) rhi_->BindTexture(27, rtDenoise_.Info(rs.denoise)); // the depths it looked at, for the upsample
    if (!gi) {
      stats_.rtReflectCpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - rtStart).count();
      if (timing) Mark(timer, "rt reflections");
    } else if (timing) Mark(timer, "rt indirect");
  };
  stats_.rtReflect = rtOn && geoDrawn_;
  stats_.rtGi = rtGiOn && geoDrawn_;
  if (stats_.rtReflect) rtStage(false);
  if (stats_.rtGi) rtStage(true);
  stats_.rtShadow = false;
#ifndef __EMSCRIPTEN__
  if (rtShadowOn && geoDrawn_) { // GFX-13: a ray to the sun per pixel, denoised; the scene pass reads it at texture units 25 (with 26: the depth it looked at)
    const auto start = std::chrono::steady_clock::now();
    RtState& rs = rtShadows_[rt.id];
    const glm::vec3 fwdNow = glm::normalize(cam.target - cam.position);
    const int sw = w, sh = h; // a ray a pixel: a shadow's edge is as fine as the picture
    if (rs.w != sw || rs.h != sh || !rs.sharedId) {
      if (rs.sharedId) {
        rt::SharedImage old{rs.shared, rs.w, rs.h, rs.sharedId}, seen{rs.surface, rs.w, rs.h, rs.surfaceId};
        vk_->DestroyImage(old);
        vk_->DestroyImage(seen);
      }
      const rt::SharedImage made = vk_->CreateImage(sw, sh), seen = vk_->CreateImage(sw, sh);
      rs.shared = made.texture;
      rs.sharedId = made.id;
      rs.surface = seen.texture;
      rs.surfaceId = seen.id;
      rs.w = sw;
      rs.h = sh;
      rs.valid = false;
    }
    if (glm::distance(rs.prevPos, cam.position) > 2.f || glm::dot(rs.prevFwd, fwdNow) < 0.85f) rs.valid = false;
    rt::RtReflectFrame rf;
    rf.pass = rt::RtReflectFrame::Pass::SunShadows;
    rf.invViewProj = glm::inverse(vp0);
    rf.camPos = cam.position;
    rf.toSun = glm::normalize(light.toLight);
    rf.sunRadius = glm::radians(q.rtSunSize);
    rf.sunRays = (uint32_t)q.rtShadowSamples;
    rf.camFwd = fwdNow;
    rf.surface = {rs.surface, sw, sh, rs.surfaceId};
    rf.frame = rs.frame;
    if (rs.surfaceId) rhi_->CopyTexture(rhi_->RenderTargetColor(geoRT_), rs.surface, sw, sh);
    if (rs.sharedId && traceScene() && vk_->Reflect({rs.shared, sw, sh, rs.sharedId}, rf)) {
      const glm::mat4 invVP = rf.invViewProj;
      const TextureHandle lit = rtDenoise_.Run(rs.denoise, rs.shared, rhi_->RenderTargetColor(geoRT_), sw, sh,
                                               {invVP, rs.valid ? rs.prevVP : vp0, cam.position, fwdNow, rs.prevPos, rs.prevFwd}, rs.valid, fullscreen_,
                                               q.rtShadowFilter ? RtDenoise::Settings{0.03f, 1.f, 1, true} : RtDenoise::Settings{1.f, 1.f, 0});
      rhi_->BindTexture(25, lit);
      rhi_->BindTexture(26, rtDenoise_.Info(rs.denoise));
      stats_.rtShadow = true;
      draws_ += 5;
    }
    rs.prevVP = vp0;
    rs.prevPos = cam.position;
    rs.prevFwd = fwdNow;
    rs.valid = stats_.rtShadow;
    ++rs.frame;
    stats_.rtShadowCpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (timing) Mark(timer, "rt shadows");
  }
#endif
  stats_.decals = 0;
  if (decalOn && geoDrawn_) { // GFX-14
    if (timing) Mark(timer, "before decals");
    if (!decalAlbedo_.Valid() || decalW_ != w || decalH_ != h) {
      rhi_->DestroyRenderTarget(decalAlbedo_);
      rhi_->DestroyRenderTarget(decalNormal_);
      decalAlbedo_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      decalNormal_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      decalW_ = w;
      decalH_ = h;
    }
    std::vector<size_t> order(std::min<size_t>(light.decals.size(), (size_t)kMaxDecals));
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return light.decals[a].order < light.decals[b].order; });
    const size_t blocks = (order.size() + kDecalBlock - 1) / kDecalBlock;
    std::vector<float> data(blocks * kDecalBlock * 40, 0.f);
    for (size_t k = 0; k < order.size(); ++k) {
      const Decal3D& d = light.decals[order[k]];
      float* o = &data[k * 40];
      const glm::mat4 inv = glm::inverse(d.model);
      std::memcpy(o, glm::value_ptr(d.model), 64);
      std::memcpy(o + 16, glm::value_ptr(inv), 64);
      o[19] = d.roughness; // the inverse is affine: the w of its first two columns is free for the surface values (the shader reads xyz of the product)
      o[23] = d.metallic;
      o[32] = d.color.r, o[33] = d.color.g, o[34] = d.color.b, o[35] = d.color.a;
      o[36] = std::cos(glm::radians(std::clamp(d.fadeAngle, 1.f, 89.f)));
      o[37] = d.baseMap.Valid() ? 1.f : 0.f;
      o[38] = (d.normalMap.Valid() ? 1.f : 0.f) + (d.paintSurface ? 2.f : 0.f);
      o[39] = d.normalScale;
    }
    rhi_->UpdateBuffer(decalData_, data.data(), data.size() * sizeof(float));
    struct DecalFrame { float viewProj[16], invVP[16], pos[4], fwd[4]; } df{};
    std::memcpy(df.viewProj, glm::value_ptr(vp0), 64);
    std::memcpy(df.invVP, glm::value_ptr(glm::inverse(vp0)), 64);
    Put(df.pos, cam.position);
    Put(df.fwd, glm::normalize(cam.target - cam.position));
    rhi_->UpdateBuffer(decalFrame_, &df, sizeof(df));
    rhi_->BindUniformBuffer(8, decalFrame_);
    const size_t blockBytes = (size_t)kDecalBlock * 40 * sizeof(float);
    for (int pass = 0; pass < 2; ++pass) { // 0: albedo and coverage, 1: normals (only decals with a normal map)
      rhi_->BeginRenderTarget(pass == 0 ? decalAlbedo_ : decalNormal_, {0, 0, 0, 0});
      rhi_->BindTexture(2, rhi_->RenderTargetColor(geoRT_));
      size_t k = 0;
      while (k < order.size()) { // runs of decals with the same maps inside one uniform block
        const Decal3D& first = light.decals[order[k]];
        size_t e = k + 1;
        while (e < order.size() && e / kDecalBlock == k / kDecalBlock && light.decals[order[e]].baseMap.id == first.baseMap.id && light.decals[order[e]].normalMap.id == first.normalMap.id && light.decals[order[e]].paintSurface == first.paintSurface) ++e;
        if (pass == 0 || first.normalMap.Valid() || first.paintSurface) {
          rhi_->BindUniformBufferRange(9, decalData_, (k / kDecalBlock) * blockBytes, blockBytes);
          rhi_->BindTexture(0, first.baseMap.Valid() ? first.baseMap : white_);
          rhi_->BindTexture(1, first.normalMap.Valid() ? first.normalMap : white_);
          rhi_->Draw(pass == 0 ? decalA_ : decalN_, fullscreen_, (uint32_t)(36 * (e - k)), (uint32_t)(36 * k));
          ++draws_;
        }
        k = e;
      }
      rhi_->EndRenderTarget();
    }
    rhi_->BindTexture(23, rhi_->RenderTargetColor(decalAlbedo_));
    rhi_->BindTexture(24, rhi_->RenderTargetColor(decalNormal_));
    stats_.decals = (uint32_t)order.size();
    if (timing) Mark(timer, "decals");
  }
  rhi_->BindTexture(8, ssaoOn ? rhi_->RenderTargetColor(aoRT_[0]) : white_);
  if (ssrOn) { // SSR: this frame's depth / normals, the previous frame's picture
    rhi_->BindTexture(10, rhi_->RenderTargetColor(geoRT_));
    rhi_->BindTexture(11, rhi_->RenderTargetColor(taaOn ? temporal->hist[temporal->cur] : temporal->prevColor));
  } else {
    rhi_->BindTexture(10, contactOn ? rhi_->RenderTargetColor(geoRT_) : white_);
    rhi_->BindTexture(11, white_);
  }
  stats_.ssao = ssaoOn;
  Color linearClear = SrgbToLinear((uint8_t)std::lround(std::clamp(clear.r, 0.f, 1.f) * 255),
                                   (uint8_t)std::lround(std::clamp(clear.g, 0.f, 1.f) * 255),
                                   (uint8_t)std::lround(std::clamp(clear.b, 0.f, 1.f) * 255));
  if (view == DebugView::Wireframe || view == DebugView::Overdraw || view == DebugView::Motion) linearClear = {0, 0, 0, 1};
  rhi_->BeginRenderTarget(hdrRT_, linearClear);
  uint32_t sceneDraws = 0;
  for (size_t r = 0; r <= runs.size(); ++r) {
    if (r == opaqueRuns && bg.draw && view != DebugView::Wireframe) { // sky where no surface was drawn
      rhi_->BindTexture(0, f.cloud[3] > 0.5f && cloudRT_.Valid() ? rhi_->RenderTargetColor(cloudRT_) : white_);
      rhi_->Draw(sky_, fullscreen_, 3);
      ++draws_;
    }
    if (r == opaqueRuns && upOn) { // what has motion vectors and the sky: the rest is told from the difference (GFX-8)
      if (!opaqueRT_.Valid() || opaqueW_ != w || opaqueH_ != h) {
        rhi_->DestroyRenderTarget(opaqueRT_);
        opaqueRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
        opaqueW_ = w;
        opaqueH_ = h;
      }
      rhi_->EndRenderTarget();
      rhi_->BeginRenderTarget(opaqueRT_, {0, 0, 0, 1});
      rhi_->BindTexture(0, rhi_->RenderTargetColor(hdrRT_));
      rhi_->Draw(copy_, fullscreen_, 3);
      rhi_->EndRenderTarget();
      rhi_->BeginRenderTargetKeep(hdrRT_);
      ++draws_;
    }
    if (r == opaqueRuns && waterDraw) { // before blended surfaces
      if (timing) Mark(timer, "scene");
      DrawWater(light, cam.position, w, h, waterFull, ssrOn);
      if (timing) Mark(timer, "water");
    }
    if (r == runs.size()) break;
    const Material3D& m = items[runs[r].item].material;
    bindMaps(m);
    if (gpuMode && r < opaqueRuns) drawIndirect(pipeOf(m), r);
    else drawRun(pipeOf(m), runs[r]);
    ++sceneDraws;
    if (!(gpuMode && r < opaqueRuns)) triangles_ += (uint64_t)((lodOf[runs[r].item] ? items[runs[r].item].mesh->lods[lodOf[runs[r].item] - 1].indexCount : items[runs[r].item].mesh->indexCount) / 3) * runs[r].count;
  }
  stats_.sceneDraws = sceneDraws;
  stats_.objects = opaqueList.size() + blendList.size() + (gpuMode ? gg.shownObjects : 0); // (GPU culling: what the newest readback said)
  if (gpuMode) triangles_ += gg.shownTriangles;
  stats_.culled = culled;
  stats_.shadowCulled = shadowCulled;
  stats_.lightmapped = 0;
  for (size_t i : opaqueList) stats_.lightmapped += usesLightmap.empty() ? 0 : usesLightmap[i];
  if (extras && extras->transparent) extras->transparent(cam.View(), cam.Projection(aspect)); // particles (6-VFX)
  rhi_->EndRenderTarget(); // resolves MSAA
  if (timing) Mark(timer, "scene");
  if (temporal && velocityOn) { // motion vectors of what moved, over the scene's depth (the rest is found from depth)
    rhi_->BindStorageBuffer(0, objectBuffer_);
    rhi_->BindUniformBuffer(9, temporalUbo_);
    rhi_->BindStorageBuffer(6, prevModelBuffer_);
    rhi_->BeginRenderTarget(temporal->velocity, {0, 0, 0, 0});
    rhi_->CopyDepth(hdrRT_, temporal->velocity);
    std::unordered_map<const Mesh3D*, uint64_t> poses;
    if (gpuMode) { // GFX-15: every object the culling kept, when anything moved (nothing moved: nothing to draw, as in the CPU path)
      if (!gpuModelsSame)
        for (size_t r = 0; r < opaqueRuns; ++r) drawIndirect(velocity_, r);
    } else
    for (size_t r = 0; r < opaqueRuns; ++r) {
      // a skinned mesh whose pose changed since this view last drew it moves by its joints too (GFX-5)
      const Mesh3D* m = items[runs[r].item].mesh;
      bool posed = false;
      if (m->poseSerial) {
        auto it = temporal->poses.find(m);
        posed = m->prevVertices.Valid() && temporal->valid && it != temporal->poses.end() && it->second != m->poseSerial;
        poses[m] = m->poseSerial;
        if (posed) rhi_->BindStorageBuffer(14, m->prevVertices);
      }
      // the stretches of the run that moved (a sharp thing is drawn still too: its flag keeps the blur off it)
      auto moved = [&](uint32_t k) {
        const size_t item = (size_t)indexStream[runs[r].first + k];
        return posed || items[item].sharp || prevModels[item] != items[item].model;
      };
      for (uint32_t a = 0; a < runs[r].count;) {
        if (!moved(a)) { ++a; continue; }
        uint32_t b = a + 1;
        while (b < runs[r].count && moved(b)) ++b;
        drawRun(posed ? velocitySkin_ : velocity_, {runs[r].first + a, b - a, runs[r].item});
        a = b;
      }
    }
    temporal->poses = std::move(poses);
    rhi_->EndRenderTarget();
    if (timing) Mark(timer, "velocity");
  }

  // Bloom: blur the bright parts over a chain of half-size targets.
  TextureHandle hdr = rhi_->RenderTargetColor(hdrRT_);
  stats_.taa = taaOn;
  stats_.taaHistory = temporal && temporal->valid;
  stats_.jitterX = jitter.x;
  stats_.jitterY = jitter.y;
  stats_.ssr = ssrOn && f.ssr[0] > 0.5f;
  stats_.volumetricFog = volFogOn;
  stats_.dynamicGI = dynamicGIFrame_;
  if (view == DebugView::Overdraw || motionOn) { // view modes drawn by their own passes (round 7)
    if (!debugRT_.Valid() || debugW_ != w || debugH_ != h) {
      rhi_->DestroyRenderTarget(debugRT_);
      rhi_->DestroyRenderTarget(overdrawRT_);
      debugRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      overdrawRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      debugW_ = w;
      debugH_ = h;
    }
    if (view == DebugView::Overdraw) { // every surface of every object adds 1, behind or not
      rhi_->BindUniformBuffer(1, frameUbo_);
      rhi_->BindStorageBuffer(0, objectBuffer_);
      rhi_->BeginRenderTarget(overdrawRT_, {0, 0, 0, 0});
      for (const Run& r : runs) drawRun(overdraw_, r);
      rhi_->EndRenderTarget();
      rhi_->BeginRenderTarget(debugRT_, {0, 0, 0, 1});
      rhi_->BindTexture(0, rhi_->RenderTargetColor(overdrawRT_));
      rhi_->Draw(overdrawHeat_, fullscreen_, 3);
      rhi_->EndRenderTarget();
    } else if (temporal) { // motion vectors from the velocity pass above
      rhi_->BeginRenderTarget(debugRT_, {0, 0, 0, 1});
      rhi_->BindTexture(0, rhi_->RenderTargetColor(temporal->velocity));
      rhi_->BindTexture(1, rhi_->RenderTargetDepth(temporal->velocity));
      rhi_->BindUniformBuffer(9, temporalUbo_);
      rhi_->Draw(motionViz_, fullscreen_, 3);
      rhi_->EndRenderTarget();
      if (!prevSkip) temporal->prevModels = std::move(nextModels);
    }
    ++draws_;
    hdr = rhi_->RenderTargetColor(debugRT_);
  }
  if (volFogOn) { // froxels: light them, integrate front to back, then fog each pixel by its depth
    const PostEffects3D& fx = light.post;
    const int gx = std::clamp(q.fogGridX, 8, 256), gy = std::clamp(q.fogGridY, 8, 256), gz = std::clamp(q.fogSlices, 8, 128);
    const size_t bytes = (size_t)gx * gy * gz * 16;
    if (bytes > fogCapacity_) {
      rhi_->DestroyBuffer(fogMedia_);
      rhi_->DestroyBuffer(fogAccum_);
      fogMedia_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, bytes, false);
      fogAccum_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, bytes, false);
      fogCapacity_ = bytes;
    }
    FogData fd{};
    fd.grid[0] = (float)gx;
    fd.grid[1] = (float)gy;
    fd.grid[2] = (float)gz;
    fd.grid[3] = (float)vertexLights;
    fd.a[0] = std::max(cam.nearZ, 0.1f);
    fd.a[1] = std::clamp(fx.fogDistance, fd.a[0] * 4.f, std::max(cam.farZ, fd.a[0] * 4.f));
    fd.a[2] = fx.fogDensity;
    fd.a[3] = fx.fogHeight;
    fd.b[0] = fx.fogFalloff;
    fd.b[1] = std::clamp(fx.fogAnisotropy, -0.95f, 0.95f);
    fd.b[2] = fx.fogLight;
    fd.b[3] = temporal && taaOn ? Halton(temporal->jitterIndex % 16 + 1, 5) : 0.5f; // slice jitter, smoothed by TAA
    fd.c[0] = fx.fogAlbedo.r;
    fd.c[1] = fx.fogAlbedo.g;
    fd.c[2] = fx.fogAlbedo.b;
    const glm::mat4 inv0 = glm::inverse(vp0);
    std::memcpy(fd.invVP, glm::value_ptr(inv0), sizeof(fd.invVP));
    rhi_->UpdateBuffer(fogUbo_, &fd, sizeof(fd));
    rhi_->BindUniformBuffer(10, fogUbo_);
    rhi_->BindUniformBuffer(1, frameUbo_);
    rhi_->BindStorageBuffer(2, lightBuffer_);
    rhi_->BindStorageBuffer(12, fogMedia_);
    rhi_->BindStorageBuffer(13, fogAccum_);
    rhi_->BindTexture(5, rhi_->RenderTargetDepth(f.shadow[0] > 0.5f ? shadowRT_ : noShadowRT_));
    rhi_->Dispatch(fogLight_, (uint32_t)(gx + 3) / 4, (uint32_t)(gy + 3) / 4, (uint32_t)(gz + 3) / 4);
    rhi_->ComputeBarrier();
    rhi_->Dispatch(fogIntegrate_, (uint32_t)(gx + 7) / 8, (uint32_t)(gy + 7) / 8, 1);
    rhi_->ComputeBarrier();
    if (!fogRT_.Valid() || fogW_ != w || fogH_ != h) {
      rhi_->DestroyRenderTarget(fogRT_);
      fogRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      fogW_ = w;
      fogH_ = h;
    }
    rhi_->BeginRenderTarget(fogRT_, {0, 0, 0, 1});
    rhi_->BindTexture(0, hdr);
    rhi_->BindTexture(1, rhi_->RenderTargetColor(geoRT_));
    rhi_->Draw(fogApply_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    ++draws_;
    hdr = rhi_->RenderTargetColor(fogRT_);
    if (timing) Mark(timer, "fog");
  }
  if (taaOn) { // TAA resolve into the next history, then sharpen into the picture the post passes read
    Temporal& t = *temporal;
    const int next = 1 - t.cur;
    rhi_->BindUniformBuffer(9, temporalUbo_);
    rhi_->BeginRenderTarget(t.hist[next], {0, 0, 0, 1});
    rhi_->BindTexture(0, hdr);
    rhi_->BindTexture(1, rhi_->RenderTargetColor(t.hist[t.cur]));
    rhi_->BindTexture(2, rhi_->RenderTargetColor(t.velocity));
    if (upOn) {
      rhi_->BindTexture(3, rhi_->RenderTargetColor(hdrRT_));
      rhi_->BindTexture(4, rhi_->RenderTargetColor(opaqueRT_));
    }
    rhi_->BindTexture(upOn ? 5 : 3, rhi_->RenderTargetDepth(t.velocity));
    rhi_->Draw(upOn ? taaUp_ : taa_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    rhi_->BeginRenderTarget(t.out, {0, 0, 0, 1});
    rhi_->BindTexture(0, rhi_->RenderTargetColor(t.hist[next]));
    rhi_->Draw(sharpen_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    draws_ += 2;
    hdr = rhi_->RenderTargetColor(t.out);
    t.cur = next;
    if (!prevSkip) t.prevModels = std::move(nextModels);
    ++t.jitterIndex;
    if (timing) Mark(timer, "taa");
  } else if (ssrOn) { // keep this frame's picture for the next frame's reflections
    rhi_->BeginRenderTarget(temporal->prevColor, {0, 0, 0, 1});
    rhi_->BindTexture(0, hdr);
    rhi_->Draw(copy_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    ++draws_;
  }
  w = outW; // GFX-8: what follows the resolve works on the full-size picture
  h = outH;
  if (blurOn) { // motion blur (GFX-5): after the anti-aliasing, before depth of field and bloom
    if (blurW_ != w || blurH_ != h || !blurRT_[0].Valid()) {
      for (RenderTargetHandle t : blurRT_) rhi_->DestroyRenderTarget(t);
      const int tw = (w + 19) / 20, th = (h + 19) / 20;
      blurRT_[0] = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      blurRT_[1] = rhi_->CreateRenderTargetEx(tw, th, 1, true, false);
      blurRT_[2] = rhi_->CreateRenderTargetEx(tw, th, 1, true, false);
      blurRT_[3] = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      blurW_ = w;
      blurH_ = h;
    }
    rhi_->BindUniformBuffer(9, temporalUbo_); // water uses the same binding
    auto pass = [&](int to, PipelineHandle p, TextureHandle a, TextureHandle b, TextureHandle c) {
      rhi_->BeginRenderTarget(blurRT_[to], {0, 0, 0, 1});
      rhi_->BindTexture(0, a);
      rhi_->BindTexture(1, b);
      rhi_->BindTexture(2, c);
      rhi_->Draw(p, fullscreen_, 3);
      rhi_->EndRenderTarget();
      ++draws_;
    };
    pass(0, blurPrep_, rhi_->RenderTargetColor(temporal->velocity), rhi_->RenderTargetColor(geoRT_), rhi_->RenderTargetDepth(temporal->velocity));
    pass(1, blurTile_, rhi_->RenderTargetColor(blurRT_[0]), white_, white_);
    pass(2, blurNeighbor_, rhi_->RenderTargetColor(blurRT_[1]), white_, white_);
    pass(3, blurGather_, hdr, rhi_->RenderTargetColor(blurRT_[0]), rhi_->RenderTargetColor(blurRT_[2]));
    hdr = rhi_->RenderTargetColor(blurRT_[3]);
    if (!taaOn && !prevSkip) temporal->prevModels = std::move(nextModels);
    if (timing) Mark(timer, "motionblur");
  }
  if (temporal) {
    temporal->valid = true;
    temporal->prevVP = vp0;
    temporal->prevPos = cam.position;
    temporal->prevFwd = glm::normalize(cam.target - cam.position);
  }
  if (q.bloom) {
    int bw = std::max(w / 2, 1), bh = std::max(h / 2, 1);
    if (!bloom_[0].Valid() || bloomW_ != bw || bloomH_ != bh) {
      for (int l = 0; l < kBloomLevels; ++l) {
        rhi_->DestroyRenderTarget(bloom_[l]);
        bloom_[l] = rhi_->CreateRenderTargetEx(std::max(bw >> l, 1), std::max(bh >> l, 1), 1, true, false);
      }
      bloomW_ = bw;
      bloomH_ = bh;
    }
    for (int l = 0; l < kBloomLevels; ++l) {
      rhi_->BeginRenderTarget(bloom_[l], {0, 0, 0, 1});
      rhi_->BindTexture(0, l == 0 ? hdr : rhi_->RenderTargetColor(bloom_[l - 1]));
      rhi_->Draw(bloomDown_, fullscreen_, 3);
      rhi_->EndRenderTarget();
      ++draws_;
    }
    for (int l = kBloomLevels - 1; l > 0; --l) {
      rhi_->BeginRenderTargetKeep(bloom_[l - 1]);
      rhi_->BindTexture(0, rhi_->RenderTargetColor(bloom_[l]));
      rhi_->Draw(bloomUp_, fullscreen_, 3);
      rhi_->EndRenderTarget();
      ++draws_;
    }
    if (timing) Mark(timer, "bloom");
  }
  const bool grading = gradingLut_.Valid() && !(extras && extras->linearOutput) && view == DebugView::Lit;
  // Post-process volumes (E-6): not on captures (lighting, not the view) or debug views
  const bool camFx = !(extras && extras->linearOutput) && view == DebugView::Lit;
  const PostEffects3D fx = camFx ? light.post : PostEffects3D{};
  ++postFrame_;
  PostData pd{{q.exposure * std::max(light.exposure, 0.f) * std::exp2(fx.exposureEV), q.bloomIntensity * std::max(fx.bloomScale, 0.f),
               q.toneMap ? 1.f : 0.f, q.bloom ? 1.f : 0.f},
              {extras && extras->linearOutput ? 1.f : 0.f, grading ? 1.f : 0.f, 0, 0},
              {std::clamp(fx.vignette, 0.f, 1.f), std::clamp(fx.vignetteSmooth, 0.f, 1.f), std::clamp(fx.aberration, 0.f, 1.f), std::clamp(fx.grain, 0.f, 1.f)},
              {fx.autoExposure ? 1.f : 0.f, std::min(fx.autoMinEV, fx.autoMaxEV), std::max(fx.autoMinEV, fx.autoMaxEV), (float)(postFrame_ % 997)},
              {0, 0, (float)w / (float)std::max(h, 1), 0},
              {std::max(fx.dofFocus, 0.05f), std::max(fx.dofRange, 0.f), std::clamp(fx.dofBlur, 0.f, 1.f) * 14.f * std::max(h, 1) / 1080.f,
               dofOn && camFx ? 1.f : 0.f},
              {std::clamp(fx.lensFlare, 0.f, 1.f), 0, 0, 0},
              {sunU, sunV, light.shafts * shaftFade, shaftsOn ? 1.f : 0.f},
              {light.color.r * light.intensity, light.color.g * light.intensity, light.color.b * light.intensity, 0}};
  if (shaftsOn) { // god rays at half size (E-7)
    const int sw = std::max(w / 2, 1), sh = std::max(h / 2, 1);
    if (!shaftRT_.Valid() || shaftW_ != sw || shaftH_ != sh) {
      rhi_->DestroyRenderTarget(shaftRT_);
      shaftRT_ = rhi_->CreateRenderTargetEx(sw, sh, 1, true, false);
      shaftW_ = sw;
      shaftH_ = sh;
    }
    rhi_->UpdateBuffer(postUbo_, &pd, sizeof(pd));
    rhi_->BindUniformBuffer(4, postUbo_);
    rhi_->BeginRenderTarget(shaftRT_, {0, 0, 0, 1});
    rhi_->BindTexture(0, rhi_->RenderTargetColor(geoRT_));
    rhi_->Draw(shafts_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    ++draws_;
    if (timing) Mark(timer, "shafts");
  }
  if (dofOn && camFx) { // blur by depth into a copy the tone map then reads
    if (!dofRT_.Valid() || dofW_ != w || dofH_ != h) {
      rhi_->DestroyRenderTarget(dofRT_);
      dofRT_ = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
      dofW_ = w;
      dofH_ = h;
    }
    rhi_->UpdateBuffer(postUbo_, &pd, sizeof(pd));
    rhi_->BindUniformBuffer(4, postUbo_);
    rhi_->BeginRenderTarget(dofRT_, {0, 0, 0, 1});
    rhi_->BindTexture(0, hdr);
    rhi_->BindTexture(1, rhi_->RenderTargetColor(geoRT_));
    rhi_->Draw(dof_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    ++draws_;
    hdr = rhi_->RenderTargetColor(dofRT_);
    if (timing) Mark(timer, "dof");
  }
  TextureHandle adapted = white_;
  if (fx.autoExposure) { // average log luminance now, then step the adapted value toward it
    if (!lumRT_.Valid()) lumRT_ = rhi_->CreateRenderTargetEx(32, 32, 1, true, false);
    Adapt& a = adapt_s[rt.id];
    if (!a.rt[0].Valid())
      for (RenderTargetHandle& r : a.rt) r = rhi_->CreateRenderTargetEx(1, 1, 1, true, false);
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const double dt = a.primed ? std::clamp(now - a.last, 0.0, 0.5) : 0.0;
    a.last = now;
    pd.post5[0] = (float)(1.0 - std::exp(-dt * std::max(fx.adaptSpeed, 0.01f)));
    pd.post5[1] = a.primed ? 0.f : 1.f;
    a.primed = true;
    rhi_->UpdateBuffer(postUbo_, &pd, sizeof(pd));
    rhi_->BindUniformBuffer(4, postUbo_);
    rhi_->BeginRenderTarget(lumRT_, {0, 0, 0, 1});
    rhi_->BindTexture(0, hdr);
    rhi_->Draw(lum_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    const int next = 1 - a.cur;
    rhi_->BeginRenderTarget(a.rt[next], {0, 0, 0, 1});
    rhi_->BindTexture(0, rhi_->RenderTargetColor(lumRT_));
    rhi_->BindTexture(1, rhi_->RenderTargetColor(a.rt[a.cur]));
    rhi_->Draw(adapt_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    a.cur = next;
    adapted = rhi_->RenderTargetColor(a.rt[a.cur]);
    draws_ += 2;
  } else if (auto it = adapt_s.find(rt.id); it != adapt_s.end()) {
    it->second.primed = false; // turned off: start fresh next time
  }
  rhi_->BindTexture(3, adapted);
  rhi_->BindTexture(4, shaftsOn ? rhi_->RenderTargetColor(shaftRT_) : white_);
  stats_.grading = grading;
  if (grading) rhi_->BindTexture(2, gradingLut_);
  rhi_->UpdateBuffer(postUbo_, &pd, sizeof(pd));
  rhi_->BindUniformBuffer(4, postUbo_);
  rhi_->BindTexture(0, hdr);
  rhi_->BindTexture(1, q.bloom ? rhi_->RenderTargetColor(bloom_[0]) : white_);
  if (q.fxaa) { // tone map into the LDR copy, then FXAA into the final picture
    rhi_->BeginRenderTarget(ldrRT_, {0, 0, 0, 1});
    rhi_->Draw(toneMap_, fullscreen_, 3);
    rhi_->EndRenderTarget();
    rhi_->BeginRenderTarget(rt, {0, 0, 0, 1});
    rhi_->BindTexture(0, rhi_->RenderTargetColor(ldrRT_));
    rhi_->Draw(fxaa_, fullscreen_, 3);
    draws_ += 2;
  } else {
    rhi_->BeginRenderTarget(rt, {0, 0, 0, 1});
    rhi_->Draw(toneMap_, fullscreen_, 3);
    ++draws_;
  }
  if (timing) Mark(timer, q.fxaa ? "tonemap+fxaa" : "tonemap");
  // Editor overlays on the finished picture: the grid hides behind objects (scene depth copied over).
  rhi_->CopyDepth(hdrRT_, rt);
  if (view == DebugView::Wireframe)
    for (const Run& r : runs) drawRun(wireXray_, r);
  else if (extras && extras->wireframe)
    for (const Run& r : runs) drawRun(wire_, r);
  if (extras && extras->grid) {
    rhi_->Draw(grid_, gridQuad_, 6);
    ++draws_;
  }
  if (outline) {
    rhi_->BindTexture(0, rhi_->RenderTargetColor(maskRT_));
    rhi_->Draw(outline_, fullscreen_, 3);
    ++draws_;
  }
  rhi_->EndRenderTarget();
  if (timing) {
    Mark(timer, "overlays");
    timer.pending = true;
  }
  StartGiJob(); // (when it did not start earlier)
  gPhases.Mark("scene and post");
  stats_.draws = draws_;
  stats_.triangles = triangles_;
  stats_.renderScale = scale;
  stats_.outW = outW;
  stats_.outH = outH;
}

// ---- Image-based lighting (GI Tier 0) ----
void Renderer3D::PrefilterInto(int layer) {
  rhi_->BindTexture(0, scratchCube_);
  for (int level = 0; level < kEnvLevels; ++level)
    for (int face = 0; face < 6; ++face) {
      PrefilterData pd{{(float)face, (float)level / (kEnvLevels - 1), (float)kEnvSize, (float)std::max(kEnvSize >> level, 1)}};
      rhi_->UpdateBuffer(prefilterUbo_, &pd, sizeof(pd));
      rhi_->BindUniformBuffer(6, prefilterUbo_);
      rhi_->BeginTextureTarget(envArray_, level, layer * 6 + face);
      rhi_->Draw(prefilter_, fullscreen_, 3);
      rhi_->EndTextureTarget();
    }
}

void Renderer3D::ComputeSH(int probe) { ComputeSHFrom(scratchCube_, 3, probeSH_[probe]); }

bool Renderer3D::ComputeSHFrom(TextureHandle cube, int level, float out[9][3]) {
  // Project a small mip of the cube onto 9 spherical harmonics, then convolve with the cosine lobe and divide by pi:
  // the shader's ProbeIrradiance(n) is then the ambient term for a diffuse surface facing n.
  std::vector<float> px;
  if (!rhi_->ReadTextureLevel(cube, level, px)) return false;
  const int size = (int)std::lround(std::sqrt((double)px.size() / 24.0)); // 6 faces of size^2 RGBA
  double sh[9][3] = {}, total = 0;
  for (int f = 0; f < 6; ++f)
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x) {
        double u = (x + 0.5) / size * 2 - 1, v = (y + 0.5) / size * 2 - 1;
        glm::dvec3 d = f == 0 ? glm::dvec3(1, -v, -u) : f == 1 ? glm::dvec3(-1, -v, u) : f == 2 ? glm::dvec3(u, 1, v)
                     : f == 3 ? glm::dvec3(u, -1, -v) : f == 4 ? glm::dvec3(u, -v, 1) : glm::dvec3(-u, -v, -1);
        d = glm::normalize(d);
        double w = 4.0 / (size * size * std::pow(1 + u * u + v * v, 1.5)); // texel solid angle
        const double basis[9] = {0.282095, 0.488603 * d.y, 0.488603 * d.z, 0.488603 * d.x, 1.092548 * d.x * d.y,
                                 1.092548 * d.y * d.z, 0.315392 * (3 * d.z * d.z - 1), 1.092548 * d.x * d.z, 0.546274 * (d.x * d.x - d.y * d.y)};
        const float* c = &px[(((size_t)f * size + y) * size + x) * 4];
        if (!std::isfinite(c[0]) || !std::isfinite(c[1]) || !std::isfinite(c[2])) { ++badTexels_; continue; }
        for (int k = 0; k < 9; ++k)
          for (int ch = 0; ch < 3; ++ch) sh[k][ch] += basis[k] * c[ch] * w;
        total += w;
      }
  const double band[9] = {1, 2.0 / 3, 2.0 / 3, 2.0 / 3, 0.25, 0.25, 0.25, 0.25, 0.25}; // cosine lobe / pi
  for (int k = 0; k < 9; ++k)
    for (int ch = 0; ch < 3; ++ch) out[k][ch] = (float)(sh[k][ch] * (4 * 3.14159265358979 / total) * band[k]);
  return true;
}

void Renderer3D::UploadProbes() {
  ProbesData d{};
  d.pos[0][3] = 1; // the sky: everywhere, no box
  for (int i = 0; i < (giOff_ ? 0 : bakedProbes_); ++i) {
    const ReflectionProbe3D& p = probes_[i];
    Put(d.min[i + 1], p.boxMin, p.boxProjection ? 1.f : 0.f);
    Put(d.max[i + 1], p.boxMax);
    Put(d.pos[i + 1], p.position, p.intensity);
  }
  for (int i = 0; i <= kMaxProbes; ++i)
    for (int k = 0; k < 9; ++k)
      for (int ch = 0; ch < 3; ++ch) d.sh[i * 9 + k][ch] = probeSH_[i][k][ch];
  d.info[0] = (float)(kEnvLevels - 1);
  if (hasVolume_ && volumeBaked_ && !giOff_) {
    Put(d.volMin, volume_.boxMin, 1);
    Put(d.volMax, volume_.boxMax, dynamicGIOn_ ? 1.f : 0.f); // w: Tier 1 visibility data bound
    Put(d.volCount, glm::vec3(volume_.count), volume_.intensity);
  }
  rhi_->UpdateBuffer(probesUbo_, &d, sizeof(d));
}

void Renderer3D::BakeSky() {
  for (int face = 0; face < 6; ++face) {
    PrefilterData pd{{(float)face, 0, (float)kEnvSize, (float)kEnvSize}};
    rhi_->UpdateBuffer(prefilterUbo_, &pd, sizeof(pd));
    rhi_->BindUniformBuffer(6, prefilterUbo_);
    rhi_->BeginTextureTarget(scratchCube_, 0, face);
    rhi_->Draw(skyCube_, fullscreen_, 3);
    rhi_->EndTextureTarget();
  }
  rhi_->GenerateMips(scratchCube_);
  PrefilterInto(0);
  ComputeSH(0);
  UploadProbes();
}

void Renderer3D::SetProbes(const std::vector<ReflectionProbe3D>& probes) {
  probes_.assign(probes.begin(), probes.begin() + std::min<size_t>(probes.size(), kMaxProbes));
  bakedProbes_ = 0;
  UploadProbes();
}

void Renderer3D::CaptureCube(const glm::vec3& at, RenderTargetHandle rt, int size, TextureHandle cube, const std::vector<DrawItem3D>& items,
                             const Light3D& light) {
  // Faces in OpenGL order; "up" points down for the side faces so the rendered rows land as the cube expects.
  const glm::vec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  const glm::vec3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
  QualitySettings q = ReferenceQuality();
  q.msaa = 1;
  RenderExtras extras;
  extras.linearOutput = true;
  for (int face = 0; face < 6; ++face) {
    Camera3D c;
    c.position = at;
    c.target = c.position + dirs[face];
    c.up = ups[face];
    c.fovY = 90.f;
    c.nearZ = 0.05f;
    c.farZ = 500.f;
    Render(rt, size, size, c, light, items, {0, 0, 0, 1}, &extras, &q);
    rhi_->CopyToCubeFace(rhi_->RenderTargetColor(rt), size, cube, face);
  }
  rhi_->GenerateMips(cube);
}

void Renderer3D::SetColorGrading(const ColorGrading3D* g) {
  if (!rhi_) return;
  uint64_t key = 0;
  if (g && !g->Neutral()) {
    key = 1469598103934665603ull;
    auto fold = [&](const void* p, size_t n) {
      for (size_t i = 0; i < n; ++i) key = (key ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull;
    };
    const float v[6] = {g->contrast, g->saturation, g->temperature, g->tint, g->intensity, (float)g->lutSize};
    fold(v, sizeof(v));
    fold(g->lut.data(), g->lut.size() * sizeof(float));
  }
  if (key == gradingKey_) return;
  gradingKey_ = key;
  rhi_->DestroyTexture(gradingLut_);
  gradingLut_ = {};
  if (key) gradingLut_ = rhi_->CreateTexture3D(32, BuildGradingLut(*g, 32).data());
}

void Renderer3D::SetVolume(const ProbeVolume3D* volume) {
  hasVolume_ = volume != nullptr;
  bakedGI_.reset();
  autoVolume_ = false;
  volumeBaked_ = false;
  if (volume) {
    volume_ = *volume;
    volume_.count = glm::clamp(volume_.count, glm::ivec3(1), glm::ivec3(16));
    volume_.boxMax = glm::max(volume_.boxMax, volume_.boxMin + glm::vec3(0.01f));
    volumeUser_ = volume_;
  }
  if (rhi_) UploadProbes();
}

glm::vec3 Renderer3D::VolumeIrradiance(const glm::vec3& p, const glm::vec3& n) const {
  // Same blend as the shader's VolumeIrradiance (probes at cell centres, clamped at the box edges).
  if (!volumeBaked_) return glm::vec3(0);
  if (bakedGI_ && dynamicGIOn_ && !visFromTrace_ && bakedGI_->Probes() == (size_t)volume_.count.x * volume_.count.y * volume_.count.z)
    return bakedGI_->Irradiance(p, n);
  const glm::ivec3 cnt = volume_.count;
  glm::vec3 g = glm::clamp((p - volume_.boxMin) / (volume_.boxMax - volume_.boxMin) * glm::vec3(cnt) - 0.5f, glm::vec3(0),
                           glm::vec3(cnt - 1));
  glm::ivec3 i0 = glm::min(glm::ivec3(glm::floor(g)), cnt - 1), i1 = glm::min(i0 + 1, cnt - 1);
  glm::vec3 f = g - glm::vec3(i0);
  const float b[9] = {0.282095f, 0.488603f * n.y, 0.488603f * n.z, 0.488603f * n.x, 1.092548f * n.x * n.y, 1.092548f * n.y * n.z,
                      0.315392f * (3 * n.z * n.z - 1), 1.092548f * n.x * n.z, 0.546274f * (n.x * n.x - n.y * n.y)};
  glm::vec3 e{0};
  float wsum = 0;
  for (int c = 0; c < 8; ++c) {
    glm::ivec3 q{(c & 1) ? i1.x : i0.x, (c & 2) ? i1.y : i0.y, (c & 4) ? i1.z : i0.z};
    size_t base = ((size_t)(q.z * cnt.y + q.y) * cnt.x + q.x) * 36;
    float w = ((c & 1) ? f.x : 1 - f.x) * ((c & 2) ? f.y : 1 - f.y) * ((c & 4) ? f.z : 1 - f.z) * std::max(volumeSH_[base + 3], 1e-4f);
    for (int k = 0; k < 9; ++k) e += w * b[k] * glm::vec3(volumeSH_[base + k * 4], volumeSH_[base + k * 4 + 1], volumeSH_[base + k * 4 + 2]);
    wsum += w;
  }
  return glm::max(e / std::max(wsum, 1e-8f), glm::vec3(0)) * volume_.intensity;
}

void Renderer3D::EnsureSmallCapture() {
  if (smallCube_.Valid()) return;
  int levels = 1;
  for (int sz = kVolumeSize; sz > 1; sz >>= 1) ++levels;
  smallCube_ = rhi_->CreateCubemap(kVolumeSize, levels);
  smallCaptureRT_ = rhi_->CreateRenderTargetEx(kVolumeSize, kVolumeSize, 1, true, true);
}

namespace {
glm::vec3 EvalSH(const float (&sh)[9][3], const glm::vec3& n) {
  const float b[9] = {0.282095f, 0.488603f * n.y, 0.488603f * n.z, 0.488603f * n.x, 1.092548f * n.x * n.y, 1.092548f * n.y * n.z,
                      0.315392f * (3 * n.z * n.z - 1), 1.092548f * n.x * n.z, 0.546274f * (n.x * n.x - n.y * n.y)};
  glm::vec3 e(0);
  for (int k = 0; k < 9; ++k) e += b[k] * glm::vec3(sh[k][0], sh[k][1], sh[k][2]);
  return glm::max(e, glm::vec3(0));
}
} // namespace

glm::vec3 Renderer3D::AmbientAt(const glm::vec3& p, const glm::vec3& n) const {
  if (hasVolume_ && volumeBaked_ && glm::all(glm::greaterThanEqual(p, volume_.boxMin)) && glm::all(glm::lessThanEqual(p, volume_.boxMax)))
    return VolumeIrradiance(p, n);
  for (int i = 0; i < bakedProbes_; ++i)
    if (glm::all(glm::greaterThanEqual(p, probes_[i].boxMin)) && glm::all(glm::lessThanEqual(p, probes_[i].boxMax)))
      return EvalSH(probeSH_[i + 1], n) * probes_[i].intensity;
  return EvalSH(probeSH_[0], n);
}

void Renderer3D::ClearLightmaps() {
  if (!rhi_) return;
  for (LightmapInstance& li : lightmaps_) DestroyMesh(li.mesh);
  lightmaps_.clear();
  lightmapIndex_.clear();
  rhi_->DestroyTexture(lightmapTex_);
  lightmapTex_ = {};
  lightmapW_ = lightmapH_ = lightmapTexels_ = 0;
  lmTexelPos_.clear();
  lmTexelN_.clear();
  lmTexelValue_.clear();
  lmTexelIndex_.clear();
  lightmapRGBA_.clear();
  lightmapInside_ = 0;
}

int Renderer3D::BakeLightmaps(const std::vector<DrawItem3D>& items, const Light3D& light, const LightmapSettings& settings) {
  if (!rhi_) return 0;
  ClearLightmaps();
  // The sky cube is baked by Render when the sky changes: one small render makes sure it matches this light.
  EnsureSmallCapture();
  {
    const RenderStats keep = stats_;
    QualitySettings q = ReferenceQuality();
    q.msaa = 1;
    RenderExtras extras;
    extras.linearOutput = true;
    Render(smallCaptureRT_, kVolumeSize, kVolumeSize, Camera3D{}, light, {}, {0, 0, 0, 1}, &extras, &q);
    stats_ = keep;
  }
  // Rays that leave the scene see the sky (a CPU copy of the sky cube's 64^2 level, layer 0).
  std::vector<float> env;
  const int skySize = kEnvSize >> 1;
  rhi_->ReadTextureLevel(envArray_, 1, env);
  LightmapBakeInput in;
  in.items = &items;
  in.light = &light;
  in.sky = [&](const glm::vec3& d) {
    const glm::vec3 a = glm::abs(d);
    int face;
    float sc, tc, ma;
    if (a.x >= a.y && a.x >= a.z) { face = d.x > 0 ? 0 : 1; ma = a.x; sc = d.x > 0 ? -d.z : d.z; tc = -d.y; }
    else if (a.y >= a.z) { face = d.y > 0 ? 2 : 3; ma = a.y; sc = d.x; tc = d.y > 0 ? d.z : -d.z; }
    else { face = d.z > 0 ? 4 : 5; ma = a.z; sc = d.z > 0 ? d.x : -d.x; tc = -d.y; }
    const int x = std::clamp((int)((sc / ma * 0.5f + 0.5f) * skySize), 0, skySize - 1);
    const int y = std::clamp((int)((tc / ma * 0.5f + 0.5f) * skySize), 0, skySize - 1);
    const size_t at = (((size_t)face * skySize + y) * skySize + x) * 4;
    return at + 2 < env.size() ? glm::vec3(env[at], env[at + 1], env[at + 2]) : glm::vec3(0);
  };
  // Surfaces without a lightmap give the light they have: inside the probe volume from a converged trace of it (the
  // volume baked before would be stale, and the global probe's sky light leaks into a closed room), else AmbientAt.
  std::shared_ptr<DynamicGI> wallTrace;
  if (hasVolume_) wallTrace = std::make_shared<DynamicGI>(ConvergedTrace(items, light));
  in.ambient = [this, wallTrace](const glm::vec3& p, const glm::vec3& n) {
    if (wallTrace && glm::all(glm::greaterThanEqual(p, volume_.boxMin)) && glm::all(glm::lessThanEqual(p, volume_.boxMax))) return wallTrace->Irradiance(p, n);
    return AmbientAt(p, n);
  };
  LightmapResult r;
  std::string err;
  if (!BakeLightmapAtlas(in, settings, r, &err)) {
    LogWarn("gi: lightmaps not baked: {}", err);
    return 0;
  }
  TextureDesc td;
  td.w = r.width;
  td.h = r.height;
  td.format = TextureFormat::RGBA16F;
  lightmapTex_ = rhi_->CreateTexture(td, r.rgba.data());
  for (size_t k = 0; k < r.meshes.size(); ++k) {
    LightmapInstance li;
    li.mesh = CreateMesh(r.meshes[k]);
    li.source = items[r.instanceItem[k]].mesh;
    li.model = items[r.instanceItem[k]].model;
    li.key = ContentKey(li.source, li.model); // by content, so a cached bake finds the item again
    lightmapIndex_[LightmapKey(li.source, li.model)] = (int)lightmaps_.size();
    lightmaps_.push_back(std::move(li));
  }
  lightmapW_ = r.width;
  lightmapH_ = r.height;
  lightmapTexels_ = (int)r.texelIndex.size();
  lightmapDensity_ = r.texelsPerMeter;
  lightmapMs_ = r.ms;
  lmTexelPos_ = std::move(r.texelPos);
  lmTexelN_ = std::move(r.texelNormal);
  for (uint32_t idx : r.texelIndex) lmTexelValue_.push_back({r.rgba[idx * 4], r.rgba[idx * 4 + 1], r.rgba[idx * 4 + 2]});
  lmTexelIndex_ = std::move(r.texelIndex);
  lightmapRGBA_ = std::move(r.rgba);
  lightmapInside_ = r.insideTexels;
  LogInfo("gi: lightmaps: {}{}", DescribeLightmaps(), r.insideTexels ? std::format(", {} texels inside geometry filled", r.insideTexels) : "");
  return (int)lightmaps_.size();
}

std::string Renderer3D::DescribeLightmaps() const {
  return std::format("{} objects, atlas {}x{}, {:.1f} texels/m, {} texels, {:.0f} ms", lightmaps_.size(), lightmapW_, lightmapH_,
                     lightmapDensity_, lightmapTexels_, lightmapMs_);
}

bool Renderer3D::LightmapAt(const glm::vec3& p, const glm::vec3& n, glm::vec3& value) const {
  float best = 1e30f;
  for (size_t i = 0; i < lmTexelPos_.size(); ++i) {
    if (glm::dot(lmTexelN_[i], n) < 0.7f) continue;
    const glm::vec3 d = lmTexelPos_[i] - p;
    const float d2 = glm::dot(d, d);
    if (d2 < best) { best = d2; value = lmTexelValue_[i]; }
  }
  return best < 1e30f;
}

bool Renderer3D::GpuRays() {
#ifndef __EMSCRIPTEN__
  if (!vkTried_) {
    vkTried_ = true;
    std::string why;
    vk_ = rt::VulkanRT::Create(*rhi_, why);
    if (!vk_) LogInfo("ray traced reflections are off: {}", why);
  }
  return vk_ && !vk_->Lost();
#else
  return false;
#endif
}

glm::vec3 Renderer3D::GITextureMean(TextureHandle t) { // a texture's mean linear colour, read once from its smallest mip
  auto it = textureMean_.find(t.id);
  if (it != textureMean_.end()) return it->second;
  float m[4] = {};
  bool srgb = false;
  glm::vec3 c(0.5f);
  if (rhi_->ReadTextureMean(t, m, &srgb)) {
    c = glm::clamp(glm::vec3(m[0], m[1], m[2]), glm::vec3(0.f), glm::vec3(1.f));
    if (std::getenv("BDG_GI_PROFILE")) LogInfo("gi: texture {} mean read {:.3f} {:.3f} {:.3f} srgb={}", t.id, m[0], m[1], m[2], srgb);
    if (srgb) c = glm::pow(c, glm::vec3(2.2f));
  }
  return textureMean_[t.id] = c;
}

void Renderer3D::BindBakedVisibility() { // the baked volume tests visibility like the traced one: no light through a thin wall
  const std::vector<float>& vis = bakedGI_->Visibility();
  if (vis.size() * sizeof(float) > visCapacity_) {
    rhi_->DestroyBuffer(visBuffer_);
    visCapacity_ = vis.size() * sizeof(float);
    visBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, visCapacity_, true);
  }
  rhi_->UpdateBuffer(visBuffer_, vis.data(), vis.size() * sizeof(float));
  dynamicGIOn_ = true;
}

DynamicGI Renderer3D::ConvergedTrace(const std::vector<DrawItem3D>& items, const Light3D& light) {
  DynamicGI tracer;
  tracer.Configure(volume_);
  tracer.SetScene(items, [this](TextureHandle t) { return GITextureMean(t); });
  DynamicGI::Settings ts;
  ts.raysPerProbe = 256;
  ts.probesPerUpdate = (int)tracer.Probes();
  ts.hysteresis = 0.5f;
  for (int i = 0; i < 12; ++i) tracer.Update(light, ts);
  return tracer;
}

int Renderer3D::BakeProbes(const std::vector<DrawItem3D>& items, const Light3D& light) {
  if ((probes_.empty() && !hasVolume_) || !rhi_) return 0;
  badTexels_ = 0;
  const auto bakeStart = std::chrono::steady_clock::now();
  const RenderStats keep = stats_;
  // Each probe sees the scene lit by the probes as they are now, so every bake adds one bounce.
  if (!probes_.empty() && !captureRT_.Valid()) captureRT_ = rhi_->CreateRenderTargetEx(kEnvSize, kEnvSize, 1, true, true);
  for (size_t i = 0; i < probes_.size(); ++i) {
    CaptureCube(probes_[i].position, captureRT_, kEnvSize, scratchCube_, items, light);
    PrefilterInto((int)i + 1);
    ComputeSH((int)i + 1);
  }
  if (hasVolume_) { // the grid: small captures, SH from the 16^2 level; all probes see the previous bounce
    // The grid is traced, not captured: the converged CPU tracer (many rays, light bounced until it settles) gives the
    // light the room really has; a render from the probe would add the sky's ambient light to every wall it sees, also
    // through a closed roof, and so light a shut room from outside (compared against a path trace, round 8).
    const glm::ivec3 cnt = volume_.count;
    const size_t n = (size_t)cnt.x * cnt.y * cnt.z;
    DynamicGI tracer = ConvergedTrace(items, light);
    invalidVolumeProbes_ = tracer.InsideProbes();
    std::vector<float> next = tracer.SH();
    next.resize(n * 36, 0.f);
    volumeSH_ = std::move(next);
    bakedGI_ = std::make_shared<DynamicGI>(std::move(tracer));
    if (n * 9 > volumeCapacity_) {
      rhi_->DestroyBuffer(volumeBuffer_);
      volumeCapacity_ = n * 9;
      volumeBuffer_ = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, volumeCapacity_ * 16, true);
    }
    rhi_->UpdateBuffer(volumeBuffer_, volumeSH_.data(), volumeSH_.size() * sizeof(float));
    BindBakedVisibility();
    volumeBaked_ = true;
  }
  if (badTexels_) LogWarn("gi: {} captured texel(s) were not finite (NaN/inf) and were left out", badTexels_);
  probeBakeMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - bakeStart).count();
  bakedProbes_ = (int)probes_.size();
  UploadProbes();
  stats_ = keep;
  return bakedProbes_ + VolumeProbes();
}

bool Renderer3D::ReadProbeFace(int probe, int face, std::vector<float>& rgb, int& size) {
  std::vector<float> all;
  if (probe < 0 || probe > kMaxProbes || !rhi_->ReadTextureLevel(envArray_, 0, all)) return false;
  size = kEnvSize;
  const size_t faceFloats = (size_t)kEnvSize * kEnvSize * 4, at = ((size_t)probe * 6 + face) * faceFloats;
  rgb.resize((size_t)kEnvSize * kEnvSize * 3);
  for (size_t i = 0; i < (size_t)kEnvSize * kEnvSize; ++i)
    for (int ch = 0; ch < 3; ++ch) rgb[i * 3 + ch] = all[at + i * 4 + ch];
  return true;
}

void Renderer3D::Mark(TimerFrame& t, const char* passEnded) {
  if (t.marks >= kMarks) return;
  t.names[t.marks] = passEnded;
  rhi_->Timestamp(t.q[t.marks++]);
}

void Renderer3D::CollectTimers() {
  // The oldest pending frame first; stop at the first one the GPU has not finished.
  for (int k = 1; k <= kTimerFrames; ++k) {
    TimerFrame& t = timers_[(timerFrame_ + k) % kTimerFrames];
    if (!t.pending) continue;
    std::vector<uint64_t> ns(t.marks);
    bool ready = true;
    for (int i = 0; i < t.marks && ready; ++i) ready = rhi_->QueryNs(t.q[i], ns[i]);
    if (!ready) break;
    std::vector<RenderStats::Pass> passes;
    for (int i = 1; i < t.marks; ++i) passes.push_back({t.names[i], (double)(ns[i] - ns[i - 1]) / 1e6});
    stats_.passes = std::move(passes);
    if (auto it = temporal_.find(t.target); it != temporal_.end() && t.marks > 1) it->second.gpuMs = (float)((double)(ns[t.marks - 1] - ns[0]) / 1e6);
    t.pending = false;
  }
}

const char* DebugViewName(DebugView v) {
  switch (v) {
    case DebugView::Lit: return "Lit";
    case DebugView::Albedo: return "Albedo";
    case DebugView::Normal: return "Normal";
    case DebugView::Roughness: return "Roughness";
    case DebugView::Metallic: return "Metallic";
    case DebugView::Depth: return "Depth";
    case DebugView::Shadow: return "Shadow";
    case DebugView::Indirect: return "Indirect";
    case DebugView::Cascades: return "Cascades";
    case DebugView::AO: return "AO";
    case DebugView::LightCount: return "Light Complexity";
    case DebugView::Unlit: return "Unlit";
    case DebugView::LightingOnly: return "Lighting Only";
    case DebugView::DetailLighting: return "Detail Lighting";
    case DebugView::Reflections: return "Reflections";
    case DebugView::Emissive: return "Emissive";
    case DebugView::Wireframe: return "Wireframe";
    case DebugView::Overdraw: return "Shader Complexity";
    case DebugView::TexelDensity: return "Texel Density";
    case DebugView::LodColor: return "LOD Coloration";
    case DebugView::Motion: return "Motion Vectors";
    case DebugView::Count: break;
  }
  return "Lit";
}

const char* DebugViewKey(DebugView v) {
  switch (v) {
    case DebugView::Lit: return "Alt+4";
    case DebugView::Wireframe: return "Alt+2";
    case DebugView::Unlit: return "Alt+3";
    case DebugView::DetailLighting: return "Alt+5";
    case DebugView::LightingOnly: return "Alt+6";
    case DebugView::LightCount: return "Alt+7";
    case DebugView::Overdraw: return "Alt+8";
    case DebugView::Reflections: return "Alt+9";
    default: return "";
  }
}

int DebugViewGroup(DebugView v) {
  switch (v) {
    case DebugView::Lit: case DebugView::Unlit: case DebugView::Wireframe: case DebugView::DetailLighting:
    case DebugView::LightingOnly: case DebugView::Reflections: return 0;
    case DebugView::Albedo: case DebugView::Normal: case DebugView::Roughness: case DebugView::Metallic: case DebugView::AO:
    case DebugView::Depth: case DebugView::Emissive: case DebugView::Motion: return 1;
    case DebugView::Overdraw: case DebugView::LightCount: case DebugView::LodColor: case DebugView::TexelDensity: return 2;
    case DebugView::Shadow: case DebugView::Cascades: case DebugView::Indirect: case DebugView::Count: return 3;
  }
  return 3;
}

DebugLegend DebugViewLegend(DebugView v) {
  auto c = [](float r, float g, float b) { return Color{r, g, b, 1}; };
  switch (v) { // the same colours the shaders use
    case DebugView::Overdraw:
      return {{c(0, 0, 0), c(0.05f, 0.1f, 0.6f), c(0.1f, 0.8f, 0.2f), c(1, 0.9f, 0.1f), c(1, 0.15f, 0.1f), c(1, 1, 1)},
              {"0", "1", "2", "4", "8", "16+"}, "Surfaces per pixel"};
    case DebugView::LightCount:
      return {{c(0.1f, 0.2f, 1), c(0.1f, 1, 0.2f), c(1, 0.15f, 0.1f)}, {"1", "8", "16+"}, "Lights per pixel"};
    case DebugView::TexelDensity:
      return {{c(0.15f, 0.3f, 1), c(0.1f, 0.9f, 0.2f), c(1, 0.15f, 0.1f)}, {"128", "512", "2048"}, "Texels per metre"};
    case DebugView::LodColor:
      return {{c(1, 1, 1), c(0.2f, 1, 0.2f), c(0.25f, 0.45f, 1), c(1, 0.9f, 0.2f), c(1, 0.2f, 0.15f)}, {"0", "1", "2", "3", "4+"}, "LOD"};
    default: return {};
  }
}

std::string Renderer3D::DescribePasses() const {
  std::string out;
  double total = 0;
  for (const RenderStats::Pass& p : stats_.passes) {
    out += std::format("{}{} {:.2f} ms", out.empty() ? "" : " | ", p.name, p.ms);
    total += p.ms;
  }
  return out.empty() ? "(no GPU timings yet)" : out + std::format(" | total {:.2f} ms", total);
}

std::string Renderer3D::DescribeStats() const {
  const RenderStats& s = stats_;
  return std::format("{}x{} msaa={} view={} draws={} scene_draws={} objects={} culled={} shadow_culled={} tris={} lights={} shadow_map={} casters={} tonemap={} fxaa={} bloom={} cascades={} ssao={} clustered={} cluster_refs={} cluster_max={} aniso={} blobs={} grading={} local_shadows={} local_tiles={}x{}", s.w, s.h,
                     s.msaa, DebugViewName(s.view), s.draws, s.sceneDraws, s.objects, s.culled, s.shadowCulled, s.triangles, s.localLights, s.shadowMap, s.shadowCasters, s.toneMap ? 1 : 0,
                     s.fxaa ? 1 : 0, s.bloom ? 1 : 0, s.cascades, s.ssao ? 1 : 0, s.clustered ? 1 : 0, s.clusterRefs, s.clusterMax, s.anisotropy,
                     s.blobs, s.grading ? 1 : 0, s.localShadows, s.localShadowTiles, s.localShadowTile);
}
}
