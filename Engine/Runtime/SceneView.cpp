#include "Runtime/SceneView.h"
#include "Debug/DebugDraw.h"
#include "Core/Utf8Path.h"
#include "Anim/AnimationSystem.h"
#include "Sequencer/SequencePlayback.h"
#include "Assets/AssetImport.h"
#include "Assets/ModelImport.h"
#include "Assets/AssetDatabase.h"
#include "Assets/GltfImport.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Core/Space.h"
#include "Core/Image.h"
#include "Render2D/Batch2D.h"
#include "Render3D/Benchmark.h"
#include "Runtime/EditorModel.h"
#include "Scene/Components.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <format>
#include <glm/gtc/matrix_transform.hpp>
#include "VFX/VfxRender.h"
#include "Render3D/Atmosphere.h"
#include "Spline/SplineCurve.h"
#include "Anim/CpuSkin.h"
#include "Anim/Morph.h"
#include "Spline/SplineTool.h"
#include "Tilemap/TileTool.h"
#include "Terrain/TerrainTool.h"
#include "Terrain/TerrainView.h"
#include "VFX/VfxWorld.h"

namespace bdg {
namespace fs = std::filesystem;
namespace {
std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
Color WithAlpha(Color c, float a) { return {c.r, c.g, c.b, a}; }

// Ray / triangle (Moller-Trumbore); t along the ray, false when missed or behind.
bool RayTriangle(const glm::vec3& o, const glm::vec3& d, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float& t) {
  glm::vec3 e1 = b - a, e2 = c - a, p = glm::cross(d, e2);
  float det = glm::dot(e1, p);
  if (std::fabs(det) < 1e-12f) return false;
  float inv = 1.f / det;
  glm::vec3 s = o - a;
  float u = glm::dot(s, p) * inv;
  if (u < 0 || u > 1) return false;
  glm::vec3 q = glm::cross(s, e1);
  float v = glm::dot(d, q) * inv;
  if (v < 0 || u + v > 1) return false;
  t = glm::dot(e2, q) * inv;
  return t > 1e-6f;
}

// The box of a mesh moved by `world`: the eight corners of its model-space box (found once per mesh, then cached by address and
// vertex count; a re-imported mesh changes one of them). Walking every vertex of every object each frame cost 24 ms in Bistro.
void Bounds(const MeshData& m, const glm::mat4& world, glm::vec3& lo, glm::vec3& hi, bool& any) {
  if (m.vertices.empty()) return;
  struct Box { size_t count = 0; glm::vec3 lo{0}, hi{0}; };
  static std::unordered_map<const MeshData*, Box> cache;
  Box& b = cache[&m];
  if (b.count != m.vertices.size()) {
    b.count = m.vertices.size();
    b.lo = b.hi = glm::vec3(m.vertices[0].px, m.vertices[0].py, m.vertices[0].pz);
    for (const Vertex3D& v : m.vertices) {
      b.lo = glm::min(b.lo, glm::vec3(v.px, v.py, v.pz));
      b.hi = glm::max(b.hi, glm::vec3(v.px, v.py, v.pz));
    }
  }
  for (int c = 0; c < 8; ++c) {
    const glm::vec3 p = glm::vec3(world * glm::vec4((c & 1) ? b.hi.x : b.lo.x, (c & 2) ? b.hi.y : b.lo.y, (c & 4) ? b.hi.z : b.lo.z, 1.f));
    lo = any ? glm::min(lo, p) : p;
    hi = any ? glm::max(hi, p) : p;
    any = true;
  }
}

MeshData Centered(MeshData m) { // cylinder and cone are built from y = 0; built-ins sit on their centre
  float lo = 1e9f, hi = -1e9f;
  for (const Vertex3D& v : m.vertices) { lo = std::min(lo, v.py); hi = std::max(hi, v.py); }
  for (Vertex3D& v : m.vertices) v.py -= (lo + hi) * 0.5f;
  return m;
}
}

glm::vec3 EditorCamera::Forward() const {
  float y = glm::radians(yaw), p = glm::radians(pitch);
  return {-std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)};
}

Camera3D EditorCamera::ToCamera() const {
  Camera3D c;
  c.position = Position();
  c.target = c.position + Forward();
  c.fovY = fovY;
  if (twoD) c.orthoSize = distance * std::tan(glm::radians(fovY * 0.5f)); // the same picture size as the perspective view at this distance
  c.nearZ = std::clamp(distance * 0.002f, 0.01f, 1.f);
  c.farZ = std::max(2000.f, distance * 50.f);
  return c;
}

bool SceneView::Init(RHI& rhi, Renderer3D& r) {
  rhi_ = &rhi;
  r_ = &r;
  terrain_ = std::make_shared<TerrainView>();
  terrainTool_ = std::make_shared<TerrainTool>();
  splineTool_ = std::make_shared<SplineTool>();
  tileTool_ = std::make_shared<TileTool>();
  auto add = [&](const char* name, MeshData d) {
    MeshEntry e;
    e.cpu = std::move(d);
    e.mesh = r.CreateMesh(e.cpu);
    builtins_[name] = std::move(e);
  };
  add("plane", MakePlaneXZ(1, 1));
  add("cube", MakeBox(1, 1, 1));
  add("sphere", MakeSphere(0.5f));
  add("cylinder", Centered(MakeCylinder(0.5f, 1)));
  add("cone", Centered(MakeCone(0.5f, 1)));
  { // greybox grid (3-3c): light grey with darker lines at the edges of every 1 m tile, a fine line every 25 cm
    std::vector<uint8_t> px(128 * 128 * 4);
    for (int y = 0; y < 128; ++y)
      for (int x = 0; x < 128; ++x) {
        const bool edge = x < 2 || y < 2 || x > 125 || y > 125, fine = x % 32 == 0 || y % 32 == 0;
        const uint8_t c = edge ? 150 : fine ? 190 : 214;
        uint8_t* o = &px[(y * 128 + x) * 4];
        o[0] = o[1] = c;
        o[2] = (uint8_t)std::min(255, c + 6);
        o[3] = 255;
      }
    TextureDesc td;
    td.w = td.h = 128;
    td.format = TextureFormat::SRGBA8;
    td.mipmaps = true;
    td.repeat = true;
    gridTex_ = rhi.CreateTexture(td, px.data());
  }
  return true;
}

void SceneView::Shutdown() {
  if (uploading_ && r_) r_->DestroyModel(uploading_->model);
  uploading_.reset();
  if (!r_) return;
  if (terrain_ && rhi_) terrain_->Shutdown(*rhi_, *r_);
  if (rhi_) ShutdownParticleRenderer(*rhi_);
  if (rhi_) sprites_.Shutdown(*rhi_);
  if (rhi_) DestroyVfxMeshes(*r_, vfxMeshes_);
  for (auto& [name, e] : builtins_) r_->DestroyMesh(e.mesh);
  for (auto& [name, e] : meshes_) DestroyEntry(e);
  for (auto& [id, s] : skinInsts_) DestroySkinInst(s);
  skinInsts_.clear();
  for (auto& [id, m] : morphInsts_) DestroyMorphInst(m);
  morphInsts_.clear();
  for (auto& [id, e] : splineMeshes_) r_->DestroyMesh(e.mesh);
  splineMeshes_.clear();
  builtins_.clear();
  meshes_.clear();
  rhi_->DestroyRenderTarget(rt_);
  rhi_->DestroyRenderTarget(gameRT_);
  r_ = nullptr;
}

void SceneView::DestroyEntry(MeshEntry& e) {
  if (!r_) return;
  if (e.isModel) r_->DestroyModel(e.model);
  for (Renderer3D::SkinSource& s : e.skinSrc) r_->DestroySkinSource(s);
  e.skinSrc.clear();
}

void SceneView::DestroySkinInst(SkinInst& s) {
  if (!r_) return;
  for (Mesh3D& m : s.targets) r_->DestroyMesh(m);
  rhi_->DestroyBuffer(s.joints);
  s = {};
}

// Skinning on the GPU needs compute shaders; without them (the web) the CPU skins. BDG_CPU_SKIN=1 forces the CPU path on the desktop (checks).
bool SceneView::GpuSkinning() const {
  static const bool forced = std::getenv("BDG_CPU_SKIN") != nullptr;
  return rhi_ && rhi_->SupportsCompute() && !forced;
}

void SceneView::DestroyMorphInst(MorphInst& m) {
  for (Mesh3D& mesh : m.meshes) r_->DestroyMesh(mesh);
  for (Renderer3D::SkinSource& src : m.sources) r_->DestroySkinSource(src);
  m = {};
}

const SceneView::MeshEntry* SceneView::Resolve(const std::string& name, const AssetDatabase* assets, bool now) {
  if (name.empty()) return nullptr;
  std::string ext = Lower(bdg::PathToU8(fs::path(name).extension()));
  const AssetRecord* rec = assets && IsModelFile(ext) ? assets->ByPath(name) : nullptr;
  auto it = meshes_.find(name);
  if (it != meshes_.end() && (!rec || it->second.hash == rec->hash)) return it->second.missing ? &builtins_["cube"] : &it->second;
  std::unique_ptr<LoadedModel> loaded;
  Model3D uploaded; // already on the GPU (asyncModels)
  if (rec) {
    const fs::path full = fs::path(std::u8string((const char8_t*)assets->Root().c_str())) / fs::path(std::u8string((const char8_t*)name.c_str()));
    if (asyncModels && !now) {
      const auto waiting = [&]() { return it != meshes_.end() && !it->second.missing ? &it->second : nullptr; }; // a changed file: the old one until then
      if (!uploading_) { // one model at a time goes up
        std::unique_ptr<LoadedModel> read = loader_.Take(full, rec->hash);
        if (!read) return waiting();
        if (read->ok) {
          uploading_ = std::make_unique<Uploading>(Uploading{name, std::move(read), {}, 0});
          uploading_->model = r_->BeginModel(uploading_->loaded->model); // the textures; the meshes follow from the next frame
          uploadedThisFrame_ = true;
          return waiting();
        }
        loaded = std::move(read);
      } else {
        if (uploading_->name != name || uploadedThisFrame_) return waiting();
        uploadedThisFrame_ = true;
        const ImportedModel& big = uploading_->loaded->model;
        const auto start = std::chrono::steady_clock::now();
        while (uploading_->next < big.primitives.size() && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < 0.1)
          r_->AddModelPrimitive(uploading_->model, big, uploading_->next++);
        if (uploading_->next < big.primitives.size()) return waiting();
        r_->FinishModel(uploading_->model, big);
        uploaded = std::move(uploading_->model);
        loaded = std::move(uploading_->loaded);
        uploading_.reset();
      }
    } else {
      loaded = std::make_unique<LoadedModel>();
      loaded->ok = ImportModel(full, loaded->model, &loaded->error);
    }
  }
  if (it != meshes_.end()) { DestroyEntry(it->second); meshes_.erase(it); } // the file changed: imported again
  MeshEntry e;
  if (rec) {
    ImportedModel& im = loaded->model;
    const std::string& err = loaded->error;
    const fs::path full = fs::path(std::u8string((const char8_t*)assets->Root().c_str())) / fs::path(std::u8string((const char8_t*)name.c_str()));
    if (loaded->ok) {
      e.isModel = true;
      e.hash = rec->hash;
      e.model = uploaded.meshes.empty() ? r_->UploadModel(im) : std::move(uploaded);
      e.gen = ++importGen_;
      if (!im.morphNames.empty()) { // ANIM-8: blend shapes
        e.morph = std::make_shared<MeshEntry::MorphInfo>();
        e.morph->names = im.morphNames;
        e.morph->rest = im.morphRest;
        for (const ImportedPrimitive& p : im.primitives) {
          e.morph->targets.push_back(p.morphs);
          e.morph->skin.push_back(p.skin);
        }
      }
      if (im.skinned) { // 7-1: skin sources on the GPU, joint boxes for the pose bounds, the rest pose
        e.skinned = im.skinned;
        RememberSkinnedModel(name, rec->hash, im.skinned); // the animation system reuses this import
        const size_t joints = im.skinned->skeleton.joints.size();
        for (const ImportedPrimitive& p : im.primitives) {
          const bool gpuSkin = GpuSkinning(); // else the CPU skins (the web)
          e.skinSrc.push_back(p.skin.empty() || !gpuSkin ? Renderer3D::SkinSource{} : r_->CreateSkinSource(p.mesh, p.skin));
          e.cpuSkin.push_back(gpuSkin ? std::vector<SkinVertex>{} : p.skin);
          e.jointBoxes.emplace_back();
          if (!p.skin.empty()) JointBoxes(&p.mesh.vertices[0].px, sizeof(Vertex3D) / sizeof(float), p.skin, joints, e.jointBoxes.back());
        }
        LocalPose rest;
        RestPose(im.skinned->skeleton, rest);
        std::vector<glm::mat4> model;
        PoseToModel(im.skinned->skeleton, rest, model);
        ModelToSkin(im.skinned->skeleton, model, e.restSkin);
      }
      for (ImportedPrimitive& p : im.primitives) e.cpuPrims.push_back(std::move(p.mesh));
      if (ext == ".gltf" || ext == ".obj") { // its buffers / .mtl and images: a change to one of them re-imports the model
        const size_t slash = name.find_last_of('/');
        const std::string dir = slash == std::string::npos ? std::string() : name.substr(0, slash + 1);
        for (const std::string& d : ModelDependencies(full)) e.deps.push_back((fs::path(dir) / d).lexically_normal().generic_string());
      }
      return &(meshes_[name] = std::move(e));
    }
    LogWarn("scene view: {} did not import ({}); showing a placeholder cube", name, err);
  } else {
    auto b = builtins_.find(Lower(bdg::PathToU8(fs::path(name).stem())));
    if (b != builtins_.end()) return &b->second;
    LogWarn("scene view: mesh '{}' is not in the project; showing a placeholder cube", name);
  }
  e.missing = true;
  e.hash = rec ? rec->hash : 0;
  meshes_[name] = std::move(e);
  return &builtins_["cube"];
}

Material3D SceneView::MaterialFor(const std::string& name) {
  Material3D m;
  if (name == "bdg:Grid") { // built-in 1 m grid (new scenes' ground, 2-6): darker than greybox blocks so they stand out
    m.baseColor = {0.42f, 0.43f, 0.45f, 1};
    m.roughness = 0.85f;
    m.baseMap = gridTex_;
    return m;
  }
  if (materials_ && !name.empty() && materials_->Find(name, m)) return m;
  std::string n = Lower(name);
  auto has = [&](const char* k) { return n.find(k) != std::string::npos; };
  if (has("ground")) { m.baseColor = {0.26f, 0.27f, 0.28f, 1}; m.roughness = 0.95f; }
  else if (has("gold")) { m.baseColor = {1.f, 0.766f, 0.336f, 1}; m.metallic = 1; m.roughness = 0.3f; }
  else if (has("steel") || has("metal")) { m.baseColor = {0.56f, 0.57f, 0.58f, 1}; m.metallic = 1; m.roughness = 0.35f; }
  else if (has("copper")) { m.baseColor = {0.955f, 0.638f, 0.538f, 1}; m.metallic = 1; m.roughness = 0.3f; }
  else if (has("glow") || has("emissive")) { m.baseColor = {0.9f, 0.6f, 0.3f, 1}; m.emissive = {6.f, 3.6f, 1.2f, 1}; }
  else if (has("white")) { m.baseColor = {0.8f, 0.8f, 0.8f, 1}; m.roughness = 0.9f; } // test rooms (GI checks)
  else if (has("red")) { m.baseColor = {0.8f, 0.1f, 0.1f, 1}; m.roughness = 0.9f; }
  else if (has("green")) { m.baseColor = {0.1f, 0.7f, 0.1f, 1}; m.roughness = 0.9f; }
  else if (has("glass")) { m.baseColor = {0.7f, 0.85f, 0.95f, 0.35f}; m.roughness = 0.05f; m.alpha = Material3D::Alpha::Blend; }
  else if (!n.empty()) { // stable pastel from the name (FNV-1a)
    uint32_t h = 2166136261u;
    for (char c : n) h = (h ^ (uint8_t)c) * 16777619u;
    float hue = (h % 360) / 60.f;
    float x = 1.f - std::fabs(std::fmod(hue, 2.f) - 1.f);
    float r = 0, g = 0, b = 0;
    if (hue < 1) { r = 1; g = x; } else if (hue < 2) { r = x; g = 1; } else if (hue < 3) { g = 1; b = x; }
    else if (hue < 4) { g = x; b = 1; } else if (hue < 5) { r = x; b = 1; } else { r = 1; b = x; }
    m.baseColor = {0.25f + 0.45f * r, 0.25f + 0.45f * g, 0.25f + 0.45f * b, 1};
    m.roughness = 0.55f;
  }
  return m;
}

void SceneView::BuildItems(EditorModel& model, const AssetDatabase* assets) {
  loader_.NewFrame();
  uploadedThisFrame_ = false;
  if (assets && assets->Root() != lodRoot_) { // levels of detail are kept beside the project's other caches
    lodRoot_ = assets->Root();
    LodBuilder::Instance().SetCacheFolder(PathU8(lodRoot_).parent_path() / ".cache" / "lods");
  }
  for (auto it = blocks_.begin(); it != blocks_.end();) { // greybox meshes nobody used last frame
    if (it->second.hash == 0) { r_->DestroyMesh(it->second.mesh); it = blocks_.erase(it); }
    else { it->second.hash = 0; ++it; }
  }
  items_.clear();
  info_.clear();
  icons_.clear();
  ++builds_;
  sprites_.SetAssetRoot(assets ? assets->Root() : std::string());
  sprites_.Begin(); // the Sprites found by the walk below (queue 2D-1)
  skinnedLast_ = 0;
  bool skinnedThisBuild = false;
  const AnimationSystem* anim = AnimationSystem::Active();
  extras_ = {};
  extras_.grid = showGrid && !camera.twoD; // the 2D view draws its own grid in the XY plane (DrawGrid2D)
  extras_.view = debugView;
  probes_.clear();
  hasVolume_ = false;
  lightmapItems_ = 0;
  extras_.wireframe = wireframe;
  light_ = {};
  light_.toLight = {-0.35f, 0.85f, 0.4f};
  light_.intensity = 2.6f;
  light_.shadows = true;
  light_.background.draw = true; // default sky until a Sky component says otherwise
  bool sun = false, skySet = false, worldSet = false;
  const Sky* atmosphereSky = nullptr; // GFX-1: a Sky with `atmosphere` on, applied after the whole scene was read
  postVolumes_.clear();
  hasGrading_ = false;
  const Scene& scene = model.scene;
  std::set<std::string> selected(model.Selection().begin(), model.Selection().end());
  auto isSelected = [&](std::string id) { // the object or one of its parents
    while (!id.empty()) {
      if (selected.count(id)) return true;
      const SceneObject* o = scene.Find(id);
      id = o ? o->parent : "";
    }
    return false;
  };
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    std::string id = stack.back();
    stack.pop_back();
    const SceneObject* o = scene.Find(id);
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    glm::mat4 world = scene.WorldMatrix(id);
    const MeshRenderer* mr = nullptr;
    const Blockout* bo = nullptr;
    const Spline* spl = nullptr;
    const SplineMesh* sm = nullptr;
    for (const Component& c : o->components) {
      if (c.type == &MeshRenderer::StaticType()) mr = static_cast<const MeshRenderer*>(c.data);
      if (c.type == &Blockout::StaticType()) bo = static_cast<const Blockout*>(c.data);
      if (c.type == &Spline::StaticType()) spl = static_cast<const Spline*>(c.data);
      if (c.type == &Sprite::StaticType()) sprites_.Add(*rhi_, id, *static_cast<const Sprite*>(c.data), world);
      if (c.type == &Tilemap::StaticType()) sprites_.AddTiles(*rhi_, id, *static_cast<const Tilemap*>(c.data), world);
      if (c.type == &SplineMesh::StaticType()) sm = static_cast<const SplineMesh*>(c.data);
      if (c.type == &Light::StaticType()) {
        const Light& l = *static_cast<const Light*>(c.data);
        bool directional = l.type == LightType::Directional;
        glm::vec3 forward = glm::normalize(glm::vec3(world * glm::vec4(0, 0, -1, 0))); // lights shine along -Z
        if (directional && !sun) {
          sun = true;
          light_.toLight = -forward;
          light_.color = l.color;
          light_.intensity = l.intensity;
          light_.shadows = l.castShadows;
          light_.contactShadows = l.contactShadows;
          light_.shafts = l.lightShafts ? std::max(l.lightShaftIntensity, 0.f) : 0.f;
        } else if (!directional) {
          LocalLight3D local;
          local.position = glm::vec3(world[3]);
          local.direction = forward;
          local.color = l.color;
          local.intensity = l.intensity;
          local.range = l.range;
          local.spot = l.type == LightType::Spot;
          local.outerAngle = l.spotAngle;
          local.innerAngle = l.innerSpotAngle;
          local.castShadows = l.castShadows; // point / spot shadows (3-4b), limited per quality tier
          local.contactShadows = l.contactShadows;
          if (l.type == LightType::Rect || l.type == LightType::Tube) { // GFX-4
            const float sx = glm::length(glm::vec3(world[0])), sy = glm::length(glm::vec3(world[1]));
            local.area = l.type == LightType::Rect ? 1 : 2;
            local.right = glm::vec3(world[0]) / std::max(sx, 1e-6f);
            local.width = std::max(l.width * sx, 0.01f);
            local.height = std::max(l.height * sy, 0.01f);
            local.length = std::max(l.length * sx, 0.01f);
            local.radius = std::max(l.radius, 0.001f);
            if (local.area == 1) { // what bakes, fog and per-vertex lighting see: a wide spot
              local.spot = true;
              local.outerAngle = 170.f;
              local.innerAngle = 90.f;
            } else
              local.castShadows = false;
          }
          light_.locals.push_back(local);
        }
        if (icons_.empty() || icons_.back().id != id) {
          Icon ic{id, glm::vec3(world[3]), directional ? 0 : l.type == LightType::Spot ? 3 : 1, directional ? "comp-sun" : "comp-light"};
          const float m = std::max({l.color.r, l.color.g, l.color.b, 1e-3f}); // the light's hue, kept bright
          ic.tint = {0.5f + 0.5f * l.color.r / m, 0.5f + 0.5f * l.color.g / m, 0.5f + 0.5f * l.color.b / m, 1};
          ic.world = world;
          ic.a = l.range;
          ic.b = l.spotAngle;
          if (l.type == LightType::Rect) ic.kind = 5, ic.a = l.width, ic.b = l.height;
          if (l.type == LightType::Tube) ic.kind = 6, ic.a = l.length;
          icons_.push_back(ic);
        }
      }
      if (c.type == &Camera::StaticType()) {
        const Camera& cm = *static_cast<const Camera*>(c.data);
        if (!icons_.empty() && icons_.back().id == id) icons_.pop_back(); // the camera icon wins
        Icon ic{id, glm::vec3(world[3]), 2, "comp-camera"};
        ic.world = world;
        ic.a = cm.fov;
        ic.b = cm.nearClip;
        ic.c = cm.farClip;
        icons_.push_back(ic);
      }
      if ((c.type == &ReflectionProbe::StaticType() || c.type == &LightProbeVolume::StaticType() || c.type == &CameraBookmark::StaticType()) &&
          (icons_.empty() || icons_.back().id != id)) {
        const bool rp = c.type == &ReflectionProbe::StaticType(), lp = c.type == &LightProbeVolume::StaticType();
        Icon ic{id, glm::vec3(world[3]), rp ? 4 : lp ? 5 : 6, rp ? "comp-reflection-probe" : lp ? "comp-light-probe" : "comp-bookmark"};
        ic.world = world;
        icons_.push_back(ic);
      }
      if (c.type == &LightProbeVolume::StaticType() && !hasVolume_) {
        const LightProbeVolume& lv = *static_cast<const LightProbeVolume*>(c.data);
        glm::vec3 centre = glm::vec3(world[3]), half = glm::abs(space::ToGlm(lv.size)) * 0.5f;
        volume_.boxMin = centre - half;
        volume_.boxMax = centre + half;
        volume_.count = glm::clamp(glm::ivec3(lv.countX, lv.countY, lv.countZ), glm::ivec3(1), glm::ivec3(16));
        volume_.intensity = lv.intensity;
        hasVolume_ = true;
      }
      if (c.type == &ReflectionProbe::StaticType() && probes_.size() < (size_t)kMaxProbes) {
        const ReflectionProbe& rp = *static_cast<const ReflectionProbe*>(c.data);
        ReflectionProbe3D p;
        p.position = glm::vec3(world[3]);
        glm::vec3 half = glm::abs(space::ToGlm(rp.size)) * 0.5f;
        p.boxMin = p.position - half;
        p.boxMax = p.position + half;
        p.boxProjection = rp.boxProjection;
        p.intensity = rp.intensity;
        probes_.push_back(p);
      }
      if (c.type == &ColorGrading::StaticType() && !hasGrading_) { // 3-5b
        const ColorGrading& cg = *static_cast<const ColorGrading*>(c.data);
        hasGrading_ = true;
        grading_ = {};
        grading_.intensity = cg.intensity;
        grading_.contrast = cg.contrast;
        grading_.saturation = cg.saturation;
        grading_.temperature = cg.temperature;
        grading_.tint = cg.tint;
        if (cg.lut != lutPath_) { // read the .cube file once per path
          lutPath_ = cg.lut;
          lutCache_.clear();
          lutCacheSize_ = 0;
          if (!cg.lut.empty() && assets) {
            fs::path full = fs::path(std::u8string((const char8_t*)assets->Root().c_str())) / fs::path(std::u8string((const char8_t*)cg.lut.c_str()));
            std::ifstream in(full, std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            std::string err;
            if (!in && text.empty()) LogWarn("scene view: colour grading table {} not found", cg.lut);
            else if (!ParseCubeLut(text, lutCacheSize_, lutCache_, &err)) LogWarn("scene view: {}: {}", cg.lut, err);
          }
        }
        grading_.lutSize = lutCacheSize_;
        grading_.lut = lutCache_;
      }
      if (c.type == &Water::StaticType()) { // GFX-2
        const Water& wa = *static_cast<const Water*>(c.data);
        WaterSurface3D s;
        s.center = glm::vec3(world[3]);
        s.size = {std::max(wa.width, 0.5f), std::max(wa.length, 0.5f)};
        s.depth = std::max(wa.depth, 0.1f);
        s.waveHeight = wa.waveHeight;
        s.waveLength = wa.waveLength;
        s.waveSpeed = wa.waveSpeed;
        s.direction = wa.direction;
        s.shallow = wa.shallow;
        s.deep = wa.deep;
        s.clarity = wa.clarity;
        s.foam = wa.foam;
        s.roughness = wa.roughness;
        s.time = (float)waterTime;
        light_.waters.push_back(s);
        Icon ic{id, s.center, 4, "comp-reflection-probe"};
        ic.tint = {0.45f, 0.8f, 1.f, 1};
        ic.world = world;
        ic.a = s.size.x;
        ic.b = s.size.y;
        icons_.push_back(ic);
      }
      if (c.type == &Decal::StaticType() && light_.decals.size() < 4032) { // GFX-14
        const Decal& dc = *static_cast<const Decal*>(c.data);
        static std::unordered_map<std::string, double> born; // when a timed decal was first seen (its lifetime counts from there)
        float fade = 1.f;
        if (dc.lifetime > 0.f) {
          const double age = waterTime - born.try_emplace(id, waterTime).first->second;
          fade = dc.fadeTime > 0.f ? std::clamp(1.f - (float)(age - dc.lifetime) / dc.fadeTime, 0.f, 1.f) : (age > dc.lifetime ? 0.f : 1.f);
        }
        if (fade > 0.f) {
          Material3D dm;
          if (!dc.material.empty()) dm = MaterialFor(dc.material);
          Decal3D d;
          d.model = world * glm::scale(glm::mat4(1.f), glm::abs(space::ToGlm(dc.size)));
          d.color = {dm.baseColor.r * dc.color.r, dm.baseColor.g * dc.color.g, dm.baseColor.b * dc.color.b, dm.baseColor.a * dc.color.a * dc.opacity * fade};
          d.fadeAngle = dc.fadeAngle;
          d.normalScale = dc.normalScale * dm.normalScale;
          d.order = dc.order;
          d.paintSurface = !dc.material.empty();
          d.roughness = dm.roughness;
          d.metallic = dm.metallic;
          d.baseMap = dm.baseMap;
          d.normalMap = dm.normalMap;
          light_.decals.push_back(d);
        }
      }
      if (c.type == &PostProcessVolume::StaticType()) { // E-6
        const PostProcessVolume& pv = *static_cast<const PostProcessVolume*>(c.data);
        PostVolume3D v;
        v.world = world;
        v.size = space::ToGlm(pv.size);
        v.unbound = pv.unbound;
        v.blendRadius = pv.blendRadius;
        v.weight = pv.blendWeight;
        v.priority = pv.priority;
        v.fx.exposureEV = pv.exposureCompensation;
        v.fx.autoExposure = pv.autoExposure;
        v.fx.autoMinEV = pv.autoMinEV;
        v.fx.autoMaxEV = pv.autoMaxEV;
        v.fx.adaptSpeed = pv.adaptationSpeed;
        v.fx.bloomScale = pv.bloomIntensity;
        v.fx.vignette = pv.vignette;
        v.fx.vignetteSmooth = pv.vignetteSmoothness;
        v.fx.aberration = pv.chromaticAberration;
        v.fx.grain = pv.filmGrain;
        v.fx.lensFlare = pv.lensFlare;
        v.fx.fogDensity = std::max(pv.fogDensity, 0.f); // volumetric fog (round 6)
        v.fx.fogHeight = pv.fogHeight;
        v.fx.fogFalloff = std::max(pv.fogHeightFalloff, 0.f);
        v.fx.fogAlbedo = {pv.fogAlbedo.r, pv.fogAlbedo.g, pv.fogAlbedo.b};
        v.fx.fogAnisotropy = std::clamp(pv.fogAnisotropy, -0.95f, 0.95f);
        v.fx.fogDistance = std::max(pv.fogDistance, 4.f);
        v.fx.fogLight = std::max(pv.fogLightScattering, 0.f);
        v.fx.motionBlur = std::clamp(pv.motionBlur, 0.f, 360.f);
        v.fx.dofBlur = pv.dofBlur;
        v.fx.dofFocus = pv.dofFocusDistance;
        v.fx.dofRange = pv.dofFocusRange;
        postVolumes_.push_back(v);
      }
      if (c.type == &WorldSettings::StaticType() && !worldSet) { // fog and exposure (2-6)
        const WorldSettings& ws = *static_cast<const WorldSettings*>(c.data);
        worldSet = true;
        light_.fogDensity = ws.fog ? std::max(ws.fogDensity, 0.f) : 0.f;
        light_.fogStart = ws.fogStart;
        light_.fogColor = ws.fogColor;
        light_.exposure = ws.exposure;
      }
      if (c.type == &Sky::StaticType() && !skySet) {
        const Sky& sky = *static_cast<const Sky*>(c.data);
        skySet = true;
        light_.background.zenith = sky.zenith;
        light_.background.horizon = sky.horizon;
        light_.background.ground = sky.ground;
        light_.background.intensity = sky.intensity;
        light_.background.sunSize = sky.sunSize;
        if (sky.atmosphere) atmosphereSky = &sky;
      }
    }
    if (bo) { // greybox block (3-3c)
      const MeshEntry* be = BlockMesh((int)bo->shape, space::ToGlm(bo->size), bo->steps);
      Material3D bm;
      if (!bo->material.empty()) bm = MaterialFor(bo->material);
      else {
        bm.baseColor = {0.78f, 0.78f, 0.8f, 1};
        bm.roughness = 0.85f;
        bm.baseMap = gridTex_;
      }
      if (isSelected(id)) extras_.outlined.push_back(items_.size());
      items_.push_back({&be->mesh, world, bm});
      items_.back().key = std::hash<std::string>{}(id) * 4 + 1; // the same object from frame to frame (motion vectors)
      info_.push_back({id, &be->cpu});
      info_.back().ownerWorld = world;
      bool any = false;
      Bounds(be->cpu, world, info_.back().lo, info_.back().hi, any);
    }
    if (spl && sm) { // 6-5c: a road, pipe or deformed mesh along the spline
      if (const MeshEntry* se = SplineMeshFor(id, *spl, *sm, assets)) {
        Material3D smat;
        if (!sm->material.empty()) smat = MaterialFor(sm->material);
        else {
          smat.baseColor = {0.62f, 0.63f, 0.66f, 1};
          smat.roughness = 0.9f;
          smat.baseMap = gridTex_;
        }
        if (isSelected(id)) extras_.outlined.push_back(items_.size());
        items_.push_back({&se->mesh, world, smat});
        items_.back().key = std::hash<std::string>{}(id) * 4 + 2;
        info_.push_back({id, &se->cpu});
        info_.back().ownerWorld = world;
        bool any = false;
        Bounds(se->cpu, world, info_.back().lo, info_.back().hi, any);
      }
    }
    if (!mr) continue;
    const MeshEntry* e = Resolve(mr->mesh, assets);
    if (!e) continue;
    bool sel = isSelected(id);
    MorphInst* mi = nullptr; // ANIM-8: the blend shapes of this object (a component's weights, then what clips animate)
    if (e->isModel && e->morph) {
      const MeshEntry::MorphInfo& info = *e->morph;
      SceneObject* so = model.scene.Find(id);
      MorphTargets* mt = nullptr;
      if (so)
        if (Component* mc = so->Find("MorphTargets")) {
          mt = static_cast<MorphTargets*>(mc->data);
          SyncMorphNames(*mt, info.names, info.rest); // the sliders list the model's shapes
        }
      std::vector<float> w = MorphWeightsFor(mt, info.names, info.rest);
      const AnimationSystem::Pose* mp = anim ? anim->PoseOf(id) : PreviewPoseOf(id);
      if (mp && mp->mesh == mr->mesh && mp->morph.size() == w.size() && mp->morphSet.size() == w.size())
        for (size_t k = 0; k < w.size(); ++k)
          if (mp->morphSet[k]) w[k] = mp->morph[k];
      mi = &morphInsts_[id];
      if (mi->gen != e->gen) {
        DestroyMorphInst(*mi);
        mi->gen = e->gen;
        mi->meshes.assign(e->cpuPrims.size(), Mesh3D{});
        mi->sources.assign(e->cpuPrims.size(), Renderer3D::SkinSource{});
        mi->cpuBind.assign(e->cpuPrims.size(), {});
        for (size_t p = 0; p < e->cpuPrims.size() && p < info.targets.size(); ++p) {
          if (info.targets[p].empty()) continue;
          // the vertex buffers are made again as dynamic ones: the renderer's own are immutable (written once at creation)
          const std::vector<Vertex3D>& base = e->cpuPrims[p].vertices;
          if (!info.skin[p].empty() && !GpuSkinning()) continue; // CPU skinning: the morphed bind pose is kept in cpuBind
          if (!info.skin[p].empty()) {
            mi->sources[p] = r_->CreateSkinSource(e->cpuPrims[p], info.skin[p]);
            rhi_->DestroyBuffer(mi->sources[p].vertices);
            mi->sources[p].vertices = rhi_->CreateBuffer(BufferUsage::Storage, base.data(), base.size() * sizeof(Vertex3D), true);
          } else {
            mi->meshes[p] = r_->CreateSkinTarget(e->cpuPrims[p]);
            rhi_->DestroyBuffer(mi->meshes[p].vertices);
            mi->meshes[p].vertices = rhi_->CreateBuffer(BufferUsage::Vertex, base.data(), base.size() * sizeof(Vertex3D), true);
          }
        }
      }
      mi->used = builds_;
      if (w != mi->weights) { // only a change costs anything: the morphed vertices are made and uploaded again
        mi->weights = w;
        ++mi->version;
        std::vector<Vertex3D> morphed;
        for (size_t p = 0; p < e->cpuPrims.size() && p < info.targets.size(); ++p) {
          if (info.targets[p].empty()) continue;
          ApplyMorph(e->cpuPrims[p].vertices, info.targets[p], w, morphed);
          if (!info.skin[p].empty() && !GpuSkinning()) { // skinned on the CPU below: keep the morphed bind pose
            mi->cpuBind[p] = morphed;
            continue;
          }
          const BufferHandle dst = mi->sources[p].vertices.Valid() ? mi->sources[p].vertices : mi->meshes[p].vertices;
          if (dst.Valid()) {
            rhi_->UpdateBuffer(dst, morphed.data(), morphed.size() * sizeof(Vertex3D));
            ++morphUploads_;
          }
        }
      }
    }
    SkinInst* si = nullptr; // 7-1: pose this object's skinned primitives on the GPU
    const std::vector<glm::mat4>* skin = nullptr;
    if (e->isModel && e->skinned && !e->restSkin.empty()) {
      const AnimationSystem::Pose* pose = anim ? anim->PoseOf(id) : PreviewPoseOf(id); // lane C: Animation editor preview
      if (pose && (pose->mesh != mr->mesh || pose->skin.size() != e->restSkin.size())) pose = nullptr;
      skin = pose ? &pose->skin : &e->restSkin;
      si = &skinInsts_[id];
      if (si->gen != e->gen) { // first use, or the model was imported again
        DestroySkinInst(*si);
        si->gen = e->gen;
        si->jointCount = e->restSkin.size();
        si->joints = rhi_->CreateBuffer(BufferUsage::Storage, nullptr, si->jointCount * sizeof(glm::mat4), true);
        for (size_t p = 0; p < e->cpuPrims.size(); ++p) {
          const bool cpu = p < e->cpuSkin.size() && !e->cpuSkin[p].empty(); // skinned on the CPU: a dynamic vertex buffer the pose is written to
          si->targets.push_back(e->skinSrc[p].vertices.Valid() || cpu ? r_->CreateSkinTarget(e->cpuPrims[p]) : Mesh3D{});
          if (cpu) {
            Mesh3D& t = si->targets.back();
            const std::vector<Vertex3D>& base = e->cpuPrims[p].vertices;
            rhi_->DestroyBuffer(t.vertices);
            t.vertices = rhi_->CreateBuffer(BufferUsage::Vertex, base.data(), base.size() * sizeof(Vertex3D), true);
          }
        }
      }
      si->used = builds_;
      const uint64_t serial = pose ? pose->serial : 0;
      const bool morphChanged = mi && si->morphVersion != mi->version;
      if (serial != si->serial || morphChanged) {
        rhi_->UpdateBuffer(si->joints, skin->data(), skin->size() * sizeof(glm::mat4));
        for (size_t p = 0; p < si->targets.size(); ++p) {
          if (p < e->cpuSkin.size() && !e->cpuSkin[p].empty()) { // no compute shaders: skin here and upload (every pass then draws this pose)
            if (!si->targets[p].vertices.Valid()) continue;
            const std::vector<Vertex3D>& bind = mi && p < mi->cpuBind.size() && !mi->cpuBind[p].empty() ? mi->cpuBind[p] : e->cpuPrims[p].vertices;
            SkinVerticesCpu(bind, e->cpuSkin[p], *skin, cpuSkinned_);
            rhi_->UpdateBuffer(si->targets[p].vertices, cpuSkinned_.data(), cpuSkinned_.size() * sizeof(Vertex3D));
          } else {
            const Renderer3D::SkinSource& source = mi && p < mi->sources.size() && mi->sources[p].vertices.Valid() ? mi->sources[p] : e->skinSrc[p];
            if (!source.vertices.Valid() || !r_->Skin(source, si->joints, si->targets[p])) continue;
          }
          glm::vec3 lo, hi;
          if (PoseBounds(e->jointBoxes[p], *skin, lo, hi)) { si->targets[p].boundsMin = lo; si->targets[p].boundsMax = hi; }
          ++skinPasses_;
          skinnedThisBuild = true;
        }
        si->serial = serial;
        if (mi) si->morphVersion = mi->version;
      }
      ++skinnedLast_;
    }
    if (e->isModel) {
      for (const Model3D::Instance& in : e->model.instances) {
        if (in.mesh < 0 || in.mesh >= (int)e->model.meshes.size() || !e->model.meshes[in.mesh].indexCount) continue;
        if (sel) extras_.outlined.push_back(items_.size());
        const bool posed = si && in.mesh < (int)si->targets.size() && si->targets[in.mesh].indexCount;
        const bool morphed = !posed && mi && in.mesh < (int)mi->meshes.size() && mi->meshes[in.mesh].indexCount;
        items_.push_back({posed ? &si->targets[in.mesh] : morphed ? &mi->meshes[in.mesh] : &e->model.meshes[in.mesh], world * in.world, e->model.materials[in.mesh]});
        items_.back().lightmapped = mr->bakeLightmap && !posed;
        items_.back().sharp = !mr->motionBlur;
        items_.back().key = (std::hash<std::string>{}(id) ^ ((uint64_t)(&in - e->model.instances.data() + 1) * 0x9E3779B97F4A7C15ull)) * 4 + 3;
        info_.push_back({id, &e->cpuPrims[in.mesh]});
        info_.back().ownerWorld = world;
        if (posed) { // bounds of this pose: the joint boxes moved by the skin matrices (Renderer3D culls with them too)
          ItemInfo& ii = info_.back();
          ii.posed = true;
          ii.boxLo = si->targets[in.mesh].boundsMin;
          ii.boxHi = si->targets[in.mesh].boundsMax;
          for (int c = 0; c < 8; ++c) {
            const glm::vec3 corner((c & 1) ? ii.boxHi.x : ii.boxLo.x, (c & 2) ? ii.boxHi.y : ii.boxLo.y, (c & 4) ? ii.boxHi.z : ii.boxLo.z);
            const glm::vec3 p = glm::vec3(items_.back().model * glm::vec4(corner, 1.f));
            ii.lo = c ? glm::min(ii.lo, p) : p;
            ii.hi = c ? glm::max(ii.hi, p) : p;
          }
          continue;
        }
        bool any = false;
        Bounds(e->cpuPrims[in.mesh], items_.back().model, info_.back().lo, info_.back().hi, any);
      }
    } else {
      if (sel) extras_.outlined.push_back(items_.size());
      items_.push_back({&e->mesh, world, MaterialFor(mr->material)});
      items_.back().lightmapped = mr->bakeLightmap;
      items_.back().sharp = !mr->motionBlur;
      items_.back().key = std::hash<std::string>{}(id) * 4 + 3;
      info_.push_back({id, &e->cpu});
      info_.back().ownerWorld = world;
      bool any = false;
      Bounds(e->cpu, world, info_.back().lo, info_.back().hi, any);
    }
  }
  if (atmosphereSky) { // GFX-1: the hour gives the sun, the moon and the colours of the sky; clouds drift with the wind
    const AtmosphereSky at = EvaluateAtmosphere(atmosphereSky->timeOfDay);
    light_.toLight = at.toLight;
    if (at.moon) {
      light_.color = {at.lightColor.x, at.lightColor.y, at.lightColor.z, 1};
      light_.intensity = kMoonIntensity * at.lightScale;
    } else {
      light_.color = {at.lightColor.x, at.lightColor.y, at.lightColor.z, 1};
      light_.intensity = (sun ? light_.intensity : 6.f) * at.lightScale;
    }
    SkyBackground3D& bg = light_.background;
    bg.zenith = {at.zenith.x, at.zenith.y, at.zenith.z, 1};
    bg.horizon = {at.horizon.x, at.horizon.y, at.horizon.z, 1};
    bg.ground = {at.ground.x, at.ground.y, at.ground.z, 1};
    bg.atmosphere = true;
    bg.cloudCoverage = atmosphereSky->cloudCoverage;
    bg.cloudDensity = atmosphereSky->cloudDensity;
    const float wind = glm::radians(atmosphereSky->windDirection), travel = (float)std::fmod(waterTime * atmosphereSky->cloudSpeed, 1.0e6);
    bg.cloudOffsetX = std::cos(wind) * travel;
    bg.cloudOffsetZ = std::sin(wind) * travel;
    if (!sun) light_.shadows = true; // a day without a placed sun still casts shadows
  }
  if (skinnedThisBuild) r_->SkinBarrier(); // the posed vertices are written before any pass reads them
  for (auto it = splineMeshes_.begin(); it != splineMeshes_.end();) { // spline meshes no longer drawn (6-5c)
    if (it->second.gen + 4 < builds_) { r_->DestroyMesh(it->second.mesh); it = splineMeshes_.erase(it); }
    else ++it;
  }
  for (auto it = morphInsts_.begin(); it != morphInsts_.end();) { // ANIM-8: objects gone or no longer morphing
    if (it->second.used + 4 < builds_) { DestroyMorphInst(it->second); it = morphInsts_.erase(it); }
    else ++it;
  }
  for (auto it = skinInsts_.begin(); it != skinInsts_.end();) { // objects gone or no longer skinned (kept a few builds: two views)
    if (it->second.used + 4 < builds_) { DestroySkinInst(it->second); it = skinInsts_.erase(it); }
    else ++it;
  }
  if ((int)light_.locals.size() > kMaxLocalLights) // nearest to what the camera looks at
    std::partial_sort(light_.locals.begin(), light_.locals.begin() + kMaxLocalLights, light_.locals.end(),
                      [&](const LocalLight3D& a, const LocalLight3D& b) {
                        return glm::distance(a.position, camera.pivot) < glm::distance(b.position, camera.pivot);
                      });
}

QualityTier SceneView::DetectQuality(const ProjectQuality& range, const std::string& cachePath) {
  AutoQuality& a = autoQuality;
  a = {};
  a.on = true;
  a.min = range.min;
  const std::string device = rhi_->gpuName + " | " + rhi_->glVersion;
  std::vector<uint8_t> text;
  if (!cachePath.empty() && ReadFileBytes(std::filesystem::path(std::u8string((const char8_t*)cachePath.c_str())), text) &&
      ParseBenchmarkCache(std::string(text.begin(), text.end()), device, a.highMs, a.measured)) {
    a.cached = true;
  } else {
    BenchmarkResult b;
    const auto t0 = std::chrono::steady_clock::now();
    if (RunQualityBenchmark(*rhi_, *r_, b)) a.highMs = b.highMs;
    a.measured = TierFromBenchmark(a.highMs);
    LogInfo("quality: benchmark {:.2f} ms per frame at high 1920x1080 ({} frames, {:.0f} ms) -> {}", a.highMs, b.frames,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), TierKey(a.measured));
    if (!cachePath.empty() && a.highMs > 0) {
      const std::filesystem::path p(std::u8string((const char8_t*)cachePath.c_str()));
      std::error_code ec;
      std::filesystem::create_directories(p.parent_path(), ec);
      const std::string json = BenchmarkCacheJson(device, a.highMs, a.measured);
      if (std::FILE* f = _wfopen(p.c_str(), L"wb")) {
        std::fwrite(json.data(), 1, json.size(), f);
        std::fclose(f);
      }
    }
  }
  a.chosen = range.Clamp(a.measured);
  governor.Reset();
  LogInfo("quality: auto {} (device {}, {:.2f} ms at high{}, project range {}..{})", TierKey(a.chosen), TierKey(a.measured), a.highMs,
          a.cached ? ", cached" : "", TierKey(range.min), TierKey(range.max));
  return a.chosen;
}

bool SceneView::FeedFrameTime(double now, double frameMs) {
  if (!autoQuality.on || !governor.Feed(now, frameMs) || quality.tier <= autoQuality.min) return false;
  const QualityTier from = quality.tier, to = (QualityTier)((int)from - 1);
  LogInfo("quality: frame time {:.1f} ms over the {:.1f} ms budget -> {} to {}", governor.lastStepAverageMs, governor.budgetMs, TierKey(from),
          TierKey(to));
  quality = QualityPreset(to);
  ++autoQuality.stepsDown;
  if (onAutoTier) onAutoTier(to);
  return true;
}

void SceneView::Render(EditorModel& model, const AssetDatabase* assets, const Widget& v, float scale) {
  vx_ = v.x; vy_ = v.y; vw_ = std::max(v.w, 1.f); vh_ = std::max(v.h, 1.f);
  int32_t pw = std::max(1, (int32_t)std::lround(v.w * scale)), ph = std::max(1, (int32_t)std::lround(v.h * scale));
  if (!rt_.Valid() || pw != pw_ || ph != ph_) {
    rhi_->DestroyRenderTarget(rt_);
    rt_ = rhi_->CreateRenderTarget(pw, ph, 1); // MSAA (by tier) happens inside the renderer
    pw_ = pw;
    ph_ = ph;
  }
  auto t0 = std::chrono::steady_clock::now();
  if (materials_) materials_->SetTextureLimits(quality); // texture groups of the tier (3-5c)
  BuildItems(model, assets);
  const auto tBuilt = std::chrono::steady_clock::now();
  r_->SetColorGrading(hasGrading_ ? &grading_ : nullptr);
  { // GI Tier 0: probes or the volume changed (added, moved, resized) -> bake again, two bounces; the chip adds one more
    uint64_t key = 1469598103934665603ull;
    auto fold = [&](float value) {
      uint32_t bits;
      std::memcpy(&bits, &value, 4);
      key = (key ^ bits) * 1099511628211ull;
    };
    for (const ReflectionProbe3D& p : probes_)
      for (float value : {p.position.x, p.position.y, p.position.z, p.boxMin.x, p.boxMin.y, p.boxMin.z, p.boxMax.x, p.boxMax.y, p.boxMax.z,
                          p.intensity, p.boxProjection ? 1.f : 0.f}) fold(value);
    if (hasVolume_)
      for (float value : {volume_.boxMin.x, volume_.boxMin.y, volume_.boxMin.z, volume_.boxMax.x, volume_.boxMax.y, volume_.boxMax.z,
                          (float)volume_.count.x, (float)volume_.count.y, (float)volume_.count.z, volume_.intensity}) fold(value);
    const bool anyGI = !probes_.empty() || hasVolume_;
    // Lightmaps (GI Tier 0-C) take longer: they bake from the chip only; the chip lights up while they are stale.
    uint64_t lmKey = 1469598103934665603ull;
    for (const DrawItem3D& it : items_) {
      if (!it.lightmapped) continue;
      ++lightmapItems_;
      lmKey = (lmKey ^ (uint64_t)(uintptr_t)it.mesh) * 1099511628211ull;
      for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
          uint32_t bits;
          std::memcpy(&bits, &it.model[c][r], 4);
          lmKey = (lmKey ^ bits) * 1099511628211ull;
        }
    }
    lightmapKey_ = lightmapItems_ ? lmKey : 0;
    if (!lightmapItems_ && r_->LightmappedObjects()) {
      r_->ClearLightmaps();
      bakedLightmapKey_ = 0;
    }
    // Baked GI cache (GI Tier 0-D): a bake of exactly these inputs is loaded instead of baked again.
    auto cachePath = [](uint64_t h) { return bdg::PathToU8((std::filesystem::current_path() / ".cache" / "gi" / std::format("scene-{:016x}.bdggi", h))); };
    auto tryLoad = [&]() {
      const uint64_t h = r_->GIInputHash(items_, light_);
      std::string err;
      if (!r_->LoadGI(cachePath(h), items_, h, &err)) return false;
      r_->giCacheNote = "loaded " + cachePath(h);
      if (r_->LightmappedObjects()) bakedLightmapKey_ = lightmapKey_;
      LogInfo("gi: loaded {} ({} probe(s), {} volume probe(s), {} lightmapped)", cachePath(h), r_->BakedProbes(), r_->VolumeProbes(),
              r_->LightmappedObjects());
      return true;
    };
    bool baked = false;
    if (bakeRequested_ && lightmapItems_) {
      r_->BakeLightmaps(items_, light_);
      bakedLightmapKey_ = lightmapKey_;
      baked = true;
    }
    if (key != probeKey_) {
      probeKey_ = key;
      r_->SetProbes(probes_);
      r_->SetVolume(hasVolume_ ? &volume_ : nullptr);
      firstBake_ = anyGI && !(bakeRequested_ ? false : tryLoad());
    } else if (lightmapItems_ && lightmapKey_ != lastLoadTry_ && lightmapKey_ != bakedLightmapKey_ && !bakeRequested_) {
      lastLoadTry_ = lightmapKey_; // lightmapped objects changed: a matching earlier bake may be on disk
      tryLoad();
    }
    if ((firstBake_ || bakeRequested_) && anyGI) {
      auto b0 = std::chrono::steady_clock::now();
      r_->BakeProbes(items_, light_);
      if (firstBake_) r_->BakeProbes(items_, light_);
      LogInfo("gi: baked {} probe(s){}{} in {:.0f} ms", probes_.size(), firstBake_ ? ", 2 bounces" : ", one more bounce",
              hasVolume_ ? std::format(", volume {} probes", r_->VolumeProbes()) : std::string(),
              std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - b0).count());
      baked = true;
    }
    if (baked) { // keep it for the next time these inputs come back (reopening the scene, undo)
      const uint64_t h = r_->GIInputHash(items_, light_);
      std::string err;
      if (r_->SaveGI(cachePath(h), h, &err)) {
        r_->giCacheNote = "saved " + cachePath(h);
        LogInfo("gi: saved {}", cachePath(h));
      } else {
        LogWarn("gi: could not save the bake: {}", err);
      }
      if (std::getenv("BDG_GI_DIAGNOSE")) {
        std::string text = r_->DiagnoseGI(items_);
        for (size_t a = 0, b; a < text.size(); a = b + 1) {
          b = text.find('\n', a);
          if (b == std::string::npos) b = text.size();
          LogInfo("gi diagnose: {}", text.substr(a, b - a));
        }
      }
    }
    firstBake_ = bakeRequested_ = false;
  }
  light_.post = PostAt(camera.ToCamera().position);
  extras_.needDepth = VfxWorld::Instance().NeedsDepth();
  extras_.transparent = [this](const glm::mat4& view, const glm::mat4& proj) { // particles (6-VFX P-1) while playing
    VfxWorld::Instance().SetTier(quality.tier);
    DrawParticles(*rhi_, VfxWorld::Instance(), view, proj, r_->SceneGeometry());
    sprites_.Draw(*rhi_, view, proj);
  };
  const size_t sceneItems = items_.size();
  terrain_->Append(model.scene, assets ? assets->Root() : std::string(), *rhi_, *r_, camera.ToCamera(), pw_ / (float)std::max(ph_, 1), quality, items_);
  const size_t particleItems = items_.size(), particleLights = light_.locals.size(); // mesh and light particles
  AppendParticleScene(VfxWorld::Instance(), *r_, vfxMeshes_, items_, light_.locals);
  const auto tRender = std::chrono::steady_clock::now();
  extras_.noMotionBlur = true; // the editing view stays sharp (GFX-5)
  r_->Render(rt_, pw_, ph_, camera.ToCamera(), light_, items_, {0.17f, 0.19f, 0.22f, 1}, &extras_, &quality);
  if (static const bool profile = std::getenv("BDG_CPU_PROFILE") != nullptr; profile && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > 16.0) {
    const auto tEnd = std::chrono::steady_clock::now();
    LogInfo("cpu: scene view: items {:.1f} ms, before render {:.1f} ms, Render() {:.1f} ms", std::chrono::duration<double, std::milli>(tBuilt - t0).count(),
            std::chrono::duration<double, std::milli>(tRender - tBuilt).count(), std::chrono::duration<double, std::milli>(tEnd - tRender).count());
    LogInfo("cpu: render phases:{}", RenderCpuPhases());
  }
  items_.resize(particleItems);
  light_.locals.resize(particleLights);
  items_.resize(sceneItems);
  lastShafts_ = r_->Stats().shafts;
  lastStats_ = r_->Stats();
  if (autoQuality.on && !r_->Stats().passes.empty()) { // frame drop guard (3-5c): the GPU time of a finished frame
    double gpu = 0;
    for (const RenderStats::Pass& p : r_->Stats().passes) gpu += p.ms;
    FeedFrameTime(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), gpu);
  }
  { // platform budget (3-7): what this view drew, and its heaviest objects
    const RenderStats& st = r_->Stats();
    budgetUse_.draws = st.sceneDraws;
    budgetUse_.triangles = 0;
    std::unordered_map<std::string, Culprit> by;
    for (size_t i = 0; i < items_.size(); ++i) {
      if (!items_[i].mesh) continue;
      const double tris = items_[i].mesh->indexCount / 3.0;
      budgetUse_.triangles += tris;
      Culprit& c = by[info_[i].owner];
      c.id = info_[i].owner;
      c.triangles += tris;
      ++c.draws;
    }
    budgetUse_.textureMB = rhi_->Memory().textures / (1024.0 * 1024.0);
    budgetUse_.lights = st.localLights + (light_.intensity > 0 ? 1 : 0);
    budgetUse_.shadowLights = (st.shadowMap > 0 ? 1 : 0) + st.localShadows;
    culprits_.clear();
    for (auto& [id, c] : by) {
      const SceneObject* o = model.scene.Find(id);
      if (!o) continue;
      c.name = o->name;
      culprits_.push_back(c);
    }
    std::sort(culprits_.begin(), culprits_.end(), [](const Culprit& a, const Culprit& b) { return a.triangles > b.triangles; });
    if (culprits_.size() > 3) culprits_.resize(3);
  }
  renderMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

bool SceneView::ProjectUI(const glm::vec3& p, float& x, float& y) const {
  float px = 0, py = 0;
  if (pw_ <= 0 || !ProjectToPixel(camera.ToCamera(), pw_, ph_, p, px, py)) return false;
  x = vx_ + px / pw_ * vw_;
  y = vy_ + (1.f - py / ph_) * vh_;
  return true;
}

std::string SceneView::Pick(const EditorModel& model, float x, float y) const {
  if (pw_ <= 0) return {};
  // Icons first (lights and cameras have no surface): within the icon's radius of the cursor.
  std::string best;
  float bestD = iconSize > 0 ? std::max(IconPixels(iconSize) * 0.6f, 8.f) : 0.f;
  for (const Icon& ic : icons_) {
    float ix, iy;
    if (ProjectUI(ic.pos, ix, iy) && std::hypot(ix - x, iy - y) < bestD) { bestD = std::hypot(ix - x, iy - y); best = ic.id; }
  }
  if (!best.empty()) return best;
  Camera3D cam = camera.ToCamera();
  glm::mat4 inv = glm::inverse(cam.Projection((float)pw_ / ph_) * cam.View());
  float nx = (x - vx_) / vw_ * 2.f - 1.f, ny = 1.f - (y - vy_) / vh_ * 2.f;
  glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  glm::vec3 o = glm::vec3(a) / a.w, d = glm::normalize(glm::vec3(b) / b.w - o);
  float bestT = 1e30f;
  for (size_t i = 0; i < items_.size(); ++i) {
    if (!info_[i].cpu || !model.scene.Find(info_[i].owner)) continue;
    glm::mat4 toLocal = glm::inverse(items_[i].model);
    glm::vec3 lo = glm::vec3(toLocal * glm::vec4(o, 1)), ld = glm::vec3(toLocal * glm::vec4(d, 0));
    const MeshData& m = *info_[i].cpu;
    for (size_t k = 0; k + 2 < m.indices.size(); k += 3) {
      const Vertex3D &p0 = m.vertices[m.indices[k]], &p1 = m.vertices[m.indices[k + 1]], &p2 = m.vertices[m.indices[k + 2]];
      float t;
      if (!RayTriangle(lo, ld, {p0.px, p0.py, p0.pz}, {p1.px, p1.py, p1.pz}, {p2.px, p2.py, p2.pz}, t)) continue;
      float dist = glm::distance(o, glm::vec3(items_[i].model * glm::vec4(lo + ld * t, 1))); // compare in world units
      if (dist < bestT) { bestT = dist; best = info_[i].owner; }
    }
  }
  float st = 0;
  if (const std::string sp = sprites_.Pick(o, d, st); !sp.empty() && st < bestT) best = sp; // a sprite in front of the meshes
  return best;
}

std::string SceneView::PlaceSprite(EditorModel& model, const std::string& imagePath, float x, float y) {
  Camera3D cam = camera.ToCamera();
  const glm::mat4 inv = glm::inverse(cam.Projection((float)pw_ / std::max(ph_, 1)) * cam.View());
  const float nx = (x - vx_) / std::max(vw_, 1.f) * 2.f - 1.f, ny = 1.f - (y - vy_) / std::max(vh_, 1.f) * 2.f;
  const glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  const glm::vec3 o = glm::vec3(a) / a.w, d = glm::normalize(glm::vec3(b) / b.w - o);
  glm::vec3 at = camera.pivot;
  if (std::fabs(d.z) > 1e-4f) {
    const float t = -o.z / d.z;
    if (t > 0) at = o + d * t;
  }
  at.z = 0;
  if (snap.always) {
    at.x = SnapValue(at.x, snap.move);
    at.y = SnapValue(at.y, snap.move);
  }
  std::string id;
  for (int k = 1; id.empty() || model.scene.Find(id); ++k) id = std::format("sp{}", k);
  const size_t slash = imagePath.find_last_of('/'), dot = imagePath.find_last_of('.');
  const size_t from = slash == std::string::npos ? 0 : slash + 1;
  const std::string stem = imagePath.substr(from, dot == std::string::npos || dot < from ? std::string::npos : dot - from);
  auto esc = [](const std::string& in) {
    std::string out;
    for (char ch : in) {
      if (ch == '"' || ch == '\\') out += '\\';
      out += ch;
    }
    return out;
  };
  model.bus.BeginGroup(std::format("Add {}", stem), "ui");
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!model.bus.Execute(c, &err)) LogWarn("drop: {}", err);
  };
  run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, esc(stem)));
  run("addcomp", id, std::format(R"({{"type":"Sprite","value":{{"image":"{}"}}}})", esc(imagePath)));
  run("set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", at.x, at.y, at.z));
  model.bus.EndGroup();
  model.Select(id);
  return id;
}

glm::mat4 SceneView::ItemMatrix(const EditorModel& model, size_t i) const {
  if (!model.scene.Find(info_[i].owner)) return items_[i].model;
  return model.scene.WorldMatrix(info_[i].owner) * glm::inverse(info_[i].ownerWorld) * items_[i].model;
}

bool SceneView::Owned(const EditorModel& model, const std::string& owner, const std::set<std::string>& ids) const {
  for (std::string o = owner; !o.empty();) {
    if (ids.count(o)) return true;
    const SceneObject* so = model.scene.Find(o);
    o = so ? so->parent : "";
  }
  return false;
}

bool SceneView::ObjectBounds(const EditorModel& model, const std::string& id, glm::vec3& lo, glm::vec3& hi) const {
  bool any = false;
  const std::set<std::string> ids{id};
  any = sprites_.Bounds(id, lo, hi);
  for (size_t i = 0; i < items_.size(); ++i)
    if (info_[i].cpu && Owned(model, info_[i].owner, ids)) {
      if (info_[i].posed) { // 7-1: the pose's box
        const glm::mat4 m = ItemMatrix(model, i);
        for (int c = 0; c < 8; ++c) {
          const glm::vec3 corner((c & 1) ? info_[i].boxHi.x : info_[i].boxLo.x, (c & 2) ? info_[i].boxHi.y : info_[i].boxLo.y,
                                 (c & 4) ? info_[i].boxHi.z : info_[i].boxLo.z);
          const glm::vec3 p = glm::vec3(m * glm::vec4(corner, 1.f));
          lo = any ? glm::min(lo, p) : p;
          hi = any ? glm::max(hi, p) : p;
          any = true;
        }
      } else Bounds(*info_[i].cpu, ItemMatrix(model, i), lo, hi, any);
    }
  return any;
}

bool SceneView::RaycastUI(const EditorModel& model, float x, float y, const std::set<std::string>& skip, glm::vec3& hit,
                          glm::vec3& normal, std::string* owner) const {
  if (pw_ <= 0) return false;
  Camera3D cam = camera.ToCamera();
  glm::mat4 inv = glm::inverse(cam.Projection((float)pw_ / ph_) * cam.View());
  float nx = (x - vx_) / vw_ * 2.f - 1.f, ny = 1.f - (y - vy_) / vh_ * 2.f;
  glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  glm::vec3 o = glm::vec3(a) / a.w, d = glm::normalize(glm::vec3(b) / b.w - o);
  if (!RaycastWorld(model, o, d, skip, hit, normal, owner)) return false;
  if (glm::dot(normal, d) > 0) normal = -normal; // facing the camera
  return true;
}

bool SceneView::RaycastWorld(const EditorModel& model, const glm::vec3& o, const glm::vec3& d, const std::set<std::string>& skip, glm::vec3& hit,
                             glm::vec3& normal, std::string* owner) const {
  float best = 1e30f;
  for (size_t i = 0; i < items_.size(); ++i) {
    if (!info_[i].cpu || !model.scene.Find(info_[i].owner) || Owned(model, info_[i].owner, skip)) continue;
    const glm::mat4 m = ItemMatrix(model, i);
    const MeshData& md = *info_[i].cpu;
    for (size_t k = 0; k + 2 < md.indices.size(); k += 3) {
      const Vertex3D &v0 = md.vertices[md.indices[k]], &v1 = md.vertices[md.indices[k + 1]], &v2 = md.vertices[md.indices[k + 2]];
      const glm::vec3 p0 = glm::vec3(m * glm::vec4(v0.px, v0.py, v0.pz, 1)), p1 = glm::vec3(m * glm::vec4(v1.px, v1.py, v1.pz, 1)),
                      p2 = glm::vec3(m * glm::vec4(v2.px, v2.py, v2.pz, 1));
      float t;
      if (!RayTriangle(o, d, p0, p1, p2, t) || t >= best) continue;
      best = t;
      hit = o + d * t;
      glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
      normal = glm::dot(n, n) > 1e-20f ? glm::normalize(n) : glm::vec3(0, 1, 0);
      if (glm::dot(normal, d) > 0) normal = -normal; // facing the ray
      if (owner) *owner = info_[i].owner;
    }
  }
  return best < 1e30f;
}

bool SceneView::NearestVertexUI(const EditorModel& model, float x, float y, const std::set<std::string>& ids, bool inIds, float maxDist,
                                glm::vec3& vertex) const {
  float best = maxDist;
  bool found = false;
  for (size_t i = 0; i < items_.size(); ++i) {
    if (!info_[i].cpu || !model.scene.Find(info_[i].owner) || Owned(model, info_[i].owner, ids) != inIds) continue;
    const glm::mat4 m = ItemMatrix(model, i);
    for (const Vertex3D& v : info_[i].cpu->vertices) {
      const glm::vec3 p = glm::vec3(m * glm::vec4(v.px, v.py, v.pz, 1));
      float sx, sy;
      if (!ProjectUI(p, sx, sy)) continue;
      const float dist = std::hypot(sx - x, sy - y);
      if (dist < best) { best = dist; vertex = p; found = true; }
    }
  }
  return found;
}

bool SceneView::MeasurePoint(const EditorModel& model, float x, float y, glm::vec3& p) const {
  if (vHeld_ && NearestVertexUI(model, x, y, {}, false, 24.f, p)) return true; // V: onto a vertex
  glm::vec3 n;
  if (RaycastUI(model, x, y, {}, p, n)) return true;
  // nothing under the mouse: the ground plane (y = 0)
  Camera3D cam = camera.ToCamera();
  glm::mat4 inv = glm::inverse(cam.Projection((float)pw_ / ph_) * cam.View());
  float nx = (x - vx_) / vw_ * 2.f - 1.f, ny = 1.f - (y - vy_) / vh_ * 2.f;
  glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  glm::vec3 o = glm::vec3(a) / a.w, d = glm::normalize(glm::vec3(b) / b.w - o);
  if (std::abs(d.y) < 1e-6f || -o.y / d.y <= 0) return false;
  p = o + d * (-o.y / d.y);
  return true;
}

const SceneView::MeshEntry* SceneView::BlockMesh(int shape, const glm::vec3& size, int steps) {
  const std::string key = std::format("{}|{}|{}|{}|{}", shape, size.x, size.y, size.z, shape == (int)BlockoutShape::Stairs ? steps : 0);
  auto it = blocks_.find(key);
  if (it == blocks_.end()) {
    MeshEntry e;
    e.cpu = MakeBlock((BlockShape)shape, std::abs(size.x), std::abs(size.y), std::abs(size.z), steps);
    e.mesh = r_->CreateMesh(e.cpu);
    it = blocks_.emplace(key, std::move(e)).first;
  }
  it->second.hash = 1; // used this frame
  return &it->second;
}

const SceneView::MeshEntry* SceneView::SplineMeshFor(const std::string& id, const Spline& spline, const SplineMesh& sm, const AssetDatabase* assets) {
  ValueType sv, mv;
  sv.type = mv.type = FieldType::Struct;
  sv.structType = &Spline::StaticType();
  mv.structType = &SplineMesh::StaticType();
  const MeshEntry* src = sm.shape == SplineMeshShape::Mesh ? Resolve(sm.mesh, assets, true) : nullptr; // built once: read it now
  MeshData merged; // a model: every placed primitive in model space
  const MeshData* source = nullptr;
  if (src && !src->isModel) source = &src->cpu;
  else if (src) {
    for (const Model3D::Instance& in : src->model.instances) {
      if (in.mesh < 0 || in.mesh >= (int)src->cpuPrims.size()) continue;
      const uint32_t base = (uint32_t)merged.vertices.size();
      for (Vertex3D v : src->cpuPrims[in.mesh].vertices) {
        const glm::vec3 p = glm::vec3(in.world * glm::vec4(v.px, v.py, v.pz, 1));
        v.px = p.x; v.py = p.y; v.pz = p.z;
        merged.vertices.push_back(v);
      }
      for (uint32_t i : src->cpuPrims[in.mesh].indices) merged.indices.push_back(base + i);
    }
    source = &merged;
  }
  const uint64_t hash = std::hash<std::string>{}(Registry::ToJson(&spline, sv) + Registry::ToJson(&sm, mv)) ^ (uint64_t)(uintptr_t)src ^ (src ? src->gen * 31 + src->hash : 0);
  MeshEntry& e = splineMeshes_[id];
  e.gen = builds_;
  if (e.hash != hash) {
    if (e.mesh.indexCount) r_->DestroyMesh(e.mesh);
    e.mesh = {};
    e.cpu = BuildSplineMesh(sm, SplineCurve::Of(spline), source);
    e.hash = hash;
    if (!e.cpu.indices.empty()) e.mesh = r_->CreateMesh(e.cpu);
  }
  return e.mesh.indexCount ? &e : nullptr;
}

// The Spline tool's snapping (6-5c): the nearest mesh or terrain surface under a UI point, skipping the spline itself.
std::function<bool(float, float, const std::string&, glm::vec3&)> SceneView::SplineSurface(const EditorModel& model, const Widget& v) const {
  return [this, &model, &v](float x, float y, const std::string& skip, glm::vec3& hit) {
    const Camera3D cam = camera.ToCamera();
    std::set<std::string> sk;
    if (!skip.empty()) sk.insert(skip);
    glm::vec3 h, n;
    bool any = RaycastUI(model, x, y, sk, h, n);
    if (any) hit = h;
    std::string tid;
    TerrainData* td = nullptr;
    glm::vec3 local;
    if (TerrainTool::Pick(model, v, cam, x, y, tid, td, local)) {
      const glm::vec3 w = local + glm::vec3(model.scene.WorldMatrix(tid)[3]);
      if (!any || glm::distance(cam.position, w) < glm::distance(cam.position, hit)) hit = w;
      any = true;
    }
    return any;
  };
}

std::vector<SceneView::FaceHandle> SceneView::FaceHandles(const EditorModel& model) const {
  std::vector<FaceHandle> out;
  if (model.tool != "blockout" || model.Selected().empty()) return out;
  SceneObject* o = const_cast<SceneObject*>(model.scene.Find(model.Selected()));
  Component* c = o ? o->Find("Blockout") : nullptr;
  if (!c) return out;
  const glm::vec3 s = space::ToGlm(static_cast<const Blockout*>(c->data)->size);
  const glm::mat4 w = model.scene.WorldMatrix(o->id);
  const glm::vec3 centers[6] = {{s.x * 0.5f, s.y * 0.5f, 0}, {-s.x * 0.5f, s.y * 0.5f, 0}, {0, s.y, 0}, {0, 0, 0},
                                {0, s.y * 0.5f, s.z * 0.5f}, {0, s.y * 0.5f, -s.z * 0.5f}};
  const glm::vec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  const glm::mat3 nm = glm::transpose(glm::inverse(glm::mat3(w)));
  for (int f = 0; f < 6; ++f) out.push_back({f, glm::vec3(w * glm::vec4(centers[f], 1)), glm::normalize(nm * dirs[f])});
  return out;
}

bool SceneView::FaceHandlePoint(const EditorModel& model, int face, float& x, float& y) const {
  for (const FaceHandle& h : FaceHandles(model))
    if (h.face == face) return ProjectUI(h.center, x, y);
  return false;
}

int SceneView::Reimport(const std::vector<std::string>& changed) {
  int n = 0;
  for (auto it = meshes_.begin(); it != meshes_.end();) {
    MeshEntry& e = it->second;
    std::string why;
    for (const std::string& c : changed) {
      if (c == it->first) { why = "changed"; break; }
      if (std::find(e.deps.begin(), e.deps.end(), c) != e.deps.end()) { why = c + " changed"; break; }
    }
    if (why.empty()) { ++it; continue; }
    DestroyEntry(e);
    LogInfo("assets: re-importing {} ({})", it->first, why);
    it = meshes_.erase(it);
    ++n;
  }
  reimports_ += n;
  return n;
}

std::string SceneView::PlacePrefab(EditorModel& model, const std::string& prefabPath) { return PlacePrefabAt(model, prefabPath, hoverX_, hoverY_); }

bool SceneView::DropPoint(const EditorModel& model, float x, float y, glm::vec3& at) const {
  glm::vec3 n;
  at = {0, 0, 0};
  if (!RaycastUI(model, x, y, {}, at, n) && !MeasurePoint(model, x, y, at)) at = glm::vec3(camera.pivot.x, 0, camera.pivot.z);
  if (snap.always) {
    at.x = SnapValue(at.x, snap.move);
    at.z = SnapValue(at.z, snap.move);
  }
  return true;
}

std::string SceneView::PlacePrefabAt(EditorModel& model, const std::string& prefabPath, float x, float y) {
  glm::vec3 at;
  DropPoint(model, x, y, at);
  const Vec3 p{at.x, at.y, at.z};
  return model.AddPrefabInstance(prefabPath, "", &p);
}

std::string SceneView::PlaceModel(EditorModel& model, const std::string& meshPath, float x, float y) {
  glm::vec3 at{0}, n;
  if (!RaycastUI(model, x, y, {}, at, n) && !MeasurePoint(model, x, y, at)) at = glm::vec3(camera.pivot.x, 0, camera.pivot.z);
  if (snap.always) {
    at.x = SnapValue(at.x, snap.move);
    at.z = SnapValue(at.z, snap.move);
  }
  std::string id;
  for (int k = 1; id.empty() || model.scene.Find(id); ++k) id = std::format("m{}", k);
  const size_t slash = meshPath.find_last_of('/'), dot = meshPath.find_last_of('.');
  const std::string stem = meshPath.substr(slash == std::string::npos ? 0 : slash + 1,
                                           dot == std::string::npos || (slash != std::string::npos && dot < slash) ? std::string::npos
                                                                                                                 : dot - (slash == std::string::npos ? 0 : slash + 1));
  model.bus.BeginGroup(std::format("Add {}", stem), "ui");
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!model.bus.Execute(c, &err)) LogWarn("drop: {}", err);
  };
  std::string q; // JSON string body
  for (char ch : meshPath) {
    if (ch == '"' || ch == '\\') q += '\\';
    q += ch;
  }
  std::string qn;
  for (char ch : stem) {
    if (ch == '"' || ch == '\\') qn += '\\';
    qn += ch;
  }
  run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, qn));
  run("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}"}}}})", q));
  run("set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", at.x, at.y, at.z));
  model.bus.EndGroup();
  model.Select(id);
  return id;
}

std::string SceneView::CreateBlock(EditorModel& model, int shape) {
  static const char* names[] = {"Box", "Stairs", "Ramp", "Cylinder"};
  static const char* sizes[] = {"[1,1,1]", "[1,1,2]", "[1,1,2]", "[1,1,1]"};
  shape = std::clamp(shape, 0, 3);
  glm::vec3 at{0}, n;
  if (!RaycastUI(model, vx_ + vw_ * 0.5f, vy_ + vh_ * 0.5f, {}, at, n)) at = glm::vec3(camera.pivot.x, 0, camera.pivot.z);
  const float step = snap.always ? snap.move : 0.5f; // on the grid
  at.x = SnapValue(at.x, step);
  at.z = SnapValue(at.z, step);
  std::string id;
  for (int k = 1; id.empty() || model.scene.Find(id); ++k) id = std::format("b{}", k);
  model.bus.BeginGroup(std::format("Add {}", names[shape]), "ui");
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!model.bus.Execute(c, &err)) LogWarn("blockout: {}", err);
  };
  run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, names[shape]));
  run("addcomp", id, std::format(R"({{"type":"Blockout","value":{{"shape":"{}","size":{}}}}})", names[shape], sizes[shape]));
  run("set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", at.x, at.y, at.z));
  model.bus.EndGroup();
  model.Select(id);
  return id;
}

std::vector<BudgetBar> SceneView::BudgetBars() const {
  return EvaluateBudget(budgetUse_, BudgetForTier(budgetMedium[std::clamp(budgetPlatform, 0, kBudgetPlatforms - 1)], quality.tier));
}

bool SceneView::BudgetOver() const {
  for (const BudgetBar& b : BudgetBars())
    if (b.level == 2) return true;
  return false;
}

std::vector<SceneView::Culprit> SceneView::BudgetCulprits() const { return culprits_; }

std::string SceneView::DescribeBudget() const {
  std::string s = std::format("{} · {}", PlatformName(budgetPlatform), TierLabel(quality.tier));
  for (const BudgetBar& b : BudgetBars()) s += std::format(" · {} {}{}", b.label, b.text, b.level == 2 ? " OVER" : b.level == 1 ? " near" : "");
  return s;
}

bool SceneView::AlignSelection(EditorModel& model, int axis, AlignMode mode) {
  std::set<std::string> sel(model.Selection().begin(), model.Selection().end());
  std::vector<std::string> ids;
  for (const std::string& id : model.Selection()) { // top-level picks only: a selected parent carries its children
    const SceneObject* o = model.scene.Find(id);
    if (o && const_cast<SceneObject*>(o)->Find("Transform") && !(!o->parent.empty() && Owned(model, o->parent, sel))) ids.push_back(id);
  }
  std::vector<AlignBox> boxes;
  std::vector<std::string> kept;
  for (const std::string& id : ids) {
    AlignBox b;
    if (!ObjectBounds(model, id, b.lo, b.hi)) b.lo = b.hi = space::ToGlm(model.scene.WorldPosition(id));
    boxes.push_back(b);
    kept.push_back(id);
  }
  if (boxes.size() < (mode == AlignMode::Distribute ? 3u : 2u)) return false;
  const std::vector<float> offsets = AlignOffsets(boxes, axis, mode);
  const char* modeName = mode == AlignMode::Min ? "min" : mode == AlignMode::Center ? "centre" : mode == AlignMode::Max ? "max" : "distribute";
  model.bus.BeginGroup(std::format("Align {} {} ({} objects)", "XYZ"[axis], modeName, kept.size()), "ui");
  int moved = 0;
  for (size_t k = 0; k < kept.size(); ++k) {
    if (std::abs(offsets[k]) < 1e-6f) continue;
    const SceneObject* o = model.scene.Find(kept[k]);
    glm::vec3 world = glm::vec3(model.scene.WorldMatrix(kept[k])[3]);
    world[axis] += offsets[k];
    const glm::mat4 toParent = o->parent.empty() ? glm::mat4(1.f) : glm::inverse(model.scene.WorldMatrix(o->parent));
    const glm::vec3 local = glm::vec3(toParent * glm::vec4(world, 1.f));
    Command c;
    c.name = "set";
    c.target = kept[k];
    c.args = std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", local.x, local.y, local.z);
    std::string err;
    if (model.bus.Execute(c, &err)) ++moved;
    else LogWarn("align: {}", err);
  }
  if (moved) model.bus.EndGroup();
  else { std::string err; model.bus.CancelGroup(&err); }
  return moved > 0;
}

bool SceneView::ObjectCenter(const EditorModel& model, const std::string& id, glm::vec3& center, float& radius) const {
  glm::vec3 lo{0}, hi{0};
  bool any = false;
  for (size_t i = 0; i < items_.size(); ++i) {
    std::string owner = info_[i].owner; // the object or one of its children
    bool inside = false;
    while (!owner.empty() && !inside) {
      inside = owner == id;
      const SceneObject* o = model.scene.Find(owner);
      owner = o ? o->parent : "";
    }
    if (inside && info_[i].cpu) Bounds(*info_[i].cpu, items_[i].model, lo, hi, any);
  }
  if (!any) {
    if (!model.scene.Find(id)) return false;
    lo = hi = space::ToGlm(model.scene.WorldPosition(id));
    lo -= glm::vec3(0.5f);
    hi += glm::vec3(0.5f);
  }
  center = (lo + hi) * 0.5f;
  radius = std::max(glm::length(hi - lo) * 0.5f, 0.25f);
  return true;
}

bool SceneView::CurrentGizmo(const EditorModel& model, GizmoMode& mode, GizmoFrame& frame, GizmoView& view) const {
  if (model.tool == "move") mode = GizmoMode::Move;
  else if (model.tool == "rotate") mode = GizmoMode::Rotate;
  else if (model.tool == "scale") mode = GizmoMode::Scale;
  else return false;
  const SceneObject* o = model.Selected().empty() ? nullptr : model.scene.Find(model.Selected());
  if (!o || !const_cast<SceneObject*>(o)->Find("Transform") || pw_ <= 0) return false;
  view.camera = camera.ToCamera();
  view.x = vx_; view.y = vy_; view.w = vw_; view.h = vh_;
  glm::mat4 world = model.scene.WorldMatrix(o->id);
  glm::mat3 axes(1.f);
  if (localSpace || mode == GizmoMode::Scale)
    for (int i = 0; i < 3; ++i) {
      glm::vec3 c = glm::vec3(world[i]);
      axes[i] = glm::length(c) > 1e-8f ? glm::normalize(c) : glm::mat3(1.f)[i];
    }
  frame = MakeGizmoFrame(view, glm::vec3(world[3]), axes);
  return true;
}

bool SceneView::GizmoPoint(const EditorModel& model, GizmoHandle h, float& x, float& y) const {
  GizmoMode mode;
  GizmoFrame f;
  GizmoView v;
  glm::vec2 p;
  if (!CurrentGizmo(model, mode, f, v) || !GizmoHandlePoint(mode, h, f, v, p)) return false;
  x = p.x;
  y = p.y;
  return true;
}

// Applies a drag delta to every dragged object from its values at the start of the drag (never accumulates).
void SceneView::ApplyGizmo(EditorModel& model, const GizmoDelta& d) {
  auto rotationOf = [](const glm::mat4& m) {
    glm::mat3 r;
    for (int i = 0; i < 3; ++i) {
      glm::vec3 c = glm::vec3(m[i]);
      r[i] = glm::length(c) > 1e-8f ? glm::normalize(c) : glm::mat3(1.f)[i];
    }
    return glm::normalize(glm::quat_cast(r));
  };
  auto set = [&](const std::string& id, const char* field, const glm::vec3& v) {
    Command c;
    c.name = "set";
    c.target = id;
    c.args = std::format(R"({{"path":"Transform.{}","value":[{},{},{}]}})", field, v.x, v.y, v.z);
    std::string err;
    if (!model.bus.Execute(c, &err)) LogWarn("gizmo: {}", err);
  };
  const GizmoMode mode = gizmo_.Mode();
  const glm::vec3 pivot = gizmo_.Frame().origin;
  for (const DragStart& s : starts_) {
    glm::vec3 worldPos = glm::vec3(s.world[3]);
    glm::mat4 toParent = glm::inverse(s.parentWorld);
    if (mode == GizmoMode::Move) {
      set(s.id, "position", glm::vec3(toParent * glm::vec4(worldPos + d.move, 1.f)));
    } else if (mode == GizmoMode::Rotate) {
      glm::quat local = glm::inverse(rotationOf(s.parentWorld)) * (d.rotate * rotationOf(s.world));
      set(s.id, "rotation", space::ToGlm(space::QuatToEulerDegrees(glm::normalize(local))));
      if (starts_.size() > 1) // several objects turn around the primary one
        set(s.id, "position", glm::vec3(toParent * glm::vec4(pivot + d.rotate * (worldPos - pivot), 1.f)));
    } else {
      set(s.id, "scale", space::ToGlm(s.scale) * d.scale);
    }
  }
  gizmoChanged_ = true;
}

void SceneView::Frame(const EditorModel& model) {
  glm::vec3 lo{0}, hi{0};
  bool any = false;
  std::vector<std::string> ids = model.Selection();
  if (ids.empty())
    for (const ItemInfo& in : info_) ids.push_back(in.owner);
  for (const std::string& id : ids) {
    glm::vec3 c;
    float r;
    if (!ObjectCenter(model, id, c, r)) continue;
    lo = any ? glm::min(lo, c - glm::vec3(r)) : c - glm::vec3(r);
    hi = any ? glm::max(hi, c + glm::vec3(r)) : c + glm::vec3(r);
    any = true;
  }
  if (!any) return;
  camera.pivot = (lo + hi) * 0.5f;
  float radius = glm::length(hi - lo) * 0.5f / std::sqrt(3.f) * 1.2f; // the cube around a sphere back to its radius
  camera.distance = std::max(radius / std::sin(glm::radians(camera.fovY * 0.5f)), 0.5f);
  frameT_ = 1.f;
}

void SceneView::FrameSmooth(const EditorModel& model) {
  const glm::vec3 fromPivot = camera.pivot;
  const float fromDist = camera.distance;
  Frame(model);
  frameFromPivot_ = fromPivot;
  frameFromDist_ = fromDist;
  frameToPivot_ = camera.pivot;
  frameToDist_ = camera.distance;
  camera.pivot = fromPivot;
  camera.distance = fromDist;
  frameT_ = frameEaseSeconds > 0 ? 0.f : 1.f;
  if (frameT_ >= 1.f) { camera.pivot = frameToPivot_; camera.distance = frameToDist_; }
}

void SceneView::SetFlySpeed(float s) { // the nearest level at this scalar, then exactly s
  flySpeed_ = std::clamp(s, 0.1f, 500.f);
  int best = 1;
  for (int k = 1; k <= 8; ++k)
    if (std::fabs(std::log(SpeedOfLevel(k) * speedScalar / flySpeed_)) < std::fabs(std::log(SpeedOfLevel(best) * speedScalar / flySpeed_))) best = k;
  speedLevel = best;
  bookmarkNote_ = std::format("카메라 속도 {:.2g} m/s", flySpeed_);
  noteFrames_ = 90;
}

void SceneView::HandleEvents(std::vector<InputEvent>& events, const Widget& v, EditorModel& model, double dt, bool textFocused) {
  using T = InputEvent::Type;
  vx_ = v.x; vy_ = v.y; vw_ = std::max(v.w, 1.f); vh_ = std::max(v.h, 1.f);
  auto inside = [&](const InputEvent& e) { return e.x >= v.x && e.y >= v.y && e.x < v.x + v.w && e.y < v.y + v.h; };
  for (const InputEvent& e : events)
    if ((e.type == InputEvent::Type::MouseMove || e.type == InputEvent::Type::MouseUp) && inside(e)) { hoverX_ = e.x; hoverY_ = e.y; }
  { // toolbar tooltips: which control the pointer rests on, and for how long
    std::string over;
    for (const Chip& c : chips_)
      if (c.toolbar && hover_ && hoverX_ >= c.x && hoverY_ >= c.y && hoverX_ < c.x + c.w && hoverY_ < c.y + c.h) over = c.name;
    for (const InputEvent& e : events)
      if (e.type == InputEvent::Type::MouseDown) over.clear(); // a click hides it
    if (over != tipName_) { tipName_ = over; tipSeconds_ = 0; }
    else if (!over.empty()) tipSeconds_ += dt;
  }
  const float deg = 0.3f; // degrees per UI unit of mouse travel
  for (size_t i = 0; i < events.size();) {
    InputEvent& e = events[i];
    bool used = false;
    const bool mouseEvent = e.type == T::MouseDown || e.type == T::MouseUp || e.type == T::MouseMove || e.type == T::Wheel;
    if (ui_ && ui_->DialogOpen()) { ++i; continue; }                                    // a modal dialog owns all input
    if (mouseEvent && ui_ && ui_->MenuOpen() && drag_ == Drag::None) { ++i; continue; } // an open list owns the mouse
    if (mouseEvent && model.tool == "terrain" && drag_ == Drag::None && e.type != T::Wheel && // the Terrain tool (round 6)
        terrainTool_->Handle(e, v, camera.ToCamera(), model)) {
      events.erase(events.begin() + (std::ptrdiff_t)i);
      continue;
    }
    const bool onChip = std::any_of(chips_.begin(), chips_.end(), [&](const Chip& c) { return e.x >= c.x && e.y >= c.y && e.x < c.x + c.w && e.y < c.y + c.h; });
    if (mouseEvent && model.tool == "spline" && drag_ == Drag::None && e.type != T::Wheel && !(onChip && e.type == T::MouseDown) && // the Spline tool (6-5c)
        splineTool_->Handle(e, v, camera.ToCamera(), model, SplineSurface(model, v), [this](const glm::vec3& p, float& x, float& y) { return ProjectUI(p, x, y); })) {
      events.erase(events.begin() + (std::ptrdiff_t)i);
      continue;
    }
    if (mouseEvent && model.tool == "tilemap" && (drag_ == Drag::None || tileTool_->Dragging()) && e.type != T::Wheel && !(onChip && e.type == T::MouseDown) && tileTool_->Handle(e, v, camera.ToCamera(), model)) { // 2D-4
      events.erase(events.begin() + (std::ptrdiff_t)i);
      continue;
    }
    if (quickDrag_ && (e.type == T::MouseMove || e.type == T::MouseUp)) { // UX-1: moving the quick-action row by its grip
      quickOffset_ = glm::vec2(e.x, e.y) - quickDragFrom_;
      if (e.type == T::MouseUp) quickDrag_ = false;
      events.erase(events.begin() + (std::ptrdiff_t)i);
      continue;
    }
    if (drag_ == Drag::Fly && e.type != InputEvent::Type::Text) flyBoost_ = e.shift; // x3 only while Shift is held
    switch (e.type) {
      case T::MouseDown:
        if (drag_ == Drag::None && inside(e) && e.button == 3) { // right-click on a snap toggle: its values
          const Chip* hit = nullptr;
          for (const Chip& c : chips_)
            if (e.x >= c.x && e.y >= c.y && e.x < c.x + c.w && e.y < c.y + c.h) hit = &c;
          if (hit && (hit->name == "snap" || hit->name == "rsnap" || hit->name == "ssnap")) { OpenChipMenu(*hit, model); used = true; break; }
        }
        if (speedPopup_ && e.button == 1) { // a click outside the camera speed popup (and its button) closes it
          const LegendRect& r = speedPopupRect_;
          bool onButton = false;
          for (const Chip& c : chips_)
            if (c.name == "speed") onButton = e.x >= c.x && e.y >= c.y && e.x < c.x + c.w && e.y < c.y + c.h;
          if (!onButton && !(e.x >= r.x && e.y >= r.y && e.x < r.x + r.w && e.y < r.y + r.h)) speedPopup_ = false;
        }
        if (drag_ == Drag::None && inside(e) && e.button == 1) { // chips first
          const Chip* hit = nullptr;
          for (const Chip& c : chips_)
            if (e.x >= c.x && e.y >= c.y && e.x < c.x + c.w && e.y < c.y + c.h) hit = &c;
          if (hit) {
            if (hit->toolbar) ToolbarClick(*hit, model);
            else if (hit->name.starts_with("bud.sel.")) model.Select(hit->name.substr(8)); // the heavy object
            else if (hit->name.starts_with("bo.")) CreateBlock(model, hit->name[3] - '0'); // bo.<shape>
            else if (hit->name == "qa.grip") { quickDrag_ = true; quickDragFrom_ = glm::vec2(e.x, e.y) - quickOffset_; } // UX-1
            else if (hit->name == "qa.ground") DropToGround(model, false); // UX-1 quick actions
            else if (hit->name.starts_with("qa.")) { if (onQuick) onQuick(hit->name.substr(3)); }
            else if (hit->name.starts_with("al.")) { // al.<axis>.<mode>
              const int axis = hit->name[3] - 'x';
              const std::string m = hit->name.substr(5);
              AlignSelection(model, axis, m == "min" ? AlignMode::Min : m == "mid" ? AlignMode::Center : m == "max" ? AlignMode::Max
                                                                        : AlignMode::Distribute);
            }
            used = true;
            break;
          }
        }
        if (drag_ == Drag::None && inside(e) && e.button == 1 && !e.alt) { // a gizmo handle wins over picking
          GizmoMode mode;
          GizmoFrame frame;
          GizmoView gv;
          GizmoHandle h = CurrentGizmo(model, mode, frame, gv) ? GizmoHit(mode, frame, gv, {e.x, e.y}) : GizmoHandle::None;
          if (h != GizmoHandle::None && gizmo_.Begin(mode, h, frame, gv, {e.x, e.y})) {
            starts_.clear();
            std::set<std::string> sel(model.Selection().begin(), model.Selection().end());
            std::vector<std::string> ids = model.Selection();
            std::stable_partition(ids.begin(), ids.end(), [&](const std::string& id) { return id == model.Selected(); });
            for (const std::string& id : ids) {
              SceneObject* o = model.scene.Find(id);
              Component* c = o ? o->Find("Transform") : nullptr;
              if (!c) continue;
              bool underSelected = false; // a selected parent already carries it
              for (const SceneObject* p = o->parent.empty() ? nullptr : model.scene.Find(o->parent); p && !underSelected;
                   p = p->parent.empty() ? nullptr : model.scene.Find(p->parent))
                underSelected = sel.count(p->id) > 0;
              if (underSelected) continue;
              const Transform& t = *static_cast<const Transform*>(c->data);
              starts_.push_back({id, t.position, t.rotation, t.scale, model.scene.WorldMatrix(id),
                                 o->parent.empty() ? glm::mat4(1.f) : model.scene.WorldMatrix(o->parent)});
            }
            const char* label = mode == GizmoMode::Move ? "Move" : mode == GizmoMode::Rotate ? "Rotate" : "Scale";
            model.bus.BeginGroup(std::format("{} {}", label, starts_.size() == 1 ? model.scene.Find(starts_[0].id)->name
                                                                                 : std::format("{} objects", starts_.size())), "ui");
            gizmoChanged_ = false;
            drag_ = Drag::Gizmo;
            dragButton_ = 1;
            downX_ = lastX_ = e.x;
            downY_ = lastY_ = e.y;
            vertexSourceSet_ = hasSnapTarget_ = false;
            lastMove_ = glm::vec3(0);
            if (starts_.empty() || !ObjectBounds(model, starts_[0].id, startLo_, startHi_))
              startLo_ = startHi_ = starts_.empty() ? glm::vec3(0) : glm::vec3(starts_[0].world[3]);
            used = true;
            break;
          }
        }
        if (drag_ == Drag::None && inside(e) && e.button == 1 && !e.alt && model.tool == "blockout") { // a face handle (3-3c)
          for (const FaceHandle& fh : FaceHandles(model)) {
            float hx, hy;
            if (!ProjectUI(fh.center, hx, hy) || std::hypot(hx - e.x, hy - e.y) > 9.f) continue;
            const SceneObject* o = model.scene.Find(model.Selected());
            Component* tc = const_cast<SceneObject*>(o)->Find("Transform");
            Component* bc = const_cast<SceneObject*>(o)->Find("Blockout");
            if (!tc || !bc) break;
            GizmoView gv;
            gv.camera = camera.ToCamera();
            gv.x = vx_; gv.y = vy_; gv.w = vw_; gv.h = vh_;
            GizmoFrame f;
            f.origin = fh.center;
            const glm::vec3 helper = std::abs(fh.normal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            const glm::vec3 t1 = glm::normalize(glm::cross(helper, fh.normal));
            f.axes = glm::mat3(fh.normal, t1, glm::cross(fh.normal, t1));
            if (!gizmo_.Begin(GizmoMode::Move, GizmoHandle::X, f, gv, {e.x, e.y})) break;
            face_ = {o->id, fh.face, static_cast<const Blockout*>(bc->data)->size, static_cast<const Transform*>(tc->data)->position,
                     model.scene.WorldMatrix(o->id), o->parent.empty() ? glm::mat4(1.f) : model.scene.WorldMatrix(o->parent)};
            static const char* faceNames[] = {"+X", "-X", "top", "bottom", "+Z", "-Z"};
            model.bus.BeginGroup(std::format("Resize {} ({})", o->name, faceNames[fh.face]), "ui");
            drag_ = Drag::Face;
            dragButton_ = 1;
            used = true;
            break;
          }
          if (used) break;
        }
        if (drag_ == Drag::None && inside(e) && e.button == 1 && !e.alt && model.tool == "measure") { // the ruler (3-3b)
          glm::vec3 p;
          if (MeasurePoint(model, e.x, e.y, p)) {
            measure_ = {p, p};
            hasMeasure_ = true;
            drag_ = Drag::Measure;
            dragButton_ = 1;
            used = true;
            break;
          }
        }
        if (drag_ == Drag::None && inside(e)) {
          dragButton_ = e.button;
          drag_ = e.button == 1 ? (e.alt && !camera.twoD ? Drag::Orbit : Drag::Click) : e.button == 2 ? Drag::Pan : e.button == 3 ? (camera.twoD ? Drag::Pan : Drag::Fly) : Drag::None;
          lastX_ = downX_ = e.x;
          lastY_ = downY_ = e.y;
          clickCtrl_ = e.ctrl || e.shift;
          used = drag_ != Drag::None;
          frameT_ = 1.f; // a drag takes the camera back from a framing ease
          if (drag_ == Drag::Pan && camera.twoD) panDepth_ = 0.f; // orthographic: the same scale at every depth
          else if (drag_ == Drag::Pan) { // the surface under the cursor follows it at its own depth (not the pivot's)
            glm::vec3 hit;
            panDepth_ = MeasurePoint(model, e.x, e.y, hit) ? glm::dot(hit - camera.Position(), camera.Forward()) : 0.f;
            if (panDepth_ < 0.05f) panDepth_ = 0.f;
          }
        }
        break;
      case T::MouseMove: {
        hover_ = inside(e);
        if (drag_ == Drag::Gizmo) {
          const bool surface = ((e.ctrl && e.shift) || snap.surface) && gizmo_.Mode() == GizmoMode::Move;
          // each mode's own snap toggle (grid, rotation, scale); Ctrl flips it for this drag
          const bool snapOn = gizmo_.Mode() == GizmoMode::Rotate ? snap.rotateOn : gizmo_.Mode() == GizmoMode::Scale ? snap.scaleOn : snap.always;
          GizmoDelta d = gizmo_.Update({e.x, e.y}, !surface && snapOn != e.ctrl, snap);
          hasSnapTarget_ = false;
          if (gizmo_.Mode() == GizmoMode::Move && !starts_.empty()) {
            std::set<std::string> moving;
            for (const DragStart& s : starts_) moving.insert(s.id);
            if (vHeld_) { // vertex snap: the selection's vertex nearest the grab point onto the vertex under the mouse
              glm::vec3 p;
              if (!vertexSourceSet_ && NearestVertexUI(model, downX_, downY_, moving, true, 1e9f, p)) {
                vertexSource_ = p - lastMove_; // where it was when the drag began
                vertexSourceSet_ = true;
              }
              if (vertexSourceSet_ && NearestVertexUI(model, e.x, e.y, moving, false, 24.f, p)) {
                d.move = p - vertexSource_;
                snapTarget_ = p;
                hasSnapTarget_ = true;
              }
            } else if (surface) { // surface snap: rest on what is under the mouse
              glm::vec3 hit, n;
              if (RaycastUI(model, e.x, e.y, moving, hit, n)) {
                const glm::vec3 pivot = glm::vec3(starts_[0].world[3]);
                d.move = hit + n * RestOffset(pivot, startLo_, startHi_, n) - pivot;
                snapTarget_ = hit;
                hasSnapTarget_ = true;
              }
            }
          }
          lastMove_ = d.move;
          ApplyGizmo(model, d);
          used = true;
          break;
        }
        if (drag_ == Drag::Measure) {
          glm::vec3 p;
          if (MeasurePoint(model, e.x, e.y, p)) measure_.b = p;
          used = true;
          break;
        }
        if (drag_ == Drag::Face) { // push / pull: the size grows on that side, the opposite face stays
          const GizmoDelta d = gizmo_.Update({e.x, e.y}, snap.always != e.ctrl, snap);
          const int a = face_.face / 2;
          const float sign = face_.face % 2 == 0 ? 1.f : -1.f;
          const glm::vec3 normal = gizmo_.Frame().axes[0];
          const float scaleOnAxis = std::max(glm::length(glm::vec3(face_.world[a])), 1e-6f);
          const glm::vec3 size0 = space::ToGlm(face_.size);
          glm::vec3 size = size0;
          size[a] = std::max(size0[a] + glm::dot(d.move, normal) / scaleOnAxis, 0.05f);
          const float grown = size[a] - size0[a];
          glm::vec3 shift(0); // pivot (bottom centre) in the block's own space
          if (a != 1) shift[a] = sign * grown * 0.5f;
          else if (sign < 0) shift.y = -grown;
          const glm::vec3 world = glm::vec3(face_.world * glm::vec4(shift, 1.f));
          const glm::vec3 local = glm::vec3(glm::inverse(face_.parentWorld) * glm::vec4(world, 1.f));
          auto set = [&](const char* path, const glm::vec3& v) {
            Command c;
            c.name = "set";
            c.target = face_.id;
            c.args = std::format(R"({{"path":"{}","value":[{},{},{}]}})", path, v.x, v.y, v.z);
            std::string err;
            if (!model.bus.Execute(c, &err)) LogWarn("blockout: {}", err);
          };
          set("Blockout.size", size);
          set("Transform.position", local);
          used = true;
          break;
        }
        if (drag_ == Drag::None) {
          GizmoMode mode;
          GizmoFrame frame;
          GizmoView gv;
          hot_ = hover_ && CurrentGizmo(model, mode, frame, gv) ? GizmoHit(mode, frame, gv, {e.x, e.y}) : GizmoHandle::None;
          hotFace_ = -1;
          for (const FaceHandle& fh : FaceHandles(model)) {
            float hx, hy;
            if (hover_ && ProjectUI(fh.center, hx, hy) && std::hypot(hx - e.x, hy - e.y) <= 9.f) hotFace_ = fh.face;
          }
          break;
        }
        float dx = e.x - lastX_, dy = e.y - lastY_;
        lastX_ = e.x;
        lastY_ = e.y;
        if (drag_ == Drag::Orbit) {
          camera.yaw -= dx * deg;
          camera.pitch = std::clamp(camera.pitch - dy * deg, -89.f, 89.f);
        } else if (drag_ == Drag::Fly) { // look around from where the camera is
          glm::vec3 pos = camera.Position();
          camera.yaw -= dx * deg;
          camera.pitch = std::clamp(camera.pitch - dy * deg, -89.f, 89.f);
          camera.pivot = pos + camera.Forward() * camera.distance;
        } else if (drag_ == Drag::Pan) { // the point under the cursor follows it
          glm::vec3 f = camera.Forward(), right = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0))), up = glm::cross(right, f);
          float k = 2.f * (panDepth_ > 0 ? panDepth_ : camera.distance) * std::tan(glm::radians(camera.fovY * 0.5f)) / vh_;
          camera.pivot += (-dx * right + dy * up) * k;
        }
        used = true;
        break;
      }
      case T::MouseUp:
        if (drag_ == Drag::Gizmo && e.button == 1) {
          model.bus.EndGroup();
          drag_ = Drag::None;
          hasSnapTarget_ = false;
          used = true;
          break;
        }
        if (drag_ == Drag::Face && e.button == 1) {
          model.bus.EndGroup();
          drag_ = Drag::None;
          used = true;
          break;
        }
        if (drag_ == Drag::Measure && e.button == 1) {
          LogInfo("measure: {:.3f} m (x {:.3f} y {:.3f} z {:.3f})", measure_.Length(), measure_.Delta().x, measure_.Delta().y, measure_.Delta().z);
          drag_ = Drag::None;
          used = true;
          break;
        }
        if (drag_ != Drag::None && e.button == dragButton_) {
          if (drag_ == Drag::Click && std::hypot(e.x - downX_, e.y - downY_) < 4.f) {
            std::string id = Pick(model, e.x, e.y);
            if (clickCtrl_) {
              std::vector<std::string> sel = model.Selection();
              auto it = std::find(sel.begin(), sel.end(), id);
              if (it != sel.end()) sel.erase(it);
              else if (!id.empty()) sel.push_back(id);
              model.SetSelection(sel);
            } else if (id.empty()) model.SetSelection({});
            else model.Select(id);
          }
          if (drag_ == Drag::Fly) held_.clear();
          drag_ = Drag::None;
          used = true;
        }
        break;
      case T::Wheel:
        if (inside(e)) {
          if (drag_ == Drag::Fly) SetSpeedLevel(speedLevel + (e.wheel > 0 ? 1 : e.wheel < 0 ? -1 : 0)); // Unreal: the level
          else {
            frameT_ = 1.f;
            const float s = std::pow(0.88f, e.wheel);
            glm::vec3 hit;
            if (camera.twoD) { // zoom about the point under the cursor: it stays where it is on screen
              const float before = 2.f * camera.distance * std::tan(glm::radians(camera.fovY * 0.5f)) / std::max(vh_, 1.f);
              camera.distance = std::clamp(camera.distance * s, 0.05f, 20000.f);
              const float after = 2.f * camera.distance * std::tan(glm::radians(camera.fovY * 0.5f)) / std::max(vh_, 1.f);
              const float ox = e.x - (vx_ + vw_ * 0.5f), oy = (vy_ + vh_ * 0.5f) - e.y;
              camera.pivot.x += ox * (before - after);
              camera.pivot.y += oy * (before - after);
            } else if (MeasurePoint(model, e.x, e.y, hit)) { // zoom toward the point under the cursor (scale about it)
              const glm::vec3 pos = hit + (camera.Position() - hit) * s;
              camera.distance = std::clamp(camera.distance * s, 0.05f, 20000.f);
              camera.pivot = pos + camera.Forward() * camera.distance;
            } else if (camera.distance * s < 0.3f && e.wheel > 0) { // at the pivot already: keep moving forward
              camera.pivot += camera.Forward() * std::max(0.3f, flySpeed_ * 0.05f) * e.wheel;
            } else {
              camera.distance = std::clamp(camera.distance * s, 0.05f, 20000.f);
            }
          }
          used = true;
        }
        break;
      case T::KeyDown:
        if (e.key == Key::V && !textFocused && !e.ctrl && !e.alt && (hover_ || drag_ != Drag::None)) { // vertex snap while held
          vHeld_ = true;
          used = true;
          break;
        }
        if (e.key == Key::Escape && hasMeasure_ && drag_ != Drag::Gizmo && hover_) {
          hasMeasure_ = false;
          drag_ = drag_ == Drag::Measure ? Drag::None : drag_;
          used = true;
          break;
        }
        if (drag_ == Drag::Face && e.key == Key::Escape) {
          std::string err;
          if (!model.bus.CancelGroup(&err)) LogWarn("blockout: cancel failed: {}", err);
          drag_ = Drag::None;
          used = true;
          break;
        }
        if (drag_ == Drag::Gizmo && e.key == Key::Escape) { // cancel: the whole drag goes away
          std::string err;
          if (!model.bus.CancelGroup(&err)) LogWarn("gizmo: cancel failed: {}", err);
          drag_ = Drag::None;
          used = true;
          break;
        }
        if (e.key >= Key::Num1 && e.key <= Key::Num9 && hover_ && !textFocused && drag_ == Drag::None) {
          int n = (int)e.key - (int)Key::Num0;
          if (e.alt) { // Alt + 1..9: view modes with Unreal's keys (1, 2 wireframe, 3 unlit, 4 lit, 5 detail lighting,
                       // 6 lighting only, 7 light complexity, 8 shader complexity; 9 reflections)
            static const DebugView keys[] = {DebugView::Wireframe, DebugView::Wireframe, DebugView::Unlit, DebugView::Lit, DebugView::DetailLighting,
                                             DebugView::LightingOnly, DebugView::LightCount, DebugView::Overdraw, DebugView::Reflections};
            debugView = keys[n - 1];
          }
          else if (e.ctrl) StoreBookmark(model, n);                       // Ctrl + 1..9: remember this view
          else if (!JumpToBookmark(model, n)) LogInfo("scene view: no camera bookmark {}", n);
          used = true;
          break;
        }
        if (e.key == Key::X && hover_ && !textFocused && !e.ctrl && !e.alt && drag_ == Drag::None) {
          localSpace = !localSpace;
          used = true;
          break;
        }
        if (drag_ == Drag::Fly && (e.key == Key::W || e.key == Key::A || e.key == Key::S || e.key == Key::D || e.key == Key::Q || e.key == Key::E)) {
          held_.insert(e.key);
          used = true;
        } else if (e.key == Key::F && hover_ && !textFocused && !e.ctrl && !e.alt) {
          FrameSmooth(model);
          used = true;
        }
        break;
      case T::KeyUp:
        held_.erase(e.key);
        if (e.key == Key::V) vHeld_ = false;
        used = true; // the UI has no use for key releases
        break;
      default: break;
    }
    if (used) events.erase(events.begin() + (std::ptrdiff_t)i);
    else ++i;
  }
  const float step = (float)std::clamp(dt, 0.0, 0.1);
  if (frameT_ < 1.f) { // ease onto a framed selection (smoothstep, 0.25 s)
    frameT_ = std::min(1.f, frameT_ + step / std::max(frameEaseSeconds, 1e-3f));
    const float k = frameT_ * frameT_ * (3.f - 2.f * frameT_);
    camera.pivot = glm::mix(frameFromPivot_, frameToPivot_, k);
    camera.distance = glm::mix(frameFromDist_, frameToDist_, k);
  }
  glm::vec3 want{0};
  if (drag_ == Drag::Fly && !held_.empty()) {
    glm::vec3 f = camera.Forward(), right = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0)));
    glm::vec3 move{0};
    if (held_.count(Key::W)) move += f;
    if (held_.count(Key::S)) move -= f;
    if (held_.count(Key::D)) move += right;
    if (held_.count(Key::A)) move -= right;
    if (held_.count(Key::E)) move += glm::vec3(0, 1, 0);
    if (held_.count(Key::Q)) move -= glm::vec3(0, 1, 0);
    if (glm::length(move) > 0) want = glm::normalize(move) * flySpeed_ * (flyBoost_ ? 3.f : 1.f);
  }
  if (drag_ != Drag::Fly) want = glm::vec3(0);
  // speed up over ~0.1 s, glide to a stop over ~0.12 s (frame-rate independent exponential ease)
  const float rate = glm::length(want) > 0 ? 10.f : 8.f;
  if (flyEasing) flyVel_ += (want - flyVel_) * (1.f - std::exp(-rate * step));
  else flyVel_ = want;
  if (glm::length(want) == 0 && glm::length(flyVel_) < 0.02f * std::max(flySpeed_, 1.f)) flyVel_ = glm::vec3(0);
  camera.pivot += flyVel_ * step;
}

namespace {
// Every CameraBookmark component in the scene: (object id, component).
std::vector<std::pair<std::string, CameraBookmark*>> Bookmarks(const EditorModel& model) {
  std::vector<std::pair<std::string, CameraBookmark*>> out;
  std::vector<std::string> stack(model.scene.Roots().rbegin(), model.scene.Roots().rend());
  while (!stack.empty()) {
    std::string id = stack.back();
    stack.pop_back();
    const SceneObject* o = model.scene.Find(id);
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    for (const Component& c : o->components)
      if (c.type == &CameraBookmark::StaticType()) out.push_back({id, static_cast<CameraBookmark*>(c.data)});
  }
  return out;
}
}

bool SceneView::JumpToBookmark(const EditorModel& model, int slot) {
  for (auto& [id, b] : Bookmarks(model)) {
    if (b->slot != slot) continue;
    camera.pivot = space::ToGlm(b->pivot);
    camera.yaw = b->yaw;
    camera.pitch = std::clamp(b->pitch, -89.f, 89.f);
    camera.distance = std::max(b->distance, 0.05f);
    QualityTier tier;
    if (!b->tier.empty() && TierFromString(b->tier, tier)) quality = QualityPreset(tier);
    const SceneObject* o = model.scene.Find(id);
    bookmarkNote_ = std::format("{}  ·  {}", slot, o ? o->name : id);
    noteFrames_ = 90;
    return true;
  }
  return false;
}

std::string SceneView::BookmarkName(const EditorModel& model, int slot) const {
  for (auto& [id, b] : Bookmarks(model))
    if (b->slot == slot) {
      const SceneObject* o = model.scene.Find(id);
      return o ? o->name : id;
    }
  return {};
}

bool SceneView::StoreBookmark(EditorModel& model, int slot) {
  std::string target;
  for (auto& [id, b] : Bookmarks(model))
    if (b->slot == slot) target = id;
  auto run = [&](const char* name, const std::string& id, const std::string& args) {
    Command c;
    c.name = name;
    c.target = id;
    c.args = args;
    std::string err;
    if (!model.bus.Execute(c, &err)) { LogWarn("bookmark: {}", err); return false; }
    return true;
  };
  model.bus.BeginGroup(std::format("Store camera bookmark {}", slot), "ui");
  bool ok = true;
  std::string view = std::format(R"({{"slot":{},"pivot":[{},{},{}],"yaw":{},"pitch":{},"distance":{}}})", slot, camera.pivot.x,
                                 camera.pivot.y, camera.pivot.z, camera.yaw, camera.pitch, camera.distance);
  if (target.empty()) { // a new object under "Bookmarks" when the scene has one
    std::string parent;
    for (const std::string& r : model.scene.Roots())
      if (const SceneObject* o = model.scene.Find(r); o && o->name == "Bookmarks") parent = r;
    target = model.scene.NewId();
    ok = run("add", "", std::format(R"({{"name":"Bookmark {}","id":"{}"{}}})", slot, target,
                                    parent.empty() ? "" : std::format(R"(,"parent":"{}")", parent))) &&
         run("addcomp", target, std::format(R"({{"type":"CameraBookmark","value":{}}})", view));
  } else {
    ok = run("set", target, std::format(R"({{"path":"CameraBookmark.pivot","value":[{},{},{}]}})", camera.pivot.x, camera.pivot.y,
                                        camera.pivot.z)) &&
         run("set", target, std::format(R"({{"path":"CameraBookmark.yaw","value":{}}})", camera.yaw)) &&
         run("set", target, std::format(R"({{"path":"CameraBookmark.pitch","value":{}}})", camera.pitch)) &&
         run("set", target, std::format(R"({{"path":"CameraBookmark.distance","value":{}}})", camera.distance));
  }
  model.bus.EndGroup();
  bookmarkNote_ = std::format("{}  ·  stored", slot);
  noteFrames_ = 90;
  return ok;
}

std::vector<std::pair<std::string, std::string>> SceneView::IconList() const {
  std::vector<std::pair<std::string, std::string>> out;
  for (const Icon& ic : icons_) out.emplace_back(ic.id, ic.icon);
  return out;
}

// The selected objects' shapes, like Unity's gizmos: a camera's view frustum (far plane capped at 25 m so it stays
// readable), a point light's range as three circles, a spot light's cone, a directional light's direction.
// The 2D view's grid: lines every 1, 10, 100 ... units (whichever keeps them at least 14 px apart; a finer set fades in
// when zoomed in), the X axis red and the Y axis green.
void SceneView::DrawGrid2D(Batch2D& b, const Theme& t) {
  if (pw_ <= 0 || vw_ <= 0 || vh_ <= 0) return;
  const float perPixel = 2.f * camera.distance * std::tan(glm::radians(camera.fovY * 0.5f)) / vh_; // world units per UI pixel
  const float cx = camera.pivot.x, cy = camera.pivot.y;
  const float x0 = cx - vw_ * 0.5f * perPixel, x1 = cx + vw_ * 0.5f * perPixel, y0 = cy - vh_ * 0.5f * perPixel, y1 = cy + vh_ * 0.5f * perPixel;
  auto sx = [&](float wx) { return vx_ + (wx - x0) / perPixel; };
  auto sy = [&](float wy) { return vy_ + (y1 - wy) / perPixel; };
  float step = 1.f;
  while (step / perPixel < 14.f) step *= 10.f;
  while (step / perPixel > 140.f) step /= 10.f;
  const Color grid = WithAlpha(t.C("fg"), 0.10f), major = WithAlpha(t.C("fg"), 0.22f);
  for (float tier : {step, step * 10.f}) {
    const Color c = tier == step ? grid : major;
    for (float x = std::ceil(x0 / tier) * tier; x <= x1; x += tier) b.Line(sx(x), vy_, sx(x), vy_ + vh_, 1.f, c);
    for (float y = std::ceil(y0 / tier) * tier; y <= y1; y += tier) b.Line(vx_, sy(y), vx_ + vw_, sy(y), 1.f, c);
  }
  if (y0 <= 0 && y1 >= 0) b.Line(vx_, sy(0), vx_ + vw_, sy(0), 1.5f, Color{0.88f, 0.27f, 0.27f, 0.8f});
  if (x0 <= 0 && x1 >= 0) b.Line(sx(0), vy_, sx(0), vy_ + vh_, 1.5f, Color{0.35f, 0.8f, 0.4f, 0.8f});
}

void SceneView::DrawSelectionShapes(Batch2D& b, const Theme& t, const EditorModel& model) {
  gizmoLines_ = 0;
  const Camera3D view = camera.ToCamera();
  const glm::mat4 V = view.View();
  const float lim = view.nearZ * 1.5f;
  auto line = [&](glm::vec3 p0, glm::vec3 p1, Color c) {
    const float d0 = -(V * glm::vec4(p0, 1)).z, d1 = -(V * glm::vec4(p1, 1)).z; // depth in front of the editor camera
    if (d0 < lim && d1 < lim) return;                                             // wholly behind
    if (d0 < lim) p0 = glm::mix(p0, p1, (lim - d0) / (d1 - d0));                  // cut at the near plane
    else if (d1 < lim) p1 = glm::mix(p1, p0, (lim - d1) / (d0 - d1));
    float x0, y0, x1, y1;
    if (!ProjectUI(p0, x0, y0) || !ProjectUI(p1, x1, y1)) return;
    b.Line(x0, y0, x1, y1, 1.2f, c);
    ++gizmoLines_;
  };
  auto circle = [&](const glm::vec3& c, const glm::vec3& u, const glm::vec3& v, float r, Color col) {
    constexpr int kSeg = 32;
    for (int k = 0; k < kSeg; ++k) {
      const float a0 = k * 6.2831853f / kSeg, a1 = (k + 1) * 6.2831853f / kSeg;
      line(c + (u * std::cos(a0) + v * std::sin(a0)) * r, c + (u * std::cos(a1) + v * std::sin(a1)) * r, col);
    }
  };
  const Color lightCol{1.f, 0.88f, 0.45f, 0.85f}, camCol = WithAlpha(t.C("fg"), 0.8f);
  {
    std::set<std::string> boxed; // a selected Tilemap has thousands of quads: one box around all of them
    for (const std::string& id : model.Selection()) {
      const SceneObject* so = model.scene.Find(id);
      const bool map = so && std::any_of(so->components.begin(), so->components.end(), [](const Component& c) { return c.type == &Tilemap::StaticType(); });
      glm::vec3 lo{0}, hi{0};
      if (map && sprites_.Bounds(id, lo, hi)) {
        boxed.insert(id);
        const glm::vec3 c[4] = {{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z}};
        for (int k = 0; k < 4; ++k) line(c[k], c[(k + 1) % 4], lightCol);
      }
    }
    for (const SpriteRenderer::Quad& q : sprites_.Quads()) { // a selected sprite: its rectangle
      if (std::find(model.Selection().begin(), model.Selection().end(), q.owner) == model.Selection().end() || boxed.count(q.owner)) continue;
      for (int k = 0; k < 4; ++k) line(q.Corner(k), q.Corner((k + 1) % 4), lightCol);
    }
  }
  for (const Icon& ic : icons_) {
    if (std::find(model.Selection().begin(), model.Selection().end(), ic.id) == model.Selection().end()) continue;
    const glm::vec3 p = ic.pos;
    const glm::vec3 fwd = glm::normalize(glm::vec3(ic.world * glm::vec4(0, 0, -1, 0)));
    const glm::vec3 up = glm::normalize(glm::vec3(ic.world * glm::vec4(0, 1, 0, 0)));
    const glm::vec3 right = glm::normalize(glm::cross(fwd, up));
    if (ic.kind == 5) { // rect light: the panel and a short line the way it shines
      const glm::vec3 x = glm::vec3(ic.world[0]) * (ic.a * 0.5f), y = glm::vec3(ic.world[1]) * (ic.b * 0.5f);
      line(p - x - y, p + x - y, lightCol);
      line(p + x - y, p + x + y, lightCol);
      line(p + x + y, p - x + y, lightCol);
      line(p - x + y, p - x - y, lightCol);
      line(p, p + fwd * 0.5f, lightCol);
    }
    if (ic.kind == 6) { // tube light: its axis
      const glm::vec3 x = glm::vec3(ic.world[0]) * (ic.a * 0.5f);
      line(p - x, p + x, lightCol);
    }
    if (ic.kind == 4) { // water: the rectangle it covers (it does not turn with the object)
      const glm::vec3 x(ic.a * 0.5f, 0, 0), z(0, 0, ic.b * 0.5f);
      const Color blue{0.45f, 0.8f, 1.f, 0.9f};
      line(p - x - z, p + x - z, blue);
      line(p + x - z, p + x + z, blue);
      line(p + x + z, p - x + z, blue);
      line(p - x + z, p - x - z, blue);
    }
    if (ic.kind == 2) { // camera frustum (16:9, like the Game view's default)
      const float tanY = std::tan(glm::radians(std::clamp(ic.a, 1.f, 179.f)) * 0.5f), tanX = tanY * 16.f / 9.f;
      const float dn = std::max(ic.b, 0.01f), df = std::clamp(ic.c, dn + 0.01f, 25.f);
      glm::vec3 nearC[4], farC[4];
      const float sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
      for (int k = 0; k < 4; ++k) {
        nearC[k] = p + fwd * dn + right * (sx[k] * tanX * dn) + up * (sy[k] * tanY * dn);
        farC[k] = p + fwd * df + right * (sx[k] * tanX * df) + up * (sy[k] * tanY * df);
      }
      for (int k = 0; k < 4; ++k) {
        line(nearC[k], nearC[(k + 1) % 4], camCol);
        line(farC[k], farC[(k + 1) % 4], camCol);
        line(nearC[k], farC[k], camCol);
      }
    } else if (ic.kind == 1) { // point light range
      circle(p, {1, 0, 0}, {0, 1, 0}, ic.a, lightCol);
      circle(p, {1, 0, 0}, {0, 0, 1}, ic.a, lightCol);
      circle(p, {0, 1, 0}, {0, 0, 1}, ic.a, lightCol);
    } else if (ic.kind == 3) { // spot cone out to its range
      const float h = std::tan(glm::radians(std::clamp(ic.b, 1.f, 179.f)) * 0.5f) * ic.a;
      const glm::vec3 end = p + fwd * ic.a;
      circle(end, right, up, h, lightCol);
      for (int k = 0; k < 4; ++k) {
        const float a = k * 1.5707963f;
        line(p, end + (right * std::cos(a) + up * std::sin(a)) * h, lightCol);
      }
    } else if (ic.kind == 0) { // sun: parallel rays along its direction
      for (int k = 0; k < 4; ++k) {
        const float a = k * 1.5707963f;
        const glm::vec3 o = p + (right * std::cos(a) + up * std::sin(a)) * 0.35f;
        line(o, o + fwd * 1.5f, lightCol);
      }
      line(p, p + fwd * 2.f, lightCol);
    }
  }
}

bool SceneView::ChipArea(const std::string& name, LegendRect& out) const {
  for (const Chip& c : chips_)
    if (c.name == name) {
      out = {c.x, c.y, c.w, c.h};
      return true;
    }
  return false;
}

bool SceneView::ChipCenter(const std::string& name, float& x, float& y) const {
  for (const Chip& c : chips_)
    if (c.name == name) { x = c.x + c.w * 0.5f; y = c.y + c.h * 0.5f; return true; }
  return false;
}

void SceneView::ReadPixels(int32_t& w, int32_t& h, std::vector<uint8_t>& rgba) { rhi_->ReadRenderTarget(rt_, w, h, rgba); }
void SceneView::ReadGamePixels(int32_t& w, int32_t& h, std::vector<uint8_t>& rgba) { rhi_->ReadRenderTarget(gameRT_, w, h, rgba); }

void SceneView::RenderGame(EditorModel& model, const AssetDatabase* assets, const Widget& v, float scale) {
  const float fw = gameFrame.aspect > 0 ? gameFrame.w : v.w, fh = gameFrame.aspect > 0 ? gameFrame.h : v.h; // a picked device: its own shape
  const int32_t pw = std::max(1, (int32_t)std::lround(fw * scale)), ph = std::max(1, (int32_t)std::lround(fh * scale));
  // The first Camera component in hierarchy order
  std::string camId;
  const Camera* cam = nullptr;
  std::vector<std::string> stack(model.scene.Roots().rbegin(), model.scene.Roots().rend());
  while (!stack.empty() && !cam) {
    const SceneObject* o = model.scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    for (const Component& c : o->components)
      if (c.type == &Camera::StaticType() && (viewCamera.empty() || o->name == viewCamera)) { cam = static_cast<const Camera*>(c.data); camId = o->id; break; }
  }
  gameCamera_ = cam != nullptr;
  if (!cam) return;
  if (!gameRT_.Valid() || gameW_ != pw || gameH_ != ph) {
    rhi_->DestroyRenderTarget(gameRT_);
    gameRT_ = rhi_->CreateRenderTarget(pw, ph, 1);
    gameW_ = pw;
    gameH_ = ph;
  }
  if (materials_) materials_->SetTextureLimits(quality); // texture groups of the tier (3-5c)
  BuildItems(model, assets); // the Scene view may be hidden behind the Game tab
  const glm::mat4 w = model.scene.WorldMatrix(camId);
  Camera3D c;
  c.position = glm::vec3(w[3]);
  glm::vec3 fwd = -glm::vec3(w[2]), up = glm::vec3(w[1]); // objects look along -Z (Core/Space.h)
  c.target = c.position + (glm::length(fwd) > 1e-6f ? glm::normalize(fwd) : glm::vec3(0, 0, -1));
  c.up = glm::length(up) > 1e-6f ? glm::normalize(up) : glm::vec3(0, 1, 0);
  c.fovY = std::clamp(cam->fov, 1.f, 179.f);
  c.orthoSize = cam->orthographic ? std::max(cam->orthographicSize, 0.01f) : 0.f; // 2D (queue 2D-2)
  c.nearZ = std::max(cam->nearClip, 0.001f);
  c.farZ = std::max(cam->farClip, c.nearZ * 2);
  if (const SequenceCameraState& sq = SequenceCamera(); sq.on && viewCamera.empty()) c = sq.camera; // 7-2: a sequence's camera cut
  if (gameShake.Size() > 0) { // camera shake (E-9): offset along the camera's own axes, small turns, FOV
    glm::vec3 f = glm::normalize(c.target - c.position), u = c.up, r = glm::normalize(glm::cross(f, u));
    u = glm::normalize(glm::cross(r, f));
    c.position += r * gameShake.location.x + u * gameShake.location.y + f * gameShake.location.z;
    const glm::mat4 turn = glm::rotate(glm::mat4(1.f), glm::radians(gameShake.rotation.y), u) *
                           glm::rotate(glm::mat4(1.f), glm::radians(gameShake.rotation.x), r) *
                           glm::rotate(glm::mat4(1.f), glm::radians(gameShake.rotation.z), f);
    f = glm::vec3(turn * glm::vec4(f, 0.f));
    c.up = glm::normalize(glm::vec3(turn * glm::vec4(u, 0.f)));
    c.target = c.position + f;
    c.fovY = std::clamp(c.fovY + gameShake.fov, 1.f, 179.f);
  }
  gameCam_ = c;
  gamePw_ = pw;
  gamePh_ = ph;
  light_.post = PostAt(c.position);
  RenderExtras gameExtras;
  gameExtras.needDepth = VfxWorld::Instance().NeedsDepth();
  gameExtras.transparent = [this](const glm::mat4& view, const glm::mat4& proj) { // particles (6-VFX P-1)
    VfxWorld::Instance().SetTier(quality.tier);
    DrawParticles(*rhi_, VfxWorld::Instance(), view, proj, r_->SceneGeometry());
    sprites_.Draw(*rhi_, view, proj);
  };
  const size_t sceneItems = items_.size();
  terrain_->Append(model.scene, assets ? assets->Root() : std::string(), *rhi_, *r_, c, pw / (float)std::max(ph, 1), quality, items_);
  const size_t particleItems = items_.size(), particleLights = light_.locals.size(); // mesh and light particles
  AppendParticleScene(VfxWorld::Instance(), *r_, vfxMeshes_, items_, light_.locals);
  QualitySettings game = quality; // the project's upscaling settings apply to the game, not the editing view (GFX-8)
  if (renderScalePercent > 0) game.renderScale = std::clamp(renderScalePercent, 40, 100) / 100.f;
  if (rayShadows) game.rtShadow = std::max(game.rtShadow, 1); // (GFX-10 to 13; kept apart so a tier change does not drop them)
  if (rayReflections) game.rtReflect = 1;
  if (rayIndirect) game.rtGi = 1;
  if (targetFps > 0) game.autoResolutionMs = 1000.f / (float)targetFps;
  r_->Render(gameRT_, pw, ph, c, light_, items_, {0.17f, 0.19f, 0.22f, 1}, &gameExtras, &game);
  items_.resize(particleItems);
  light_.locals.resize(particleLights);
  items_.resize(sceneItems);
  ++gameFrames_;
}

TextureHandle SceneView::GameColor() const { return gameCamera_ && gameRT_.Valid() ? rhi_->RenderTargetColor(gameRT_) : TextureHandle{}; }

void SceneView::DrawGame(Widget& w, UIContext& ui, double playTime) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  if (!gameCamera_ || !gameRT_.Valid()) {
    b.Rect(w.x, w.y, w.w, w.h, t.C("ground"));
    const char* msg = "Game view: the scene has no Camera";
    ui.Text(w.x + (w.w - ui.Measure(t.FontSize("label", 12), msg)) * 0.5f, w.y + w.h * 0.5f - 12, t.FontSize("label", 12), t.C("fg-faint"), msg);
    return;
  }
  if (gameFrame.aspect > 0) { // a phone or tablet: the picture in its own shape, the safe area marked over it
    b.Rect(w.x, w.y, w.w, w.h, t.C("ground"));
    b.Image(gameFrame.x, gameFrame.y, gameFrame.w, gameFrame.h, rhi_->RenderTargetColor(gameRT_), 0, 1, 1, 0);
    if (!hideGameOverlays) {
    const Color band = WithAlpha(t.C("err"), 0.16f), edge = WithAlpha(t.C("err"), 0.7f);
    const GameFrame& g = gameFrame;
    b.Rect(g.x, g.y, g.w, g.sy - g.y, band);                                   // top
    b.Rect(g.x, g.sy + g.sh, g.w, g.y + g.h - (g.sy + g.sh), band);            // bottom
    b.Rect(g.x, g.sy, g.sx - g.x, g.sh, band);                                 // left
    b.Rect(g.sx + g.sw, g.sy, g.x + g.w - (g.sx + g.sw), g.sh, band);          // right
    b.Rect(g.sx, g.sy, g.sw, g.sh, {0, 0, 0, 0}, 0, 1, edge);
    const float fs = t.FontSize("overlay", 11), lw = ui.Measure(fs, g.label + " · 안전 영역") + 16;
    b.Rect(w.x + w.w - lw - 10, w.y + 8, lw, 22, WithAlpha(t.C("win"), 0.85f), t.N("radius-pill", 12), 1, t.C("line"));
    ui.Text(w.x + w.w - lw - 2, w.y + 12, fs, t.C("fg-dim"), g.label + " · 안전 영역");
    }
  } else
  b.Image(w.x, w.y, w.w, w.h, rhi_->RenderTargetColor(gameRT_), 0, 1, 1, 0);
  if (hideGameOverlays) return; // a capture of the picture alone
  const std::string badge = playTime >= 0 ? std::format("▶ Playing  {:.1f} s", playTime) : std::string("Game view (press Play)");
  const float bw = ui.Measure(t.FontSize("overlay", 11), badge) + 18;
  b.Rect(w.x + 10, w.y + 8, bw, 22, WithAlpha(playTime >= 0 ? t.C("accent") : t.C("win"), 0.85f), t.N("radius-pill", 12), 1, t.C("line"));
  ui.Text(w.x + 19, w.y + 12, t.FontSize("overlay", 11), playTime >= 0 ? t.C("on-accent") : t.C("fg-dim"), badge);
}

void SceneView::Draw(Widget& w, UIContext& ui, const EditorModel* model) {
  ui_ = &ui;
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  if (!rt_.Valid()) { b.Rect(w.x, w.y, w.w, w.h, t.C("sunk")); return; }
  b.Image(w.x, w.y, w.w, w.h, rhi_->RenderTargetColor(rt_), 0, 1, 1, 0);
  b.PushClip(w.x, w.y, w.w, w.h);
  if (camera.twoD && showGrid) DrawGrid2D(b, t);
  if (ModelsLoading() > 0) { // model files still being read or going up: they appear when ready
    const float fs = t.FontSize("overlay", 11);
    const std::string note = "모델 불러오는 중…";
    const float nw = ui.Measure(fs, note) + 18;
    b.Rect(w.x + 10, w.y + w.h - 32, nw, 22, t.C("win"), t.N("radius-pill", 12), 1, t.C("line"));
    ui.Text(w.x + 19, w.y + w.h - 28, fs, t.C("fg-dim"), note);
  }
  if (model) DrawSelectionShapes(b, t, *model); // camera frustum, light range / cone / direction (E-3)
  if (model && !camera.twoD) navView_.Draw(b, &ui, camera.ToCamera(), pw_, ph_, vx_, vy_, vw_, vh_, *model); // navigation mesh, paths (AI-1)
  if (model && model->playing) DebugDraw::Instance().Draw(b, &ui, camera.ToCamera(), pw_, ph_, vx_, vy_, vw_, vh_); // Debug.DrawLine ... (4-4b)
  if (model && model->tool == "terrain") // the brush ring (round 6)
    terrainTool_->Draw(b, *model, [this](const glm::vec3& p, float& x, float& y) { return ProjectUI(p, x, y); });
  if (model && model->tool == "tilemap") // the brush outline and the tile row (2D-4)
    tileTool_->Draw(ui, w, camera.ToCamera(), *model, [this](const glm::vec3& p, float& x, float& y) { return ProjectUI(p, x, y); },
                    w.x + w.w - 18 - ui.Measure(t.FontSize("overlay", 11), std::format("Draw {}  ·  Tris {}  ·  {:.2f} ms", r_->DrawsLastFrame(), r_->TrianglesLastFrame(), renderMs_)) - 18);
  if (model && model->tool == "spline") // curves, points, handles and the point panel (6-5c)
    splineTool_->Draw(ui, w, *model, [this](const glm::vec3& p, float& x, float& y) { return ProjectUI(p, x, y); },
                      w.x + w.w - 18 - ui.Measure(t.FontSize("overlay", 11), std::format("Draw {}  ·  Tris {}  ·  {:.2f} ms", r_->DrawsLastFrame(), r_->TrianglesLastFrame(), renderMs_)) - 18); // the stats chip

  else if (model)
    SplineTool::DrawSelected(ui, *model, [this](const glm::vec3& p, float& x, float& y) { return ProjectUI(p, x, y); });
  // Icons of objects without a surface (lights, cameras, probes, bookmarks), the same size at any distance (E-3).
  const float isz = IconPixels(iconSize), ir = isz * 0.5f;
  for (const Icon& ic : icons_) {
    float x, y;
    if (iconSize <= 0 || !ProjectUI(ic.pos, x, y)) continue;
    bool sel = model && std::find(model->Selection().begin(), model->Selection().end(), ic.id) != model->Selection().end();
    Color ring = sel ? t.C("accent") : WithAlpha(t.C("line-strong"), 0.9f);
    b.Rect(x - ir, y - ir, isz, isz, WithAlpha(t.C("win"), 0.82f), ir, sel ? 2.f : 1.f, ring);
    if (ui.Icon(ic.icon, x - ir * 0.78f, y - ir * 0.78f, ir * 1.56f, ic.tint)) continue;
    if (ic.kind == 0) { // sun: disc and rays
      b.Rect(x - 4, y - 4, 8, 8, t.C("gizmo-hot"), t.N("radius-md", 4));
      for (int k = 0; k < 8; ++k) {
        float a = k * 0.785398f;
        b.Line(x + std::cos(a) * 6, y + std::sin(a) * 6, x + std::cos(a) * 8.5f, y + std::sin(a) * 8.5f, 1.4f, t.C("gizmo-hot"));
      }
    } else if (ic.kind == 1) { // light bulb
      b.Rect(x - 5, y - 6, 10, 10, t.C("gizmo-hot"), t.N("radius-lg", 5));
      b.Rect(x - 3, y + 4, 6, 3, t.C("fg-dim"), t.N("radius-xs", 2));
    } else { // camera body and lens
      b.Rect(x - 7, y - 4, 10, 8, t.C("fg"), t.N("radius-xs", 2));
      b.Triangle(x + 2, y - 4, 6, 8, t.C("fg"));
    }
  }
  if (model) { // gizmo of the active tool on the selection
    GizmoMode mode;
    GizmoFrame frame;
    GizmoView gv;
    if (CurrentGizmo(*model, mode, frame, gv))
      DrawGizmo(b, t, mode, frame, gv, drag_ == Drag::Gizmo ? gizmo_.Handle() : hot_);
  }
  // Toolbar (round 7, Runtime/SceneViewToolbar.cpp): one row, never wrapping; blockout / align rows below it.
  const float rowY = w.y + 8;
  const bool several = model && model->Selection().size() >= 2;
  chips_.clear();
  DrawToolbar(b, t, ui, w, model, rowY);
  if (model && model->tool == "blockout") { // greybox (3-3c): add blocks; handles on the selected block's faces
    float bx2 = w.x + 10, by2 = rowY + (several && alignOpen_ ? 54 : 28);
    for (int s = 0; s < 4; ++s) {
      static const char* labels[] = {"+ Box", "+ Stairs", "+ Ramp", "+ Cylinder"};
      const float cw = ui.Measure(t.FontSize("overlay", 11), labels[s]) + 16;
      b.Rect(bx2, by2, cw, 20, WithAlpha(t.C("win"), 0.85f), t.N("radius-pill", 12), 1, t.C("focus"));
      ui.Text(bx2 + 8, by2 + 3, t.FontSize("overlay", 11), t.C("fg"), labels[s]);
      chips_.push_back({std::format("bo.{}", s), bx2, by2, cw, 20});
      bx2 += cw + 4;
    }
    for (const FaceHandle& fh : FaceHandles(*model)) {
      float hx, hy;
      if (!ProjectUI(fh.center, hx, hy)) continue;
      const bool hot = (drag_ == Drag::Face && face_.face == fh.face) || (drag_ != Drag::Face && hotFace_ == fh.face);
      const Color col = hot ? t.C("gizmo-hot") : fh.face / 2 == 0 ? t.C("axis-x") : fh.face / 2 == 1 ? t.C("axis-y") : t.C("axis-z");
      b.Rect(hx - 6, hy - 6, 12, 12, col, t.N("radius-xs", 2), 1.5f, {0, 0, 0, 0.6f});
    }
  }
  if (several && alignOpen_) { // second row: align / distribute per axis
    float ax2 = w.x + 10;
    for (const char* axis : {"x", "y", "z"})
      for (const char* m : {"min", "mid", "max", "dist"}) {
        const std::string name = std::format("al.{}.{}", axis, m), text = std::format("{} {}", (char)std::toupper(axis[0]), m);
        const float cw = ui.Measure(t.FontSize("overlay", 11), text) + 14;
        b.Rect(ax2, rowY + 28, cw, 20, WithAlpha(t.C("win"), 0.85f), t.N("radius-pill", 12), 1, t.C("line"));
        ui.Text(ax2 + 7, rowY + 31, t.FontSize("overlay", 11), t.C("fg"), text);
        chips_.push_back({name, ax2, rowY + 28, cw, 20});
        ax2 += cw + (m[0] == 'd' ? 12 : 4);
      }
  }
  if (model) DrawQuickBar(b, t, ui, w, *model, rowY + 26 + (several && alignOpen_ ? 26 : 0) + (model->tool == "blockout" ? 26 : 0)); // UX-1
  { // snap target (vertex / surface) and the ruler
    float sx, sy;
    if (hasSnapTarget_ && ProjectUI(snapTarget_, sx, sy)) b.Rect(sx - 5, sy - 5, 10, 10, {0, 0, 0, 0}, t.N("radius-xs", 2), 2.f, t.C("gizmo-hot"));
    float ax3, ay3, bx3, by3;
    if (hasMeasure_ && ProjectUI(measure_.a, ax3, ay3) && ProjectUI(measure_.b, bx3, by3)) {
      b.Line(ax3, ay3, bx3, by3, 2.f, t.C("gizmo-hot"));
      for (auto [px3, py3] : {std::pair{ax3, ay3}, std::pair{bx3, by3}}) b.Rect(px3 - 4, py3 - 4, 8, 8, t.C("gizmo-hot"), t.N("radius-md", 4));
      const glm::vec3 d = measure_.Delta();
      const std::string label = std::format("{:.2f} m  ·  x {:.2f}  y {:.2f}  z {:.2f}", measure_.Length(), d.x, d.y, d.z);
      const float lw = ui.Measure(t.FontSize("overlay", 11), label) + 16;
      b.Rect((ax3 + bx3) * 0.5f - lw * 0.5f, (ay3 + by3) * 0.5f - 26, lw, 20, WithAlpha(t.C("win"), 0.9f), t.N("radius-lg", 5), 1, t.C("gizmo-hot"));
      ui.Text((ax3 + bx3) * 0.5f - lw * 0.5f + 8, (ay3 + by3) * 0.5f - 23, t.FontSize("overlay", 11), t.C("fg"), label);
    }
  }
  if (bounds) // world-space boxes of every drawn mesh
    for (size_t i = 0; i < info_.size(); ++i) {
      glm::vec3 lo = info_[i].lo, hi = info_[i].hi, c[8];
      for (int k = 0; k < 8; ++k) c[k] = {(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z};
      float sx[8], sy[8];
      bool ok = true;
      for (int k = 0; k < 8 && ok; ++k) ok = ProjectUI(c[k], sx[k], sy[k]);
      if (!ok) continue;
      bool sel = model && std::find(model->Selection().begin(), model->Selection().end(), info_[i].owner) != model->Selection().end();
      Color col = sel ? WithAlpha(t.C("accent"), 0.95f) : WithAlpha(t.C("gizmo-hot"), 0.55f);
      for (int k = 0; k < 8; ++k)
        for (int bit : {1, 2, 4})
          if (!(k & bit)) b.Line(sx[k], sy[k], sx[k | bit], sy[k | bit], 1.f, col);
    }
  if (statsPanel) { // what the renderer did, and the GPU time of each pass
    const RenderStats& st = r_->Stats();
    std::vector<std::string> lines = {
      std::format("{} · {}x{} · MSAA {}x", TierLabel(quality.tier), st.w, st.h, st.msaa),
      std::format("draws {} · triangles {}", st.draws, st.triangles),
      std::format("lights {} · shadow map {} · casters {}", st.localLights, st.shadowMap, st.shadowCasters),
      std::format("post: tone map {} · FXAA {} · bloom {}", st.toneMap ? "on" : "off", st.fxaa ? "on" : "off", st.bloom ? "on" : "off")};
    double total = 0;
    for (const RenderStats::Pass& p : st.passes) { lines.push_back(std::format("{:<14} {:6.3f} ms", p.name, p.ms)); total += p.ms; }
    lines.push_back(st.passes.empty() ? std::string("GPU timings: waiting for the GPU") : std::format("{:<14} {:6.3f} ms", "GPU total", total));
    float pw = 0;
    for (const std::string& l : lines) pw = std::max(pw, ui.Measure(t.FontSize("overlay", 11), l, true));
    float bx = w.x + 10, by = rowY + 30;
    b.Rect(bx, by, pw + 20, lines.size() * 16.f + 12, WithAlpha(t.C("win"), 0.88f), t.N("radius-lg", 5), 1, t.C("line"));
    for (size_t i = 0; i < lines.size(); ++i) ui.Text(bx + 10, by + 6 + i * 16.f, t.FontSize("overlay", 11), t.C("fg"), lines[i], true);
  }
  if (budgetPanel) { // platform budget bars (3-7), bottom-left above the axis widget
    const std::vector<BudgetBar> bars = BudgetBars();
    const float pw = 330, rowH = 20, ph = 30 + bars.size() * rowH + (culprits_.empty() ? 0 : 26);
    const float bx = w.x + 10, by = w.y + w.h - 78 - ph;
    b.Rect(bx, by, pw, ph, WithAlpha(t.C("win"), 0.9f), t.N("radius-lg", 5), 1, t.C("line"));
    ui.Text(bx + 10, by + 7, t.FontSize("overlay", 11), t.C("fg"), std::format("{} · {} 예산", PlatformName(budgetPlatform), TierLabel(quality.tier)));
    for (size_t i = 0; i < bars.size(); ++i) {
      const BudgetBar& bar = bars[i];
      const float y = by + 28 + i * rowH;
      ui.Text(bx + 10, y, t.FontSize("overlay", 11), t.C("fg-dim"), bar.label);
      const float barX = bx + 60, barW = 130;
      b.Rect(barX, y + 3, barW, 9, t.C("sunk"), t.N("radius-md", 4));
      const Color fill = bar.level == 2 ? t.C("warn") : bar.level == 1 ? WithAlpha(t.C("warn"), 0.65f) : t.C("ok");
      b.Rect(barX, y + 3, barW * std::min(bar.fraction, 1.f), 9, fill, t.N("radius-md", 4));
      ui.Text(barX + barW + 8, y, t.FontSize("overlay", 11), bar.level == 2 ? t.C("warn") : t.C("fg"), bar.text + (bar.level == 2 ? "  ⚠" : ""));
    }
    if (!culprits_.empty()) { // the heaviest objects: a click selects one
      float cx = bx + 10;
      const float cy = by + 28 + bars.size() * rowH + 2;
      ui.Text(cx, cy + 3, t.FontSize("badge", 10), t.C("fg-faint"), "무거운 것");
      cx += ui.Measure(t.FontSize("badge", 10), "무거운 것") + 8;
      for (const Culprit& c : culprits_) {
        const std::string label = std::format("{} {}", c.name, FormatCount(c.triangles));
        const float cw = ui.Measure(t.FontSize("badge", 10), label) + 14;
        if (cx + cw > bx + pw - 6) break;
        b.Rect(cx, cy, cw, 18, WithAlpha(t.C("raise"), 0.95f), t.N("radius-pill", 12), 1, t.C("line"));
        ui.Text(cx + 7, cy + 3, t.FontSize("badge", 10), t.C("fg"), label);
        chips_.push_back({"bud.sel." + c.id, cx, cy, cw, 18});
        cx += cw + 4;
      }
    }
  }
  if (noteFrames_ > 0) { // the bookmark just jumped to
    --noteFrames_;
    float nw = ui.Measure(t.FontSize("control", 12.5f), bookmarkNote_) + 24;
    b.Rect(w.x + (w.w - nw) * 0.5f, w.y + 44, nw, 28, WithAlpha(t.C("win"), 0.9f), 14, 1, t.C("focus"));
    ui.Text(w.x + (w.w - nw) * 0.5f + 12, w.y + 49, t.FontSize("control", 12.5f), t.C("fg"), bookmarkNote_);
  }
  std::string stats = std::format("Draw {}  ·  Tris {}  ·  {:.2f} ms", r_->DrawsLastFrame(), r_->TrianglesLastFrame(), renderMs_);
  float sw = ui.Measure(t.FontSize("overlay", 11), stats) + 18;
  const float sy = rowY + 28; // under the toolbar, at the right
  b.Rect(w.x + w.w - sw - 10, sy, sw, 22, WithAlpha(t.C("win"), 0.85f), t.N("radius-pill", 12), 1, t.C("line"));
  ui.Text(w.x + w.w - sw - 1, sy + 4, t.FontSize("overlay", 11), t.C("fg-dim"), stats);
  // Axis widget (bottom-left): world axes turned by the view.
  float ax = w.x + 36, ay = w.y + w.h - 36;
  b.Rect(ax - 26, ay - 26, 52, 52, WithAlpha(t.C("win"), 0.6f), 26);
  glm::mat4 view = camera.ToCamera().View();
  struct Axis { glm::vec3 d; const char* token; const char* name; } axes[3] = {
    {{1, 0, 0}, "axis-x", "X"}, {{0, 1, 0}, "axis-y", "Y"}, {{0, 0, 1}, "axis-z", "Z"}};
  std::sort(std::begin(axes), std::end(axes), [&](const Axis& a, const Axis& c) { // far axes first
    return (view * glm::vec4(a.d, 0)).z < (view * glm::vec4(c.d, 0)).z;
  });
  for (const Axis& a : axes) {
    glm::vec3 s = glm::vec3(view * glm::vec4(a.d, 0));
    float ex = ax + s.x * 18, ey = ay - s.y * 18;
    b.Line(ax, ay, ex, ey, 2, t.C(a.token));
    ui.Text(ex + (s.x >= 0 ? 2 : -9), ey - 7, t.FontSize("badge", 10), t.C(a.token), a.name);
  }
  // Heat map legend (view modes, round 7): the colour stops and what they mean, bottom-left above the axes.
  if (const DebugLegend lg = DebugViewLegend(debugView); !lg.colors.empty()) {
    const float stopW = 34, lx = w.x + 12, ly = w.y + w.h - 100, lw = stopW * (float)lg.colors.size() + 16;
    b.Rect(lx, ly - 22, lw, 54, WithAlpha(t.C("win"), 0.85f), t.N("radius-lg", 5));
    ui.Text(lx + 8, ly - 18, t.FontSize("overlay", 11), t.C("fg"), lg.title);
    for (size_t i = 0; i < lg.colors.size(); ++i) {
      const float x = lx + 8 + stopW * (float)i;
      b.Rect(x, ly, stopW - 2, 10, lg.colors[i], t.N("radius-xs", 2));
      if (i < lg.labels.size()) ui.Text(x + 1, ly + 13, t.FontSize("badge", 10), t.C("fg-dim"), lg.labels[i]);
    }
    legendRect_ = {lx, ly - 22, lw, 54};
  } else {
    legendRect_ = {0, 0, 0, 0};
  }
  // Controls hint (bottom-right, only while the pointer is over the view).
  if (hover_) {
    const char* hint = "Alt+드래그 궤도 · 휠 확대 · 가운데 드래그 이동 · 우클릭+WASD 비행 · F 맞추기";
    float hw = ui.Measure(t.FontSize("overlay", 11), hint) + 16;
    b.Rect(w.x + w.w - hw - 10, w.y + w.h - 30, hw, 22, WithAlpha(t.C("win"), 0.8f), t.N("radius-lg", 5));
    ui.Text(w.x + w.w - hw - 2, w.y + w.h - 26, t.FontSize("overlay", 11), t.C("fg-dim"), hint);
  }
  b.PopClip();
  SaveToolbarStateIfChanged();
}
}
