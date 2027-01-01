// GX-1b: the graph editor while the game plays (what ran, values on wires, breakpoints, why it stopped, which object
// is watched) and note boxes. The rest of the editor is GraphEditor.cpp; Docs/features/graph-debug.md says what it does.
#include "Core/Log.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphRunner.h"
#include "Graph/GraphTrace.h"
#include "Render3D/MaterialGraphDoc.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/GraphEditor.h"
#include "Runtime/NodeStyle.h"
#include "Runtime/GraphHistoryPanel.h"
#include "Scene/Scene.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>

namespace bdg {

namespace {
constexpr float kOpW = 124, kNodeW = 184, kHead = 26, kRow = 20; // the same as GraphEditor.cpp
constexpr float kNoteHead = 30, kNoteMinW = 140, kNoteMinH = 80;

Color A(Color c, float a) { return {c.r, c.g, c.b, a}; }
bool In(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
Color Hx(unsigned v, float a = 1) { return {((v >> 16) & 255) / 255.f, ((v >> 8) & 255) / 255.f, (v & 255) / 255.f, a}; }
std::string FileName(const std::string& p) {
  const size_t s = p.find_last_of("/\\");
  return s == std::string::npos ? p : p.substr(s + 1);
}
std::string ReflectType(const std::string& t) {
  if (t == "int" || t == "float" || t == "double" || t == "uint" || t == "number") return "number";
  if (t == "bool") return "bool";
  if (t == "vec2" || t == "vec3" || t == "vec4" || t == "quat" || t == "Vector3" || t == "Vector2" || t == "Color") return "vector";
  if (t == "string") return "text";
  if (t == "object") return "object";
  return "any";
}
std::string LiteralType(const std::string& text) { // what a new node's default text says about its pin
  if (text.empty()) return "any";
  if (text == "true" || text == "false") return "bool";
  if (text.front() == '\'' || text.front() == '"') return "text";
  if (text.rfind("vec", 0) == 0) return "vector";
  char* end = nullptr;
  std::strtod(text.c_str(), &end);
  return end && *end == 0 ? "number" : "any";
}
} // namespace

Color GraphEditor::TypeColor(const std::string& type) { return nodestyle::TypeColor(type); }

std::string GraphEditor::PinType(const GraphNode& n, const std::string& pin, bool input) const {
  const std::string& op = n.op;
  if (op.rfind("Bt.", 0) == 0) return "any"; // behavior tree values
  if (IsMaterialOp(op)) { // material graph: numbers, vectors (colours, uv), textures (a parameter's name)
    if (op == "Mat.Particle") return pin == "Size" ? "number" : "vector";
    if (op == "Mat.Output") return pin == "BaseColor" || pin == "Emissive" || pin == "Normal" || pin == "SubsurfaceColor" || pin == "SheenColor" ? "vector" : "number";
    const MatNodeSpec* ms = FindMaterialNode(op.substr(4));
    if (!ms) return "any";
    if (input) {
      for (const MatNodeSpec::In& i : ms->in)
        if (i.pin == pin) return i.type == MatType::Float ? "number" : i.type == MatType::Texture ? "object" : "vector";
      return "any";
    }
    return ms->out == 'f' ? "number" : ms->out == 's' ? "any" : "vector";
  }
  if (op == "Branch") return input && pin == "cond" ? "bool" : "any";
  if (op == "For") return "number";
  if (op == "Log") return input ? "text" : "any";
  if (op == "Expr" || op == "Set") return "any";
  if (const GraphOpInfo* oi = FindGraphOp(op)) {
    const bool logic = op == "Op.And" || op == "Op.Or" || op == "Op.Not";
    if (input) return logic ? "bool" : "number";
    return oi->boolOut ? "bool" : "number";
  }
  if (const GraphApiInfo* api = FindGraphApi(op)) {
    if (input) {
      for (const auto& [p, def] : api->in)
        if (p == pin) return LiteralType(def);
      return "any";
    }
    if (api->result == "pressed" || api->result == "released" || api->result == "down") return "bool";
    if (api->result == "distance" || api->result == "count") return "number";
    return "any";
  }
  if (const GraphNodeDesc* d = FindGraphNode(lib_, op))
    for (const GraphPin& p : input ? d->inputs : d->outputs)
      if (p.name == pin) return ReflectType(p.type);
  return "any";
}

std::string GraphEditor::WireType(const std::string& dst, const std::string& dstPin) const {
  for (const Route& r : routes_)
    if (r.dst == dst && r.dstPin == dstPin) return r.type;
  return {};
}

void GraphEditor::NoteSize(const GraphNode& n, float& w, float& h) const {
  w = 320;
  h = 200;
  if (const GraphNodeIn* i = n.Input("w")) w = std::max(kNoteMinW, std::strtof(i->text.c_str(), nullptr));
  if (const GraphNodeIn* i = n.Input("h")) h = std::max(kNoteMinH, std::strtof(i->text.c_str(), nullptr));
}

void GraphEditor::CarryInside() {
  carried_.clear();
  const GraphDoc* d = Doc();
  if (!d) return;
  for (const std::string& id : selected_) {
    const GraphNode* note = d->graph->Find(id);
    if (!note || note->op != "Note") continue;
    float nw, nh;
    NoteSize(*note, nw, nh);
    for (const GraphNode& n : d->graph->nodes) {
      if (n.id == id || selected_.count(n.id) || !n.raw.empty() || n.fn != note->fn) continue;
      float w, h;
      if (n.op == "Note") NoteSize(n, w, h);
      else {
        const Spec& s = SpecOf(n);
        w = NodeWidth(s);
        h = NodeHeight(s, n);
      }
      if (n.x >= note->x && n.y >= note->y && n.x + w <= note->x + nw && n.y + h <= note->y + nh) carried_.insert(n.id);
    }
  }
}

bool GraphEditor::SameGraph(const std::string& ref) const {
  return !doc_.empty() && !ref.empty() && (ref == doc_ || FileName(ref) == FileName(doc_));
}

std::vector<std::pair<std::string, std::string>> GraphEditor::WatchTargets(EditorModel& model) const {
  std::vector<std::pair<std::string, std::string>> out;
  if (doc_.empty()) return out;
  std::vector<std::string> stack(model.scene.Roots().rbegin(), model.scene.Roots().rend());
  while (!stack.empty() && out.size() < 64) {
    SceneObject* o = model.scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    if (const Component* c = o->Find("GraphBehaviour"))
      if (SameGraph(static_cast<const GraphBehaviour*>(c->data)->graph)) out.emplace_back(o->id, o->name);
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
  }
  return out;
}

void GraphEditor::ToggleBreakpoint(const std::string& id) {
  const GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(id) : nullptr;
  if (!trace || !n || n->op == "Note" || IsGraphValueOp(n->op)) return; // a value node is not reached by a line
  if (!trace->breakpoints.erase(id)) trace->breakpoints.insert(id);
  LogInfo("graph: breakpoint {} {}", id, trace->breakpoints.count(id) ? "on" : "off");
}

std::string GraphEditor::AddNote(EditorModel& model, const std::string& title, float gx, float gy) {
  GraphDoc* d = Doc();
  if (!d) return {};
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (const std::string& id : selected_)
    if (const GraphNode* n = d->graph->Find(id)) {
      float w, h;
      if (n->op == "Note") NoteSize(*n, w, h);
      else {
        const Spec& s = SpecOf(*n);
        w = NodeWidth(s);
        h = NodeHeight(s, *n);
      }
      x0 = std::min(x0, n->x); y0 = std::min(y0, n->y); x1 = std::max(x1, n->x + w); y1 = std::max(y1, n->y + h);
    }
  GraphNode note;
  note.op = "Note";
  note.fn = fn_;
  note.id = NewId("note");
  note.hasPos = true;
  float w = 320, h = 200;
  if (x0 < x1) { // around the selection: room for the title above
    note.x = std::round(x0 - 24);
    note.y = std::round(y0 - kNoteHead - 16);
    w = std::round(x1 - x0 + 48);
    h = std::round(y1 - y0 + kNoteHead + 40);
  } else {
    note.x = std::round(gx);
    note.y = std::round(gy);
  }
  auto in = [&](const char* pin, const std::string& text) {
    GraphNodeIn i;
    i.pin = pin;
    i.text = text;
    note.in.push_back(std::move(i));
  };
  in("text", title);
  in("w", std::format("{}", w));
  in("h", std::format("{}", h));
  ApplyEdits(model, "note " + note.id, {{note.id, Graph::NodeLine(note)}});
  selected_ = {note.id};
  return note.id;
}

void GraphEditor::UpdateLive(EditorModel& model) {
  live_ = nullptr;
  held_ = false;
  stopped_.clear();
  if (++targetsAge_ > 30) { targets_ = WatchTargets(model); targetsAge_ = 0; } // a scene walk twice a second at most
  if (!trace || !model.playing || trace->object.empty()) return;
  SceneObject* o = model.scene.Find(trace->object);
  const Component* c = o ? o->Find("GraphBehaviour") : nullptr;
  if (!c || !SameGraph(static_cast<const GraphBehaviour*>(c->data)->graph)) return;
  live_ = history ? history->Shown(*trace) : trace->Last();
  if (runner && runner->Held() > 0 && Doc() && Doc()->graph->Find(trace->StoppedAt())) {
    held_ = true;
    stopped_ = trace->StoppedAt();
  }
}

void GraphEditor::DrawNotes(Batch2D& b, UIContext& ui, const Theme& t, float nfs) {
  for (const NoteL& n : notes_) {
    const bool sel = selected_.count(n.node->id) > 0;
    const float rad = std::max(3.f, 6.f * zoom), head = kNoteHead * zoom;
    b.Rect(n.x, n.y, n.w, n.h, A(t.C("fg"), 0.035f), rad, sel ? 2.f : 1.f, sel ? t.C("focus") : A(t.C("fg"), 0.16f));
    b.Rect(n.x + 1, n.y + head - 1, n.w - 2, 1, A(t.C("fg"), 0.08f));
    const GraphNodeIn* in = n.node->Input("text");
    const bool editing = edit_.active && edit_.node == n.node->id;
    const std::string text = editing ? edit_.text : in && !in->text.empty() ? in->text : std::string("메모");
    const float tfs = std::max(6.f, (nfs + 1));
    b.PushClip(n.x + 4, n.y, std::max(0.f, n.w - 8), head);
    const float tx = n.x + 10 * zoom, ty = n.y + (head - tfs) * 0.5f;
    ui.Text(tx, ty, tfs, editing ? t.C("fg") : t.C("fg-dim"), text);
    if (editing) b.Rect(tx + ui.Measure(tfs, text) + 1, ty - 1, 1, tfs + 2, t.C("focus"));
    b.PopClip();
    if (sel || In(mouseX_, mouseY_, n.x, n.y, n.w, n.h)) { // the resize corner
      const float g = 10 * zoom;
      for (int k = 1; k <= 2; ++k)
        b.Line(n.x + n.w - 3 - g * k * 0.45f, n.y + n.h - 3, n.x + n.w - 3, n.y + n.h - 3 - g * k * 0.45f, 1, t.C("fg-faint"));
    }
  }
}

void GraphEditor::DrawLive(Batch2D& b, UIContext& ui, const Theme& t, float nfs) {
  whyNote_.clear();
  // breakpoint dots (also when not playing: they are set before a run)
  if (trace)
    for (const NL& l : vis_) {
      const float r = std::max(4.f, 6.f * zoom);
      const bool on = trace->breakpoints.count(l.node->id) > 0;
      const bool hover = std::fabs(mouseX_ - l.x) <= r + 1 && std::fabs(mouseY_ - l.y) <= r + 1 && drag_ == Drag::None;
      if (on) b.Rect(l.x - r, l.y - r, r * 2, r * 2, Hx(0xE5484D), r, 1.5f, {1, 1, 1, 1});
      else if (hover && !IsGraphValueOp(l.node->op)) b.Rect(l.x - r, l.y - r, r * 2, r * 2, Hx(0xE5484D, 0.25f), r, 1.5f, Hx(0xE5484D, 0.8f));
    }
  // values: on wires (collected while drawing them), then on the input fields that hold an expression
  const Color chipBg = Hx(0x2F2F2F), chipFg = Hx(0xECECEC);
  const float cfs = std::max(6.f, nfs - 1);
  auto chip = [&](float cx, float cy, const std::string& text, bool centre) {
    const float w = ui.Measure(cfs, text) + 10 * std::max(0.6f, zoom), h = cfs + 6;
    const float x = centre ? cx - w * 0.5f : cx - w;
    b.Rect(x, cy - h * 0.5f, w, h, chipBg, 3, 1, A(t.C("fg"), 0.18f));
    for (const Box& s : symbols_)
      if (x < s.x + s.w && s.x < x + w && cy - h * 0.5f < s.y + s.h && s.y < cy + h * 0.5f) ++chipsOver_;
    ui.Text(x + (w - ui.Measure(cfs, text)) * 0.5f, cy - cfs * 0.5f - 1, cfs, chipFg, text);
    ++chips_;
  };
  for (const Chip& c : wireChips_) chip(c.x, c.y, c.text, true);
  if (live_ && zoom >= 0.45f)
    for (const NL& l : vis_) {
      const GraphNode& n = *l.node;
      for (const GraphNodeIn& in : n.in) {
        if (Doc()->graph->Find(in.text.substr(0, in.text.find('.')))) continue; // wired: the wire has the chip
        if (in.text.empty() || LiteralType(in.text) != "any") continue;     // a constant shows itself
        const std::string* v = live_->Value(n.id + "." + in.pin);
        float px, py;
        if (!v || !PinScreen(l, in.pin, PartKind::InDot, px, py)) continue;
        // outside the node, so that it never covers what is typed in the box: left of the input dot (an expression input
        // has no wire coming in there), or right of the node when another node is in the way on the left
        const std::string text = "= " + GraphValueChip(*v, 10);
        const float w = ui.Measure(cfs, text) + 10 * std::max(0.6f, zoom), gap = 4 * std::max(0.6f, zoom);
        auto free = [&](float x0) {
          return std::none_of(vis_.begin(), vis_.end(), [&](const NL& o) { return o.node != l.node && x0 < o.x + o.w && o.x < x0 + w && py - cfs < o.y + o.h && o.y < py + cfs; });
        };
        const float left = l.x - gap - w, beside = l.x + l.w + gap;
        chip((free(left) || !free(beside) ? left : beside) + w, py, text, false);
      }
    }
  // where the line waits: the node outlined, and a note under it with why
  if (!held_) return;
  for (const NL& l : vis_) {
    if (l.node->id != stopped_) continue;
    const float rad = std::max(2.f, 4.f * zoom);
    b.Rect(l.x - 2, l.y - 2, l.w + 4, l.h + 4, {0, 0, 0, 0}, rad + 2, 2, {1, 1, 1, 1});
    std::string why = "중단점";
    if (const GraphTraceEdge* e = trace->LastBranch(stopped_)) {
      const GraphNode* br = Doc()->graph->Find(e->from);
      const GraphNodeIn* cond = br ? br->Input("cond") : nullptr;
      const std::string* v = live_ ? live_->Value(e->from + ".cond") : nullptr;
      std::string got = v ? GraphValueChip(*v, 10) : std::string(e->pin == "true" ? "True" : "False");
      if (got == "1" || got == "0") got = got == "1" ? "True" : "False"; // a condition is a bool, however it was kept
      why = std::format("{} = {} 이라서 {}", cond ? cond->text : e->from + ".cond", got, e->pin == "true" ? "True" : "False");
    }
    if (!trace->stoppedCall.empty()) why += "  (호출: " + trace->stoppedCall + ")"; // which call of the function
    whyNote_ = "여기서 멈춤\n" + why;
    const float pad = 10, lfs = std::max(8.f, nfs), w = std::max(ui.Measure(lfs, "여기서 멈춤"), ui.Measure(lfs, why)) + pad * 2, h = lfs * 2 + 14 + pad;
    const float x = l.x, y = l.y + l.h + 8;
    b.Shadow(x, y + 2, w, h, {0, 0, 0, 0.35f}, 4, 8);
    b.Rect(x, y, w, h, Hx(0xF2F2F2), 4);
    b.Triangle(x + 14, y - 6, 12, 6, Hx(0xF2F2F2)); // the pointer up to the node
    ui.Text(x + pad, y + pad * 0.6f, lfs, Hx(0x202020), "여기서 멈춤");
    ui.Text(x + pad, y + pad * 0.6f + lfs + 6, lfs, Hx(0x202020), why);
  }
}

void GraphEditor::OpenWatchMenu(UIContext& ui, EditorModel& model, float x, float y) {
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  items.push_back({"볼 오브젝트 (이 그래프를 쓰는 것)", {}, true, false, "", true});
  targets_ = WatchTargets(model);
  for (const auto& [id, name] : targets_)
    items.push_back({name, [this, &model, id] {
                       if (!trace) return;
                       if (history) history->Watch(model, *trace, id);
                       else trace->object = id;
                     },
                     true, trace && trace->object == id});
  if (targets_.empty()) items.push_back({"이 그래프를 쓰는 오브젝트가 없습니다", {}, false});
  ui.OpenMenu(x, y, std::move(items));
}

bool GraphEditor::NoteRect(const std::string& id, float& x, float& y, float& w, float& h) const {
  for (const NoteL& n : notes_)
    if (n.node->id == id) { x = n.x; y = n.y; w = n.w; h = n.h; return true; }
  return false;
}

} // namespace bdg
