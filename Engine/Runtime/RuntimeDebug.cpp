#include "Runtime/RuntimeDebug.h"
#include "Core/Reflection.h"
#include "GameUI/UIRuntime.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <format>

namespace bdg {

bool RuntimeDebug::Read(Scene& scene, const std::string& path, std::string& json) { return UIRuntime::ReadBinding(scene, path, json); }

std::vector<ComponentState> RuntimeDebug::Components(Scene& scene, const std::string& id) {
  std::vector<ComponentState> out;
  SceneObject* o = scene.Find(id);
  if (!o) return out;
  for (const Component& c : o->components) {
    ComponentState cs;
    cs.name = c.type->name;
    for (const FieldInfo& f : c.type->fields) {
      StateRow r;
      r.name = f.name;
      r.path = std::format("{}.{}.{}", id, cs.name, f.name);
      if (!Registry::Get(c.data, *c.type, f.name, r.json)) continue;
      cs.rows.push_back(std::move(r));
    }
    out.push_back(std::move(cs));
  }
  return out;
}

bool RuntimeDebug::Watching(const std::string& path) const { return std::find(watches.begin(), watches.end(), path) != watches.end(); }
void RuntimeDebug::ToggleWatch(const std::string& path) {
  auto it = std::find(watches.begin(), watches.end(), path);
  if (it == watches.end()) watches.push_back(path);
  else watches.erase(it);
}

bool RuntimeDebug::SetCondition(const std::string& expr, std::string* error) {
  wasTrue_ = false;
  if (expr.empty()) {
    condition_.clear();
    compiled_ = GraphExprPtr();
    return true;
  }
  GraphExprPtr e;
  std::string err;
  if (!e.Compile(expr, &err)) {
    if (error) *error = err;
    return false;
  }
  condition_ = expr;
  compiled_ = e;
  return true;
}

namespace {
struct Env : GraphEnv {
  Scene& scene;
  std::vector<std::pair<std::string, std::string>> read; // what the expression looked at
  explicit Env(Scene& s) : scene(s) {}
  bool Lookup(const std::string& name, GValue& out) override {
    std::string json;
    if (!RuntimeDebug::Read(scene, name, json)) return false;
    read.emplace_back(name, json);
    out = GValue::FromJson(json);
    return true;
  }
};
} // namespace

bool RuntimeDebug::Check(Scene& scene, std::string* detail) {
  if (!compiled_.Ok()) return false;
  Env env(scene);
  GValue v;
  std::string err;
  const bool now = compiled_.Eval(env, v, &err) && v.Truthy();
  const bool fire = now && !wasTrue_;
  wasTrue_ = now;
  if (fire) {
    std::string d = condition_ + "  (";
    for (size_t i = 0; i < env.read.size(); ++i) d += std::format("{}{} = {}", i ? ", " : "", env.read[i].first, env.read[i].second);
    d += ")";
    ++breaks_;
    lastBreak_ = d;
    if (detail) *detail = d;
  }
  return fire;
}

} // namespace bdg
