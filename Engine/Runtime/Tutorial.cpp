#include "Runtime/Tutorial.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Render2D/Batch2D.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "GameUI/GameUIComponents.h"
#include "Graph/GraphComponents.h"
#include "Scripting/LuaComponents.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <yyjson.h>
#include <cstring>
#include <fstream>

namespace bdg {
namespace fs = std::filesystem;
namespace {
fs::path FlagPath() {
#ifdef _WIN32
  if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) return fs::path(local) / "Bidulgi" / "TutorialDone";
#endif
  if (const char* home = std::getenv("HOME")) return fs::path(home) / ".bidulgi" / "TutorialDone";
  return {};
}
// Word wrap at spaces (Korean sentences have spaces between words).
std::vector<std::string> WrapWords(UIContext& ui, float size, const std::string& text, float maxW) {
  std::vector<std::string> lines;
  std::string line;
  size_t i = 0;
  while (i < text.size()) {
    const size_t sp = text.find(' ', i);
    const std::string word = text.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
    const std::string tryLine = line.empty() ? word : line + " " + word;
    if (!line.empty() && ui.Measure(size, tryLine) > maxW) {
      lines.push_back(line);
      line = word;
    } else line = tryLine;
    if (sp == std::string::npos) break;
    i = sp + 1;
  }
  if (!line.empty()) lines.push_back(line);
  return lines;
}
}

bool Tutorial::ShouldShow(bool automatedRun) {
  if (const char* env = std::getenv("BDG_TUTORIAL")) return std::string(env) != "0";
  if (automatedRun) return false;
  std::error_code ec;
  const fs::path flag = FlagPath();
  return !flag.empty() && !fs::exists(flag, ec);
}

void Tutorial::MarkShown() {
  if (std::getenv("BDG_TUTORIAL")) return; // forced on or off: the user's flag is left alone
  const fs::path flag = FlagPath();
  if (flag.empty()) return;
  std::error_code ec;
  fs::create_directories(flag.parent_path(), ec);
  std::ofstream(flag) << "1\n";
}

const std::vector<Tutorial::Step>& Tutorial::Steps() {
  static const std::vector<Step> steps = {
      {"바닥과 벽 놓기", "GameObject 메뉴에서 평면으로 바닥을, 큐브로 벽을 놓고 이름을 Floor와 Wall로 바꾸세요.", "menu.gameobject",
       "여기를 누르고 3D 도형에서 평면(바닥)과 큐브(벽)를 고르세요."},
      {"플레이어 놓기", "원기둥이나 큐브를 하나 놓고 이름을 Player로 바꾸세요. 게임의 주인공입니다.", "menu.gameobject",
       "여기를 누르고 3D 도형에서 하나 고른 뒤 이름을 Player로 바꾸세요."},
      {"플레이어를 움직이기", "Player를 고르고 컴포넌트 추가에서 Lua Behaviour나 Graph Behaviour를 넣으세요. 대신 해 줘를 누르면 WASD로 걷고 Space로 뛰는 스크립트를 만들어 붙입니다.",
       "insp.add", "Player를 고른 뒤 여기를 눌러 Lua Behaviour를 고르세요."},
      {"적 만들기", "큐브를 하나 더 놓고 이름을 Enemy로 바꾸세요.", "menu.gameobject", "여기를 누르고 큐브를 고른 뒤 이름을 Enemy로 바꾸세요."},
      {"점수 화면 만들기", "GameObject 메뉴의 UI에서 UI 캔버스와 UI 텍스트를 넣으세요. 텍스트에 점수가 나옵니다.", "menu.gameobject",
       "여기를 누르고 UI에서 UI 캔버스, 그다음 UI 텍스트를 고르세요."},
      {"exe로 내보내기", "빌드를 누르면 게임을 exe로 만듭니다. 결과는 Build Log 탭에 나옵니다.", "tool.build", "여기를 누르면 게임 exe를 만듭니다."},
  };
  return steps;
}

namespace {
std::string JsonQuote(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c == '\n') o += "\\n";
    else if (c == '\r') o += "\\r";
    else if (c == '\t') o += "\\t";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
bool Starts(const std::string& lowerName, std::initializer_list<const char*> words) {
  for (const char* w : words)
    if (lowerName.rfind(w, 0) == 0) return true;
  return false;
}
template <class T> const T* Get(const SceneObject& o, const char* type) {
  const Component* c = const_cast<SceneObject&>(o).Find(type);
  return c ? static_cast<const T*>(c->data) : nullptr;
}
bool Moves(const SceneObject& o) { // a script or a controller on it
  for (const Component& c : o.components) {
    if (!c.type) continue;
    const std::string& n = c.type->name;
    if (n == "LuaBehaviour" || n == "GraphBehaviour" || n.find("Controller") != std::string::npos || n.find("Move") != std::string::npos) return true;
  }
  return false;
}
// The new object's id: the "add" line the bus just logged.
std::string AddObject(CommandBus& bus, const std::string& name, const std::string& parent, std::string* error) {
  Command add;
  add.name = "add";
  add.args = parent.empty() ? std::format(R"({{"name":{}}})", JsonQuote(name)) : std::format(R"({{"name":{},"parent":{}}})", JsonQuote(name), JsonQuote(parent));
  const size_t before = bus.Log().size();
  if (!bus.Execute(add, error)) return {};
  std::string id;
  for (size_t i = before; i < bus.Log().size() && id.empty(); ++i)
    if (yyjson_doc* d = yyjson_read(bus.Log()[i].data(), bus.Log()[i].size(), 0)) {
      if (const char* t = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "target"))) id = t;
      yyjson_doc_free(d);
    }
  return id;
}
constexpr const char* kMoveScript = R"(-- PlayerMove (the guide's step 3): WASD / arrows / left stick walk, Space jumps.
local PlayerMove = Behaviour {
  speed = 5,
  jump = 6,
  gravity = 18,
  vy = 0,
  ground = 0,
  Start = function(self) self.ground = self.transform.position.y end,
  Update = function(self, dt)
    local move = Input.Value("Move") or { 0, 0, 0 }
    local p = self.transform.position
    if Input.Pressed("Jump") and p.y <= self.ground + 0.01 then self.vy = self.jump end
    self.vy = self.vy - self.gravity * dt
    local y = math.max(self.ground, p.y + self.vy * dt)
    if y <= self.ground then self.vy = 0 end
    self.transform.position = Vector3(p.x + move[1] * self.speed * dt, y, p.z + move[2] * self.speed * dt)
  end,
}
return PlayerMove
)";

// "guidefile" {file, text}: writes an Assets file (step 3's script); the inverse puts back what was there, or removes it.
bool ApplyGuideFile(Scene&, Command& cmd, Command& inv, std::string* error) {
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(cmd.args.data(), cmd.args.size(), 0), yyjson_doc_free);
  yyjson_val* a = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  const char* file = a ? yyjson_get_str(yyjson_obj_get(a, "file")) : nullptr;
  const char* text = a ? yyjson_get_str(yyjson_obj_get(a, "text")) : nullptr;
  const bool remove = a && yyjson_get_bool(yyjson_obj_get(a, "remove"));
  if (!file || (!text && !remove)) {
    if (error) *error = "guidefile: needs {\"file\", \"text\"} or {\"file\", \"remove\": true}";
    return false;
  }
  std::error_code ec;
  const fs::path path = PathU8(file);
  std::string old;
  const bool existed = fs::exists(path, ec) && ReadTextU8(file, old);
  if (remove) fs::remove(path, ec);
  else {
    fs::create_directories(path.parent_path(), ec);
    std::ofstream o(path, std::ios::binary | std::ios::trunc);
    o.write(text, (std::streamsize)std::strlen(text));
    if (!o) {
      if (error) *error = std::format("guidefile: cannot write {}", file);
      return false;
    }
  }
  inv.name = "guidefile";
  inv.target = cmd.target;
  inv.args = existed ? std::format(R"({{"file":{},"text":{}}})", JsonQuote(file), JsonQuote(old)) : std::format(R"({{"file":{},"remove":true}})", JsonQuote(file));
  return true;
}
void RegisterGuideFile() {
  static const bool once = [] {
    CommandBus::RegisterHandler("guidefile", ApplyGuideFile, [](const Scene&, const Command&) { return std::string("Write a guide file"); });
    return true;
  }();
  (void)once;
}
}

std::vector<bool> Tutorial::Done(const Scene& scene, bool built) {
  bool floor = false, wall = false, player = false, moves = false, enemy = false, canvas = false, text = false;
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  Scene& sc = const_cast<Scene&>(scene);
  while (!stack.empty()) {
    const SceneObject* o = sc.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    const std::string n = Lower(o->name);
    const MeshRenderer* mr = Get<MeshRenderer>(*o, "MeshRenderer");
    if (Starts(n, {"floor", "ground", "바닥"}) || (mr && Lower(mr->mesh) == "plane")) floor = true;
    if (Starts(n, {"wall", "벽"})) wall = true;
    if (Starts(n, {"player", "플레이어"})) {
      player = true;
      moves = moves || Moves(*o);
    }
    if (Starts(n, {"enemy", "적"})) enemy = true;
    if (Get<UICanvas>(*o, "UICanvas")) canvas = true;
    if (const UIElement* el = Get<UIElement>(*o, "UIElement"); el && el->kind == UIKind::Text) text = true;
    for (auto it = o->children.rbegin(); it != o->children.rend(); ++it) stack.push_back(*it);
  }
  return {floor && wall, player, player && moves, enemy, canvas && text, built};
}

bool Tutorial::DoStep(size_t index, const Scene& scene, CommandBus& bus, const std::string& assetsDir, std::string* note, std::string* error) {
  if (index >= Steps().size()) return false;
  if (index == 5) { // export: the editor's build (not a scene edit)
    if (!build) {
      if (error) *error = "빌드를 시작할 수 없습니다";
      return false;
    }
    build();
    if (note) *note = "빌드를 시작했습니다 (Build Log 탭)";
    return true;
  }
  const std::vector<bool> now = Done(scene, false);
  bool ok = true;
  std::string err, did;
  auto exec = [&](const char* name, const std::string& target, const std::string& args) {
    if (!ok) return;
    Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    ok = bus.Execute(c, &err);
  };
  auto add = [&](const std::string& name, const std::string& parent = {}) {
    if (!ok) return std::string();
    std::string id = AddObject(bus, name, parent, &err);
    ok = !id.empty();
    return id;
  };
  auto shape = [&](const std::string& name, const char* mesh, const char* pos, const char* scale, bool collider) {
    const std::string id = add(name);
    exec("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}"}}}})", mesh));
    exec("set", id, std::format(R"({{"path":"Transform.position","value":{}}})", pos));
    if (scale) exec("set", id, std::format(R"({{"path":"Transform.scale","value":{}}})", scale));
    if (collider) exec("addcomp", id, R"({"type":"Collider"})");
    return id;
  };
  // the player (also for step 3 when there is none yet)
  auto findPlayer = [&]() -> std::string {
    std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
    Scene& sc = const_cast<Scene&>(scene);
    while (!stack.empty()) {
      const SceneObject* o = sc.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (Starts(Lower(o->name), {"player", "플레이어"})) return o->id;
      stack.insert(stack.end(), o->children.begin(), o->children.end());
    }
    return {};
  };
  bus.BeginGroup(std::string("가이드: ") + Steps()[index].title, "ui");
  switch (index) {
  case 0: {
    bool floor = false;
    { // a floor already (the templates have Ground)?
      std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
      Scene& sc = const_cast<Scene&>(scene);
      while (!stack.empty() && !floor) {
        const SceneObject* o = sc.Find(stack.back());
        stack.pop_back();
        if (!o) continue;
        const MeshRenderer* mr = Get<MeshRenderer>(*o, "MeshRenderer");
        floor = Starts(Lower(o->name), {"floor", "ground", "바닥"}) || (mr && Lower(mr->mesh) == "plane");
        stack.insert(stack.end(), o->children.begin(), o->children.end());
      }
    }
    if (!floor) shape("Floor", "Plane", "[0,0,0]", "[2,1,2]", true), did = "바닥";
    if (!now[0]) shape("Wall", "Cube", "[0,1.5,8]", "[16,3,0.5]", true), did += did.empty() ? "벽" : "과 벽";
    did = did.empty() ? "바닥과 벽이 이미 있습니다" : did + "을 놓았습니다";
    break;
  }
  case 1:
    shape("Player", "Cylinder", "[0,1,0]", "[0.7,1,0.7]", false);
    exec("addcomp", findPlayer(), R"({"type":"Collider","value":{"shape":"Capsule","radius":0.35,"height":2}})");
    did = "Player를 놓았습니다";
    break;
  case 2: {
    std::string player = findPlayer();
    if (player.empty()) {
      player = shape("Player", "Cylinder", "[0,1,0]", "[0.7,1,0.7]", false);
      exec("addcomp", player, R"({"type":"Collider","value":{"shape":"Capsule","radius":0.35,"height":2}})");
    }
    RegisterGuideFile();
    const std::string file = PathToU8(PathU8(assetsDir) / "Scripts" / "PlayerMove.lua");
    std::error_code ec;
    if (!fs::exists(PathU8(file), ec)) exec("guidefile", "", std::format(R"({{"file":{},"text":{}}})", JsonQuote(file), JsonQuote(kMoveScript)));
    exec("addcomp", player, R"({"type":"LuaBehaviour","value":{"script":"Scripts/PlayerMove.lua"}})");
    did = "Player에 PlayerMove.lua를 붙였습니다 (WASD로 걷기, Space로 뛰기)";
    break;
  }
  case 3: {
    shape("Enemy", "Cube", "[3,0.5,3]", nullptr, true);
    did = "Enemy를 놓았습니다";
    break;
  }
  case 4: {
    const std::string canvas = add("HUD");
    exec("addcomp", canvas, R"({"type":"UICanvas"})");
    const std::string score = add("Score", canvas);
    exec("addcomp", score, R"({"type":"UIElement","value":{"kind":"Text","text":"점수 0","anchor":"TopLeft","position":[40,30],"size":[400,70],"fontSize":44,"align":"Left"}})");
    did = "점수 화면(HUD 캔버스와 Score 텍스트)을 넣었습니다";
    break;
  }
  default: break;
  }
  if (!ok) {
    std::string cancelErr;
    bus.CancelGroup(&cancelErr);
    if (error) *error = err;
    LogWarn("guide: step {} failed: {}", index + 1, err);
    return false;
  }
  bus.EndGroup();
  if (note) *note = did;
  LogInfo("guide: did step {} ({})", index + 1, did);
  return true;
}

void Tutorial::Start(const Signals& now) {
  active = true;
  skipped = false;
  pointing = -1;
  Update(now);
  LogInfo("guide: opened ({} of {} done)", doneCount, Steps().size());
}

void Tutorial::Update(const Signals& now) {
  if (!active || !now.scene) return;
  std::vector<bool> d = Done(*now.scene, now.built);
  if (d == done) return;
  for (size_t i = 0; i < d.size(); ++i)
    if (d[i] && (i >= done.size() || !done[i]) && !done.empty()) LogInfo("guide: step {} done ({})", i + 1, Steps()[i].title);
  done = std::move(d);
  doneCount = (size_t)std::count(done.begin(), done.end(), true);
  step = (size_t)(std::find(done.begin(), done.end(), false) - done.begin());
  if (pointing >= 0 && (size_t)pointing < done.size() && done[(size_t)pointing]) pointing = -1; // the bubble goes once its step is done
  finished = doneCount == done.size();
}

void Tutorial::Skip() {
  if (!active) return;
  active = false;
  skipped = true;
  pointing = -1;
  MarkShown();
  LogInfo("guide: closed at step {}", step + 1);
}

void Tutorial::Point(int index) { pointing = index; }

void Tutorial::HandleEvents(std::vector<InputEvent>& events) {
  if (pointing < 0) return;
  for (const InputEvent& ev : events)
    if (ev.type == InputEvent::Type::MouseDown) { pointing = -2; break; } // hidden after this frame's click is handled (-2: the panel's own toggle sees "off")
}

void Tutorial::Draw(UIContext& ui, float windowW, float windowH) {
  if (pointing == -2) pointing = -1;
  fits_ = true;
  if (!active || pointing < 0 || (size_t)pointing >= Steps().size()) return;
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const Step& s = Steps()[(size_t)pointing];
  Widget* target = ui.Find(s.target);
  if ((!target || target->hidden || target->w <= 0) && std::string(s.target).rfind("menu.", 0) == 0) target = ui.Find("menu.more"); // a narrow window: the menus are behind one button
  if (!target || target->hidden || target->w <= 0) return;
  // the thing to press: outlined (white, as the picture), the bubble below it, else above
  b.Rect(target->x - 3, target->y - 3, target->w + 6, target->h + 6, Color{0, 0, 0, 0}, 6, 2.f, t.C("fg"));
  const float body = t.FontSize("body", 13), pad = 12, bw = std::min(320.f, windowW - 16);
  const std::vector<std::string> lines = WrapWords(ui, body, s.bubble, bw - pad * 2);
  const float lineH = body * 1.45f, bh = pad * 2 + lines.size() * lineH;
  float bx = std::clamp(target->x, 8.f, std::max(8.f, windowW - bw - 8)), by = target->y + target->h + 10;
  if (by + bh > windowH - 8) by = target->y - 10 - bh;
  by = std::clamp(by, 8.f, std::max(8.f, windowH - bh - 8));
  fits_ = bx >= 0 && by >= 0 && bx + bw <= windowW + 0.5f && by + bh <= windowH + 0.5f;
  b.Shadow(bx, by, bw, bh, Color{0, 0, 0, 0.45f}, 8, 16);
  b.Rect(bx, by, bw, bh, t.C("fg"), 8); // white bubble, dark text (the picture)
  float y = by + pad;
  for (const std::string& l : lines) {
    ui.Text(bx + pad, y, body, t.C("win"), l);
    y += lineH;
  }
}
}
