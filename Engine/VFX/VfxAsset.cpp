#include "VFX/VfxAsset.h"
#include "VFX/VfxGraph.h"
#include "Core/Utf8Path.h"
#include <cstring>
#include <cctype>
#include <yyjson.h>
#include <algorithm>
#include <format>
#include <memory>

namespace bdg::vfx {
namespace {
struct KindInfo { const char* name; Kind kind; Stage stage; };
constexpr KindInfo kKinds[] = {
    {"SpawnRate", Kind::SpawnRate, Stage::EmitterUpdate},       {"SpawnBurst", Kind::SpawnBurst, Stage::EmitterUpdate},
    {"Lifetime", Kind::Lifetime, Stage::ParticleSpawn},         {"PositionPoint", Kind::PositionPoint, Stage::ParticleSpawn},
    {"PositionSphere", Kind::PositionSphere, Stage::ParticleSpawn}, {"PositionCone", Kind::PositionCone, Stage::ParticleSpawn},
    {"Velocity", Kind::Velocity, Stage::ParticleSpawn},         {"VelocityCone", Kind::VelocityCone, Stage::ParticleSpawn},
    {"Size", Kind::Size, Stage::ParticleSpawn},                 {"Color", Kind::Color, Stage::ParticleSpawn},
    {"Gravity", Kind::Gravity, Stage::ParticleUpdate},          {"Drag", Kind::Drag, Stage::ParticleUpdate},
    {"ColorOverLife", Kind::ColorOverLife, Stage::ParticleUpdate}, {"SizeOverLife", Kind::SizeOverLife, Stage::ParticleUpdate},
    {"Collision", Kind::Collision, Stage::ParticleUpdate},      {"Sprite", Kind::Sprite, Stage::Render},
    {"CurlNoise", Kind::CurlNoise, Stage::ParticleUpdate},      {"Mesh", Kind::Mesh, Stage::Render},
    {"Ribbon", Kind::Ribbon, Stage::Render},                    {"Light", Kind::Light, Stage::Render},
    {"Custom", Kind::Custom, Stage::ParticleUpdate},
};
const char* kShapeNames[] = {"cube", "sphere", "cone"};
std::string Quote(const std::string& s);
std::string Json(yyjson_val* v) {
  char* w = yyjson_val_write(v, 0, nullptr);
  std::string s = w ? w : "null";
  std::free(w);
  return s;
}
void Compile(Module& m, const std::string& lines, const std::vector<Param>& params = {}) {
  std::vector<MatCompileError> errors;
  m.program = CompileCustom(lines, errors, params);
  m.graphErrors.clear();
  for (const MatCompileError& e : errors) m.graphErrors.push_back({e.node, e.message});
}
const char* kStageNames[] = {"emitter-update", "particle-spawn", "particle-update", "render"};

float Num(yyjson_val* v, float def) { return yyjson_is_num(v) ? (float)yyjson_get_num(v) : def; }
bool IsRef(yyjson_val* v) { const char* s = yyjson_get_str(v); return s && s[0] == '@'; }

// A number or [min, max].
bool ReadRange(yyjson_val* v, Range& out) {
  if (yyjson_is_num(v)) { out.lo = out.hi = (float)yyjson_get_num(v); return true; }
  if (yyjson_is_arr(v) && yyjson_arr_size(v) == 2 && yyjson_is_num(yyjson_arr_get(v, 0)) && yyjson_is_num(yyjson_arr_get(v, 1))) {
    out.lo = (float)yyjson_get_num(yyjson_arr_get(v, 0));
    out.hi = (float)yyjson_get_num(yyjson_arr_get(v, 1));
    if (out.lo > out.hi) std::swap(out.lo, out.hi);
    return true;
  }
  return false;
}
template <int N>
bool ReadVec(yyjson_val* v, glm::vec<N, float>& out) {
  if (!yyjson_is_arr(v) || yyjson_arr_size(v) != (size_t)N) return false;
  for (int i = 0; i < N; ++i) {
    yyjson_val* e = yyjson_arr_get(v, i);
    if (!yyjson_is_num(e)) return false;
    out[i] = (float)yyjson_get_num(e);
  }
  return true;
}
} // namespace

const char* KindName(Kind k) {
  for (const KindInfo& i : kKinds)
    if (i.kind == k) return i.name;
  return "?";
}

float EffectDef::LongestLife() const {
  float longest = 0;
  for (const EmitterDef& e : emitters) {
    float life = 1;
    for (const Module& m : e.modules)
      if (m.kind == Kind::Lifetime && m.enabled) life = m.value.hi;
    longest = std::max(longest, life);
  }
  return longest;
}

glm::vec4 SampleGradient(const std::vector<std::pair<float, glm::vec4>>& g, float t) {
  if (g.empty()) return glm::vec4(1);
  if (t <= g.front().first) return g.front().second;
  for (size_t i = 1; i < g.size(); ++i)
    if (t <= g[i].first) {
      const float span = g[i].first - g[i - 1].first;
      return glm::mix(g[i - 1].second, g[i].second, span > 1e-6f ? (t - g[i - 1].first) / span : 1.f);
    }
  return g.back().second;
}

float SampleCurve(const std::vector<std::pair<float, float>>& c, float t) {
  if (c.empty()) return 1.f;
  if (t <= c.front().first) return c.front().second;
  for (size_t i = 1; i < c.size(); ++i)
    if (t <= c[i].first) {
      const float span = c[i].first - c[i - 1].first;
      return c[i - 1].second + (c[i].second - c[i - 1].second) * (span > 1e-6f ? (t - c[i - 1].first) / span : 1.f);
    }
  return c.back().second;
}

bool ParseEffect(std::string_view text, EffectDef& out, std::vector<std::string>* problems, std::string* error) {
  out = EffectDef{};
  auto problem = [&](int line, std::string what) {
    if (problems) problems->push_back(std::format("line {}: {}", line, what));
  };
  int lineNo = 0;
  size_t pos = 0;
  std::string notes; // comment lines waiting for the next item
  while (pos <= text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = text.substr(pos, end - pos);
    pos = end + 1;
    ++lineNo;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    if (line.empty() || line.starts_with("//") || line.starts_with("#")) {
      if (!line.empty()) notes += std::string(line) + "\n";
      if (end == text.size()) break;
      continue;
    }
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(line.data(), line.size(), 0), yyjson_doc_free);
    yyjson_val* o = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
    if (!yyjson_is_obj(o)) {
      problem(lineNo, "not a JSON object");
      if (end == text.size()) break;
      continue;
    }
    if (const char* name = yyjson_get_str(yyjson_obj_get(o, "vfx"))) {
      out.name = name;
      out.raw = std::string(line);
      if (yyjson_val* params = yyjson_obj_get(o, "params"); yyjson_is_obj(params)) {
        size_t i, n;
        yyjson_val *k, *v;
        yyjson_obj_foreach(params, i, n, k, v) {
          Param p;
          p.name = yyjson_get_str(k);
          p.width = yyjson_is_arr(v) ? (int)yyjson_arr_size(v) : 1;
          bool ok = p.width >= 1 && p.width <= 4;
          for (int c = 0; ok && c < p.width; ++c) {
            yyjson_val* x = yyjson_is_arr(v) ? yyjson_arr_get(v, (size_t)c) : v;
            ok = yyjson_is_num(x);
            if (ok) p.value[c] = (float)yyjson_get_num(x);
          }
          if (ok && p.width == 3) p.value.w = 1; // a colour without alpha is opaque
          const bool named = !p.name.empty() && std::all_of(p.name.begin(), p.name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
          if (!ok || !named || IsReservedInput(p.name)) problem(lineNo, std::format("parameter \"{}\": a name of letters and digits that is no built-in input, with 1 to 4 numbers", p.name));
          else if ((int)out.params.size() >= kMaxParams) problem(lineNo, std::format("parameter \"{}\": at most {}", p.name, kMaxParams));
          else out.params.push_back(p);
        }
      }
      out.notes = std::move(notes);
      notes.clear();
    } else if (const char* ename = yyjson_get_str(yyjson_obj_get(o, "emitter"))) {
      EmitterDef e;
      e.name = ename;
      e.raw = std::string(line);
      e.notes = std::move(notes);
      notes.clear();
      e.max = std::clamp((int)Num(yyjson_obj_get(o, "max"), 100), 1, 100000);
      e.duration = std::max(Num(yyjson_obj_get(o, "duration"), 1), 0.01f);
      e.delay = std::max(Num(yyjson_obj_get(o, "delay"), 0), 0.f);
      if (yyjson_val* l = yyjson_obj_get(o, "loop"); yyjson_is_bool(l)) e.loop = yyjson_get_bool(l);
      if (const char* sp = yyjson_get_str(yyjson_obj_get(o, "space"))) e.local = std::string_view(sp) == "local";
      if (const char* sim = yyjson_get_str(yyjson_obj_get(o, "sim"))) e.gpu = std::string_view(sim) == "gpu";
      if (const char* from = yyjson_get_str(yyjson_obj_get(o, "from"))) e.from = from;
      if (const char* on = yyjson_get_str(yyjson_obj_get(o, "on"))) {
        e.onCollision = std::string_view(on) == "collision";
        if (!e.onCollision && std::string_view(on) != "death") problem(lineNo, std::format("emitter {}: \"on\" is \"death\" or \"collision\"", ename));
      }
      e.inherit = std::clamp(Num(yyjson_obj_get(o, "inherit"), 0), 0.f, 1.f);
      out.emitters.push_back(std::move(e));
    } else if (const char* mod = yyjson_get_str(yyjson_obj_get(o, "module"))) {
      if (out.emitters.empty()) { problem(lineNo, std::format("module {} before any emitter", mod)); goto next; }
      {
        const KindInfo* info = nullptr;
        for (const KindInfo& k : kKinds)
          if (std::string_view(k.name) == mod) info = &k;
        if (!info) { // kept as text, so saving from the editor does not lose it
          problem(lineNo, std::format("unknown module \"{}\"", mod));
          notes += std::string(line) + "\n";
          goto next;
        }
        if (const char* st = yyjson_get_str(yyjson_obj_get(o, "stage")); st && std::string_view(st) != kStageNames[(int)info->stage])
          problem(lineNo, std::format("{} belongs to the {} stage, not {}", mod, kStageNames[(int)info->stage], st));
        Module m;
        if (yyjson_val* en = yyjson_obj_get(o, "enabled"); yyjson_is_bool(en)) m.enabled = yyjson_get_bool(en);
        m.raw = std::string(line);
        m.notes = std::move(notes);
        notes.clear();
        m.kind = info->kind;
        m.stage = info->stage;
        // "@name" in place of the module's main value: the parameter gives it (its default is what the module shows)
        const char* mainKey = m.kind == Kind::SpawnRate ? "rate" : m.kind == Kind::SpawnBurst ? "count" : "value";
        yyjson_val* value = yyjson_obj_get(o, mainKey);
        if (!value) value = yyjson_obj_get(o, "value");
        if (IsRef(value)) {
          const bool takes = m.kind == Kind::SpawnRate || m.kind == Kind::SpawnBurst || m.kind == Kind::Lifetime || m.kind == Kind::Velocity || m.kind == Kind::Color || m.kind == Kind::Size || m.kind == Kind::Gravity;
          m.param = takes ? out.ParamIndex(yyjson_get_str(value) + 1) : -1;
          if (m.param >= 0) m.paramName = out.params[(size_t)m.param].name;
          if (!takes) problem(lineNo, std::format("{}: a parameter works on SpawnRate, SpawnBurst, Lifetime, Velocity, Color, Size and Gravity", mod));
          else if (m.param < 0) problem(lineNo, std::format("{}: no parameter \"{}\" in the vfx line; the default is used", mod, yyjson_get_str(value) + 1));
        }
        auto range = [&](const char* key, Range& r) {
          yyjson_val* v = yyjson_obj_get(o, key);
          if (v && !IsRef(v) && !ReadRange(v, r)) problem(lineNo, std::format("{}.{}: a number or [min, max]", mod, key));
        };
        auto vec3 = [&](const char* key, glm::vec3& v) {
          yyjson_val* x = yyjson_obj_get(o, key);
          if (x && !IsRef(x) && !ReadVec<3>(x, v)) problem(lineNo, std::format("{}.{}: [x, y, z]", mod, key));
        };
        switch (m.kind) {
          case Kind::SpawnRate: m.value = {10, 10}; range("rate", m.value); range("value", m.value); break;
          case Kind::SpawnBurst:
            m.count = std::max((int)Num(yyjson_obj_get(o, "count"), 10), 0);
            m.time = std::max(Num(yyjson_obj_get(o, "time"), 0), 0.f);
            break;
          case Kind::Lifetime: range("value", m.value); break;
          case Kind::PositionPoint: vec3("value", m.vec); vec3("offset", m.vec); break;
          case Kind::PositionSphere: m.value = {0.5f, 0.5f}; range("radius", m.value); m.surface = yyjson_get_bool(yyjson_obj_get(o, "surface")); break;
          case Kind::PositionCone:
          case Kind::VelocityCone:
            m.vec = {0, 1, 0};
            vec3("axis", m.vec);
            m.angle = std::clamp(Num(yyjson_obj_get(o, "angle"), 30), 0.f, 180.f);
            if (m.kind == Kind::PositionCone) { m.value = {1, 1}; range("length", m.value); }
            else range("speed", m.speed);
            if (glm::length(m.vec) < 1e-6f) m.vec = {0, 1, 0};
            m.vec = glm::normalize(m.vec);
            break;
          case Kind::Velocity: vec3("value", m.vec); vec3("random", m.spread); break;
          case Kind::Size: m.value = {0.1f, 0.1f}; range("value", m.value); break;
          case Kind::Color:
            if (yyjson_val* c = yyjson_obj_get(o, "value"); c && !ReadVec<4>(c, m.color)) {
              glm::vec3 rgb;
              if (ReadVec<3>(c, rgb)) m.color = glm::vec4(rgb, 1);
              else if (!IsRef(c)) problem(lineNo, "Color.value: [r, g, b, a]");
            }
            break;
          case Kind::Gravity: m.vec = {0, -9.81f, 0}; vec3("value", m.vec); break;
          case Kind::Drag: range("value", m.value); break;
          case Kind::ColorOverLife:
          case Kind::SizeOverLife: {
            yyjson_val* keys = yyjson_obj_get(o, m.kind == Kind::ColorOverLife ? "gradient" : "curve");
            size_t i, n;
            yyjson_val* k;
            yyjson_arr_foreach(keys, i, n, k) {
              const float t = Num(yyjson_arr_get(k, 0), -1);
              yyjson_val* v = yyjson_arr_get(k, 1);
              if (t < 0 || t > 1) { problem(lineNo, std::format("{}: key {} needs a life value 0..1 first", mod, i)); continue; }
              if (m.kind == Kind::ColorOverLife) {
                glm::vec4 c(1);
                glm::vec3 rgb;
                if (ReadVec<4>(v, c)) m.gradient.push_back({t, c});
                else if (ReadVec<3>(v, rgb)) m.gradient.push_back({t, glm::vec4(rgb, 1)});
                else problem(lineNo, std::format("{}: key {} colour [r, g, b, a]", mod, i));
              } else if (yyjson_is_num(v)) {
                m.curve.push_back({t, (float)yyjson_get_num(v)});
              } else {
                problem(lineNo, std::format("{}: key {} needs a number", mod, i));
              }
            }
            std::stable_sort(m.gradient.begin(), m.gradient.end(), [](auto& a, auto& b) { return a.first < b.first; });
            std::stable_sort(m.curve.begin(), m.curve.end(), [](auto& a, auto& b) { return a.first < b.first; });
            break;
          }
          case Kind::Collision:
            m.plane = Num(yyjson_obj_get(o, "plane"), 0);
            m.bounce = std::clamp(Num(yyjson_obj_get(o, "bounce"), 0.3f), 0.f, 1.f);
            m.friction = std::clamp(Num(yyjson_obj_get(o, "friction"), 0.2f), 0.f, 1.f);
            m.kill = yyjson_get_bool(yyjson_obj_get(o, "kill"));
            m.depth = yyjson_get_bool(yyjson_obj_get(o, "depth"));
            break;
          case Kind::Sprite: {
            const char* b = yyjson_get_str(yyjson_obj_get(o, "blend"));
            m.blend = b && std::string_view(b) == "additive" ? Blend::Additive : Blend::Alpha;
            m.intensity = std::max(Num(yyjson_obj_get(o, "intensity"), 1), 0.f);
            m.soft = std::clamp(Num(yyjson_obj_get(o, "soft"), 0), 0.f, 100.f);
            if (yyjson_obj_get(o, "material") || yyjson_obj_get(o, "flipbook"))
              problem(lineNo, "Sprite: materials and flipbooks come later; drawn as a soft round sprite");
            break;
          }
          case Kind::CurlNoise:
            m.value = {3, 3};
            range("value", m.value);
            m.frequency = std::clamp(Num(yyjson_obj_get(o, "frequency"), 0.6f), 0.01f, 100.f);
            m.scroll = Num(yyjson_obj_get(o, "scroll"), 0.3f);
            break;
          case Kind::Mesh: {
            const char* shape = yyjson_get_str(yyjson_obj_get(o, "shape"));
            bool known = !shape;
            for (int k = 0; shape && k < 3; ++k)
              if (std::string_view(shape) == kShapeNames[k]) m.shape = (MeshShape)k, known = true;
            if (!known) problem(lineNo, "Mesh.shape: cube, sphere or cone");
            m.spin = Num(yyjson_obj_get(o, "spin"), 360);
            break;
          }
          case Kind::Ribbon: {
            const char* b = yyjson_get_str(yyjson_obj_get(o, "blend"));
            m.blend = b && std::string_view(b) == "alpha" ? Blend::Alpha : Blend::Additive;
            m.intensity = std::max(Num(yyjson_obj_get(o, "intensity"), 1), 0.f);
            m.length = std::clamp(Num(yyjson_obj_get(o, "length"), 0.25f), 0.02f, 5.f);
            break;
          }
          case Kind::Custom: {
            yyjson_val *nodes = yyjson_obj_get(o, "nodes"), *outs = yyjson_obj_get(o, "out");
            std::string lines;
            size_t i, n;
            yyjson_val *k, *v;
            yyjson_arr_foreach(nodes, i, n, v) lines += Json(v) + "\n";
            yyjson_obj_foreach(outs, i, n, k, v) lines += std::format("{{\"out\":{},\"from\":{}}}\n", Quote(yyjson_get_str(k)), Json(v));
            m.graph = std::format("\"nodes\":{},\"out\":{}", nodes ? Json(nodes) : "[]", outs ? Json(outs) : "{}");
            if (yyjson_val* at = yyjson_obj_get(o, "outPos")) m.graph += ",\"outPos\":" + Json(at); // the editor's output node
            Compile(m, lines, out.params);
            for (const auto& [node, message] : m.graphErrors)
              problem(lineNo, std::format("Custom{}{}: {} (the module is skipped)", node.empty() ? "" : " node ", node, message));
            break;
          }
          case Kind::Light:
            m.radius = std::clamp(Num(yyjson_obj_get(o, "radius"), 6), 0.1f, 200.f);
            m.intensity = std::max(Num(yyjson_obj_get(o, "intensity"), 10), 0.f);
            break;
        }
        if (m.param >= 0) { // until a script says otherwise
          const glm::vec4 d = out.params[(size_t)m.param].value;
          if (m.kind == Kind::SpawnRate || m.kind == Kind::Size || m.kind == Kind::Lifetime) m.value = {d.x, d.x};
          if (m.kind == Kind::SpawnBurst) m.count = std::max((int)d.x, 0);
          if (m.kind == Kind::Color) m.color = d;
          if (m.kind == Kind::Gravity || m.kind == Kind::Velocity) m.vec = glm::vec3(d);
        }
        out.emitters.back().modules.push_back(std::move(m));
      }
    } else {
      problem(lineNo, "a line needs \"vfx\", \"emitter\" or \"module\"");
    }
  next:
    if (end == text.size()) break;
  }
  out.tail = std::move(notes);
  ApplyDerived(out);
  if (out.emitters.empty()) {
    if (error) *error = "no emitter in the effect";
    return false;
  }
  return true;
}

Stage StageOf(Kind k) {
  for (const KindInfo& i : kKinds)
    if (i.kind == k) return i.stage;
  return Stage::ParticleSpawn;
}
const char* StageName(Stage s) { return kStageNames[(int)s]; }
const std::vector<Kind>& AllKinds() {
  static const std::vector<Kind> all = [] {
    std::vector<Kind> v;
    for (const KindInfo& i : kKinds) v.push_back(i.kind);
    return v;
  }();
  return all;
}

bool EmitterDef::NeedsCpu() const {
  if (source >= 0 || feeds) return true;
  for (const Module& m : modules)
    if (m.enabled && (m.kind == Kind::CurlNoise || m.kind == Kind::Mesh || m.kind == Kind::Ribbon || m.kind == Kind::Light)) return true;
  return false;
}

void ApplyDerived(EffectDef& d) {
  for (EmitterDef& e : d.emitters) e.source = -1, e.feeds = false;
  for (EmitterDef& e : d.emitters) {
    for (size_t i = 0; i < d.emitters.size(); ++i)
      if (!e.from.empty() && &d.emitters[i] != &e && d.emitters[i].name == e.from) e.source = (int)i, d.emitters[i].feeds = true;
    bool sprite = false, other = false;
    for (const Module& m : e.modules) {
      if (!m.enabled) continue;
      sprite = sprite || m.kind == Kind::Sprite;
      other = other || m.kind == Kind::Mesh || m.kind == Kind::Ribbon || m.kind == Kind::Light;
    }
    e.sprite = sprite || !other;
    e.blend = Blend::Alpha;
    e.intensity = 1;
    e.soft = 0;
    for (const Module& m : e.modules)
      if (m.kind == Kind::Sprite && m.enabled) e.blend = m.blend, e.intensity = m.intensity, e.soft = m.soft;
  }
}

Module DefaultModule(Kind k) {
  Module m;
  m.kind = k;
  m.stage = StageOf(k);
  switch (k) {
    case Kind::SpawnRate: m.value = {20, 20}; break;
    case Kind::SpawnBurst: m.count = 30; break;
    case Kind::Lifetime: m.value = {0.6f, 1.2f}; break;
    case Kind::PositionSphere: m.value = {0.3f, 0.3f}; break;
    case Kind::PositionCone: m.value = {0.5f, 0.5f}; m.vec = {0, 1, 0}; break;
    case Kind::VelocityCone: m.vec = {0, 1, 0}; m.speed = {1, 3}; m.angle = 30; break;
    case Kind::Velocity: m.vec = {0, 1, 0}; break;
    case Kind::Size: m.value = {0.1f, 0.2f}; break;
    case Kind::Color: m.color = {1, 0.6f, 0.2f, 1}; break;
    case Kind::Gravity: m.vec = {0, -9.81f, 0}; break;
    case Kind::Drag: m.value = {1, 1}; break;
    case Kind::ColorOverLife: m.gradient = {{0.f, {1, 1, 1, 1}}, {1.f, {1, 1, 1, 0}}}; break;
    case Kind::SizeOverLife: m.curve = {{0.f, 1.f}, {1.f, 0.f}}; break;
    case Kind::Sprite: m.blend = Blend::Additive; m.intensity = 2; break;
    case Kind::CurlNoise: m.value = {3, 3}; break;
    case Kind::Ribbon: m.blend = Blend::Additive; m.intensity = 3; break;
    case Kind::Light: m.intensity = 10; break;
    case Kind::Custom: // a swirl about the vertical axis
      m.graph = R"("nodes":[{"id":"push","node":"Multiply","in":{"a":[0,6,0],"b":"dt"}},{"id":"side","node":"Multiply","in":{"a":"position.zyx","b":[-1,0,1]}},{"id":"turn","node":"Multiply","in":{"a":"side","b":"push.y"}},{"id":"v","node":"Add","in":{"a":"velocity","b":"turn"}}],"out":{"Velocity":"v"})";
      Compile(m, R"({"id":"push","node":"Multiply","in":{"a":[0,6,0],"b":"dt"}}
{"id":"side","node":"Multiply","in":{"a":"position.zyx","b":[-1,0,1]}}
{"id":"turn","node":"Multiply","in":{"a":"side","b":"push.y"}}
{"id":"v","node":"Add","in":{"a":"velocity","b":"turn"}}
{"out":"Velocity","from":"v"}
)");
      break;
    default: break;
  }
  return m;
}

namespace {
std::string F(float v) {
  std::string s = std::format("{:.4f}", v);
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s == "-0" ? "0" : s;
}
std::string R(const Range& r) { return r.lo == r.hi ? F(r.lo) : std::format("[{},{}]", F(r.lo), F(r.hi)); }
std::string V3(const glm::vec3& v) { return std::format("[{},{},{}]", F(v.x), F(v.y), F(v.z)); }
std::string V4(const glm::vec4& v) { return std::format("[{},{},{},{}]", F(v.x), F(v.y), F(v.z), F(v.w)); }
std::string Quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if ((unsigned char)c >= 0x20) out += c;
  }
  return out + "\"";
}
} // namespace

std::string ModuleLine(const Module& m) {
  std::string s = std::format("{{\"stage\":\"{}\",\"module\":\"{}\"", kStageNames[(int)m.stage], KindName(m.kind));
  auto add = [&](const char* key, const std::string& v) { s += std::format(",\"{}\":{}", key, v); };
  switch (m.kind) {
    case Kind::SpawnRate: add("rate", R(m.value)); break;
    case Kind::SpawnBurst:
      add("count", std::to_string(m.count));
      if (m.time > 0) add("time", F(m.time));
      break;
    case Kind::Lifetime:
    case Kind::Size:
    case Kind::Drag: add("value", R(m.value)); break;
    case Kind::PositionPoint: add("value", V3(m.vec)); break;
    case Kind::PositionSphere:
      add("radius", R(m.value));
      if (m.surface) add("surface", "true");
      break;
    case Kind::PositionCone: add("angle", F(m.angle)); add("length", R(m.value)); add("axis", V3(m.vec)); break;
    case Kind::VelocityCone: add("angle", F(m.angle)); add("speed", R(m.speed)); add("axis", V3(m.vec)); break;
    case Kind::Velocity:
      add("value", V3(m.vec));
      if (m.spread != glm::vec3(0)) add("random", V3(m.spread));
      break;
    case Kind::Color: add("value", V4(m.color)); break;
    case Kind::Gravity: add("value", V3(m.vec)); break;
    case Kind::ColorOverLife: {
      std::string keys = "[";
      for (size_t i = 0; i < m.gradient.size(); ++i)
        keys += std::format("{}[{},{}]", i ? "," : "", F(m.gradient[i].first), V4(m.gradient[i].second));
      add("gradient", keys + "]");
      break;
    }
    case Kind::SizeOverLife: {
      std::string keys = "[";
      for (size_t i = 0; i < m.curve.size(); ++i) keys += std::format("{}[{},{}]", i ? "," : "", F(m.curve[i].first), F(m.curve[i].second));
      add("curve", keys + "]");
      break;
    }
    case Kind::Collision:
      add("plane", F(m.plane)); add("bounce", F(m.bounce)); add("friction", F(m.friction));
      if (m.kill) add("kill", "true");
      if (m.depth) add("depth", "true");
      break;
    case Kind::Sprite:
      add("blend", m.blend == Blend::Additive ? "\"additive\"" : "\"alpha\"");
      add("intensity", F(m.intensity));
      if (m.soft > 0) add("soft", F(m.soft));
      break;
    case Kind::CurlNoise: add("value", R(m.value)); add("frequency", F(m.frequency)); add("scroll", F(m.scroll)); break;
    case Kind::Mesh: add("shape", Quote(kShapeNames[(int)m.shape])); add("spin", F(m.spin)); break;
    case Kind::Ribbon:
      add("blend", m.blend == Blend::Additive ? "\"additive\"" : "\"alpha\"");
      add("intensity", F(m.intensity));
      add("length", F(m.length));
      break;
    case Kind::Light: add("radius", F(m.radius)); add("intensity", F(m.intensity)); break;
    case Kind::Custom: s += "," + m.graph; break;
  }
  if (!m.paramName.empty()) { // the value written above gives way to the parameter's name
    const char* key = m.kind == Kind::SpawnRate ? ",\"rate\":" : m.kind == Kind::SpawnBurst ? ",\"count\":" : ",\"value\":";
    const size_t at = s.find(key);
    if (at != std::string::npos) {
      size_t end = at + std::strlen(key);
      for (int depth = 0; end < s.size() && (depth > 0 || s[end] != ','); ++end) depth += s[end] == '[' ? 1 : s[end] == ']' ? -1 : 0;
      s.replace(at + std::strlen(key), end - at - std::strlen(key), Quote("@" + m.paramName));
    }
  }
  if (!m.enabled) add("enabled", "false");
  return s + "}";
}

std::string SaveEffect(const EffectDef& d) {
  std::string out = d.notes;
  out += d.raw.empty() ? std::format("{{\"vfx\":{}}}\n", Quote(d.name)) : d.raw + "\n";
  for (const EmitterDef& e : d.emitters) {
    out += e.notes;
    if (!e.raw.empty()) out += e.raw + "\n";
    else {
      out += std::format("{{\"emitter\":{},\"max\":{},\"duration\":{},\"loop\":{}", Quote(e.name), e.max, F(e.duration), e.loop ? "true" : "false");
      if (e.delay > 0) out += ",\"delay\":" + F(e.delay);
      if (e.local) out += ",\"space\":\"local\"";
      if (e.gpu) out += ",\"sim\":\"gpu\"";
      if (!e.from.empty()) out += std::format(",\"from\":{},\"on\":\"{}\"", Quote(e.from), e.onCollision ? "collision" : "death");
      if (e.inherit > 0) out += ",\"inherit\":" + F(e.inherit);
      out += "}\n";
    }
    for (const Module& m : e.modules) out += m.notes + (m.raw.empty() ? ModuleLine(m) : m.raw) + "\n";
  }
  return out + d.tail;
}

bool LoadEffectFile(const std::string& path, EffectDef& out, std::vector<std::string>* problems, std::string* error) {
  std::string text;
  if (!ReadTextU8(path, text)) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  return ParseEffect(text, out, problems, error);
}

} // namespace bdg::vfx
