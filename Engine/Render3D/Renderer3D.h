#pragma once
// Forward 3D renderer: metal/roughness GGX, sun + point/spot lights, sky, shadow map (3-0 ... 3-4). The scene is
// drawn in linear light into an HDR target (RGBA16F, MSAA by tier); post-processing (bloom, ACES tone mapping,
// FXAA, queue 3-5) writes the display-encoded result into the caller's RGBA8 target, which the UI shows as an
// image. Editor overlays (grid, selection outline) go on top of the final picture with the scene's depth.
#include "Render3D/LodBuilder.h"
#include "Render3D/RtDenoise.h"
#include "Anim/Skeleton.h"
#include "Render3D/MeshGen.h"
#include "Render3D/ColorGrading.h"
#include "Render3D/PostVolume.h"
#include "Render3D/Quality.h"
#include "Render3D/Water.h"
#include "RHI/RHI.h"
#include <glm/glm.hpp>
#include <functional>
#include "Render3D/MaterialGraph.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace bdg {
struct Mesh3D {
  BufferHandle vertices, indices;
  uint32_t indexCount = 0;
  glm::vec3 boundsMin{0}, boundsMax{0}; // local box (culling); equal = unknown, never culled
  std::shared_ptr<const MeshData> source; // CPU copy (lightmap unwrap and ray casts); null for meshes made elsewhere
  std::shared_ptr<const MeshData> bind;   // skinned targets: the bind pose (the ray tracer takes indices and UVs from it)
  uint64_t contentHash = 0;               // of the vertex and index data (baked GI cache keys)
  // Skinned targets (GFX-5): the pose before the last Skin call, for motion vectors, and which call posed it.
  BufferHandle prevVertices;
  uint64_t poseSerial = 0;
  // Coarser levels of detail (GFX-7), made when the mesh is created: they share the vertex buffer and only thin out the indices
  // (level k + 1 = lods[k]). `error` is how far, in the mesh's own units, the level's surface can lie from the full one.
  // They arrive some frames later (Render3D/LodBuilder) and every copy of the mesh sees them.
  using Lod = Mesh3DLod;
  SharedList<Lod> lods;
};

struct Material3D {
  enum class Alpha { Opaque, Mask, Blend };
  Color baseColor{0.8f, 0.8f, 0.8f, 1};  // linear
  float metallic = 0, roughness = 0.5f;
  Color emissive{0, 0, 0, 1};            // linear, may exceed 1
  bool unlit = false;                    // output baseColor (x texture) as is: reference cards and patches
  bool doubleSided = false;
  Alpha alpha = Alpha::Opaque;
  float alphaCutoff = 0.5f, normalScale = 1, occlusionStrength = 1;
  // Optional maps (glTF layout): base colour (SRGBA8), metal/rough (G roughness, B metallic), tangent-space
  // normal, occlusion (R), emissive (SRGBA8).
  TextureHandle baseMap, metalRoughMap, normalMap, occlusionMap, emissiveMap;
  // Material kinds (GFX-3), each off at 0; on top of the standard surface or a graph's.
  float clearCoat = 0, clearCoatRoughness = 0.1f;          // a clear layer (car paint, lacquer)
  float subsurface = 0;                                    // skin: light wraps past the terminator
  Color subsurfaceColor{1.f, 0.35f, 0.2f, 1};              // linear: the colour that travels furthest under it
  float sheen = 0, sheenRoughness = 0.5f;                  // cloth: the soft rim of fibres (roughness 0.4 to 1)
  Color sheenColor{1, 1, 1, 1};
  float anisotropy = 0, anisotropyAngle = 0;               // hair, brushed metal: -1..1 along the tangent, turned by degrees
  // Parallax (GFX-6): a height map (R, white = the mesh surface, black = deepest) recessed `heightScale` metres into it.
  TextureHandle heightMap;
  float heightScale = 0.05f;
  // Material graph (Render3D/MaterialGraph): the compiled surface and its parameters. null = the standard surface. The renderer builds one
  // pipeline per graph hash (a frame at a time; until it is ready the standard one draws), reads `graphParams` (4 floats per parameter, in
  // graph->floats order) from a per-material block and binds `graphTex` (graph->textures order) at texture units 12 and up.
  std::shared_ptr<const MatCompiled> graph;
  std::vector<float> graphParams;
  TextureHandle graphTex[8];
};

struct DrawItem3D {
  const Mesh3D* mesh = nullptr;
  glm::mat4 model{1.f};
  Material3D material;
  uint8_t lod = 0;          // level of detail drawn (LOD coloration view); 0 = the full mesh (set by Render from the mesh's lods)
  bool lightmapped = false; // static GI (Tier 0-C): baked into a lightmap; used while mesh and placement stay the same
  bool sharp = false;       // GFX-5: never motion blurred (a first-person weapon)
  uint64_t key = 0;         // the same thing from frame to frame (motion vectors); 0 = found by mesh and order
};

struct Camera3D {
  glm::vec3 position{0, 2, 8}, target{0, 1, 0};
  glm::vec3 up{0, 1, 0};
  float fovY = 45.f;                     // degrees, vertical
  float nearZ = 0.1f, farZ = 500.f;
  float orthoSize = 0.f;                 // > 0: orthographic (2D, queue 2D-2), half the view height in world units; fovY is then unused
  glm::mat4 View() const;
  glm::mat4 Projection(float aspect) const;
};

// Point and spot lights (queue 3-4). Falloff: windowed inverse square, intensity 1 = the sun's 1 at 1 m.
struct LocalLight3D {
  glm::vec3 position{0}, direction{0, -1, 0}; // direction: where a spot light points
  Color color{1, 1, 1, 1};
  float intensity = 1, range = 10;
  bool spot = false;
  float innerAngle = 30, outerAngle = 45;      // full cone angles in degrees
  // Shadow map (3-4b): a spot light renders one atlas tile through its cone, a point light six (cube faces). Only
  // the tier's localShadows nearest lights that are on screen get one; the others light without shadows.
  bool castShadows = false;
  // Area lights (GFX-4). Rect: `width` along `right`, `height`, emitting to one side (`direction`); the caller also
  // sets spot with a wide cone, which is what bakes, fog and per-vertex lighting use. Tube: `length` along `right`.
  // `intensity` is the whole emitter's: far away it lights like a point light of the same intensity.
  uint8_t area = 0; // 0 point or spot, 1 rect, 2 tube
  float width = 1, height = 1, length = 1, radius = 0.05f;
  glm::vec3 right{1, 0, 0};
  bool reference = false;      // tests: integrate the emitter with many samples instead of the formulas
  bool contactShadows = false; // short screen-space shadows where things touch (High and up)
};

// Procedural sky drawn behind everything; also the ambient light and the reflections (queue 3-4).
struct SkyBackground3D {
  bool draw = false;                           // false: keep the clear colour, ambient from Light3D sky/ground
  Color zenith{0.16f, 0.32f, 0.62f, 1}, horizon{0.62f, 0.70f, 0.80f, 1}, ground{0.20f, 0.18f, 0.16f, 1}; // linear
  float intensity = 1, sunSize = 1.5f;         // sun disk in degrees (0 = none)
  // GFX-1: with `atmosphere` the colours above were worked out from the hour (SceneView), and the sky gets a glow round the sun
  // and, from `cloudCoverage` > 0, a slab of clouds that also shades the ground.
  bool atmosphere = false;
  float cloudCoverage = 0.f, cloudDensity = 1.f;
  float cloudOffsetX = 0.f, cloudOffsetZ = 0.f; // metres the wind has carried the clouds
  float cloudBase = 1100.f, cloudThickness = 1500.f;
};

// Decals (GFX-14): a box that paints the surfaces inside it (colour, normal) along its local +Z axis.
struct Decal3D {
  glm::mat4 model{1.f};           // the box: unit cube scaled by the decal's size, placed
  Color color{1, 1, 1, 1};        // multiplies the base map; alpha = opacity (fades included)
  float fadeAngle = 75.f;         // degrees: surfaces turned further away than this from the decal's face fade out (no stretching at edges)
  float normalScale = 1.f;
  int32_t order = 0;              // higher is drawn over lower
  bool paintSurface = false;      // the material's roughness and metallic are mixed into the surface below too
  float roughness = 0.5f, metallic = 0.f;
  TextureHandle baseMap, normalMap;
};

struct Light3D {
  glm::vec3 toLight{0.3f, 1.f, 0.5f};    // direction toward the light (normalised in the shader)
  Color color{1, 1, 1, 1};
  float intensity = 2.5f;
  Color sky{0.3f, 0.36f, 0.45f, 1}, ground{0.1f, 0.09f, 0.08f, 1}; // ambient hemisphere (linear) without a sky
  bool shadows = false;                  // directional shadow map fitted to the camera
  bool contactShadows = false;           // the sun's screen-space contact shadows (GFX-4, High and up)
  float contactLength = 0.25f;           // metres they reach
  float shadowDistance = 40.f;           // metres from the camera that get shadows
  std::vector<WaterSurface3D> waters;    // Water components (GFX-2)
  std::vector<LocalLight3D> locals;      // per pixel: up to the tier's maxLights (<= kMaxClusteredLights); per vertex: first 16
  SkyBackground3D background;
  // World Settings (2-6). Fog: colour = mix(fogColor, surface, exp(-fogDensity * metres past fogStart)); 0 = off.
  // Not applied to probe and lightmap captures (they are lighting, not the view).
  float fogDensity = 0, fogStart = 0;
  Color fogColor{0.62f, 0.70f, 0.80f, 1}; // linear
  float exposure = 1;                     // times the quality tier's exposure
  PostEffects3D post;                     // post-process volumes at the camera (E-6)
  // Light shafts / god rays (E-7, Unreal's): sky seen around the sun streaks toward the camera, blocked by
  // geometry. 0 = off; the sun's colour and intensity tint them.
  float shafts = 0;
  std::vector<Decal3D> decals;            // GFX-14
};
constexpr int kMaxLocalLights = 16;        // per-vertex lighting (low tier), uniform buffer
constexpr int kMaxClusteredLights = 1024;  // per-pixel lighting, storage buffer (Forward+, 3-5b)
constexpr int kClusterX = 16, kClusterY = 9, kClusterZ = 24; // screen tiles and depth slices (logarithmic)

Color SrgbToLinear(uint8_t r, uint8_t g, uint8_t b); // exact sRGB transfer function
// World point -> pixel in a w x h target (x from the left, y from the BOTTOM, like the render target rows).
// false when the point is behind the camera.
bool ProjectToPixel(const Camera3D& cam, int32_t w, int32_t h, const glm::vec3& p, float& px, float& py);

struct ImportedModel;

// A glTF model on the GPU: one mesh per primitive, materials with their textures.
struct Model3D {
  std::vector<Mesh3D> meshes;            // per ImportedModel primitive (empty mesh = skipped primitive)
  std::vector<Material3D> materials;     // per primitive (default material when it had none)
  std::vector<TextureHandle> textures;
  struct Instance { int mesh; glm::mat4 world; };
  std::vector<Instance> instances;
  glm::vec3 boundsMin{0}, boundsMax{0};
};

// Editor additions to a render (queue 3-2).
// Reflection probe (GI Tier 0): the scene seen from `position`, prefiltered by roughness for reflections and
// reduced to SH9 for diffuse light. Objects whose centre is inside the box use it; box projection makes a
// room's reflections line up with its walls. Index 0 is always the sky.
struct ReflectionProbe3D {
  glm::vec3 position{0}, boxMin{-5}, boxMax{5};
  bool boxProjection = true;
  float intensity = 1;
};
constexpr int kMaxProbes = 7; // + the sky

// Lightmap bake settings (GI Tier 0-C, see Render3D/Lightmap.h).
struct LightmapSettings {
  float texelsPerMeter = 12;
  int samples = 64;       // rays per texel and bounce (rounded to a square for stratification)
  int bounces = 2;
  int maxSize = 2048;     // atlas side limit; the density drops to fit
  int padding = 2;        // texels between charts
};

// Light probe volume (GI Tier 0-B): a grid of SH9 irradiance probes filling a box, one probe at the centre of each
// cell. Surfaces inside the box blend the 8 nearest probes per pixel (trilinear) for their diffuse light, so the
// light changes across a floor or wall instead of being one value per object. Reflections still use the probes above.
struct ProbeVolume3D {
  glm::vec3 boxMin{-5}, boxMax{5};
  glm::ivec3 count{4, 2, 4}; // probes along x, y, z (each 1..16)
  float intensity = 1;
};

// What the picture shows (render pass viewer, queue 3-8). Data views skip tone mapping and post effects.
// What the picture shows (queue 3-8; UE-like view modes, round 7). The numbers are the shader's; new ones go last.
enum class DebugView {
  Lit, Albedo, Normal, Roughness, Metallic, Depth, Shadow, Indirect, Cascades, AO, LightCount,
  Unlit,          // base colour + emissive, no lighting
  LightingOnly,   // grey 0.5 surfaces, no normal maps, all the lighting
  DetailLighting, // grey 0.5 surfaces with their normal maps
  Reflections,    // every surface a smooth mirror: what the probes / sky give it
  Emissive,       // emissive light only
  Wireframe,      // triangle edges, also the hidden ones, on black
  Overdraw,       // how many surfaces each pixel draws (shader complexity / overdraw heat map)
  TexelDensity,   // base map texels per metre (green ~512), on a UV checker
  LodColor,       // LOD level of each object (terrain chunks and trees; meshes without LODs are LOD 0)
  Motion,         // motion vectors (TAA's)
  Count
};
const char* DebugViewName(DebugView v); // "Lit", "Albedo", ...
// The menu groups (UE-like): 0 modes, 1 buffer visualisation, 2 optimisation, 3 debug.
int DebugViewGroup(DebugView v);
const char* DebugViewKey(DebugView v); // its shortcut in the Scene view ("Alt+4"), "" if none
// Heat maps get a legend: its colour stops (display sRGB, 0..1) and labels; empty for other views.
struct DebugLegend { std::vector<Color> colors; std::vector<std::string> labels; std::string title; };
DebugLegend DebugViewLegend(DebugView v);

struct RenderExtras {
  bool grid = false;             // ground grid at y = 0: 1 m and 10 m lines, red X axis and blue Z axis lines, fades out
  std::vector<size_t> outlined;  // indices into the item list: drawn with a selection outline, visible through walls
  DebugView view = DebugView::Lit;
  bool wireframe = false;        // triangle edges over the picture
  bool linearOutput = false;     // write linear light into an RGBA16F target (probe captures), no display curve
  bool noMotionBlur = false;     // the editor's scene view (GFX-5)
  // Drawn inside the scene pass after the scene (particles, 6-VFX): the HDR target with its depth, linear light,
  // before bloom and tone mapping. Draws with depth test and no depth writes.
  std::function<void(const glm::mat4& view, const glm::mat4& proj)> transparent;
  bool needDepth = false; // make the depth prepass for `transparent` (soft particles, particle depth collision)
};

// What the last Render() did (stats overlay, `bdg render stats`).
std::string RenderCpuPhases(); // BDG_CPU_PROFILE: the last Render call's CPU time by phase (text)
struct RenderStats {
  int32_t w = 0, h = 0, msaa = 1, shadowMap = 0, localLights = 0, shadowCasters = 0;
  uint32_t draws = 0;
  uint64_t triangles = 0;
  bool toneMap = false, fxaa = false, bloom = false;
  DebugView view = DebugView::Lit;
  struct Pass { const char* name; double ms; };
  std::vector<Pass> passes; // GPU time per pass of the newest finished frame (empty until one is ready)
  float renderScale = 1.f;  // GFX-8: share of the target's size the scene was drawn at (w, h above are that size)
  int32_t outW = 0, outH = 0;
  size_t occluded = 0;
  uint64_t trianglesSaved = 0; // triangles the levels of detail left out (GFX-7)
  uint32_t lodCounts[4] = {};  // objects drawn at the full mesh and at each of three coarser levels      // objects left out because the previous frames' depth hides them (GFX-7)
  uint32_t sceneDraws = 0;  // draw calls of the scene pass (with instancing: one per run of alike objects)
  size_t objects = 0;       // objects drawn in the scene pass
  size_t graphMaterials = 0, graphPending = 0; // distinct material graphs drawn / still being built (drawn with the standard surface meanwhile)
  size_t culled = 0;        // objects outside the camera frustum (not drawn)
  size_t shadowCulled = 0;  // opaque objects outside the light's frustum (not drawn into the shadow map)
  size_t lightmapped = 0;   // objects drawn with a baked lightmap
  int cascades = 0;         // shadow cascades drawn (3-5b)
  bool ssao = false;        // screen-space ambient occlusion pass ran (3-5b)
  bool shafts = false;      // light shafts were drawn (E-7): the sun was on or near the screen
  float sunU = 0, sunV = 0; // where the sun was on the picture (0..1, from the bottom left)
  bool clustered = false;   // Forward+ light lists were used (3-5b)
  uint32_t clusterRefs = 0, clusterMax = 0, clustersUsed = 0; // light references, most lights in one cluster, clusters with any
  int anisotropy = 1;       // texture filtering used (3-5b)
  size_t blobs = 0;         // blob shadows drawn (low tier)
  bool grading = false;     // colour grading table applied
  int localShadows = 0;     // point / spot lights drawn with a shadow map (3-4b)
  int localShadowTiles = 0, localShadowTile = 0; // atlas tiles used (spot 1, point 6) and their size in pixels
  int localShadowSkipped = 0; // shadow-casting lights over the tier's limit (or off screen): lit without shadows
  bool taa = false;         // temporal anti-aliasing ran (round 6)
  bool taaHistory = false;  // ... and blended with an earlier frame (false right after a camera cut)
  uint32_t decals = 0;
  bool gpuCull = false;     // GFX-15: the opaque objects were picked on the GPU and drawn indirectly
  uint32_t gpuCullLag = 0;  // frames the counts (objects, triangles) of the GPU culling are late: they are read back without stalling      // GFX-14: decals painted
  bool rtGi = false;        // GFX-11: fine indirect light from rays replaced the probe light (and SSAO)
  bool rtGiGpu = false;     // ... and the rays ran on the ray tracing GPU
  bool rtReflect = false;   // GFX-10: reflections from rays were blended in
  bool rtReflectGpu = false; // ... and the rays ran on the ray tracing GPU
  double rtReflectMs = -1;   // GPU time of a recent ray dispatch
  double rtReflectCpuMs = 0; // CPU time of the reflection step (scene, rays, accumulation)
  uint32_t rtPending = 0;    // meshes not in the traced scene yet (built a few per frame)
  bool rtShadow = false;     // GFX-13: the sun's shadows came from rays
  double rtShadowCpuMs = 0;  // CPU time of that step
  bool ssr = false;         // screen-space reflections were traced (round 6; not on the first frame after a cut)
  bool volumetricFog = false; // the froxel fog ran (round 6)
  bool dynamicGI = false;     // GI Tier 1 updated the probe volume this frame (round 6)
  float jitterX = 0, jitterY = 0; // this frame's sub-pixel offset (pixels)
};

class DynamicGI;
class RtReflect;
class GpuShadowCull;
namespace rt {
class VulkanRT;
}
struct DdsImage;
class Renderer3D {
public:
  // The surface hook (material graph): the scene fragment shader with `surfaceFn` (GLSL defining `Surface EvalSurface()`, see the
  // comment above kSurfaceStruct in Renderer3D.cpp) in place of the standard PBR surface; empty = the standard one.
  static std::string FragmentSource(const std::string& surfaceFn = {});
  // The scene vertex shader; with a graph's `vertexFn` (MAT-1, its WorldOffset) the vertices move before anything else reads them. Without one: as before.
  static std::string VertexSource(const std::string& vertexFn = {});
  static std::string DefaultSurfaceFn(); // the standard surface function (what a graph replaces)
  // Builds the scene shader with `surfaceFn` on the GPU driver and drops it again: true = it compiles and links (checks; a material
  // that fails here keeps its last good shader). Needs Init.
  bool CompileSurface(const std::string& surfaceFn, std::string* log = nullptr, const std::string& vertexFn = {}); // (vertexFn: MAT-1, also the graph's shadow vertex shader)

  bool RayTracingAvailable() { return GpuRays(); } // can the ray traced effects show here (made at the first ask)
  bool Init(RHI& rhi);
  void Shutdown();
  Mesh3D CreateMesh(const MeshData& data, bool autoLods = true); // autoLods false: the caller has its own levels (terrain chunks)
  void DestroyMesh(Mesh3D& mesh);
  Model3D UploadModel(const ImportedModel& model);
  // The same in steps, so that a big model can go up over several frames: the textures, then one primitive at a time
  // (in order), then the instances.
  Model3D BeginModel(const ImportedModel& model);
  void AddModelPrimitive(Model3D& m, const ImportedModel& model, size_t index);
  void FinishModel(Model3D& m, const ImportedModel& model);
  void DestroyModel(Model3D& model);
  // GPU skinning (7-1): a skinned primitive keeps its bind-pose vertices and skin weights on the GPU (SkinSource);
  // each instance owns a Mesh3D (CreateSkinTarget) whose vertices a compute pass rewrites from that instance's joint
  // matrices (a storage buffer of mat4, skin[j] = jointModel * inverseBind). Every pass and quality tier then draws it
  // like any other mesh. Call SkinBarrier once after the Skin calls of a frame, before rendering.
  struct SkinSource { BufferHandle vertices, skin; uint32_t vertexCount = 0; };
  SkinSource CreateSkinSource(const MeshData& bind, const std::vector<SkinVertex>& skin);
  void DestroySkinSource(SkinSource& source);
  Mesh3D CreateSkinTarget(const MeshData& bind);
  bool Skin(const SkinSource& source, BufferHandle joints, Mesh3D& target);
  void SkinBarrier();
  uint64_t SkinnedVertices() const { return skinnedVertices_; } // since Init (test hook)
  // Adds every instance of the model, placed by `placement` (model space -> world).
  static void AppendModel(const Model3D& model, const glm::mat4& placement, std::vector<DrawItem3D>& items);
  // Draws the items into rt (cleared to `clear`, given in display/sRGB values like UI colours).
  void Render(RenderTargetHandle rt, int32_t w, int32_t h, const Camera3D& cam, const Light3D& light,
              const std::vector<DrawItem3D>& items, Color clear, const RenderExtras* extras = nullptr,
              const QualitySettings* quality = nullptr); // nullptr: ReferenceQuality()
  // rt must be single-sampled with depth (RHI::CreateRenderTarget(w, h, 1)); MSAA happens inside.
  void NewFrame() { draws_ = 0; triangles_ = 0; } // stats count every Render() since the last call
  // World normal (rgb) and view depth (a; nothing there: 65000) of the opaque objects, this Render()'s; invalid when
  // the prepass did not run (RenderExtras::needDepth asks for it). For `transparent`.
  TextureHandle SceneGeometry() const { return geoDrawn_ ? rhi_->RenderTargetColor(geoRT_) : TextureHandle{}; }
  uint32_t DrawsLastFrame() const { return draws_; }
  uint64_t TrianglesLastFrame() const { return triangles_; }
  const RenderStats& Stats() const { return stats_; }
  // Tests (GFX-15): the objects the camera pass drew as (item index, level of detail). The CPU path keeps its list when `debugCullCapture` is set; the GPU path
  // reads its lists back (waiting for the GPU), so the two can be compared as sets.
  bool debugCullCapture = false;
  std::vector<std::pair<uint32_t, uint8_t>> debugCpuOpaque;
  bool GpuCullSurvivors(std::vector<std::pair<uint32_t, uint8_t>>& out);
  // Reflection probes (GI Tier 0). SetProbes replaces the list (unbaked probes are not used); BakeProbes captures
  // every probe from the current scene: each call adds one bounce of light. Returns how many were baked.
  void SetProbes(const std::vector<ReflectionProbe3D>& probes);
  int BakeProbes(const std::vector<DrawItem3D>& items, const Light3D& light);
  int BakedProbes() const { return bakedProbes_; }
  // Probe volume (GI Tier 0-B): nullptr removes it. Baked by BakeProbes together with the reflection probes.
  void SetVolume(const ProbeVolume3D* volume);
  // Colour grading (3-5b): nullptr or neutral settings remove it. Rebuilds the table only when the settings change.
  void SetColorGrading(const ColorGrading3D* grading);
  int VolumeProbes() const { return volumeBaked_ ? volume_.count.x * volume_.count.y * volume_.count.z : 0; }
  // GI Tier 1 (round 6): the traced probe grid, or null before a high / ultra render with a probe volume.
  const DynamicGI* TracedGI() const ;  // waits for the rays of the last frame
  // A DDS texture (Core/DDS.h): its blocks uploaded as they are when the driver has the format, else decoded to
  // RGBA8 level by level. srgb: colour data (base colour, emissive); normal and data maps are linear.
  TextureHandle UploadDDS(const DdsImage& img, bool srgb, bool repeat = true, bool nearest = false);
  uint64_t DdsUploaded() const { return ddsUploaded_; } // DDS textures uploaded as blocks / decoded first
  uint64_t DdsDecoded() const { return ddsDecoded_; }
  // Test hook: the volume's diffuse light (ambient / pi) at a point for a normal, from the baked coefficients (CPU).
  glm::vec3 VolumeIrradiance(const glm::vec3& p, const glm::vec3& n) const;
  // Lightmaps (GI Tier 0-C): bakes the items marked `lightmapped` (CPU rays, see Render3D/Lightmap.h). Bake them
  // before the probes so the probes see the lightmapped surfaces. Returns how many objects got a lightmap.
  int BakeLightmaps(const std::vector<DrawItem3D>& items, const Light3D& light, const LightmapSettings& settings = {});
  void ClearLightmaps();
  int LightmappedObjects() const { return (int)lightmaps_.size(); }
  std::string DescribeLightmaps() const; // "7 objects, atlas 512x384, 12.0 texels/m, 41230 texels, 1840 ms"
  // Test hook: the baked value (ambient / pi) of the covered texel nearest to p whose normal is within ~45 deg of n.
  bool LightmapAt(const glm::vec3& p, const glm::vec3& n, glm::vec3& value) const;
  // Baked GI cache (GI Tier 0-D, Render3D/GICache.cpp). GIInputHash covers everything a bake depends on: the items
  // (meshes, placements, materials, lightmap flags), the light, the probes and volume set now, the lightmap settings.
  // SaveGI writes what is baked now; LoadGI restores it when the file's hash matches (lightmaps are matched to the
  // items again by mesh and placement). Runtime builds only load; the editor bakes and saves.
  uint64_t GIInputHash(const std::vector<DrawItem3D>& items, const Light3D& light, const LightmapSettings& settings = {}) const;
  bool SaveGI(const std::string& path, uint64_t inputHash, std::string* error = nullptr) const;
  bool LoadGI(const std::string& path, const std::vector<DrawItem3D>& items, uint64_t inputHash, std::string* error = nullptr);
  // `bdg gi diagnose` (text, one finding per line): probes inside objects, light leak suspects between volume
  // probes, lightmap coverage, memory, bake times, and what to change.
  std::string DiagnoseGI(const std::vector<DrawItem3D>& items) const;
  std::string giCacheNote; // "loaded <path>" / "saved <path>" / "none": shown by DiagnoseGI
  // Test hooks: one face of a probe's mirror-sharp level (0 = sky), RGB linear, and its SH9 (ambient / pi).
  bool ReadProbeFace(int probe, int face, std::vector<float>& rgb, int& size);
  const float (&ProbeSH(int probe) const)[9][3] { return probeSH_[probe]; }
  std::string DescribePasses() const; // "shadow 0.21 ms | scene 0.80 ms | ..." (GPU)
  std::string DescribeStats() const;  // resolution, MSAA, draws, triangles, lights, shadow casters, post

private:
  RHI* rhi_ = nullptr;
  PipelineHandle opaque_, twoSided_, blend_;
  // Graph materials: one set of pipelines per graph hash, built at most one hash per frame (state 0 pending, 1 ready, 2 failed)
  struct GraphPipes { PipelineHandle opaque, twoSided, blend, shadow, prepass, prepassTwo; int state = 0; bool masked = false; std::string surfaceFn; std::string vertexFn; /* MAT-1: the WorldOffset function: its objects move in the scene, depth and shadow passes */ };
  std::unordered_map<uint64_t, GraphPipes> graphPipes_;
  BufferHandle matParamBuffer_;
  size_t matParamCapacity_ = 0;
  void BuildGraphPipes(GraphPipes& gp);
  BufferHandle frameUbo_, objectBuffer_, instanceIds_; // object constants (storage buffer), per-pass object index lists
  size_t objectCapacity_ = 0, indexCapacity_ = 0;
  TextureHandle white_;
  uint32_t draws_ = 0;
  uint64_t triangles_ = 0;
  // Editor passes: grid plane, selection mask (own target) and the outline drawn from it.
  PipelineHandle grid_, mask_, outline_, sky_, clouds_, shadowPipe_;
  BufferHandle lightsUbo_;
  RenderTargetHandle shadowRT_, noShadowRT_; // shadow atlas (one tile per cascade, size by tier); 1x1 stand-in when off
  // Occlusion culling (GFX-7): the depth of the finished frame, shrunk to a small farthest-depth picture, comes back a frame or two
  // late; the next frames test object boxes against it (in the matrix it was drawn with). One state per render target.
  struct OcclusionState {
    RenderTargetHandle rt;
    int32_t w = 0, h = 0;
    uint32_t slots[3] = {};
    struct Pending { bool used = false; glm::mat4 vp{1.f}; glm::vec3 pos{0.f}; glm::vec3 fwd{0.f, 0.f, -1.f}; uint64_t frame = 0; } pend[3];
    uint64_t frame = 0;
    std::vector<float> depth;      // RGBA floats of the newest arrived picture (red: the farthest view depth in the cell)
    int32_t depthW = 0, depthH = 0;
    glm::mat4 depthVP{1.f};
    glm::vec3 depthPos{0.f}, depthFwd{0.f, 0.f, -1.f};
    uint64_t depthFrame = 0;
  };
  std::unordered_map<uint32_t, OcclusionState> occlusion_;
  std::unordered_map<uint64_t, uint8_t> lodState_; // the level each object drew last frame (hysteresis)
  PipelineHandle occReduce_;
  // Reflections of what is off screen (GFX-10): a half-size image of ray results (Render3D/RtReflect), accumulated over frames
  // (reprojected by the surface's own motion) and blurred a little where depth and normal agree; the scene shader mixes it in
  // between the SSR and the probe. One state per render target.
  struct RtState {
    TextureHandle rays;                // what the tracer wrote: rgb radiance, a = +-stamp of the frame (rows are updated one by one)
    RenderTargetHandle acc[2], blur;
    int32_t w = 0, h = 0;
    int cur = 0;
    glm::mat4 prevVP{1.f};
    glm::vec3 prevPos{0.f}, prevFwd{0.f, 0.f, -1.f};
    bool valid = false;
    uint32_t frame = 0, sceneAge = 0;
    RtDenoise::View denoise; // the reflections (GFX-12)
    TextureHandle shared; // the same image written by the ray tracing GPU (an rt::SharedImage)
    uint32_t sharedId = 0;
    TextureHandle surface; // GFX-13: the prepass as the ray tracing GPU reads it
    uint32_t surfaceId = 0;
    uint32_t buildFrames = 0; // while the traced scene is still being built a few meshes per frame
    double buildWorst = 0;    // the longest such step (CPU ms)
  };
  bool GpuRays(); // ray tracing beside OpenGL (GFX-9), made at the first use; false when this machine cannot
  std::shared_ptr<rt::VulkanRT> vk_;
  bool vkTried_ = false;
  // GFX-15: the camera pass's opaque objects picked by a compute shader and drawn by indirect draws. The grouping (which objects share a
  // draw: mesh, pipeline, maps) and the world boxes are kept from frame to frame while their hashes stay the same.
  struct GpuGroup {
    uint64_t layoutHash = 0, dataHash = 0;
    size_t items = 0, slots = 0;
    struct GRun { uint32_t item, first, count, lod; }; // a stretch of the instance stream for the objects of one group drawn at one level of detail
    std::vector<GRun> runs;
    std::vector<int32_t> runOf; // per item: the first run of its group, -1 = not in the camera's opaque list
    BufferHandle bounds, commands, ids, table, state; // table: per group the number of levels and their errors; state: the level each object had last frame
    size_t boundsCap = 0, commandsCap = 0, idsCap = 0, tableCap = 0, stateCap = 0;
    TextureHandle occTex; // the newest depth picture for the occlusion test
    int32_t occW = 0, occH = 0;
    uint64_t occFrame = 0;
    float minY = 0.f;          // the lowest world box among the objects with one (shadow sweeps), kept with the boxes
    uint64_t objKey = 0;       // hash of everything this frame's object constants are made from (see objectsHash_)
    uint32_t reads[3] = {};    // buffer readbacks of the run counts, three in flight
    uint32_t readNext = 0;
    uint64_t shownObjects = 0, shownTriangles = 0; // the newest counts that have arrived (a frame or two late)
    bool prevIsCurrent = false; // the buffer of last frame's placements holds this frame's too (nothing moved for two frames): it is not written again
  };
  GpuGroup gpuCam_, gpuShadow_;
  int gpuAutoSkip_ = 0;     // frames the automatic GPU culling stays off after finding the scene a poor fit (many runs, few objects each)
  bool softwareGl_ = false; // the GL renderer is a software rasteriser (llvmpipe, WARP): the automatic GPU culling stays off
  uint64_t objectsHash_ = 0; // the object constants in the GPU buffer were made from items with this hash (GFX-15: not made again while it stays)
  PipelineHandle gpuCull_;
  BufferHandle gpuCullUbo_;
  PipelineHandle decalA_, decalN_;     // GFX-14: albedo and normal passes of the decal boxes (vertex pulling, no depth test: the prepass depth is read)
  RenderTargetHandle decalAlbedo_, decalNormal_;
  int32_t decalW_ = 0, decalH_ = 0;
  BufferHandle decalFrame_, decalData_;
  std::unordered_map<uint32_t, RtState> rtRefl_, rtGi_; // the same stages for the reflections (GFX-10) and the fine indirect light (GFX-11)
  PipelineHandle rtAccum_, rtBlur_;
  RtDenoise rtDenoise_;
  std::unordered_map<uint32_t, RtState> rtShadows_; // GFX-13: the sun by ray, full size
  BufferHandle rtUbo_;
  std::shared_ptr<RtReflect> rtReflect_;
  std::shared_ptr<GpuShadowCull> gpuShadowCull_; // GFX-15: the shadow casters of each cascade picked on the GPU
  int32_t shadowSize_ = 0, shadowTiles_ = 0;
  glm::mat4 shadowTileVP_[4];     // the matrix each cascade tile was last drawn with (the far tiles are redrawn every 2nd and 3rd frame)
  int shadowTileAge_[4] = {};
  bool shadowTilesOK_ = false;    // the tiles hold a finished picture
  glm::mat4 cascadeVP_[4]{};
  // Point / spot shadows (3-4b): one depth atlas of square tiles, a light-space matrix per tile (storage buffer).
  RenderTargetHandle localShadowRT_;
  int32_t localShadowW_ = 0, localShadowH_ = 0;
  BufferHandle localShadowBuffer_;
  size_t localShadowCapacity_ = 0;
  BufferHandle shadowPassUbo_;
  // Post-processing: HDR scene, LDR copy for FXAA, bloom chain (half size down to 1/32).
  PipelineHandle toneMap_, fxaa_, bloomDown_, bloomUp_;
  // Auto exposure (E-6): the picture's log luminance on a 32x32 target, then per output target a 1x1 average that
  // moves toward it over time (two 1x1 targets swapped each frame).
  PipelineHandle lum_, adapt_, dof_, shafts_;
  RenderTargetHandle lumRT_, dofRT_, shaftRT_;
  int32_t shaftW_ = 0, shaftH_ = 0;
  int32_t dofW_ = 0, dofH_ = 0;
  struct Adapt { RenderTargetHandle rt[2]; int cur = 0; double last = 0; bool primed = false; };
  std::unordered_map<uint32_t, Adapt> adapt_s;
  // Temporal state per output target (round 6, TAA / SSR): the previous frame's resolved colour, its camera, the
  // objects' previous placements (by mesh and occurrence), and the jitter sequence.
  struct Temporal {
    RenderTargetHandle hist[2], out, velocity, prevColor; // prevColor: SSR without TAA
    int targets = 0; // 1: TAA history, 2: velocity (also motion blur)
    int cur = 0, w = 0, h = 0;
    glm::mat4 prevVP{1.f};
    glm::vec3 prevPos{0}, prevFwd{0, 0, -1};
    bool valid = false;
    uint32_t jitterIndex = 0;
    std::unordered_map<uint64_t, glm::mat4> prevModels;
    int32_t ow = 0, oh = 0; // the output size the history has (GFX-8: w, h are the size the scene is drawn at)
    float scale = 0, gpuMs = 0; // dynamic resolution: the share in use and the last measured frame
    int since = 0;
    std::unordered_map<const Mesh3D*, uint64_t> poses; // the skin pose this view drew last
  };
  std::unordered_map<uint32_t, Temporal> temporal_;
  PipelineHandle velocity_, taa_, sharpen_, copy_;
  PipelineHandle taaUp_;            // GFX-8
  RenderTargetHandle opaqueRT_;    // the picture before anything without motion vectors (water, glass, particles)
  int32_t opaqueW_ = 0, opaqueH_ = 0;
  PipelineHandle velocitySkin_, blurPrep_, blurTile_, blurNeighbor_, blurGather_; // GFX-5
  RenderTargetHandle blurRT_[4];                                                  // prepared velocity, tiles, neighbours, result
  int32_t blurW_ = 0, blurH_ = 0;
  uint64_t poseCounter_ = 0;
  bool keepPose_ = false; // the last Render wanted motion vectors: Skin keeps the pose it replaces
  // GI Tier 1 (round 6): the traced probe grid and its visibility buffer
  std::shared_ptr<DynamicGI> dynGI_;
  std::shared_ptr<DynamicGI> bakedGI_; // the converged trace the baked volume came from (its visibility data, CPU lookups)
  BufferHandle visBuffer_;
  size_t visCapacity_ = 0;
  bool dynamicGIOn_ = false, dynamicGIFrame_ = false;
  uint64_t giRebuilds_ = 0, giSceneAge_ = 30; // frames since the traced scene was rebuilt
  uint64_t ddsUploaded_ = 0, ddsDecoded_ = 0;
  std::unordered_map<uint32_t, glm::vec3> textureMean_; // GI Tier 1: base / emissive maps' mean colours (tint)
  // Volumetric fog (round 6): froxel media and accumulation buffers, the fogged picture
  PipelineHandle fogLight_, fogIntegrate_, fogApply_;
  BufferHandle fogUbo_, fogMedia_, fogAccum_;
  size_t fogCapacity_ = 0;
  RenderTargetHandle fogRT_;
  int32_t fogW_ = 0, fogH_ = 0;
  BufferHandle temporalUbo_, prevModelBuffer_;
  size_t prevModelCapacity_ = 0;
  void ReleaseTemporal(Temporal& t);
  uint32_t postFrame_ = 0; // grain seed
  // SSAO (3-5b): normals + view depth of opaque objects (full size), occlusion and its blur (half size).
  PipelineHandle prepass_, prepassTwo_, ssao_, aoBlur_;
  PipelineHandle skin_;          // 7-1 compute skinning
  PipelineHandle water_, waterSimple_, underwater_; // GFX-2
  BufferHandle waterGrid_, waterUbo_;
  uint32_t waterVerts_ = 0;
  RenderTargetHandle waterRT_; // the picture behind the water (refraction)
  int waterW_ = 0, waterH_ = 0;
  void DrawWater(const Light3D& light, const glm::vec3& eye, int w, int h, bool full, bool ssr);
  uint64_t skinnedVertices_ = 0;
  RenderTargetHandle cloudRT_; // the clouds, half size
  int cloudW_ = 0, cloudH_ = 0;
  RenderTargetHandle geoRT_, aoRT_[2];
  bool geoDrawn_ = false; // this Render() made geoRT_
  int32_t geoW_ = 0, geoH_ = 0;
  BufferHandle ssaoUbo_;
  // Forward+ (3-5b): every per-pixel light (4 vec4 each) and the cluster lists (first, count per cluster; indices).
  BufferHandle lightBuffer_, clusterBuffer_;
  TextureHandle gradingLut_, blobTex_; // 32^3 grading table; radial spot for blob shadows
  uint64_t gradingKey_ = 0;
  Mesh3D blobQuad_;
  size_t lightCapacity_ = 0, clusterCapacity_ = 0;
  BufferHandle postUbo_;
  RenderTargetHandle hdrRT_, ldrRT_;
  int32_t hdrW_ = 0, hdrH_ = 0, hdrSamples_ = 0;
  static constexpr int kBloomLevels = 5;
  RenderTargetHandle bloom_[kBloomLevels];
  int32_t bloomW_ = 0, bloomH_ = 0;
  QualitySettings lastQuality_;
  PipelineHandle wire_, wireXray_;
  // View modes (round 7): per-pixel overdraw count, the heat map / motion colouring passes and their targets
  PipelineHandle overdraw_, overdrawHeat_, motionViz_;
  RenderTargetHandle overdrawRT_, debugRT_;
  int debugW_ = 0, debugH_ = 0;
  RenderStats stats_;
  // Image-based lighting: probe 0 = the sky, 1..kMaxProbes = captured probes, one cube map array.
  static constexpr int kEnvSize = 128, kEnvLevels = 5;
  PipelineHandle skyCube_, prefilter_;
  BufferHandle probesUbo_, prefilterUbo_;
  TextureHandle envArray_, scratchCube_;
  RenderTargetHandle captureRT_;
  uint64_t skyKey_ = 0;
  std::vector<ReflectionProbe3D> probes_;
  int bakedProbes_ = 0;
  float probeSH_[kMaxProbes + 1][9][3] = {};
  void BakeSky();
  void PrefilterInto(int layer);      // scratchCube_ (with mips) -> envArray_ layer, all roughness levels
  void ComputeSH(int probe);          // scratchCube_ -> probeSH_[probe]
  bool ComputeSHFrom(TextureHandle cube, int level, float out[9][3]); // a cube's mip level -> SH9 (ambient / pi)
  // The scene seen from `at` into the six faces of `cube` (mip 0) through `rt` (size x size, linear light).
  void CaptureCube(const glm::vec3& at, RenderTargetHandle rt, int size, TextureHandle cube, const std::vector<DrawItem3D>& items,
                   const Light3D& light);
  // Probe volume: small captures (kVolumeSize per face), SH9 per probe in a storage buffer (9 vec4 per probe).
  static constexpr int kVolumeSize = 32, kMaxVolumeProbes = 16 * 16 * 16;
  ProbeVolume3D volume_;
  bool hasVolume_ = false, volumeBaked_ = false;
  ProbeVolume3D volumeUser_;  // what SetVolume was given (volume_.count may be denser while Tier 1 traces it)
  glm::vec3 autoLo_{0}, autoHi_{0}; // the scene's opaque bounds for the auto volume
  glm::vec3 GITextureMean(TextureHandle t);
  void BindBakedVisibility();
  DynamicGI ConvergedTrace(const std::vector<DrawItem3D>& items, const Light3D& light); // the volume traced until it settles (bakes)
  bool visFromTrace_ = false; // the visibility buffer holds the traced tier's data
  int skyBakeWait_ = 0;     // frames before the sky probe may be baked again while the sun moves (GFX-1)
  uint64_t shadowKey_ = 0;  // what the shadow map holds: cascades, casters (GFX-7)
  uint64_t skinSerial_ = 0; // counts skinning passes (a posed mesh changes its shadow without changing its address)
  float giRayUs_ = 1.f;     // microseconds one traced ray costs (smoothed), to size the quick and refining sweeps
  float giSettle_ = 0;      // work left of the refining sweeps after the quick ones, in full frames of them (a slow scene does a part per frame)
  // The settled state's rays are traced on a worker: started at the end of Render, finished at the start of the next
  // one's GI part (so what the frame uploads never depends on the timing). Off on the web (no threads) and with BDG_GI_SYNC.
  bool giAsync_ =
#ifdef __EMSCRIPTEN__
      false;
#else
      std::getenv("BDG_GI_SYNC") == nullptr;
#endif
  int giJobProbes_ = 0;
  float giJobHysteresis_ = 0;
  const Light3D* giJobLight_ = nullptr; // this frame's light while a worker start is pending
  int giJobRays_ = 0;
  void FinishGiJob();
  void StartGiJob();
  float giBoost_ = 0;        // work left of the quick sweeps after a sudden light change, counted the same way
  glm::vec4 giLightKey_{0}; // the light the probes were last traced with (direction, strength), to spot a sudden change
  float giLightSky_ = 0;
  size_t autoItems_ = 0;    // item count the auto volume was fitted for
  bool giOff_ = false;      // the quality leaves baked and traced indirect light out (UploadProbes follows)
  bool autoVolume_ = false; // hasVolume_ came from the scene's bounds (GI Tier 1, no LightProbeVolume), not SetVolume
  std::vector<float> volumeSH_; // 9 * 4 floats per probe
  BufferHandle volumeBuffer_;
  size_t volumeCapacity_ = 0;
  int badTexels_ = 0; // non-finite texels skipped by ComputeSHFrom
  int invalidVolumeProbes_ = 0; // inside objects at the last bake: switched off (neighbours fill in)
  double probeBakeMs_ = 0;
  TextureHandle smallCube_;
  RenderTargetHandle smallCaptureRT_;
  void EnsureSmallCapture();
  glm::vec3 AmbientAt(const glm::vec3& p, const glm::vec3& n) const; // CPU: volume, probe or sky SH (ambient / pi)
  // Lightmaps: one atlas; each lightmapped item has its own mesh copy with atlas coordinates, matched by the
  // original mesh and placement (moving the object drops back to the probes until the next bake).
  struct LightmapInstance { Mesh3D mesh; const Mesh3D* source = nullptr; glm::mat4 model{1.f}; uint64_t key = 0; };
  std::vector<LightmapInstance> lightmaps_;
  std::unordered_map<uint64_t, int> lightmapIndex_;
  static uint64_t ContentKey(const Mesh3D* mesh, const glm::mat4& model); // mesh data + placement
  static uint64_t LightmapKey(const Mesh3D* mesh, const glm::mat4& model); // mesh address + placement (per frame)
  TextureHandle lightmapTex_;
  int lightmapW_ = 0, lightmapH_ = 0, lightmapTexels_ = 0;
  float lightmapDensity_ = 0;
  double lightmapMs_ = 0;
  std::vector<glm::vec3> lmTexelPos_, lmTexelN_, lmTexelValue_;
  std::vector<uint32_t> lmTexelIndex_;
  std::vector<float> lightmapRGBA_; // CPU copy of the atlas (cache)
  int lightmapInside_ = 0;
  void UploadProbes();
  // GPU timings: a few frames of timestamp queries in flight, read back when the GPU has finished them.
  static constexpr int kTimerFrames = 4, kMarks = 20;
  struct TimerFrame { uint32_t q[kMarks] = {}; const char* names[kMarks] = {}; int marks = 0; bool pending = false; uint32_t target = 0; };
  TimerFrame timers_[kTimerFrames];
  int timerFrame_ = 0;
  void Mark(TimerFrame& t, const char* passEnded);
  void CollectTimers();
public:
  const QualitySettings& LastQuality() const { return lastQuality_; }
private:
public:
  static constexpr int kShadowMapSize = 2048;
  // Light-space matrix of the last frame's shadow map (tests read it back to check where shadows fall).
  const glm::mat4& ShadowMatrix() const { return shadowMatrix_; }
private:
  glm::mat4 shadowMatrix_{1.f};
  BufferHandle gridQuad_, fullscreen_;
  RenderTargetHandle maskRT_;
  int32_t maskW_ = 0, maskH_ = 0;
};
}
