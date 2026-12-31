// Lua (Luau) scripts: sandbox, limits, Behaviour{}, hot reload, easy API (queue 5-3, 5-3b).
#include <fstream>
#include <filesystem>
#include "VFX/VfxWorld.h"
#include "Scene/Components.h"
#include "GameUI/GameUIComponents.h"
#include "Scene/SampleComponents.h"
#include "Scripting/LuaComponents.h"
#include "Scripting/LuaRunner.h"
#include "Spline/SplineComponents.h"
#include "bdg_test.h"
#include <chrono>

using namespace bdg;

namespace {
struct LuaFixture {
  Scene scene;
  CommandBus bus{scene};
  LuaRunner lua;
  std::map<std::string, std::string> files;
  LuaFixture() {
    lua.load = [this](const std::string& p) {
      auto it = files.find(p);
      return it == files.end() ? std::string() : it->second;
    };
    scene.Create("hero", "Hero", "");
    scene.AddComponent("hero", Transform::StaticType());
    scene.AddComponent("hero", Health::StaticType());
  }
  void Attach(const std::string& script, const std::string& object = "hero") {
    static_cast<LuaBehaviour*>(scene.AddComponent(object, LuaBehaviour::StaticType()))->script = script;
  }
  Vec3 Pos(const std::string& object = "hero") { return static_cast<Transform*>(scene.Find(object)->Find("Transform")->data)->position; }
  Health& Hp(const std::string& object = "hero") { return *static_cast<Health*>(scene.Find(object)->Find("Health")->data); }
};
std::string RunOk(LuaRunner& r, const std::string& src) {
  std::string out, err;
  if (!r.Run("test.lua", src, &out, &err)) return "ERROR: " + err;
  return out;
}
} // namespace

TEST_CASE("lua sandbox: no files, processes, debug, require, loadstring, environments; standard tables are read-only (5-3)") {
  LuaRunner r;
  CHECK(RunOk(r, "return tostring(io == nil and os == nil and debug == nil and require == nil and loadstring == nil and getfenv == nil and setfenv == nil and dofile == nil and loadfile == nil)") == "true");
  CHECK(RunOk(r, "string.foo = 1").rfind("ERROR", 0) == 0);                       // the libraries are read-only
  CHECK(RunOk(r, "math.floor = nil").rfind("ERROR", 0) == 0);
  CHECK(RunOk(r, "getmetatable('').__index.bar = 2").rfind("ERROR", 0) == 0);      // not even through the string metatable
  CHECK(RunOk(r, "local ok = pcall(function() return string.rep('x', 1e9) end) return tostring(ok)").find("ERROR") == std::string::npos); // fails or not: the editor lives
  RunOk(r, "leak = 5");
  CHECK(RunOk(r, "return tostring(leak)") == "nil"); // globals do not leak between scripts
  CHECK(RunOk(r, "return tostring(_G.__req ~= nil and _G.os == nil)") == "true");
  CHECK(RunOk(r, "return 1 + 1") == "2");
  // a compile error and a run error name the file and the line
  std::string out, err;
  CHECK(!r.Run("my/script.lua", "local x = 1\nerror('boom')", &out, &err) && err.find("my/script.lua:2:") != std::string::npos && err.find("boom") != std::string::npos);
  CHECK(!r.Run("my/script.lua", "local x = = 1", &out, &err) && err.find("my/script.lua:1:") != std::string::npos);
}

TEST_CASE("lua limits: an endless loop stops without killing the editor (5-3)") {
  LuaRunner r;
  r.callMs = 40;
  const auto t0 = std::chrono::steady_clock::now();
  std::string out, err;
  CHECK(!r.Run("loop.lua", "while true do end", &out, &err) && err.find("ran too long") != std::string::npos);
  CHECK(!r.Run("loop2.lua", "local function f() return f() end local n = 0 repeat n = n + 1 until false", &out, &err) && err.find("ran too long") != std::string::npos);
  const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  CHECK(s < 3.0);
  CHECK(RunOk(r, "return 2 * 21") == "42"); // the state still works
}

TEST_CASE("lua limits: memory is capped (5-3)") {
  std::string out, err;
  LuaRunner small;
  small.memoryBytes = 6u * 1024 * 1024; small.callMs = 20000; // the memory limit is what stops it, also in a slow AddressSanitizer build
  CHECK(!small.Run("mem.lua", "local t = {} for i = 1, 1e8 do t[i] = {i} end", &out, &err));
  CHECK(err.find("memory") != std::string::npos);
  CHECK(RunOk(small, "return 1") == "1"); // the state is usable again: its garbage was collected
}

TEST_CASE("lua Behaviour{}: lifecycle order, fields, Transform, Callable functions, spawn / destroy (5-3, 5-3b)") {
  LuaFixture f;
  f.files["hero.lua"] =
      "local Hero = Behaviour {\n"
      "  log = '', speed = 2, hits = 0,\n"
      "  Awake = function(self) self.log = self.log .. 'A' end,\n"
      "  OnEnable = function(self) self.log = self.log .. 'E' end,\n"
      "  Start = function(self) self.log = self.log .. 'S' end,\n"
      "  Update = function(self, dt)\n"
      "    self.log = self.log .. 'U'\n"
      "    self.transform.position = self.transform.position + Vector3(0, 1, 0) * self.speed * dt\n"
      "    if self.log == 'AESU' then\n"
      "      self.object:Get('Health'):Damage(30)\n"
      "      local c = Game.Spawn('Coin', Vector3(1, 2, 3))\n"
      "      self.coin = c.name\n"
      "      Game.Destroy(c)\n"
      "    end\n"
      "  end,\n"
      "  OnCollisionEnter = function(self, info) self.hits = self.hits + 1 self.other = info.other.name end,\n"
      "}\n"
      "return Hero\n";
  f.Attach("hero.lua");
  f.lua.Begin(f.scene, f.bus, nullptr);
  CHECK(f.lua.Instances() == 1 && f.lua.Field("hero", "log") == "\"AE\""); // Awake, OnEnable at once
  f.lua.Frame(f.scene, f.bus, 0.5);
  CHECK(f.lua.Field("hero", "log") == "\"AESU\""); // Start before the first Update
  CHECK(std::fabs(f.Pos().y - 1.0f) < 1e-4f);      // 1 up per second * speed 2 * 0.5 s
  CHECK(f.Hp().current == 70);                      // a BFUNCTION(Callable) through the command bus
  CHECK(f.lua.Field("hero", "coin") == "\"Coin\"" && f.scene.Roots().size() == 1); // spawned, then destroyed
  f.scene.Create("rock", "Rock", "");
  f.lua.SendEvent(f.scene, f.bus, "hero", "OnCollisionEnter", R"({"other":"rock","point":[0,0,0],"normal":[0,1,0]})");
  CHECK(f.lua.Field("hero", "hits") == "1" && f.lua.Field("hero", "other") == "\"Rock\"");
  CHECK(f.bus.UndoDepth() > 0);
  f.lua.End();
  CHECK(f.lua.Instances() == 0);
}

TEST_CASE("lua errors reach the log once, and one bad script does not stop another or the game (5-3)") {
  LuaFixture f;
  f.files["bad.lua"] = "return Behaviour { Update = function(self, dt) local x = nil; return x.y end }\n";
  f.files["spin.lua"] = "return Behaviour { Update = function(self, dt) while true do end end }\n";
  f.files["good.lua"] = "return Behaviour { n = 0, Update = function(self, dt) self.n = self.n + 1 end }\n";
  f.files["broken.lua"] = "return Behaviour { Update = function(self, dt) end\n"; // does not compile
  f.scene.Create("b", "B", "");
  f.scene.Create("s", "S", "");
  f.scene.Create("g", "G", "");
  f.scene.Create("x", "X", "");
  f.Attach("bad.lua", "b");
  f.Attach("spin.lua", "s");
  f.Attach("good.lua", "g");
  f.Attach("broken.lua", "x");
  f.Attach("missing.lua", "hero");
  f.lua.callMs = 30;
  f.lua.Begin(f.scene, f.bus, nullptr);
  for (int i = 0; i < 3; ++i) f.lua.Frame(f.scene, f.bus, 0.016);
  CHECK(f.lua.Field("g", "n") == "3");
  CHECK(f.lua.Errors() == 4); // bad (once, not three times), spin (once), broken, missing
}

TEST_CASE("lua hot reload keeps the instances' state, adds new fields, keeps the old code on a bad edit (5-3)") {
  LuaFixture f;
  f.files["c.lua"] = "return Behaviour { counter = 0, Update = function(self, dt) self.counter = self.counter + 1 end }\n";
  f.Attach("c.lua");
  f.lua.Begin(f.scene, f.bus, nullptr);
  for (int i = 0; i < 3; ++i) f.lua.Frame(f.scene, f.bus, 0.016);
  CHECK(f.lua.Field("hero", "counter") == "3");
  f.files["c.lua"] = "return Behaviour { counter = 0, extra = 7, Update = function(self, dt) self.counter = self.counter + 10 end,\n"
                     "  OnReload = function(self) self.reloaded = true end }\n";
  CHECK(f.lua.CheckReload() == 1 && f.lua.Reloads() == 1);
  CHECK(f.lua.Field("hero", "counter") == "3" && f.lua.Field("hero", "extra") == "7" && f.lua.Field("hero", "reloaded") == "true");
  f.lua.Frame(f.scene, f.bus, 0.016);
  CHECK(f.lua.Field("hero", "counter") == "13"); // the new code runs, the state is the old one's
  f.files["c.lua"] = "return Behaviour { Update = function(self, dt) self.counter = ( end }\n"; // a typo
  CHECK(f.lua.CheckReload() == 0);
  f.lua.Frame(f.scene, f.bus, 0.016);
  CHECK(f.lua.Field("hero", "counter") == "23" && f.lua.Errors() >= 1); // still the last good version
  CHECK(f.lua.CheckReload() == 0);                                      // the broken text is not tried every time
}

TEST_CASE("lua easy API: Game, Vector3, component fields, GameObject members (5-3b)") {
  LuaFixture f;
  CHECK(RunOk(f.lua, "return 1").find("ERROR") == std::string::npos);
  f.lua.Begin(f.scene, f.bus, nullptr);
  CHECK(RunOk(f.lua, "return tostring(Vector3(1, 2, 3) + Vector3(1, 1, 1) * 2)") == "(3, 4, 5)");
  CHECK(RunOk(f.lua, "return tostring(Vector3(3, 4, 0):Length())") == "5");
  CHECK(RunOk(f.lua, "local h = Game.Find('Hero') return h.name .. ':' .. tostring(h:Has('Health')) .. ':' .. tostring(h:Get('Health').maxHealth)") == "Hero:true:100");
  CHECK(RunOk(f.lua, "local h = Game.Find('Hero') h:Get('Health').current = 5 return tostring(h:Get('Health').current)") == "5");
  CHECK(f.Hp().current == 5);
  CHECK(RunOk(f.lua, "return tostring(Game.Find('Nobody'))") == "nil");
  CHECK(RunOk(f.lua, "return tostring(#Game.FindAll(''))") == "1");
  CHECK(RunOk(f.lua, "local h = Game.Find('Hero') h.name = 'Renamed' return h.name") == "Renamed");
  CHECK(RunOk(f.lua, "return tostring(pcall(function() return Game.Find('Renamed'):Get('Health'):NoSuchFunction() end))") == "false");
  CHECK(RunOk(f.lua, "return type(Audio.Play) .. type(Physics.Raycast) .. type(Input.Pressed) .. type(UI.Text) .. type(Game.After)") == "functionfunctionfunctionfunctionfunction");
  f.lua.End();
}

TEST_CASE("lua self:Get and self:GetInChildren find this object's and its children's components") {
  LuaFixture f;
  f.scene.Create("rig", "Rig", "");
  f.scene.AddComponent("rig", Transform::StaticType());
  f.scene.Create("part", "Part", "rig");
  f.scene.AddComponent("part", Transform::StaticType());
  f.scene.AddComponent("part", Health::StaticType());
  f.files["get.lua"] = R"(return Behaviour { Start = function(self)
    local none = self:Get("Health") == nil and self:GetInChildren("Light") == nil
    self:Get("Transform").position = Vector3(self:GetInChildren("Health").maxHealth, none and 1 or 0, 7)
  end })";
  f.Attach("get.lua", "rig");
  f.lua.Begin(f.scene, f.bus, nullptr);
  f.lua.Frame(f.scene, f.bus, 1 / 60.0);
  CHECK(f.Pos("rig").x == 100);
  CHECK(f.Pos("rig").y == 1);
  CHECK(f.Pos("rig").z == 7);
  f.lua.End();
}

TEST_CASE("lua calls the Graph operator nodes' math (5-3b)") {
  LuaRunner r;
  CHECK(RunOk(r, "return tostring(GraphOp('Op.>=', 3, 2)) .. tostring(GraphOp('Op.Clamp', 9, 0, 3)) .. tostring(GraphOp('Op.And', true, false))") == "130");
  CHECK(RunOk(r, "return tostring(pcall(GraphOp, 'Op.Nope', 1))") == "false");
}

TEST_CASE("lua: Spline.Evaluate / ClosestPoint / Length in world space (6-5c)") {
  LuaFixture f;
  std::string err;
  static_cast<Transform*>(f.scene.Find("hero")->Find("Transform")->data)->position = {0, 1, 0};
  CHECK(f.scene.AddComponent("hero", Spline::StaticType(), R"({"points":[{"position":[0,0,0]},{"position":[10,0,0]}]})", &err));
  f.files["s.lua"] =
      "return Behaviour { Start = function(self)\n"
      "  local s = self.object:Get('Spline')\n"
      "  self.len = s:Length()\n"
      "  local p = s:Evaluate(0.5)\n"
      "  self.px = math.floor(p.x * 100 + 0.5) / 100\n"
      "  self.py = math.floor(p.y * 100 + 0.5) / 100\n"
      "  local q = s:ClosestPoint(Vector3(3, 9, 0))\n"
      "  self.qx = math.floor(q.x * 100 + 0.5) / 100\n"
      "end }\n";
  f.Attach("s.lua");
  f.lua.Begin(f.scene, f.bus, nullptr);
  f.lua.Frame(f.scene, f.bus, 0.016);
  CHECK(f.lua.Field("hero", "len") == "10");
  CHECK(f.lua.Field("hero", "px") == "5" && f.lua.Field("hero", "py") == "1"); // world: the object is 1 m up
  CHECK(f.lua.Field("hero", "qx") == "3");
  f.lua.End();
}

TEST_CASE("lua Vfx: Play returns an effect whose parameters Set changes; an object's ParticleSystem takes them too (6-VFX P-5)") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-lua-vfx";
  std::filesystem::create_directories(dir);
  std::ofstream(dir / "Glow.vfx", std::ios::binary) << "{\"vfx\":\"Glow\",\"params\":{\"rate\":5,\"tint\":[1,1,1]}}\n{\"emitter\":\"E\"}\n";
  LuaFixture f;
  f.files["v.lua"] = "return Behaviour { Start = function(self) Vfx.Play('Glow', Vector3.new(0, 1, 0)):Set('rate', 90):Set('tint', Vector3.new(0, 1, 0)) end }\n";
  f.Attach("v.lua");
  VfxWorld& vfx = VfxWorld::Instance();
  vfx.Begin({dir.string()});
  f.lua.Begin(f.scene, f.bus, nullptr);
  f.lua.Frame(f.scene, f.bus, 0.016);
  CHECK(f.lua.Errors() == 0);
  CHECK(vfx.All().size() == 1);
  if (vfx.All().size() == 1) {
    CHECK(VfxWorld::ParamValue(vfx.All()[0], 0).x == 90.f);
    CHECK(VfxWorld::ParamValue(vfx.All()[0], 1) == glm::vec4(0, 1, 0, 1));
  }
  vfx.End();
  std::filesystem::remove_all(dir);
}

TEST_CASE("lua UI.Button: clicked is true once per click, down follows the press, a function is never truthy by accident (queue Lua UI button)") {
  LuaFixture f;
  f.scene.Create("ok", "Ok", "");
  auto* el = static_cast<UIElement*>(f.scene.AddComponent("ok", UIElement::StaticType()));
  f.lua.Begin(f.scene, f.bus, nullptr);
  CHECK(RunOk(f.lua, "return tostring(UI.Button('Ok').clicked)") == "false");
  CHECK(RunOk(f.lua, "return type(UI.Button('Ok').clicked)") == "boolean");
  el->clicks = 1;
  CHECK(RunOk(f.lua, "return tostring(UI.Button('Ok').clicked)") == "true");
  CHECK(RunOk(f.lua, "return tostring(UI.Button('Ok').clicked)") == "false"); // taken
  el->clicks = 3;
  CHECK(RunOk(f.lua, "return tostring(UI.Button('Ok').clicked)") == "true");
  CHECK(RunOk(f.lua, "return tostring(UI.Button('Ok').down) .. tostring(UI.Button('Ok').held)") == "falsefalse");
  el->pressed = true;
  CHECK(RunOk(f.lua, "return tostring(UI.Button('Ok').down) .. tostring(UI.Button('Ok').held)") == "truetrue");
  CHECK(RunOk(f.lua, "UI.Button('Ok').interactable = false return tostring(UI.Button('Ok').interactable)") == "false");
  CHECK(!el->interactable);
  f.lua.End();
}
