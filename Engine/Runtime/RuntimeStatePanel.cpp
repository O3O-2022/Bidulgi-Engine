#include "Runtime/RuntimeStatePanel.h"
#include "Core/Log.h"
#include "Runtime/EditorModel.h"
#include "Runtime/PlayMode.h"
#include "Scene/Scene.h"
#include "UI/UI.h"
#include <chrono>
#include <format>
#include <yyjson.h>

namespace bdg {

namespace {
std::string Short(std::string s) {
  if (s.size() > 90) s = s.substr(0, 87) + "...";
  return s;
}
std::string Pretty(const std::string& json) { // "\"abc\"" -> abc
  if (json.size() >= 2 && json.front() == '"' && json.back() == '"') return json.substr(1, json.size() - 2);
  return json;
}
} // namespace

void RuntimeStatePanel::Install(Widget& dock) {
  auto& p = dock.Add(MakeBox(Axis::Column, 4));
  p.id = "runtimestate";
  p.padT = 6;
  auto& bar = p.Add(MakeBox(Axis::Row, 6));
  bar.height = Length::Px(30);
  bar.padL = 8;
  bar.padR = 8;
  bar.crossAlign = Align::Center;
  auto& cond = bar.Add(MakeField("rs.cond", "중단 조건", ""));
  cond.width = Length::Fill();
  cond.placeholder = "Hero.Health.current < 20";
  cond.tooltip = "값이 이 식을 만족하는 프레임에 게임을 멈춥니다. 물체이름.컴포넌트.필드 (g12.Health.current 도 됨), 비교·&&·||·산술";
  bar.Add(MakeButton("rs.apply", "걸기")).tooltip = "중단 조건을 겁니다";
  bar.Add(MakeButton("rs.clear", "해제")).tooltip = "중단 조건을 지웁니다";
  auto& status = p.Add(MakeLabel(""));
  status.id = "rs.status";
  status.variant = 1;
  status.padL = 10;
  auto& body = p.Add(MakeBox(Axis::Column, 1));
  body.id = "rs.body";
  panel_ = &p;
  body_ = &body;
}

void RuntimeStatePanel::Toggle(RuntimeDebug& dbg, const std::string& path) {
  const auto now = std::chrono::steady_clock::now();
  if (path == lastToggle_ && now - lastToggleAt_ < std::chrono::milliseconds(250)) return; // one click, not two (press and release)
  lastToggle_ = path;
  lastToggleAt_ = now;
  dbg.ToggleWatch(path);
}

bool RuntimeStatePanel::Shown() const { return panel_ && !panel_->hidden && panel_->w > 10; }

bool RuntimeStatePanel::ApplyCondition(PlayMode& play, const std::string& text) {
  std::string err;
  if (!play.Debug().SetCondition(text, &err)) {
    status_ = "식 오류: " + err;
    return false;
  }
  status_ = text.empty() ? "" : "걸림: " + text;
  return true;
}

void RuntimeStatePanel::Tick(UIContext& ui, EditorModel& model, PlayMode& play) {
  if (!Shown()) return;
  if (!ui.Find("rs.cond")) return;
  static bool bound = false; // the panel's widgets are made once per editor
  (void)bound;
  Widget* cond = ui.Find("rs.cond");
  if (cond && !cond->onCommit) {
    cond->onCommit = [this, &play](Widget& w) { ApplyCondition(play, w.text2); };
    if (Widget* b = ui.Find("rs.apply")) b->onClick = [this, &play, &ui](Widget&) {
      if (Widget* f = ui.Find("rs.cond")) ApplyCondition(play, f->text2);
    };
    if (Widget* b = ui.Find("rs.clear")) b->onClick = [this, &play, &ui](Widget&) {
      if (Widget* f = ui.Find("rs.cond")) { f->text2.clear(); f->cursor = f->anchor = 0; }
      ApplyCondition(play, "");
    };
  }
  // the signature of what would be shown: rebuild only when a value, the selection or the lists changed
  std::string sig = model.Selected() + "|" + play.Debug().Condition() + "|" + play.Debug().LastBreak() + "|" + status_ + (play.Playing() ? "|p" : "|e");
  Scene& scene = model.scene;
  for (const std::string& w : play.Debug().watches) {
    std::string j;
    sig += "|" + w + "=" + (RuntimeDebug::Read(scene, w, j) ? j : "?");
  }
  for (const ComponentState& c : RuntimeDebug::Components(scene, model.Selected()))
    for (const StateRow& r : c.rows) sig += "|" + r.json;
  if (play.Playing()) sig += play.BehaviourVars(model.Selected());
  if (sig == signature_) return;
  signature_ = std::move(sig);
  Rebuild(ui, model, play);
}

void RuntimeStatePanel::Rebuild(UIContext& ui, EditorModel& model, PlayMode& play) {
  if (!body_) return;
  Scene& scene = model.scene;
  RuntimeDebug& dbg = play.Debug();
  // what the body shows, in order; the widgets are only replaced when this list's shape changes (a value that moves every
  // frame must not replace the rows: a click needs the same widget under the mouse from press to release)
  struct Item {
    int kind = 0;  // 0 caption, 1 component header, 2 note, 3 row
    std::string id, text, value;
    bool pinned = false;
    std::function<void(Widget&)> click;
  };
  std::vector<Item> items;
  rows_.clear();
  auto caption = [&](const std::string& t) { items.push_back({0, "", t, "", false, {}}); };
  auto row = [&](const std::string& id, const std::string& name, const std::string& value, bool pinned, std::function<void(Widget&)> click) {
    items.push_back({3, id, name, Short(Pretty(value)), pinned, std::move(click)});
    rows_.emplace_back(name, Pretty(value));
  };
  std::string stat = status_;
  if (dbg.Armed() && stat.empty()) stat = "걸림: " + dbg.Condition();
  if (!dbg.LastBreak().empty()) stat += (stat.empty() ? "" : "   ") + std::string("마지막 중단: ") + dbg.LastBreak();
  if (!play.Playing()) stat += (stat.empty() ? "" : "   ") + std::string("(플레이 중에 값이 움직입니다; 동작 변수는 플레이에서만)");
  if (Widget* sw = ui.Find("rs.status")) sw->text = stat;
  caption("관찰 중 (" + std::to_string(dbg.watches.size()) + ")");
  if (dbg.watches.empty()) items.push_back({2, "", "아래 컴포넌트 값을 눌러 고정하면 여기서 봅니다", "", false, {}});
  for (const std::string& w : std::vector<std::string>(dbg.watches)) {
    std::string j;
    const bool ok = RuntimeDebug::Read(scene, w, j);
    row("rs.w." + w, w, ok ? j : "(없음)", true, [this, &dbg, w](Widget&) { Toggle(dbg, w); });
  }
  const std::string id = model.Selected();
  const SceneObject* o = id.empty() ? nullptr : scene.Find(id);
  caption(o ? std::format("컴포넌트 — {}", o->name) : std::string("컴포넌트 (물체를 고르세요)"));
  for (const ComponentState& c : RuntimeDebug::Components(scene, id)) {
    items.push_back({1, "", c.name, "", false, {}});
    for (const StateRow& r : c.rows) row("rs.c." + r.path, c.name + "." + r.name, r.json, dbg.Watching(r.path), [this, &dbg, p = r.path](Widget&) { Toggle(dbg, p); });
  }
  if (play.Playing() && o) { // the variables of the object's behaviours (C#, Lua, Graph)
    const std::string vars = play.BehaviourVars(id);
    yyjson_doc* d = yyjson_read(vars.data(), vars.size(), 0);
    yyjson_val* root = d ? yyjson_doc_get_root(d) : nullptr;
    for (const char* lang : {"csharp", "lua", "graph"}) {
      yyjson_val* v = root ? yyjson_obj_get(root, lang) : nullptr;
      if (!yyjson_is_obj(v) || yyjson_obj_size(v) == 0) continue;
      caption(std::string("동작 변수 — ") + (std::string(lang) == "csharp" ? "C#" : std::string(lang) == "lua" ? "Lua" : "Graph"));
      size_t i, n;
      yyjson_val *k, *val;
      yyjson_obj_foreach(v, i, n, k, val) {
        auto flat = [&](const std::string& name, yyjson_val* x) {
          char* w = yyjson_val_write(x, 0, nullptr);
          const std::string json = w ? w : "null";
          if (w) std::free(w);
          row(std::string("rs.v.") + lang + "." + name, name, json, false, [](Widget&) {});
        };
        if (std::string(lang) == "csharp" && yyjson_is_obj(val)) { // {"Type":{field:value}}
          size_t j, m;
          yyjson_val *fk, *fv;
          yyjson_obj_foreach(val, j, m, fk, fv) flat(std::string(yyjson_get_str(k)) + "." + yyjson_get_str(fk), fv);
        } else flat(yyjson_get_str(k), val);
      }
    }
    if (d) yyjson_doc_free(d);
  }
  std::string shape;
  for (const Item& it : items) shape += std::format("{}|{}|{}\n", it.kind, it.id, it.kind == 3 ? std::string() : it.text);
  if (shape == shape_ && body_->children.size() == items.size()) { // the same rows: only their values move
    for (size_t k = 0; k < items.size(); ++k) {
      Widget& w = *body_->children[k];
      if (items[k].kind == 3) {
        const std::string text = (items[k].pinned ? "★ " : "") + items[k].text;
        if (w.text != text) w.text = text;
        if (w.text2 != items[k].value) w.text2 = items[k].value;
        w.onClick = items[k].click;
      }
    }
    return;
  }
  shape_ = shape;
  body_->children.clear();
  for (Item& it : items) {
    switch (it.kind) {
      case 0: { auto& l = body_->Add(MakeLabel(it.text)); l.variant = 3; l.padL = 10; l.padT = 6; break; }
      case 1: { auto& l = body_->Add(MakeLabel(it.text)); l.variant = 2; l.padL = 10; break; }
      case 2: body_->Add(MakeLabel(it.text)).variant = 1; break;
      default: {
        auto& r = body_->Add(MakeListRow(it.id, (it.pinned ? "★ " : "") + it.text, it.value, 1));
        r.onClick = std::move(it.click);
      }
    }
  }
}

} // namespace bdg
