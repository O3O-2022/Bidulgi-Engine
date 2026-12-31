#include "Tasks/GameTasks.h"
#include "Runtime/PlayMode.h"
#include "GameUI/OnGui.h"
#include "Input/InputActions.h"
#include "Graph/GraphTrace.h"
#include "Spline/SplineCurve.h"
#include "Core/Log.h"
#include "Scene/SpriteAnimation.h"
#include "Runtime/EditorModel.h"
#include "Debug/DebugDraw.h"
#include "Scripting/NativeModule.h"
#include "Scripting/GameSettings.h"
#include "Scene/Components.h"
#include "Core/Space.h"
#include "Render3D/Water.h"
#include "Scene/SceneFile.h"
#include "Assets/AssetDatabase.h"
#include "Core/Utf8Path.h"
#include "VFX/VfxWorld.h"
#include <chrono>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace bdg {
namespace {
// "path" of a set command's args ({"path":"Transform.position","value":...}); empty when it has none.
std::string SetPath(const Command& c) {
  const std::string key = "\"path\":\"";
  size_t at = c.args.find(key);
  if (at == std::string::npos) return {};
  at += key.size();
  size_t end = c.args.find('"', at);
  return end == std::string::npos ? std::string() : c.args.substr(at, end - at);
}
} // namespace

bool PlayMode::Start(EditorModel& m) {
  if (playing_) return false;
  snapshot_ = WriteSceneText(m.scene, m.sceneName);
  selection_ = m.Selection();
  m.bus.PushLayer();
  pending_.clear();
  shaker_.StopAll(true);
  shakesStarted_ = false;
  shakeCache_.clear();
  time_ = 0;
  frames_ = 0;
  playing_ = true;
  m.playing = true;
  physics_.Begin(m.scene, physicsSettings, m.assets); // bodies for Rigidbody / Collider objects (6-2)
  physicsCounts_ = {};
  physicsAcc_ = 0;
  nav_.Begin(m.scene, m.assets);                       // navigation mesh (AI-1), before the scripts' Start
  OnGui::Instance().Reset();                           // OnGUI (GUI-5): the game does not get what its windows take
  InputSystem::Instance().guard = [](glm::vec2 mouse, bool down) {
    const OnGui::Capture c = OnGui::Instance().Guard(mouse, down);
    return InputSystem::Held{c.pointer, c.keyboard, c.pad};
  };
  trees_.Begin(m.assets);                              // behavior trees (AI-2)
  senses_.Begin();                                     // sight and hearing (AI-3)
  scripts_.beforeFixedStep = [this, &m](double step) { StepPhysics(m, step); };
  GameTasks::Get().Begin(); // 4-6b: waits, events, posted worker results
  graphs_.Begin(m.scene, m.bus, m.assets);
  lua_.Begin(m.scene, m.bus, m.assets);
  NativeModules::Instance().Play(true); // 4-6: game C++ modules (OnPlay)
  uiRt_.sendEvent = [this, &m](const std::string& object, const std::string& method, const std::string& json) {
    if (scripts_.Active()) scripts_.SendEvent(object, method.c_str(), json);
    if (lua_.Active()) lua_.SendEvent(m.scene, m.bus, object, method, json);
    if (graphs_.Active()) graphs_.SendEvent(m.scene, m.bus, object, method, json);
  };
  uiRt_.Begin(m.scene, m.bus); // UIScreens that open on start
  scripts_.Begin(m.scene, m.bus); // Awake / OnEnable of the C# Behaviours (no-op without C#)
  DebugDraw::Instance().Clear();
  debug_.Rearm();
  GameSettings::Instance().Load(); // the player's volumes and key bindings count in the editor's Play too
  GameSettings::Instance().Apply();
  audio_.Begin(m.scene);          // AudioSource playOnStart (6-3)
  anim_.Begin(m.assets);          // Animators (7-1)
  notify_ = {};                   // lane C
  sequences_.Begin(m.scene, m.assets); // 7-2: SequencePlayer
  { // particles (6-VFX P-1): effects are looked for in the project's Assets
    std::vector<std::string> folders;
    if (m.assets) folders.push_back(m.assets->Root());
    std::error_code ec;
    const std::u8string cwd = (std::filesystem::current_path(ec) / "Assets").generic_u8string();
    folders.emplace_back(cwd.begin(), cwd.end());
    if (const char* extra = std::getenv("BDG_ASSETS")) folders.push_back(extra);
    VfxWorld::Instance().Begin(folders);
  }
  audio_.SetPaused(paused_);
  { // multiplayer (round 7): scripts can start / leave a session while playing
    EditorModel* mp = &m;
    NetWorld::SetGame(&net_, [this, mp](const NetSettings& s, std::string* err) { return StartNet(*mp, s, err); });
    std::string err;
    if (netSettings.mode != NetMode::Standalone && !StartNet(m, netSettings, &err)) LogError("net: {}", err);
  }
  LogInfo("play: started ({} objects){}", m.scene.ObjectCount(), paused_ ? ", paused" : "");
  return true;
}

bool PlayMode::Stop(EditorModel& m) {
  if (!playing_) return false;
  GameTasks::Get().End(); // every BTask wait cancelled (Stop)
  graphs_.End();
  uiRt_.End();
  DebugDraw::Instance().Clear();
  lua_.End();
  NativeModules::Instance().Play(false); // 4-6 (OnStop)
  anim_.EndNotifies(); // lane C: notify states still running end (scripts still hear it)
  notify_.Dispatch(anim_.TakeNotifies(), anim_.TakeMontageEvents(), &scripts_);
  notify_.StopAll();
  scripts_.End(); // OnDisable / OnDestroy while the played world still exists
  scripts_.beforeFixedStep = nullptr;
  if (physics_.Active()) LogInfo("physics: stopped: {}", physics_.Describe());
  net_.Stop();
  NetWorld::SetGame(nullptr, {});
  physics_.End();
  nav_.End();
  OnGui::Instance().Reset();
  InputSystem::Instance().guard = nullptr;
  trees_.End();
  senses_.End();
  audio_.End();
  sequences_.End(m.scene);
  anim_.End();
  VfxWorld::Instance().End();
  shaker_.StopAll(true);
  // What the user changed while playing (done steps only): the last value per object field.
  std::map<std::pair<std::string, std::string>, size_t> latest;
  std::vector<Change> changes;
  for (const Command& c : m.bus.LayerCommands()) {
    if (c.name != "set") continue;
    const std::string path = SetPath(c);
    if (path.empty()) continue;
    auto key = std::make_pair(c.target, path);
    auto it = latest.find(key);
    if (it != latest.end()) changes[it->second].cmd = c;
    else {
      latest[key] = changes.size();
      changes.push_back({c, {}});
    }
  }
  m.bus.PopLayer();
  // Back to the edited world, exactly as it was (the same ids, so references and the undo history still fit).
  m.scene.Clear();
  std::string err;
  if (!ReadSceneText(m.scene, snapshot_, nullptr, nullptr, &err)) LogError("play: could not restore the edited world: {}", err);
  std::vector<std::string> sel;
  for (const std::string& id : selection_)
    if (m.scene.Find(id)) sel.push_back(id);
  m.SetSelection(sel);
  m.SceneReplaced();
  // Offer only the fields of objects that exist in the edited world (objects made while playing are gone).
  pending_.clear();
  for (Change& c : changes) {
    const SceneObject* o = m.scene.Find(c.cmd.target);
    if (!o) continue;
    c.label = std::format("{}: {}", o->name, SetPath(c.cmd));
    c.cmd.source = "ui";
    c.cmd.time = -1;
    pending_.push_back(std::move(c));
  }
  playing_ = false;
  paused_ = step_ = false;
  m.playing = false;
  LogInfo("play: stopped after {:.2f} s ({} frames), {} changed value(s) can be kept", time_, frames_, pending_.size());
  return true;
}

bool PlayMode::StartNet(EditorModel& m, const NetSettings& s, std::string* error) {
  net_.Stop();
  net_.onRpc = [this](const std::string& object, const std::string& type, const std::string& method, const std::string& args, uint32_t) {
    scripts_.InvokeRpc(object, type, method, args);
  };
  net_.onPlayer = [this](uint32_t player, bool joined) {
    scripts_.Broadcast(joined ? "OnPlayerJoined" : "OnPlayerLeft", std::format(R"({{"player":{}}})", player));
  };
  net_.onWelcome = [this, &m](const std::string& text) { // a client: the server's world replaces ours
    m.scene.Clear();
    std::string err;
    if (!ReadSceneText(m.scene, text, nullptr, nullptr, &err)) LogError("net: the server's world could not be read: {}", err);
    physics_.End();
    physics_.Begin(m.scene, physicsSettings, m.assets);
    m.SceneReplaced();
  };
  if (s.mode == NetMode::Standalone) return true;
  return net_.Start(m.scene, m.bus, s, error);
}

void PlayMode::SetTimeScale(float s) { timeScale_ = std::clamp(s, 0.1f, 4.f); }

void PlayMode::Tick(EditorModel& m, double realDt) {
  if (!playing_) return;
  double dt = realDt * timeScale_;
  if (!paused_ && UIRuntime::PausesGame(m.scene)) { // a pause menu / dialogue is up: only the UI and the sound go on
    uiRt_.Frame(m.scene, m.bus, realDt);
    audio_.Frame(m.scene, realDt);
    return;
  }
  if (paused_) {
    if (!step_) {
      audio_.Frame(m.scene, realDt); // paused sounds stay paused; the mixer keeps running (silence)
      return;
    }
    dt = kStepSeconds; // one frame, whatever the time scale
    step_ = false;
  }
  time_ += dt;
  ++frames_;
  const double netNow = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  net_.Receive(m.scene, m.bus, netNow); // what arrived, before the scripts see the world
  bool changed = false;
  std::vector<std::string> stack(m.scene.Roots().begin(), m.scene.Roots().end());
  while (!stack.empty()) {
    SceneObject* o = m.scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.begin(), o->children.end());
    Component* rc = o->Find("Rotator");
    Component* tc = rc ? o->Find("Transform") : nullptr;
    if (!tc) continue;
    const Rotator& r = *static_cast<const Rotator*>(rc->data);
    Transform& t = *static_cast<Transform*>(tc->data);
    auto wrap = [](float a) { return a - 360.f * std::floor((a + 180.f) / 360.f); };
    t.rotation = {wrap(t.rotation.x + r.speed.x * (float)dt), wrap(t.rotation.y + r.speed.y * (float)dt), wrap(t.rotation.z + r.speed.z * (float)dt)};
    changed = true;
  }
  DebugDraw::Instance().Tick(dt); // what ran out goes; the scripts below add this frame's shapes
  GameTasks::Get().Advance(dt);   // 4-6b: this frame's game time, before any Update
  if (graphs_.Active()) {
    graphs_.Frame(m.scene, m.bus, dt);
    changed = true;
    if (graphs_.trace && graphs_.trace->Hit()) { // GX-1: a graph breakpoint pauses the game on its frame
      SetPaused(true);
      LogWarn("break: graph node {} on {}", graphs_.trace->StoppedAt(), graphs_.trace->object);
    }
  }
  if (lua_.Active()) {
    lua_.Frame(m.scene, m.bus, dt);
    lua_.LateFrame(m.scene, m.bus, dt);
    changed = true;
  }
  if (NativeModules::Instance().Count() > 0) { // 4-6: game C++ modules
    NativeModules::Instance().Update(dt);
    changed = true;
  }
  TickSpriteAnimators(m.scene, (float)dt); // 2D-3: sheet clips (after the scripts that call Play, before the picture)
  uiRt_.Frame(m.scene, m.bus, dt); // bindings, subtitles, then clicks / changes since the last frame
  if (debug_.Armed()) { // the break condition (7-3b): the game pauses on the frame it turns true
    std::string why;
    if (debug_.Check(m.scene, &why)) {
      SetPaused(true);
      LogWarn("break: {}", why);
    }
  }
  if (scripts_.Active()) { // physics runs inside its fixed steps (beforeFixedStep)
    scripts_.Frame(m.scene, m.bus, dt);
    changed = true;
  } else if (physics_.Active()) { // no C#: the same fixed-step clock here
    physicsAcc_ += dt;
    int steps = 0;
    while (physicsAcc_ >= scripts_.fixedStep && steps < scripts_.maxFixedSteps) {
      physicsAcc_ -= scripts_.fixedStep;
      ++steps;
      StepPhysics(m, scripts_.fixedStep);
    }
    if (physicsAcc_ >= scripts_.fixedStep) physicsAcc_ = 0; // too slow: drop the rest instead of spiralling
    changed = changed || steps > 0;
  }
  TickNav(m, (float)dt); // AI-1 / AI-2: after every script has started and given its orders (a character body moves next step)
  changed = changed || nav_.Agents() > 0;
  { // GUI-5: OnGUI after every Update, so it shows this frame's values
    const auto guiStart = std::chrono::steady_clock::now();
    OnGui::Instance().BeginFrame();
    if (lua_.Active()) lua_.Gui(m.scene, m.bus);
    if (scripts_.Active()) scripts_.Gui(m.scene, m.bus);
    guiMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - guiStart).count();
  }
  { // animation (7-1): after the scripts, so their calls apply this frame; events go straight back to them
    std::vector<AnimationSystem::Event> events;
    anim_.Tick(m.scene, (float)dt, events, &physics_); // physics: foot IK raycasts, ragdolls (7-1b)
    changed = changed || anim_.Count() > 0;
    for (const AnimationSystem::Event& e : events) {
      std::string name;
      for (char ch : e.name) {
        if (ch == '"' || ch == '\\') name += '\\';
        name += ch;
      }
      if (scripts_.Active()) scripts_.SendEvent(e.object, "OnAnimationEvent", std::format(R"({{"name":"{}"}})", name));
    }
    notify_.Dispatch(anim_.TakeNotifies(), anim_.TakeMontageEvents(), &scripts_); // lane C: notifies, montage events
  }
  if (GameTasks::Get().Waiting() > 0) changed = true;
  GameTasks::Get().Tick(&m.scene); // 4-6b: C++ BTask waits, after every Update (game time; not while paused)
  sequences_.Tick(m.scene, m.bus, (float)dt, &scripts_, &graphs_); // 7-2: sequences drive the scene, fire events
  changed = TickSplineFollowers(m.scene, (float)dt) || changed;     // 6-5c: objects moving along splines
  audio_.Frame(m.scene, dt); // after the scripts: sounds they started or moved this frame
  net_.Send(m.scene, m.bus, netNow, dt); // after the scripts and physics: moves, spawns, fields, snapshots
  VfxWorld::Instance().Sync(m.scene); // particles (6-VFX P-1): ParticleSystem components, then the simulation
  VfxWorld::Instance().Tick((float)dt);
  if (changed) m.ValuesChanged();
  TickShakes(m, (float)dt);
}

// Water components push the dynamic bodies in them up (GFX-2), through the same accumulators as scripts' AddForce.
static void ApplyBuoyancy(Scene& scene, float time) {
  struct Pool { WaterSurface3D surface; float buoyancy, drag; };
  std::vector<Pool> pools;
  std::vector<std::pair<std::string, Rigidbody*>> bodies;
  std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
  while (!stack.empty()) {
    const std::string id = stack.back();
    stack.pop_back();
    SceneObject* o = scene.Find(id);
    if (!o) continue;
    stack.insert(stack.end(), o->children.begin(), o->children.end());
    if (Component* c = o->Find("Water")) {
      const Water& wa = *static_cast<const Water*>(c->data);
      WaterSurface3D s;
      s.center = glm::vec3(scene.WorldMatrix(id)[3]);
      s.size = {wa.width, wa.length};
      s.depth = wa.depth;
      s.waveHeight = wa.waveHeight;
      s.waveLength = wa.waveLength;
      s.waveSpeed = wa.waveSpeed;
      s.direction = wa.direction;
      s.time = time;
      pools.push_back({s, wa.buoyancy, wa.drag});
    }
    if (Component* c = o->Find("Rigidbody")) {
      Rigidbody* rb = static_cast<Rigidbody*>(c->data);
      if (rb->type == RigidbodyType::Dynamic || rb->type == RigidbodyType::Character) bodies.emplace_back(id, rb);
    }
  }
  if (pools.empty()) return;
  for (auto& [id, rb] : bodies) {
    const glm::mat4 world = scene.WorldMatrix(id);
    glm::mat3 axes(world);
    glm::vec3 scale(glm::length(axes[0]), glm::length(axes[1]), glm::length(axes[2]));
    for (int i = 0; i < 3; ++i) axes[i] /= std::max(scale[i], 1e-6f);
    glm::vec3 half = scale * 0.5f, centre(world[3]); // the unit primitives, unless a Collider says otherwise
    if (Component* c = scene.Find(id)->Find("Collider")) {
      const Collider& col = *static_cast<const Collider*>(c->data);
      centre += glm::mat3(world) * space::ToGlm(col.center);
      if (col.shape == ColliderShape::Box) half = scale * space::ToGlm(col.size) * 0.5f;
      else if (col.shape == ColliderShape::Sphere) half = glm::vec3(col.radius * std::max({scale.x, scale.y, scale.z}));
      else if (col.shape == ColliderShape::Capsule) half = {col.radius * scale.x, col.height * scale.y * 0.5f, col.radius * scale.z};
    }
    for (const Pool& p : pools) {
      glm::vec3 force(0), torque(0);
      const glm::vec3 spin = glm::radians(space::ToGlm(rb->angularVelocity));
      if (WaterBuoyancy(p.surface, centre, axes, half, space::ToGlm(rb->velocity), spin, rb->mass, 9.81f * rb->gravityScale, p.buoyancy, p.drag,
                        force, torque) <= 0)
        continue;
      rb->AddForce({force.x, force.y, force.z});
      if (!rb->freezeRotation) rb->AddTorque({torque.x, torque.y, torque.z});
      break;
    }
  }
}

void PlayMode::StepPhysics(EditorModel& m, double step) {
  if (!physics_.Active()) return;
  ApplyBuoyancy(m.scene, (float)time_);
  physics_.Step(m.scene, (float)step);
  if (graphs_.Active()) graphs_.FixedStep(m.scene, m.bus, step); // FixedUpdate events (after the physics step)
  if (lua_.Active()) lua_.FixedStep(m.scene, m.bus, step);
  for (const PhysicsWorld::Event& e : physics_.Events()) {
    using K = PhysicsWorld::EventKind;
    const char* method = e.kind == K::CollisionEnter ? "OnCollisionEnter" : e.kind == K::CollisionExit ? "OnCollisionExit"
                         : e.kind == K::TriggerEnter ? "OnTriggerEnter" : "OnTriggerExit";
    (e.kind == K::CollisionEnter ? physicsCounts_.collisionEnter : e.kind == K::CollisionExit ? physicsCounts_.collisionExit
     : e.kind == K::TriggerEnter ? physicsCounts_.triggerEnter : physicsCounts_.triggerExit)++;
    if (lua_.Active()) lua_.SendEvent(m.scene, m.bus, e.self, method, std::format(R"({{"other":"{}","point":[{},{},{}],"normal":[{},{},{}]}})", e.other, e.point.x, e.point.y, e.point.z, e.normal.x, e.normal.y, e.normal.z));
    if (graphs_.Active()) graphs_.SendEvent(m.scene, m.bus, e.self, method, std::format(R"({{"other":"{}","point":[{},{},{}],"normal":[{},{},{}]}})", e.other, e.point.x, e.point.y, e.point.z, e.normal.x, e.normal.y, e.normal.z));
    if (scripts_.Active())
      scripts_.SendEvent(e.self, method, std::format(R"({{"other":"{}","point":[{},{},{}],"normal":[{},{},{}]}})", e.other, e.point.x,
                                                     e.point.y, e.point.z, e.normal.x, e.normal.y, e.normal.z));
  }
}

void PlayMode::TickNav(EditorModel& m, float dt) {
  if (net_.IsClient()) return; // the server walks the agents; their transforms arrive
  const auto aiStart = std::chrono::steady_clock::now();
  trees_.send = [this](const std::string& object, const std::string& method, const std::string& json) { uiRt_.sendEvent(object, method, json); };
  senses_.send = trees_.send;
  senses_.Update(m.scene, dt, &trees_); // AI-3: what is noticed goes to the blackboards first
  trees_.Update(m.scene, dt); // AI-2: the trees decide, the agents then walk
  std::vector<NavWorld::Event> events;
  nav_.Update(m.scene, dt, events);
  for (const NavWorld::Event& e : events) {
    const char* method = e.arrived ? "OnNavArrived" : "OnNavFailed";
    const std::string json = std::format(R"({{"x":{},"y":{},"z":{}}})", e.point.x, e.point.y, e.point.z);
    uiRt_.sendEvent(e.object, method, json); // every script language on the object
  }
  aiMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - aiStart).count();
}

// A shake by name: built-in ("bdg:Heavy") or a .camshake asset by path, file name or name without extension.
bool PlayMode::FindShake(EditorModel& m, const std::string& name, CameraShakeDef& out) {
  if (auto it = shakeCache_.find(name); it != shakeCache_.end()) { out = it->second; return true; }
  CameraShakeDef d;
  bool ok = BuiltinCameraShake(name, d);
  if (!ok && m.assets)
    for (const AssetRecord* r : m.assets->All()) {
      const std::string file = r->path.substr(r->path.find_last_of('/') == std::string::npos ? 0 : r->path.find_last_of('/') + 1);
      if (!file.ends_with(".camshake") || (r->path != name && file != name && file.substr(0, file.size() - 9) != name)) continue;
      std::string text, err;
      const std::u8string root = std::filesystem::path(std::u8string((const char8_t*)m.assets->Root().c_str())).u8string() + u8"/";
      if (ReadTextU8(std::string((const char*)root.data(), root.size()) + r->path, text) && ParseCameraShake(text, d, &err)) ok = true;
      else LogWarn("play: camera shake {}: {}", r->path, err.empty() ? "cannot read" : err);
      break;
    }
  if (!ok) {
    LogWarn("play: no camera shake \"{}\" (bdg:Light, bdg:Medium, bdg:Heavy, bdg:Explosion, bdg:Handheld or a .camshake asset)", name);
    d = CameraShakeDef{}; // remember the miss: warn once
    d.location = d.rotation = glm::vec3(0);
  }
  shakeCache_[name] = d;
  out = d;
  return ok;
}

void PlayMode::TickShakes(EditorModel& m, float dt) {
  // the game camera: the first Camera in hierarchy order (as the Game view)
  glm::vec3 camPos(0);
  std::vector<std::string> order, stack(m.scene.Roots().rbegin(), m.scene.Roots().rend());
  while (!stack.empty()) {
    const std::string id = stack.back();
    stack.pop_back();
    const SceneObject* o = m.scene.Find(id);
    if (!o) continue;
    order.push_back(id);
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
  }
  bool haveCam = false;
  for (const std::string& id : order)
    if (SceneObject* o = m.scene.Find(id); o && o->Find("Camera") && !haveCam) {
      camPos = glm::vec3(m.scene.WorldMatrix(id)[3]);
      haveCam = true;
    }
  const bool first = !shakesStarted_;
  shakesStarted_ = true;
  for (const std::string& id : order) {
    SceneObject* o = m.scene.Find(id);
    if (Component* c = o->Find("Camera")) { // Camera.Shake(...) calls
      Camera& cam = *static_cast<Camera*>(c->data);
      for (auto& [name, scale] : cam.pendingShakes) {
        CameraShakeDef d;
        if (FindShake(m, name, d)) shaker_.Start(d, scale);
      }
      cam.pendingShakes.clear();
    }
    if (Component* c = o->Find("CameraShakeSource")) {
      CameraShakeSource& src = *static_cast<CameraShakeSource*>(c->data);
      int plays = src.pendingPlays + (first && src.playOnStart ? 1 : 0);
      src.pendingPlays = 0;
      const float k = src.scale * WorldShakeScale(glm::vec3(m.scene.WorldMatrix(id)[3]), camPos, src.innerRadius, src.outerRadius, src.falloff);
      CameraShakeDef d;
      for (; plays > 0; --plays)
        if (k > 0 && FindShake(m, src.shake, d)) shaker_.Start(d, k);
    }
  }
  shaker_.Update(dt);
}

int PlayMode::KeepPending(EditorModel& m) {
  if (pending_.empty()) return 0;
  m.bus.BeginGroup(std::format("Keep {} value(s) from play mode", pending_.size()), "ui");
  int kept = 0;
  for (const Change& c : pending_) {
    std::string err;
    if (m.bus.Execute(c.cmd, &err)) ++kept;
    else LogWarn("play: could not keep {}: {}", c.label, err);
  }
  if (kept) m.bus.EndGroup();
  else { std::string err; m.bus.CancelGroup(&err); }
  LogInfo("play: kept {} value(s)", kept);
  pending_.clear();
  return kept;
}
}

std::string bdg::PlayMode::BehaviourVars(const std::string& object) {
  return std::format(R"({{"csharp":{},"lua":{},"graph":{}}})", scripts_.Active() ? scripts_.FieldsOf(object) : std::string("{}"), lua_.Active() ? lua_.AllFields(object) : std::string("{}"),
                     graphs_.Active() ? graphs_.VarsJson(object) : std::string("{}"));
}
