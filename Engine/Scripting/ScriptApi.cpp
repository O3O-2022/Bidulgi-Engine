#include "Tasks/GameTasks.h"
#include "Scripting/ScriptApi.h"
#include "GameUI/OnGui.h"
#include "AI/BtWorld.h"
#include "AI/NavComponents.h"
#include "AI/SenseWorld.h"
#include "AI/AiComponents.h"
#include "AI/NavWorld.h"
#include "Spline/SplineCurve.h"
#include "GameUI/UIRuntime.h"
#include "Debug/DebugDraw.h"
#include "Input/InputActions.h"
#include "Scripting/GameSettings.h"
#include "Core/Utf8Path.h"
#include "Input/InputActions.h"
#include "Core/Log.h"
#include "Core/Reflection.h"
#include "Scripting/DataTable.h"
#include "Audio/Audio.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Components.h"
#include "Project/ProjectSettings.h"
#include "Scripting/SaveGame.h"
#include "VFX/VfxWorld.h"
#include "Net/NetComponents.h"
#include "Net/NetWorld.h"
#include "Terrain/TerrainComponents.h"
#include "Terrain/TerrainData.h"
#include <glm/gtc/quaternion.hpp>
#include <filesystem>
#include <yyjson.h>
#include <cstdlib>
#include <format>
#include <functional>
#include <memory>

namespace bdg {
namespace {
std::string Q(std::string_view s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((unsigned char)c < 0x20) o += std::format("\\u{:04x}", (unsigned)(unsigned char)c);
    else o += c;
  }
  return o + "\"";
}
std::string Ok(std::string_view valueJson = "null") { return std::format(R"({{"ok":true,"value":{}}})", valueJson); }
std::string Fail(std::string_view why) { return std::format(R"({{"ok":false,"error":{}}})", Q(why)); }

std::string Json(yyjson_val* v) {
  if (!v) return "null";
  size_t len = 0;
  char* s = yyjson_val_write(v, 0, &len);
  std::string r = s ? std::string(s, len) : "null";
  std::free(s);
  return r;
}
std::string Str(yyjson_val* obj, const char* key) {
  const char* s = yyjson_get_str(yyjson_obj_get(obj, key));
  return s ? s : "";
}

const SceneObject* FindByName(const Scene& scene, std::string_view name) {
  std::function<const SceneObject*(const std::vector<std::string>&)> walk = [&](const std::vector<std::string>& ids) -> const SceneObject* {
    for (const std::string& id : ids)
      if (const SceneObject* o = scene.Find(id)) {
        if (o->name == name) return o;
        if (const SceneObject* c = walk(o->children)) return c;
      }
    return nullptr;
  };
  return walk(scene.Roots());
}

// Ids of an object's children (deep: the whole subtree), in hierarchy order.
void ChildIds(const Scene& scene, const SceneObject& o, bool deep, std::vector<std::string>& out) {
  for (const std::string& id : o.children)
    if (const SceneObject* c = scene.Find(id)) {
      out.push_back(id);
      if (deep) ChildIds(scene, *c, deep, out);
    }
}

std::string IdList(const std::vector<std::string>& ids) {
  std::string s = "[";
  for (size_t i = 0; i < ids.size(); ++i) s += (i ? "," : "") + Q(ids[i]);
  return s + "]";
}

// A snapshot (Scene::Snapshot) made into a new copy: every id replaced by a fresh one, parent ids followed.
void Renumber(Scene& scene, yyjson_mut_doc* d, yyjson_mut_val* o, const std::string& parent) {
  const std::string id = scene.NewId();
  yyjson_mut_obj_put(o, yyjson_mut_strcpy(d, "id"), yyjson_mut_strcpy(d, id.c_str()));
  yyjson_mut_obj_put(o, yyjson_mut_strcpy(d, "parent"), yyjson_mut_strcpy(d, parent.c_str()));
  yyjson_mut_obj_put(o, yyjson_mut_strcpy(d, "prefab"), yyjson_mut_false(d));
  yyjson_mut_val* kids = yyjson_mut_obj_get(o, "children");
  size_t i, n;
  yyjson_mut_val* c;
  yyjson_mut_arr_foreach(kids, i, n, c) Renumber(scene, d, c, id);
}

// Sets Transform.<field> of a snapshot object to a JSON array value (adds a Transform when it has none).
void PutTransform(yyjson_mut_doc* d, yyjson_mut_val* o, const char* field, yyjson_val* value) {
  yyjson_mut_val* comps = yyjson_mut_obj_get(o, "components");
  size_t i, n;
  yyjson_mut_val* c;
  yyjson_mut_val* t = nullptr;
  yyjson_mut_arr_foreach(comps, i, n, c) {
    const char* type = yyjson_mut_get_str(yyjson_mut_obj_get(c, "type"));
    if (type && std::string_view(type) == "Transform") t = c;
  }
  if (!t) {
    t = yyjson_mut_obj(d);
    yyjson_mut_obj_add_str(d, t, "type", "Transform");
    yyjson_mut_obj_add_val(d, t, "value", yyjson_mut_obj(d));
    yyjson_mut_arr_insert(comps, t, 0);
  }
  yyjson_mut_val* v = yyjson_mut_obj_get(t, "value");
  if (!yyjson_mut_is_obj(v)) {
    v = yyjson_mut_obj(d);
    yyjson_mut_obj_put(t, yyjson_mut_strcpy(d, "value"), v);
  }
  yyjson_mut_obj_put(v, yyjson_mut_strcpy(d, field), yyjson_val_mut_copy(d, value));
}
} // namespace

namespace { bool g_quit = false; }
void RequestGameQuit() { g_quit = true; }
bool ConsumeGameQuit() {
  const bool q = g_quit;
  g_quit = false;
  return q;
}

std::string HandleScriptRequest(Scene& scene, CommandBus& bus, std::string_view requestJson) {
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(requestJson.data(), requestJson.size(), 0), yyjson_doc_free);
  yyjson_val* r = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  if (!yyjson_is_obj(r)) return Fail("the request is not a JSON object");
  const std::string op = Str(r, "op"), target = Str(r, "target");
  if (!CheckGameThread("the script API (Game, Transform, Find, Spawn ...)")) // 4-6c: from Task.Run / a worker
    return Fail("game-thread-only API '" + op + "' called from a worker thread: use the result of RunOnWorker on the game thread");
  if (op == "gui.take") return Ok(OnGui::Instance().Take(Str(r, "owner"))); // GUI-5: OnGUI's news, then its list
  if (op == "gui.submit") {
    OnGui::Instance().Submit(Str(r, "owner"), yyjson_obj_get(r, "cmds"));
    return Ok();
  }
  if (op == "events.emit") { // 4-6b: one event list for every language (WaitForEvent)
    GameTasks::Get().Emit(Str(r, "name"));
    return Ok();
  }
  if (op == "events.count") return Ok(std::to_string(GameTasks::Get().EventCount(Str(r, "name"))));
  auto run = [&](const char* name, std::string args) {
    Command c;
    c.name = name;
    c.target = target;
    c.args = std::move(args);
    c.source = "script";
    std::string err;
    return bus.Execute(c, &err) ? std::string() : (err.empty() ? std::string("command failed") : err);
  };

  if (op == "log") {
    const std::string level = Str(r, "level"), text = Str(r, "text");
    if (level == "error") LogError("{}", text);
    else if (level == "warn") LogWarn("{}", text);
    else LogInfo("{}", text);
    return Ok();
  }
  if (op == "find") {
    const std::string name = Str(r, "name");
    if (const SceneObject* o = scene.Find(name)) return Ok(Q(o->id));
    const SceneObject* o = FindByName(scene, name);
    return Ok(o ? Q(o->id) : "null");
  }
  if (op == "input") return Ok(InputSystem::Instance().StateJson(Str(r, "action"))); // 6-4: an action's state (null = unknown)
  if (op == "inputcontext") {
    const bool on = yyjson_get_bool(yyjson_obj_get(r, "on"));
    return InputSystem::Instance().EnableContext(Str(r, "name"), on) ? Ok() : Fail("no input context \"" + Str(r, "name") + "\"");
  }
  if (op.rfind("audio.", 0) == 0) { // the easy API's Audio (6-3): not undoable, not logged (game state)
    AudioSystem& audio = AudioSystem::Instance();
    if (!audio.Running()) return Fail("audio is not running (it starts with Play)");
    auto num = [&](const char* key, double def) {
      yyjson_val* v = yyjson_obj_get(r, key);
      return yyjson_is_num(v) ? yyjson_get_num(v) : def;
    };
    if (op == "audio.play") {
      AudioPlay p;
      p.clip = Str(r, "clip");
      if (const std::string g = Str(r, "group"); !g.empty()) p.group = g;
      p.volume = (float)num("volume", 1);
      p.pitch = (float)num("pitch", 1);
      p.loop = yyjson_get_bool(yyjson_obj_get(r, "loop"));
      if (yyjson_val* at = yyjson_obj_get(r, "at"); yyjson_is_arr(at) && yyjson_arr_size(at) == 3) {
        p.spatial = true;
        p.position = {(float)yyjson_get_num(yyjson_arr_get(at, 0)), (float)yyjson_get_num(yyjson_arr_get(at, 1)), (float)yyjson_get_num(yyjson_arr_get(at, 2))};
        p.minDistance = (float)num("minDistance", 1);
        p.maxDistance = (float)num("maxDistance", 50);
      }
      std::string err;
      const uint32_t id = audio.Play(p, &err);
      return id ? Ok(std::to_string(id)) : Fail(err);
    }
    const uint32_t id = (uint32_t)num("id", 0);
    if (op == "audio.stop") { audio.Stop(id); return Ok(); }
    if (op == "audio.playing") return Ok(audio.IsPlaying(id) ? "true" : "false");
    if (op == "audio.stopall") { audio.StopAll(); return Ok(); }
    if (op == "audio.volume") {
      const std::string group = Str(r, "group");
      if (yyjson_is_num(yyjson_obj_get(r, "volume")) && !audio.SetGroupVolume(group, (float)num("volume", 1)))
        return Fail(std::format("no mixer group \"{}\" (groups: Master, Music, Effects, Voice, UI, Ambient, ...)", group));
      const float v = audio.GroupVolume(group);
      return v < 0 ? Fail(std::format("no mixer group \"{}\"", group)) : Ok(std::format("{}", v));
    }
    return Fail(std::format("unknown op \"{}\"", op));
  }
  auto vec3 = [&](const char* key, glm::vec3& out) {
    yyjson_val* v = yyjson_obj_get(r, key);
    if (!yyjson_is_arr(v) || yyjson_arr_size(v) != 3) return false;
    out = {(float)yyjson_get_num(yyjson_arr_get(v, 0)), (float)yyjson_get_num(yyjson_arr_get(v, 1)), (float)yyjson_get_num(yyjson_arr_get(v, 2))};
    return true;
  };
  auto number = [&](const char* key, double def) {
    yyjson_val* v = yyjson_obj_get(r, key);
    return yyjson_is_num(v) ? yyjson_get_num(v) : def;
  };
  if (op.rfind("save.", 0) == 0) { // player saves (6-5b): the script holds the values, the engine the files
    ProjectSettings game;
    std::error_code ec;
    const std::filesystem::path settings = std::filesystem::current_path(ec) / "ProjectSettings" / "Project.json";
    if (std::filesystem::exists(settings, ec)) {
      const std::u8string u = settings.generic_u8string();
      LoadProjectSettings(std::string(u.begin(), u.end()), game);
    }
    const std::string folder = GameSaveFolder(game), slot = Str(r, "slot");
    if (op == "save.folder") return Ok(Q(folder));
    if (op == "save.list") return Ok(IdList(ListSaveSlots(folder)));
    if (op == "save.delete") return Ok(DeleteSaveSlot(folder, slot) ? "true" : "false");
    if (op == "save.info") { // when a slot was written ("saved" time, ISO 8601), "" = no such slot
      std::string text;
      if (!ReadTextU8(SaveSlotPath(folder, slot), text)) return Ok(Q(""));
      yyjson_doc* d = yyjson_read(text.data(), text.size(), 0);
      const char* saved = d ? yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "saved")) : nullptr;
      const std::string when = saved ? saved : "";
      if (d) yyjson_doc_free(d);
      return Ok(Q(when));
    }
    if (op == "save.read") {
      std::string data, err;
      if (ReadSaveSlot(folder, slot, data, &err)) return Ok(data);
      return err.empty() ? Ok("null") : Fail(err);
    }
    if (op == "save.write") {
      yyjson_val* data = yyjson_obj_get(r, "data");
      if (!yyjson_is_obj(data)) return Fail("save.write: data must be an object");
      std::string err;
      if (!WriteSaveSlot(folder, slot, Json(data), game, &err)) return Fail(err);
      return Ok(Q(SaveSlotPath(folder, slot)));
    }
    return Fail(std::format("unknown op \"{}\"", op));
  }
  if (op == "overlap") { // 6-5b: Physics.OverlapSphere through the running world
    const PhysicsWorld* world = PhysicsWorld::Current();
    if (!world) return Fail("physics is not running (it starts with Play)");
    glm::vec3 center;
    if (!vec3("center", center)) return Fail("overlap: center is [x, y, z]");
    std::vector<std::string> ids;
    for (const std::string& id : world->OverlapSphere(center, (float)number("radius", 1), yyjson_get_bool(yyjson_obj_get(r, "triggers"))))
      if (scene.Find(id)) ids.push_back(id);
    return Ok(IdList(ids));
  }
  if (op.rfind("ai.", 0) == 0) { // AI-3: noises and what a perception knows
    SenseWorld* senses = SenseWorld::Current();
    if (!senses) return Fail("perception is not running (it starts with Play)");
    if (op == "ai.noise") {
      glm::vec3 at;
      if (!vec3("position", at)) return Fail("ai.noise: position is [x, y, z]");
      senses->Noise(at, (float)number("loudness", 1), Str(r, "source"));
      return Ok();
    }
    SceneObject* o = scene.Find(target);
    Component* c = o ? o->Find("AIPerception") : nullptr;
    if (!c) return Fail(op + ": the object has no AIPerception");
    if (op == "ai.target") return Ok(std::format(R"({{"value":{}}})", Q(static_cast<AIPerception*>(c->data)->target)));
    if (op == "ai.cansee") {
      bool visible = false;
      senses->Remembers(target, Str(r, "other"), visible);
      return Ok(std::format(R"({{"value":{}}})", visible ? "true" : "false"));
    }
    return Fail(std::format("unknown op \"{}\"", op));
  }
  if (op.rfind("bt.", 0) == 0) { // AI-2: the blackboard of an object's behavior tree, and the end of a script task
    BtWorld* trees = BtWorld::Current();
    if (!trees) return Fail("behavior trees are not running (they start with Play)");
    if (op == "bt.finish") {
      yyjson_val* s = yyjson_obj_get(r, "success");
      if (!trees->Finish(target, !s || (yyjson_is_bool(s) ? yyjson_get_bool(s) : yyjson_get_num(s) != 0)))
        return Fail("bt.finish: the object runs no behavior tree");
      return Ok();
    }
    const std::string key = Str(r, "key");
    if (op == "bt.set") {
      yyjson_val* v = yyjson_obj_get(r, "value");
      bt::Value value = bt::Value::Of(std::string());
      glm::vec3 at;
      if (yyjson_is_bool(v)) value = bt::Value::Of(yyjson_get_bool(v));
      else if (yyjson_is_num(v)) value = bt::Value::Of(yyjson_get_num(v));
      else if (yyjson_is_str(v)) value = bt::Value::Of(std::string(yyjson_get_str(v)));
      else if (vec3("value", at)) value = bt::Value::Of(at);
      return trees->Set(target, key, value) ? Ok() : Fail("bt.set: the object runs no behavior tree");
    }
    if (op == "bt.get") {
      bt::Value value;
      if (!trees->Get(target, key, value)) return Fail("bt.get: the object runs no behavior tree");
      using T = bt::Value::Type;
      const std::string text = value.type == T::Bool ? (value.number != 0 ? "true" : "false")
                               : value.type == T::Number ? std::format("{}", value.number)
                               : value.type == T::Text ? Q(value.text)
                               : value.type == T::Vec3 ? std::format("[{},{},{}]", value.vec.x, value.vec.y, value.vec.z) : std::string("null");
      return Ok(std::format(R"({{"value":{}}})", text));
    }
    return Fail(std::format("unknown op \"{}\"", op));
  }
  if (op.rfind("nav.", 0) == 0) { // AI-1: orders for a NavAgent, and questions to the baked mesh
    SceneObject* o = scene.Find(target);
    Component* c = o ? o->Find("NavAgent") : nullptr;
    NavAgent* agent = c ? static_cast<NavAgent*>(c->data) : nullptr;
    const bool order = op == "nav.moveto" || op == "nav.follow" || op == "nav.stop";
    if ((order || op == "nav.status" || op == "nav.remaining") && !agent) return Fail(op + ": the object has no NavAgent");
    if (op == "nav.moveto") {
      glm::vec3 to;
      if (!vec3("position", to)) return Fail("nav.moveto: position is [x, y, z]");
      agent->MoveTo({to.x, to.y, to.z});
      return Ok();
    }
    if (op == "nav.follow") {
      agent->Follow(Str(r, "other"));
      return Ok();
    }
    if (op == "nav.stop") {
      agent->Stop();
      return Ok();
    }
    static const char* names[] = {"Idle", "Moving", "Arrived", "Failed"};
    if (op == "nav.status") return Ok(std::format(R"({{"status":"{}"}})", names[int(agent->status)]));
    if (op == "nav.remaining") return Ok(std::format(R"({{"remaining":{}}})", agent->remaining));
    NavWorld* world = NavWorld::Current();
    if (!world) return Fail("navigation is not running (it starts with Play)");
    if (!world->Baked()) world->Bake(scene, nullptr);
    if (op == "nav.path") { // the way between two points: {"reachable":true,"length":12.5,"points":[[x,y,z],...]}
      glm::vec3 from, to;
      if (!vec3("from", from) || !vec3("to", to)) return Fail("nav.path: from and to are [x, y, z]");
      std::vector<glm::vec3> path;
      world->Mesh().Refresh();
      const bool ok = world->Mesh().FindPath(from, to, path);
      std::string points;
      float length = 0;
      for (size_t i = 0; i < path.size(); ++i) {
        points += std::format("{}[{},{},{}]", i ? "," : "", path[i].x, path[i].y, path[i].z);
        if (i) length += glm::distance(path[i - 1], path[i]);
      }
      return Ok(std::format(R"({{"reachable":{},"length":{},"points":[{}]}})", ok ? "true" : "false", length, points));
    }
    return Fail(std::format("unknown op \"{}\"", op));
  }
  if (op.rfind("net.", 0) == 0) { // multiplayer (round 7): state, RPCs, players, starting / leaving a session
    NetWorld* net = NetWorld::Game();
    if (op == "net.state") {
      const bool networked = net && net->Active();
      const std::string mode = net ? NetModeName(net->Mode()) : "Standalone";
      const bool server = !networked || net->IsServer(), client = networked && net->IsClient();
      bool owner = true, authority = server;
      const std::string t = Str(r, "target");
      if (!t.empty() && networked) owner = net->IsOwner(scene, t);
      return Ok(std::format(R"({{"mode":{},"server":{},"client":{},"local":{},"owner":{},"authority":{},"joined":{}}})", Q(mode), server ? "true" : "false",
                            client ? "true" : "false", net ? net->LocalId() : 0, owner ? "true" : "false", authority ? "true" : "false",
                            !networked || net->Joined() ? "true" : "false"));
    }
    if (op == "net.players") {
      std::string out = "[";
      if (net)
        for (const NetPlayer& p : net->Players()) out += std::format("{}{{\"id\":{},\"name\":{}}}", out.size() > 1 ? "," : "", p.id, Q(p.name));
      return Ok(out + "]");
    }
    if (op == "net.stats") {
      const net::PeerStats s = net && net->Active() ? net->Stats() : net::PeerStats{};
      return Ok(std::format(R"({{"ping":{},"loss":{},"send":{},"receive":{}}})", s.rttMs, s.lossPercent, s.sendKbps, s.recvKbps));
    }
    if (op == "net.rpc") {
      const std::string kind = Str(r, "kind");
      const RpcKind k = kind == "server" ? RpcKind::Server : kind == "client" ? RpcKind::Client : RpcKind::Multicast;
      if (!net) return Fail("net.rpc: the game is not running");
      net->CallRpc(scene, target, Str(r, "type"), Str(r, "method"), Json(yyjson_obj_get(r, "args")), k, !yyjson_is_bool(yyjson_obj_get(r, "reliable")) || yyjson_get_bool(yyjson_obj_get(r, "reliable")));
      return Ok();
    }
    if (op == "net.start" || op == "net.leave") {
      NetSettings s = net ? net->Settings() : NetSettings{};
      std::string err;
      if (op == "net.leave") s.mode = NetMode::Standalone;
      else {
        const std::string mode = Str(r, "mode");
        s.mode = mode == "listen" ? NetMode::ListenServer : mode == "server" ? NetMode::DedicatedServer : NetMode::Client;
        if (s.mode == NetMode::Client) s.address = Str(r, "address").empty() ? "127.0.0.1" : Str(r, "address");
        else s.address = "";
        s.port = (uint16_t)number("port", 7777);
        if (!Str(r, "name").empty()) s.playerName = Str(r, "name");
      }
      return NetWorld::RestartGame(s, &err) ? Ok() : Fail(err);
    }
    return Fail(std::format("unknown op \"{}\"", op));
  }
  if (op == "terrain.height") { // round 6: Terrain.HeightAt / NormalAt (world x, z): the first terrain that covers it
    const double x = number("x", 0), z = number("z", 0);
    std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
    while (!stack.empty()) {
      SceneObject* o = scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
      Component* c = o->Find("Terrain");
      if (!c) continue;
      const std::string& assetPath = static_cast<const Terrain*>(c->data)->asset;
      TerrainData* t = TerrainRegistry::Instance().Get(assetPath);
      if (!t) continue;
      const glm::vec3 origin(scene.WorldMatrix(o->id)[3]);
      const float lx = (float)x - origin.x, lz = (float)z - origin.z;
      if (!t->Contains(lx, lz)) continue;
      const glm::vec3 n = t->NormalAt(lx, lz);
      return Ok(std::format(R"({{"id":{},"height":{},"normal":[{},{},{}]}})", Q(o->id), origin.y + t->HeightAt(lx, lz), n.x, n.y, n.z));
    }
    return Ok("null");
  }
  if (op.rfind("vfx.", 0) == 0) { // particle effects (6-VFX P-1), while playing
    VfxWorld& vfx = VfxWorld::Instance();
    if (!vfx.Active()) return Fail("effects play while the game runs (Play)");
    if (op == "vfx.play") {
      glm::vec3 at(0), euler(0);
      vec3("at", at);
      vec3("rotation", euler);
      std::string err;
      const uint32_t id = vfx.Play(Str(r, "effect"), at, glm::quat(glm::radians(euler)), (uint32_t)number("seed", 0), &err);
      return id ? Ok(std::to_string(id)) : Fail(err);
    }
    if (op == "vfx.set") { // a system parameter of one instance ("effect": the id from vfx.play) or of an object's ParticleSystem
      const std::string name = Str(r, "name");
      glm::vec4 value(0, 0, 0, 1);
      yyjson_val* v = yyjson_obj_get(r, "value");
      if (yyjson_is_num(v)) value = glm::vec4((float)yyjson_get_num(v));
      else if (yyjson_is_arr(v) && yyjson_arr_size(v) >= 2 && yyjson_arr_size(v) <= 4)
        for (size_t c = 0; c < yyjson_arr_size(v); ++c) value[(int)c] = (float)yyjson_get_num(yyjson_arr_get(v, c));
      else return Fail("vfx.set: \"value\" is a number or 2 to 4 numbers");
      yyjson_val* what = yyjson_obj_get(r, "effect");
      if (yyjson_is_num(what))
        return vfx.SetParam((uint32_t)yyjson_get_num(what), name, value) ? Ok() : Fail(std::format("no playing effect with a parameter \"{}\"", name));
      const SceneObject* o = scene.Find(Str(r, "effect"));
      if (!o) return Fail(std::format("no object \"{}\"", Str(r, "effect")));
      if (!const_cast<SceneObject*>(o)->Find("ParticleSystem")) return Fail(std::format("\"{}\" has no ParticleSystem", o->name));
      return vfx.SetObjectParam(o->id, name, value) ? Ok() : Fail(std::format("the effect of \"{}\" has no parameter \"{}\"", o->name, name));
    }
    const uint32_t id = (uint32_t)number("id", 0);
    if (op == "vfx.stop") { vfx.Stop(id, yyjson_get_bool(yyjson_obj_get(r, "clear"))); return Ok(); }
    if (op == "vfx.playing") return Ok(vfx.Playing(id) ? "true" : "false");
    if (op == "vfx.alive") return Ok(std::to_string(yyjson_obj_get(r, "id") ? vfx.Alive(id) : vfx.Alive()));
    return Fail(std::format("unknown op \"{}\"", op));
  }
  if (op.rfind("settings.", 0) == 0 || op.rfind("rebind.", 0) == 0 || op == "game.quit" || op.rfind("subtitle.", 0) == 0) { // 1.0 game basics
    GameSettings& gs = GameSettings::Instance();
    InputSystem& in = InputSystem::Instance();
    auto list = [](const std::vector<std::string>& v) {
      std::string o = "[";
      for (size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + Q(v[i]);
      return o + "]";
    };
    if (op == "game.quit") { RequestGameQuit(); return Ok(); }
    if (op == "subtitle.show") { UIRuntime::ShowSubtitle(scene, Str(r, "text"), (float)yyjson_get_num(yyjson_obj_get(r, "seconds"))); return Ok(); }
    if (op == "subtitle.hide") { UIRuntime::HideSubtitle(scene); return Ok(); }
    if (op == "settings.get") {
      const std::string v = gs.GetJson(Str(r, "key"));
      return v.empty() ? Fail("unknown setting \"" + Str(r, "key") + "\"") : Ok(v);
    }
    if (op == "settings.set") {
      std::string err;
      return gs.SetJson(Str(r, "key"), Json(yyjson_obj_get(r, "value")), &err) ? Ok() : Fail(err);
    }
    if (op == "settings.apply") { gs.Apply(); return Ok(); }
    if (op == "settings.save") { std::string err; return gs.Save(&err) ? Ok("true") : Fail(err); }
    if (op == "settings.reset") { gs.Reset(); return Ok(); }
    if (op == "settings.keys") return Ok(list(gs.Keys()));
    if (op == "settings.supported") return Ok(gs.Supported(Str(r, "key")) ? "true" : "false");
    if (op == "settings.choices") return Ok(list(gs.Choices(Str(r, "key"))));
    if (op == "settings.resolutions") return Ok(list(GameSettings::Resolutions()));
    if (op == "rebind.keys") return Ok(list(gs.Bindings(Str(r, "action"))));
    if (op == "rebind.begin") { in.BeginCapture(); return Ok(); }
    if (op == "rebind.cancel") { in.CancelCapture(); return Ok(); }
    if (op == "rebind.state") return Ok(std::format(R"({{"waiting":{},"key":{}}})", in.Capturing() ? "true" : "false", Q(in.Captured())));
    if (op == "rebind.reset") { gs.ResetBindings(Str(r, "action")); return Ok(); }
    if (op == "rebind.conflicts") return Ok(list(gs.Conflicts(Str(r, "action"), Str(r, "key"))));
    if (op == "rebind.commit") { // the captured key becomes the action's key; the answer names the actions that had it
      const std::string action = Str(r, "action"), key = in.Captured();
      if (key.empty()) return Fail("no key was captured");
      const std::vector<std::string> conflicts = gs.Conflicts(action, key);
      std::string err;
      if (!gs.SetBindings(action, {key}, &err)) return Fail(err);
      return Ok(std::format(R"({{"key":{},"conflicts":{}}})", Q(key), list(conflicts)));
    }
    return Fail("unknown settings request " + op);
  }
  if (op.rfind("debug.", 0) == 0) { // 4-4b: Debug.DrawLine ... (a shape for `duration` seconds, 0 = this frame)
    DebugDraw& dd = DebugDraw::Instance();
    auto vec = [&](const char* key, glm::vec3 def) {
      yyjson_val* v = yyjson_obj_get(r, key);
      if (!yyjson_is_arr(v) || yyjson_arr_size(v) < 3) return def;
      return glm::vec3((float)yyjson_get_num(yyjson_arr_get(v, 0)), (float)yyjson_get_num(yyjson_arr_get(v, 1)), (float)yyjson_get_num(yyjson_arr_get(v, 2)));
    };
    auto num = [&](const char* key, float def) { yyjson_val* v = yyjson_obj_get(r, key); return yyjson_is_num(v) ? (float)yyjson_get_num(v) : def; };
    Color col{1, 0.85f, 0.2f, 1};
    if (yyjson_val* c = yyjson_obj_get(r, "color"); yyjson_is_arr(c) && yyjson_arr_size(c) >= 3) {
      col = {(float)yyjson_get_num(yyjson_arr_get(c, 0)), (float)yyjson_get_num(yyjson_arr_get(c, 1)), (float)yyjson_get_num(yyjson_arr_get(c, 2)),
             yyjson_arr_size(c) > 3 ? (float)yyjson_get_num(yyjson_arr_get(c, 3)) : 1.f};
    }
    const float duration = num("duration", 0);
    if (op == "debug.line") dd.Line(vec("from", {0, 0, 0}), vec("to", {0, 1, 0}), col, duration);
    else if (op == "debug.ray") dd.Ray(vec("origin", {0, 0, 0}), vec("dir", {0, 0, -1}), num("length", 10), col, duration);
    else if (op == "debug.arrow") dd.Arrow(vec("from", {0, 0, 0}), vec("to", {0, 1, 0}), col, duration);
    else if (op == "debug.box") dd.Box(vec("center", {0, 0, 0}), vec("size", {1, 1, 1}), col, duration);
    else if (op == "debug.sphere") dd.Sphere(vec("center", {0, 0, 0}), num("radius", 0.5f), col, duration);
    else if (op == "debug.capsule") dd.Capsule(vec("from", {0, 0, 0}), vec("to", {0, 1, 0}), num("radius", 0.3f), col, duration);
    else if (op == "debug.text") dd.Text(vec("at", {0, 0, 0}), Str(r, "text"), col, duration);
    else return Fail("unknown debug request " + op);
    return Ok();
  }
  if (op == "ui.open" || op == "ui.close" || op == "ui.isopen") { // 7-3: UI screens (.ui assets) by name
    const std::string name = Str(r, "name");
    if (op == "ui.isopen") return Ok(UIRuntime::IsOpen(scene, name) ? "true" : "false");
    if (op == "ui.close") return Ok(UIRuntime::Close(scene, bus, name) ? "true" : "false");
    std::string err;
    const std::string id = UIRuntime::Open(scene, bus, name, &err);
    return id.empty() ? Fail(err) : Ok(Q(id));
  }
  if (op == "table") { // a data table, whole (the script caches it until play stops)
    DataTable t;
    std::string err;
    std::vector<std::string> problems;
    if (!LoadDataTable(Str(r, "name"), t, &err, &problems)) return Fail(err);
    for (const std::string& p : problems) LogWarn("data table: {}", p);
    return Ok(DataTableJson(t));
  }
  if (op == "raycast") { // 7-1b / 6-5b: Physics.Raycast(origin, direction, maxDistance, triggers, ignore) through the running world
    auto vec = [&](const char* key) {
      yyjson_val* a = yyjson_obj_get(r, key);
      glm::vec3 v(0.f);
      for (size_t i = 0; i < 3 && yyjson_is_arr(a) && i < yyjson_arr_size(a); ++i) v[(int)i] = (float)yyjson_get_num(yyjson_arr_get(a, i));
      return v;
    };
    std::vector<std::string> ignore;
    size_t i, n;
    yyjson_val* v;
    yyjson_arr_foreach(yyjson_obj_get(r, "ignore"), i, n, v)
      if (const char* s = yyjson_get_str(v)) ignore.push_back(s);
    const double maxDist = yyjson_is_num(yyjson_obj_get(r, "max")) ? yyjson_get_num(yyjson_obj_get(r, "max")) : 1000.0;
    const PhysicsWorld* world = PhysicsWorld::Current();
    PhysicsWorld::RayResult hit;
    const bool triggers = yyjson_get_bool(yyjson_obj_get(r, "triggers")); // 6-5b
    if (!world || !world->Raycast(vec("origin"), vec("dir"), (float)maxDist, hit, ignore, triggers) || !scene.Find(hit.object)) return Ok("null");
    return Ok(std::format(R"({{"id":{},"point":[{},{},{}],"normal":[{},{},{}],"distance":{}}})", Q(hit.object), hit.point.x, hit.point.y, hit.point.z,
                          hit.normal.x, hit.normal.y, hit.normal.z, hit.distance));
  }
  if (op == "findall") { // by name ("" = all), hierarchy order, with world positions (FindAll / FindNearest)
    const std::string name = Str(r, "name");
    std::string out = "[";
    std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
    while (!stack.empty()) {
      const SceneObject* o = scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
      if (!name.empty() && o->name != name) continue;
      const Vec3 p = scene.WorldPosition(o->id);
      out += std::format("{}{{\"id\":{},\"name\":{},\"pos\":[{},{},{}]}}", out.size() > 1 ? "," : "", Q(o->id), Q(o->name), p.x, p.y, p.z);
    }
    return Ok(out + "]");
  }
  if (op == "spawn") { // a copy of `source` (with its children) or a new empty object, as one "add" command
    const std::string source = Str(r, "source"), parent = Str(r, "parent"), name = Str(r, "name");
    if (!parent.empty() && !scene.Find(parent)) return Fail(std::format("spawn: no parent object \"{}\"", parent));
    if (source.empty() && (name.ends_with(".prefab") || name.starts_with("guid:"))) { // Spawn("Prefabs/Enemy.prefab"): an instance (6-1)
      const std::string id = scene.NewId();
      Command c;
      c.name = "addprefab";
      c.args = std::format(R"({{"prefab":{},"id":{},"parent":{}}})", Q(name), Q(id), Q(parent));
      c.source = "script";
      std::string err;
      if (!bus.Execute(c, &err)) return Fail("spawn: " + err);
      for (const char* f : {"position", "rotation", "scale"})
        if (yyjson_val* v = yyjson_obj_get(r, f); yyjson_is_arr(v)) {
          Command s;
          s.name = "set";
          s.target = id;
          s.source = "script";
          s.args = std::format(R"({{"path":"Transform.{}","value":{}}})", f, Json(v));
          bus.Execute(s, nullptr);
        }
      return Ok(Q(id));
    }
    std::string snap;
    if (!source.empty()) {
      if (!scene.Find(source)) return Fail(std::format("spawn: no object \"{}\" to copy", source));
      snap = scene.Snapshot(source);
    } else {
      snap = std::format(R"({{"id":"","name":{},"parent":"","index":-1,"prefab":false,"components":[{{"type":"Transform","value":{{}}}}],"children":[]}})",
                         Q(name.empty() ? "GameObject" : name));
    }
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> in(yyjson_read(snap.data(), snap.size(), 0), yyjson_doc_free);
    std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)> d(yyjson_doc_mut_copy(in.get(), nullptr), yyjson_mut_doc_free);
    yyjson_mut_val* root = d ? yyjson_mut_doc_get_root(d.get()) : nullptr;
    if (!root) return Fail("spawn: could not copy the object");
    Renumber(scene, d.get(), root, parent);
    yyjson_mut_obj_put(root, yyjson_mut_strcpy(d.get(), "index"), yyjson_mut_sint(d.get(), -1));
    if (!name.empty()) yyjson_mut_obj_put(root, yyjson_mut_strcpy(d.get(), "name"), yyjson_mut_strcpy(d.get(), name.c_str()));
    for (const char* f : {"position", "rotation", "scale"})
      if (yyjson_val* v = yyjson_obj_get(r, f); yyjson_is_arr(v)) PutTransform(d.get(), root, f, v);
    const std::string id = yyjson_mut_get_str(yyjson_mut_obj_get(root, "id"));
    char* text = yyjson_mut_val_write(root, 0, nullptr);
    const std::string json = text ? text : "";
    std::free(text);
    Command c;
    c.name = "add";
    c.args = "{\"snapshot\":" + json + "}";
    c.source = "script";
    std::string err;
    if (!bus.Execute(c, &err)) return Fail("spawn: " + (err.empty() ? std::string("could not create the object") : err));
    return Ok(Q(id));
  }
  if (op == "decal.spawn") { // GFX-14: Decal.Spawn(position, normal, size, material, lifetime): an object with a Decal laid on a surface (its +Z looks into it)
    auto vec = [&](const char* k, glm::vec3 def) {
      yyjson_val* v = yyjson_obj_get(r, k);
      if (yyjson_is_arr(v) && yyjson_arr_size(v) == 3) return glm::vec3((float)yyjson_get_num(yyjson_arr_get(v, 0)), (float)yyjson_get_num(yyjson_arr_get(v, 1)), (float)yyjson_get_num(yyjson_arr_get(v, 2)));
      if (yyjson_is_num(v)) return glm::vec3((float)yyjson_get_num(v));
      return def;
    };
    const glm::vec3 pos = vec("position", {0, 0, 0}), size = vec("size", {0.5f, 0.5f, 0.5f});
    glm::vec3 n = vec("normal", {0, 1, 0});
    n = glm::length(n) > 1e-4f ? glm::normalize(n) : glm::vec3(0, 1, 0);
    const glm::vec3 z = -n, up = std::fabs(z.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    const glm::vec3 bx = glm::normalize(glm::cross(up, z)), by = glm::cross(z, bx);
    const Vec3 e = space::QuatToEulerDegrees(glm::quat_cast(glm::mat3(bx, by, z)));
    yyjson_val* lt = yyjson_obj_get(r, "lifetime");
    const float lifetime = yyjson_is_num(lt) ? (float)yyjson_get_num(lt) : 0.f;
    const std::string snap = std::format(R"({{"id":"","name":"Decal","parent":"","index":-1,"prefab":false,"components":[{{"type":"Transform","value":{{"position":[{},{},{}],"rotation":[{},{},{}]}}}},{{"type":"Decal","value":{{"material":{},"size":[{},{},{}],"lifetime":{}}}}}],"children":[]}})",
                                         pos.x, pos.y, pos.z, e.x, e.y, e.z, Q(Str(r, "material")), size.x, size.y, size.z, lifetime);
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> in(yyjson_read(snap.data(), snap.size(), 0), yyjson_doc_free);
    std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)> d(yyjson_doc_mut_copy(in.get(), nullptr), yyjson_mut_doc_free);
    yyjson_mut_val* root = d ? yyjson_mut_doc_get_root(d.get()) : nullptr;
    if (!root) return Fail("decal.spawn: could not make the object");
    Renumber(scene, d.get(), root, "");
    yyjson_mut_obj_put(root, yyjson_mut_strcpy(d.get(), "index"), yyjson_mut_sint(d.get(), -1));
    const std::string id = yyjson_mut_get_str(yyjson_mut_obj_get(root, "id"));
    char* text = yyjson_mut_val_write(root, 0, nullptr);
    const std::string json = text ? text : "";
    std::free(text);
    Command c;
    c.name = "add";
    c.args = "{\"snapshot\":" + json + "}";
    c.source = "script";
    std::string err;
    if (!bus.Execute(c, &err)) return Fail("decal.spawn: " + (err.empty() ? std::string("could not create the object") : err));
    return Ok(Q(id));
  }
  if (op != "name" && op != "rename" && op != "children" && op != "destroy" && op != "has" && op != "get" && op != "set" && op != "call" &&
      op.rfind("ragdoll.", 0) != 0)
    return Fail(std::format("unknown op \"{}\"", op));
  SceneObject* o = scene.Find(target);
  if (!o) return Fail(std::format("no object \"{}\"", target));
  if (op == "name") return Ok(Q(o->name));
  if (op == "rename") {
    const std::string err = run("rename", std::format(R"({{"name":{}}})", Q(Str(r, "name"))));
    return err.empty() ? Ok() : Fail(err);
  }
  if (op == "children") {
    std::vector<std::string> ids;
    ChildIds(scene, *o, yyjson_get_bool(yyjson_obj_get(r, "deep")), ids);
    return Ok(IdList(ids));
  }
  if (op.rfind("ragdoll.", 0) == 0) { // 7-1b: Ragdoll.Enable / Disable / BlendTo / Hit (C#, Lua, graph)
    Component* c = o->Find("Ragdoll");
    if (!c) return Fail(std::format("\"{}\" has no Ragdoll component", o->name));
    Ragdoll& rag = *static_cast<Ragdoll*>(c->data);
    if (op == "ragdoll.enable") rag.Enable();
    else if (op == "ragdoll.disable") rag.Disable();
    else if (op == "ragdoll.blend") {
      yyjson_val* w = yyjson_obj_get(r, "weight");
      yyjson_val* sec = yyjson_obj_get(r, "seconds");
      rag.BlendTo(yyjson_is_num(w) ? (float)yyjson_get_num(w) : 1.f, yyjson_is_num(sec) ? (float)yyjson_get_num(sec) : rag.blendTime);
    } else if (op == "ragdoll.hit") {
      yyjson_val* v = yyjson_obj_get(r, "impulse");
      Vec3 imp;
      if (yyjson_arr_size(v) == 3) imp = {(float)yyjson_get_num(yyjson_arr_get(v, 0)), (float)yyjson_get_num(yyjson_arr_get(v, 1)), (float)yyjson_get_num(yyjson_arr_get(v, 2))};
      rag.Hit(Str(r, "bone"), imp);
    } else return Fail("unknown ragdoll request " + op);
    return Ok();
  }
  if (op == "destroy") { // answers the ids that went away, so the script ends their behaviours right away
    std::vector<std::string> ids{o->id};
    ChildIds(scene, *o, true, ids);
    const std::string err = run("del", "{}");
    return err.empty() ? Ok(IdList(ids)) : Fail(err);
  }
  if (op == "has") return Ok(o->Find(Str(r, "type")) ? "true" : "false");
  if (op == "get" || op == "set") {
    const std::string path = Str(r, "path");
    const size_t dot = path.find('.');
    Component* c = dot == std::string::npos ? nullptr : o->Find(std::string_view(path).substr(0, dot));
    if (!c) return Fail(std::format("\"{}\" has no component for \"{}\"", o->name, path));
    if (op == "get") {
      std::string v, err;
      if (!Registry::Get(c->data, *c->type, path.substr(dot + 1), v, &err)) return Fail(err);
      return Ok(v);
    }
    const std::string err = run("set", std::format(R"({{"path":{},"value":{}}})", Q(path), Json(yyjson_obj_get(r, "value"))));
    return err.empty() ? Ok() : Fail(err);
  }
  if (op == "call") {
    const std::string type = Str(r, "type"), function = Str(r, "function");
    Component* c = o->Find(type);
    if (!c) return Fail(std::format("\"{}\" has no component \"{}\"", o->name, type));
    const FunctionInfo* fn = c->type->FindFunction(function);
    if (!fn || !(fn->flags & (kCallable | kPure | kButton))) return Fail(std::format("{} has no callable function \"{}\"", type, function));
    yyjson_val* args = yyjson_obj_get(r, "args");
    std::vector<std::string> list;
    if (yyjson_is_arr(args)) {
      yyjson_arr_iter it = yyjson_arr_iter_with(args);
      for (yyjson_val* a = yyjson_arr_iter_next(&it); a; a = yyjson_arr_iter_next(&it)) list.push_back(Json(a));
    }
    if (list.size() != fn->params.size())
      return Fail(std::format("{}.{} takes {} argument(s), got {}", type, function, fn->params.size(), list.size()));
    if (fn->flags & kPure) { // a value: read only, no command
      std::string v, err;
      CallWorldScope world(scene.WorldMatrix(o->id)); // splines answer in world space (6-5c)
      if (!Registry::Call(c->data, *c->type, function, list, &v, &err)) return Fail(err);
      return Ok(v.empty() ? "null" : v);
    }
    std::string joined;
    for (const std::string& a : list) joined += (joined.empty() ? "" : ",") + a;
    const std::string err = run("call", std::format(R"({{"type":{},"function":{},"args":[{}]}})", Q(type), Q(function), joined));
    if (!err.empty()) return Fail(err);
    return Ok(bus.LastResult().empty() ? "null" : bus.LastResult());
  }
  return Fail("unreachable");
}

} // namespace bdg
