#include "UI/IconAtlas.h"
#include "Core/Image.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace bdg {

bool BuildIconAtlas(RHI& rhi, const std::filesystem::path& dir, IconAtlas& out, std::string* error) {
  namespace fs = std::filesystem;
  std::error_code ec;
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (e.is_regular_file() && e.path().extension() == ".png") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  if (files.empty()) {
    if (error) *error = "no icons in " + dir.string();
    return false;
  }
  constexpr int kPad = 4;
  struct Pic { std::string name; int slot, size; std::vector<uint8_t> px; };
  std::vector<Pic> pics;
  for (int slot = 3; slot >= 0; --slot) // large to small, so the shelves fill evenly
    for (const fs::path& f : files) {
      const int size = IconAtlas::kSizes[slot];
      int32_t pw = 0, ph = 0;
      Pic p{f.stem().string(), slot, size, {}};
      const fs::path at = size == 64 ? f : dir / std::to_string(size) / f.filename();
      if (size != 64 && !fs::exists(at, ec)) continue;
      if (LoadImageRGBA(at, pw, ph, p.px) && pw == size && ph == size) pics.push_back(std::move(p));
    }
  std::vector<std::array<int, 2>> spot(pics.size());
  out.w = 1024;
  int x0 = 0, y0 = 0, shelf = 0;
  for (size_t i = 0; i < pics.size(); ++i) {
    const int cell = pics[i].size + 2 * kPad;
    if (x0 + cell > out.w) x0 = 0, y0 += shelf, shelf = 0;
    spot[i] = {x0 + kPad, y0 + kPad};
    x0 += cell, shelf = std::max(shelf, cell);
  }
  out.h = (y0 + shelf + 15) / 16 * 16;
  std::vector<uint8_t> atlas((size_t)out.w * out.h * 4, 0);
  for (size_t i = 0; i < pics.size(); ++i) {
    std::vector<uint8_t>& px = pics[i].px;
    const int w = pics[i].size, h = w;
    // Spread colours into transparent pixels (a few rings) so filtering and mipmaps do not pull in black fringes.
    for (int ring = 0; ring < 4; ++ring) {
      std::vector<uint8_t> next = px;
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
          uint8_t* o = &next[((size_t)y * w + x) * 4];
          if (px[((size_t)y * w + x) * 4 + 3] != 0) continue;
          int sum[3] = {0, 0, 0}, n = 0;
          for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
              const int nx = x + dx, ny = y + dy;
              if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
              const uint8_t* q = &px[((size_t)ny * w + nx) * 4];
              if (q[3] == 0 && !(q[0] | q[1] | q[2])) continue;
              for (int c = 0; c < 3; ++c) sum[c] += q[c];
              ++n;
            }
          if (n)
            for (int c = 0; c < 3; ++c) o[c] = (uint8_t)(sum[c] / n);
        }
      px.swap(next);
    }
    const int cx = spot[i][0], cy = spot[i][1];
    for (int y = 0; y < h; ++y) std::memcpy(&atlas[((size_t)(cy + y) * out.w + cx) * 4], &px[(size_t)y * w * 4], (size_t)w * 4);
    out.uv[pics[i].name][(size_t)pics[i].slot] = {(float)cx / out.w, (float)cy / out.h, (float)(cx + w) / out.w, (float)(cy + h) / out.h};
  }
  if (pics.empty()) {
    if (error) *error = "no 64x64 icons could be read in " + dir.string();
    return false;
  }
  TextureDesc d;
  d.w = out.w;
  d.h = out.h;
  d.format = TextureFormat::RGBA8; // display values, like every UI colour
  d.mipmaps = true;
  out.texture = rhi.CreateTexture(d, atlas.data());
  return out.texture.Valid();
}

const std::array<float, 4>* IconAtlas::Pick(const std::string& name, float pixels, int& exact) const {
  exact = 0;
  auto it = uv.find(name);
  if (it == uv.end()) return nullptr;
  const std::array<float, 4>* best = nullptr;
  float off = 0.15f;
  for (size_t i = 0; i < it->second.size(); ++i) {
    const float d = std::abs((float)kSizes[i] / std::max(1.f, pixels) - 1.f);
    if (it->second[i][2] > 0 && d <= off) best = &it->second[i], off = d, exact = kSizes[i];
  }
  if (best) return best;
  for (size_t i = 0; i < it->second.size(); ++i)
    if (it->second[i][2] > 0) {
      best = &it->second[i];
      if ((float)kSizes[i] >= pixels) break;
    }
  return best;
}

const char* FileIconName(const std::string& name) {
  const size_t dot = name.find_last_of('.');
  if (dot == std::string::npos) return "folder";
  std::string ext = name.substr(dot + 1);
  for (char& c : ext) c = (char)std::tolower((unsigned char)c);
  struct Map { const char* ext; const char* icon; };
  static const Map kMap[] = {
      {"cpp", "file-cpp"}, {"cc", "file-cpp"}, {"cxx", "file-cpp"}, {"h", "file-h"}, {"hpp", "file-h"}, {"cs", "file-cs"},
      {"scene", "file-scene"}, {"material", "file-material"}, {"mat", "file-material"}, {"matinst", "file-matinst"},
      {"png", "file-texture"}, {"jpg", "file-texture"}, {"jpeg", "file-texture"}, {"tga", "file-texture"}, {"dds", "file-texture"},
      {"bmp", "file-texture"}, {"hdr", "file-texture"}, {"exr", "file-texture"}, {"glb", "file-model"}, {"gltf", "file-model"},
      {"fbx", "file-model"}, {"obj", "file-model"}, {"prefab", "file-prefab"}, {"wav", "file-audio"}, {"ogg", "file-audio"},
      {"mp3", "file-audio"}, {"flac", "file-audio"}, {"cube", "file-lut"}, {"json", "file-json"}, {"jsonl", "file-json"},
      {"meta", "file-json"}, {"glsl", "file-shader"}, {"hlsl", "file-shader"}, {"shader", "file-shader"}, {"vert", "file-shader"},
      {"frag", "file-shader"},
      {"lua", "file-lua"}, {"luau", "file-lua"}, {"py", "file-py"}, {"graph", "file-graph"}, {"animgraph", "file-animgraph"},
      {"anim", "file-anim"}, {"montage", "file-montage"}, {"sequence", "file-sequence"}, {"camshake", "comp-camera-shake"},
      {"vfx", "file-vfx"}, {"terrain", "file-terrain"}, {"ui", "file-ui"}, {"widget", "file-ui"}, {"csv", "file-table"}, {"tsv", "file-table"},
      {"ttf", "file-font"}, {"otf", "file-font"}, {"txt", "file-text"}, {"md", "file-text"}, {"psd", "file-texture"}, {"ktx2", "file-texture"},
      {"blend", "file-model"}, {"tilemap", "comp-tilemap"}, {"btree", "comp-behavior-tree"}, {"physmat", "comp-physics-material"},
  };
  for (const Map& m : kMap)
    if (ext == m.ext) return m.icon;
  return "file";
}

const char* ComponentIconName(const std::string& n) {
  static const std::unordered_map<std::string, const char*> kMap = {
      {"Transform", "comp-transform"}, {"MeshRenderer", "comp-mesh"}, {"Blockout", "comp-blockout"}, {"Light", "comp-light"},
      {"Camera", "comp-camera"}, {"CameraBookmark", "comp-bookmark"}, {"CameraShakeSource", "comp-camera-shake"},
      {"ReflectionProbe", "comp-reflection-probe"}, {"LightProbeVolume", "comp-light-probe"}, {"Sky", "comp-sky"},
      {"ColorGrading", "comp-color-grading"}, {"PostProcessVolume", "comp-post-process"}, {"ParticleSystem", "comp-particles"},
      {"Water", "comp-water"}, {"Terrain", "comp-terrain"}, {"Spline", "comp-spline"}, {"SplineFollower", "comp-spline-follower"},
      {"SplineMesh", "comp-spline-mesh"}, {"SplineScatter", "comp-spline-scatter"}, {"WorldSettings", "comp-world"},
      {"Sprite", "comp-sprite"}, {"SpriteAnimator", "comp-sprite-anim"}, {"Tilemap", "comp-tilemap"},
      {"Rigidbody", "comp-rigidbody"}, {"Rigidbody2D", "comp-rigidbody-2d"}, {"Collider", "comp-collider"}, {"Collider2D", "comp-collider-2d"},
      {"PhysicsMaterial", "comp-physics-material"}, {"Ragdoll", "comp-ragdoll"}, {"SpringBones", "comp-spring"},
      {"Animator", "comp-animator"}, {"AnimatorIK", "comp-ik"}, {"MorphTargets", "comp-morph"}, {"SequencePlayer", "comp-sequence"}, {"Rotator", "comp-rotator"},
      {"AudioSource", "comp-audio"}, {"AudioListener", "comp-audio-listener"}, {"GameMode", "comp-game-mode"}, {"Health", "comp-health"},
      {"PlayerMove", "comp-player-move"}, {"PlayerStart", "comp-player-start"}, {"QuestLogic", "comp-quest"},
      {"NetworkObject", "comp-network"}, {"NetworkTransform", "comp-network-transform"}, {"UICanvas", "comp-ui-canvas"},
      {"UIElement", "comp-ui-element"}, {"UIScreen", "comp-ui-screen"}, {"SubtitleText", "comp-subtitle"}, {"UILook", "comp-ui-look"}, {"UIMotion", "comp-ui-motion"}, {"UIFit", "comp-ui-fit"}, {"UIRange", "comp-ui-range"}, {"UIPress", "comp-ui-press"}, {"UIList", "comp-ui-list"}, {"UIHint", "comp-ui-hint"},
      {"GraphBehaviour", "comp-graph"}, {"LuaBehaviour", "comp-lua"},
      {"Decal", "comp-decal"}, {"NavSurface", "comp-nav-mesh"}, {"NavAgent", "comp-nav-agent"}, {"NavObstacle", "comp-nav-obstacle"},
      {"BehaviorTree", "comp-behavior-tree"}, {"AIPerception", "comp-ai-perception"}, {"AudioZone", "comp-audio-zone"},
  };
  std::string key;
  for (char c : n)
    if (c != ' ') key += c;
  auto it = kMap.find(key);
  return it != kMap.end() ? it->second : "comp-component";
}

const char* ObjectIconName(const std::vector<std::string>& types, bool hasChildren) {
  // What an object is, most telling first; anything not listed (scripts, bodies, colliders) comes after these.
  static const char* const kRank[] = {
      "Camera", "Light", "Terrain", "Water", "Sky", "PostProcessVolume", "ColorGrading", "ReflectionProbe", "LightProbeVolume", "CameraBookmark",
      "PlayerStart", "PlayerMove", "GameMode", "QuestLogic", "UIScreen", "UICanvas", "SubtitleText", "UIElement", "ParticleSystem",
      "SequencePlayer", "Tilemap", "SpriteAnimator", "Sprite", "SplineMesh", "SplineScatter", "SplineFollower", "Spline", "Blockout",
      "Decal", "NavSurface", "NavObstacle", "Animator", "MeshRenderer", "AudioZone", "AudioSource", "AudioListener", "WorldSettings"};
  for (const char* r : kRank)
    for (const std::string& t : types)
      if (t == r) return ComponentIconName(t);
  for (const std::string& t : types)
    if (t != "Transform") {
      const char* own = ComponentIconName(t);
      return std::strcmp(own, "comp-component") == 0 ? "comp-script" : own;
    }
  return hasChildren ? "obj-group" : "obj-object";
}

const char* PanelIconName(const std::string& id) {
  static const std::unordered_map<std::string, const char*> kMap = {
      {"hierarchy", "tab-hierarchy"}, {"scene", "tab-scene"}, {"game", "tab-game"}, {"inspector", "tab-inspector"}, {"project", "tab-project"},
      {"console", "tab-console"}, {"buildlog", "tab-buildlog"}, {"profiler", "tab-profiler"}, {"history", "tab-history"},
      {"settings", "tab-settings"}, {"runtimestate", "tab-runtime"}, {"sequencer", "tab-sequencer"}, {"problems", "tab-problems"},
      {"graphhistory", "tab-history"}, {"graphsentence", "tab-text"}, {"ai", "tab-ai"}, {"vfx", "tab-vfx"}, {"guide", "tab-guide"},
      {"packages", "tab-packages"}, {"anim.skeleton", "tab-skeleton"}, {"anim.timeline", "tab-timeline"}, {"anim.details", "tab-inspector"},
      {"anim.graph", "tab-graph"}, {"graph.details", "tab-inspector"},
  };
  auto it = kMap.find(id);
  return it != kMap.end() ? it->second : nullptr;
}

} // namespace bdg
