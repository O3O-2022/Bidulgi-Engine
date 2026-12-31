#include "AI/BtWorld.h"
#include "AI/BtComponents.h"
#include "AI/NavComponents.h"
#include "Assets/AssetDatabase.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace bdg {
namespace {
BtWorld* g_current = nullptr;

template <class T> T* Comp(SceneObject* o, const char* name) {
  Component* c = o ? o->Find(name) : nullptr;
  return c ? static_cast<T*>(c->data) : nullptr;
}

// Where a blackboard value or a node's "position" points: an object, or a place.
bool Place(Scene& scene, const bt::Node& node, const bt::Blackboard& board, glm::vec3& at, std::string& object) {
  object.clear();
  const bt::Value* v = nullptr;
  const std::string key = node.Text("key");
  if (!key.empty()) {
    const auto it = board.find(key);
    if (it != board.end()) v = &it->second;
  } else {
    const auto it = node.params.find("position");
    if (it != node.params.end()) v = &it->second;
  }
  if (!v) return false;
  if (v->type == bt::Value::Type::Vec3) {
    at = v->vec;
    return true;
  }
  if (v->type != bt::Value::Type::Text || v->text.empty() || !scene.Find(v->text)) return false;
  object = v->text;
  at = glm::vec3(scene.WorldMatrix(object)[3]);
  return true;
}

class WorldHost : public bt::Host {
public:
  WorldHost(Scene& scene, std::string self, int& finished, BtWorld::TaskMemory& state,
            const std::function<void(const std::string&, const std::string&, const std::string&)>& send)
      : scene_(scene), self_(std::move(self)), finished_(finished), state_(state), send_(send) {}

  bt::Result Start(const bt::Node& node, bt::Blackboard& board) override {
    SceneObject* o = scene_.Find(self_);
    if (!o) return bt::Result::Failure;
    state_ = {};
    if (node.type == "MoveTo") {
      NavAgent* agent = Comp<NavAgent>(o, "NavAgent");
      glm::vec3 to;
      std::string target;
      if (!agent || !Place(scene_, node, board, to, target)) return bt::Result::Failure;
      const float acceptance = (float)node.Number("acceptance", agent->stoppingDistance);
      const glm::vec3 from(scene_.WorldMatrix(self_)[3]);
      if (glm::length(glm::vec2(to.x - from.x, to.z - from.z)) <= acceptance) return bt::Result::Success;
      state_.keep = agent->stoppingDistance;
      agent->stoppingDistance = acceptance;
      state_.goal = to;
      if (target.empty()) agent->MoveTo({to.x, to.y, to.z});
      else agent->Follow(target);
      return bt::Result::Running;
    }
    if (node.type == "FaceTarget") return Face(node, board, 0);
    if (node.type == "PlayAnimation") {
      Animator* animator = Comp<Animator>(o, "Animator");
      if (!animator) return bt::Result::Failure;
      const std::string montage = node.Text("montage");
      if (!montage.empty()) animator->PlayMontage(montage, (float)node.Number("rate", 1), "");
      else animator->Play(node.Text("clip"));
      state_.timer = (float)node.Number("seconds", 0);
      return montage.empty() && state_.timer <= 0 ? bt::Result::Success : bt::Result::Running;
    }
    // every other task is a script's: it says when it is done with BT.Finish
    finished_ = 0;
    send_(self_, Name(node), "{}");
    return Finished();
  }

  bt::Result Tick(const bt::Node& node, bt::Blackboard& board, float dt) override {
    SceneObject* o = scene_.Find(self_);
    if (!o) return bt::Result::Failure;
    if (node.type == "MoveTo") {
      NavAgent* agent = Comp<NavAgent>(o, "NavAgent");
      glm::vec3 to;
      std::string target;
      if (!agent || !Place(scene_, node, board, to, target)) return End(o, bt::Result::Failure);
      if (agent->order == NavAgent::Order::None) {
        if (agent->status == NavStatus::Arrived) {
          // a followed object may have walked on since the path was made: there is only there when it is near now
          const glm::vec3 me(scene_.WorldMatrix(self_)[3]);
          if (target.empty() || glm::length(glm::vec2(to.x - me.x, to.z - me.z)) <= std::max(agent->stoppingDistance, 1.5f) + 0.5f)
            return End(o, bt::Result::Success);
          agent->Follow(target);
          return bt::Result::Running;
        }
        if (agent->status == NavStatus::Failed) return End(o, bt::Result::Failure);
        if (target.empty() && glm::distance(to, state_.goal) > 0.3f) { // the place in the blackboard has moved
          state_.goal = to;
          agent->MoveTo({to.x, to.y, to.z});
        }
      }
      return bt::Result::Running;
    }
    if (node.type == "FaceTarget") return Face(node, board, dt);
    if (node.type == "PlayAnimation") {
      const Animator* animator = Comp<Animator>(o, "Animator");
      if (!animator) return bt::Result::Failure;
      if (node.Text("montage").empty()) return (state_.timer -= dt) <= 0 ? bt::Result::Success : bt::Result::Running;
      if (animator->IsPlayingMontage()) {
        state_.started = true;
        return bt::Result::Running;
      }
      if (state_.started) return bt::Result::Success;
      return (state_.timer += dt) > 0.5f ? bt::Result::Failure : bt::Result::Running; // it never began
    }
    return Finished();
  }

  void Abort(const bt::Node& node, bt::Blackboard&) override {
    SceneObject* o = scene_.Find(self_);
    if (!o) return;
    if (node.type == "MoveTo") {
      if (NavAgent* agent = Comp<NavAgent>(o, "NavAgent")) agent->Stop();
      End(o, bt::Result::Failure);
    } else if (node.type == "PlayAnimation") {
      if (Animator* animator = Comp<Animator>(o, "Animator"); animator && !node.Text("montage").empty()) animator->StopMontage(-1);
    } else if (node.type != "FaceTarget") {
      send_(self_, Name(node) + "Abort", "{}");
    }
  }

  void Serve(const bt::Node&, const bt::Service& service, bt::Blackboard& board) override {
    const auto text = [&](const char* name, const char* fallback) {
      const auto it = service.params.find(name);
      return it != service.params.end() && it->second.type == bt::Value::Type::Text ? it->second.text : std::string(fallback);
    };
    if (service.type == "Distance") { // metres to what the key holds, written to "out"
      const auto it = board.find(text("key", "target"));
      glm::vec3 at{0};
      bool known = false;
      if (it != board.end() && it->second.type == bt::Value::Type::Vec3) at = it->second.vec, known = true;
      else if (it != board.end() && !it->second.text.empty() && scene_.Find(it->second.text))
        at = glm::vec3(scene_.WorldMatrix(it->second.text)[3]), known = true;
      const glm::vec3 me(scene_.WorldMatrix(self_)[3]);
      board[text("out", "distance")] = bt::Value::Of(known ? double(glm::length(glm::vec2(at.x - me.x, at.z - me.z))) : 1e9);
    } else {
      send_(self_, service.type == "Script" ? text("name", "Think") : service.type, "{}");
    }
  }

private:
  static std::string Name(const bt::Node& node) { return node.type == "Script" ? node.Text("name", "Task") : node.type; }
  bt::Result Finished() const {
    return finished_ == 0 ? bt::Result::Running : finished_ > 0 ? bt::Result::Success : bt::Result::Failure;
  }
  bt::Result End(SceneObject* o, bt::Result result) {
    NavAgent* agent = Comp<NavAgent>(o, "NavAgent");
    if (agent && state_.keep >= 0) {
      agent->stoppingDistance = state_.keep;
      if (agent->order == NavAgent::Order::None) agent->Stop(); // a followed target is followed no longer
    }
    state_.keep = -1;
    return result;
  }
  bt::Result Face(const bt::Node& node, bt::Blackboard& board, float dt) {
    SceneObject* o = scene_.Find(self_);
    Transform* t = Comp<Transform>(o, "Transform");
    glm::vec3 at;
    std::string target;
    if (!t || !Place(scene_, node, board, at, target)) return bt::Result::Failure;
    const glm::vec3 me(scene_.WorldMatrix(self_)[3]);
    if (std::abs(at.x - me.x) + std::abs(at.z - me.z) < 1e-4f) return bt::Result::Success;
    float turn = glm::degrees(std::atan2(me.x - at.x, me.z - at.z)) - t->rotation.y; // forward is -Z
    turn -= 360.f * std::floor((turn + 180.f) / 360.f);
    const float most = (float)node.Number("speed", 360) * dt;
    t->rotation.y += std::clamp(turn, -most, most);
    return std::abs(turn) - most <= 5.f ? bt::Result::Success : bt::Result::Running;
  }

  Scene& scene_;
  std::string self_;
  int& finished_;
  BtWorld::TaskMemory& state_;
  const std::function<void(const std::string&, const std::string&, const std::string&)>& send_;
};
} // namespace

BtWorld* BtWorld::Current() { return g_current; }

void BtWorld::Begin(const AssetDatabase* assets) {
  End();
  assets_ = assets;
  g_current = this;
}

void BtWorld::End() {
  instances_.clear();
  trees_.clear();
  updateMs_ = 0;
  if (g_current == this) g_current = nullptr;
}

std::shared_ptr<const bt::Tree> BtWorld::Load(const std::string& file) {
  if (const auto it = trees_.find(file); it != trees_.end()) return it->second;
  std::string text;
  if (assets_ && !file.empty()) {
    const AssetRecord* rec = assets_->ByPath(file);
    if (!rec)
      for (const AssetRecord* a : assets_->All()) {
        const size_t slash = a->path.find_last_of('/');
        if ((slash == std::string::npos ? a->path : a->path.substr(slash + 1)) == file) {
          rec = a;
          break;
        }
      }
    ReadTextU8(assets_->Root() + "/" + (rec ? rec->path : file), text);
  }
  auto tree = std::make_shared<bt::Tree>(bt::Tree::Parse(text));
  if (text.empty()) LogError("behavior tree \"{}\" was not found", file);
  for (const std::string& p : tree->problems) LogError("behavior tree {}: {}", file, p);
  return trees_[file] = tree;
}

void BtWorld::Update(Scene& scene, float dt) {
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> objects, stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    if (o->Find("BehaviorTree")) objects.push_back(o->id);
  }
  for (auto& [id, instance] : instances_) instance.seen = false;
  for (const std::string& id : objects) {
    SceneObject* o = scene.Find(id);
    if (!o) continue; // a task of another object destroyed it
    BehaviorTree* c = Comp<BehaviorTree>(o, "BehaviorTree");
    if (!c) continue;
    Instance& in = instances_[id];
    in.seen = true;
    if (!in.tree || in.file != c->tree) {
      in.file = c->tree;
      in.tree = Load(c->tree);
      in.runner.Begin(*in.tree);
      in.finished = 0;
    }
    if (!c->enabled) continue;
    WorldHost host(scene, id, in.finished, in.memory, send);
    in.runner.Tick(*in.tree, host, dt);
    std::string path;
    for (const std::string& node : in.runner.ActivePath(*in.tree)) path += (path.empty() ? "" : " > ") + node;
    if (BehaviorTree* again = Comp<BehaviorTree>(scene.Find(id), "BehaviorTree")) again->running = path;
  }
  for (auto it = instances_.begin(); it != instances_.end();) it = it->second.seen ? std::next(it) : instances_.erase(it);
  updateMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

bool BtWorld::Get(const std::string& object, const std::string& key, bt::Value& out) const {
  const auto it = instances_.find(object);
  if (it == instances_.end()) return false;
  const auto v = it->second.runner.Board().find(key);
  out = v == it->second.runner.Board().end() ? bt::Value{} : v->second;
  return true;
}

bool BtWorld::Set(const std::string& object, const std::string& key, const bt::Value& value) {
  const auto it = instances_.find(object);
  if (it == instances_.end()) return false;
  it->second.runner.Board()[key] = value;
  return true;
}

bool BtWorld::Finish(const std::string& object, bool success) {
  const auto it = instances_.find(object);
  if (it == instances_.end()) return false;
  it->second.finished = success ? 1 : -1;
  return true;
}

std::vector<std::string> BtWorld::ActivePath(const std::string& object) const {
  const auto it = instances_.find(object);
  return it == instances_.end() || !it->second.tree ? std::vector<std::string>() : it->second.runner.ActivePath(*it->second.tree);
}

std::vector<std::string> BtWorld::RunningIn(const std::string& file, const std::string& preferred) const {
  const auto name = [](const std::string& p) { return p.substr(p.find_last_of('/') == std::string::npos ? 0 : p.find_last_of('/') + 1); };
  const auto runs = [&](const Instance& in) { return in.tree && (in.file == file || name(in.file) == name(file)); };
  if (const auto it = instances_.find(preferred); it != instances_.end() && runs(it->second)) return it->second.runner.ActivePath(*it->second.tree);
  for (const auto& [id, in] : instances_)
    if (runs(in)) return in.runner.ActivePath(*in.tree);
  return {};
}

const bt::Tree* BtWorld::TreeOf(const std::string& object) const {
  const auto it = instances_.find(object);
  return it == instances_.end() ? nullptr : it->second.tree.get();
}

std::string BtWorld::FileOf(const std::string& object) const {
  const auto it = instances_.find(object);
  return it == instances_.end() ? std::string() : it->second.file;
}

} // namespace bdg
