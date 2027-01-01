#include "Runtime/GraphEditor.h"
#include "AI/BtGraphDoc.h"
#include "AI/BtWorld.h"
#include "Assets/AssetDatabase.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphTrace.h"
#include "Render3D/MaterialGraphDoc.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Anim/AnimAssets.h"
#include "VFX/VfxGraphDoc.h"
#include "Runtime/GraphHistoryPanel.h"
#include "Runtime/NodeStyle.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <unordered_set>

namespace bdg {

namespace {
constexpr float kOpW = 124, kNodeW = 184, kHead = 26, kRow = 20, kPad = 6, kBar = 30;
constexpr float kInset = nodestyle::kPinInset, kLabel = nodestyle::kLabelGap; // pins sit inside the node
constexpr float kMinZoom = 0.2f, kMaxZoom = 2.5f;

Color A(Color c, float a) { return {c.r, c.g, c.b, a}; }
bool In(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }

std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string EventValues(const std::string& op) {
  if (op == "Event.Update" || op == "Event.FixedUpdate") return "dt  time";
  if (op == "Event.Start") return "time";
  if (op.find("Collision") != std::string::npos || op.find("Trigger") != std::string::npos) return "other  point  normal";
  return "";
}
} // namespace

// ---------------- document ----------------
bool GraphEditor::Open(EditorModel& model, const std::string& assetPath, bool create) {
  error_.clear();
  if (!model.assets) { error_ = "no project open"; return false; }
  if (!doc_.empty() && doc_ != assetPath) GraphDocs::Instance().Close(doc_);
  if (IsVfxGraphKey(assetPath) && AnimAssets::Instance().Root() != model.assets->Root()) AnimAssets::Instance().SetRoot(model.assets->Root());
  GraphDoc* d = GraphDocs::Instance().Open(assetPath, model.assets->Root() + "/" + assetPath, create, &error_);
  if (!d) return false;
  doc_ = assetPath;
  selected_.clear();
  fn_.clear();
  views_.clear();
  clicked_.clear();
  specs_.clear();
  seenRev_ = ~0ull;
  edit_ = {};
  fitted_ = false;
  // nodes an AI wrote without positions: laid out in memory (saved with the first Save)
  bool any = false;
  for (const GraphNode& n : d->graph->nodes) any |= !n.hasPos && n.raw.empty();
  if (any) {
    std::vector<std::pair<std::string, std::string>> none;
    GraphEditor tmp;
    // Arrange without commands: positions are filled directly (no undo step for a layout nobody chose)
    std::map<std::string, int> col;
    Graph& g = *d->graph;
    std::map<std::string, float> colY;
    std::vector<const GraphNode*> order;
    for (const GraphNode& n : g.nodes) order.push_back(&n);
    std::map<std::string, int> depth;
    for (int pass = 0; pass < 64; ++pass) { // exec depth: an event is 0, what follows it +1; value nodes sit left of their reader
      bool changed = false;
      for (const GraphNode& n : g.nodes) {
        int dpt = depth.count(n.id) ? depth[n.id] : (IsGraphEventOp(n.op) ? 0 : -1);
        if (!n.after.empty()) {
          const std::string from = n.after.substr(0, n.after.find('.'));
          if (depth.count(from) || g.Find(from)) dpt = std::max(dpt, (depth.count(from) ? depth[from] : 0) + 1);
        }
        for (const auto& [pin, id] : n.next)
          if (!depth.count(id) || depth[id] < (depth.count(n.id) ? depth[n.id] : 0) + 1) {
            depth[id] = (depth.count(n.id) ? depth[n.id] : 0) + 1;
            changed = true;
          }
        if (dpt >= 0 && (!depth.count(n.id) || depth[n.id] != dpt)) {
          depth[n.id] = dpt;
          changed = true;
        }
      }
      if (!changed) break;
    }
    for (GraphNode& n : g.nodes) { // value nodes: one column left of the first node that reads them
      if (depth.count(n.id)) continue;
      int least = 1000;
      for (const GraphNode& r : g.nodes)
        for (const GraphNodeIn& in : r.in)
          if (in.text == n.id || in.text.rfind(n.id + ".", 0) == 0) least = std::min(least, depth.count(r.id) ? depth[r.id] : 1);
      depth[n.id] = least == 1000 ? 0 : std::max(0, least - 1);
    }
    for (GraphNode& n : g.nodes) {
      if (n.hasPos || !n.raw.empty()) continue;
      const int c = depth[n.id];
      n.x = (float)c * (kNodeW + 60);
      n.y = colY[std::to_string(c)];
      colY[std::to_string(c)] += kHead + kRow * 3 + 24;
      n.hasPos = true;
    }
  }
  lib_ = BuildGraphNodeLibrary();
  catalog_.clear();
  LoadFavorites(model);
  return true;
}

bool GraphEditor::FocusNode(EditorModel& model, const std::string& graph, const std::string& nodeId) {
  if (!model.assets) return false;
  std::string path = graph;
  if (!model.assets->ByPath(path)) { // a file name alone (GraphBehaviour.graph may hold one)
    path.clear();
    for (const AssetRecord* a : model.assets->All()) {
      const size_t slash = a->path.find_last_of('/');
      if ((slash == std::string::npos ? a->path : a->path.substr(slash + 1)) == graph) { path = a->path; break; }
    }
  }
  if (path.empty()) return false;
  if (doc_ != path && !Open(model, path)) return false;
  GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(nodeId) : nullptr;
  if (!n) return false;
  EnterFunction(n->fn);
  selected_ = {nodeId};
  zoom = 1;
  panX = std::max(viewW_, 400.f) * 0.5f - (n->x + kNodeW * 0.5f); // the node in the middle of the view
  panY = std::max(viewH_, 300.f) * 0.5f - (n->y + 30);
  fitted_ = true;
  return true;
}

bool GraphEditor::Save(EditorModel& model) {
  if (doc_.empty()) return false;
  std::string err;
  if (!GraphDocs::Instance().Save(doc_, &err)) {
    error_ = err;
    LogError("graph: {}", err);
    return false;
  }
  error_.clear();
  if (model.assets) model.assets->Refresh(); // a new file gets its .meta and shows in the Project panel
  if (model.materialFileChanged && Doc() && Doc()->material) model.materialFileChanged(); // (that Refresh took the change: the materials must hear it here)
  return true;
}

bool GraphEditor::Dirty() const {
  const GraphDoc* d = doc_.empty() ? nullptr : GraphDocs::Instance().Get(doc_);
  return d && d->Dirty();
}

int GraphEditor::ErrorNodes() const {
  const GraphDoc* d = doc_.empty() ? nullptr : GraphDocs::Instance().Get(doc_);
  int n = 0;
  if (d)
    for (const GraphNode& g : d->graph->nodes) n += !g.error.empty();
  return n;
}

// ---------------- node shapes ----------------
const GraphEditor::Spec& GraphEditor::SpecOf(const GraphNode& n) {
  auto it = specs_.find(n.id);
  if (it != specs_.end()) return it->second;
  return specs_[n.id] = MakeSpec(n);
}

GraphEditor::Spec GraphEditor::MakeSpec(const GraphNode& n) const {
  Spec s;
  s.title = n.op;
  const std::string& op = n.op;
  if (op == "Note") { // GX-1b: a box, no pins (drawn by DrawNotes)
    s.kind = 4;
    const GraphNodeIn* t = n.Input("text");
    s.title = t ? t->text : "메모";
    return s;
  }
  if (op == "Fn.Entry" || op == "Fn.Return" || op.rfind("Call.", 0) == 0) { // the parts of a function and its calls
    const GraphDoc* d = Doc();
    const GraphFunctionDecl* f = d ? d->graph->FindFunction(op.rfind("Call.", 0) == 0 ? op.substr(5) : n.fn) : nullptr;
    const bool entry = op == "Fn.Entry", ret = op == "Fn.Return";
    s.kind = entry ? 0 : ret ? 1 : 2;
    s.title = entry ? "시작" : ret ? "반환" : op.substr(5);
    s.execIn = !entry;
    if (!ret) s.execOut = {"then"};
    if (f) {
      if (entry)
        for (const GraphVarDecl& v : f->in) s.out.push_back(v.name);
      else
        for (const GraphVarDecl& v : ret ? f->out : f->in) s.in.push_back(v.name);
      if (!entry && !ret)
        for (const GraphVarDecl& v : f->out) s.out.push_back(v.name);
    }
  } else if (IsGraphEventOp(op)) {
    s.kind = 0;
    s.title = op.substr(6);
    s.execOut = {"then"};
    s.info = EventValues(op);
  } else if (IsMaterialOp(op)) { // a material graph node (the document is a .material file, Render3D/MaterialGraphDoc)
    s.kind = op == "Mat.Output" || op == "Mat.Particle" ? 2 : 3;
    if (op == "Mat.Particle") {
      s.title = "파티클 출력";
      s.in = {"Position", "Velocity", "Color", "Size"};
    } else if (op == "Mat.Output") {
      s.title = "머티리얼 출력";
      s.in = {"BaseColor", "Metallic", "Roughness", "Normal", "Emissive", "Opacity", "AO", "ClearCoat", "ClearCoatRoughness", "Subsurface", "SubsurfaceColor",
    "Sheen", "SheenColor", "SheenRoughness", "Anisotropy", "AnisotropyAngle", "WorldOffset", "MaxOffset"};
    } else if (const MatNodeSpec* ms = FindMaterialNode(op.substr(4))) {
      s.title = ms->korean + "  " + ms->name;
      for (const MatNodeSpec::In& i : ms->in) s.in.push_back(i.pin);
      s.out = {"out"};
    } else s.title = op;
  } else if (IsBtOp(op)) { // a behavior tree node (the document is a .btree, AI/BtGraphDoc)
    const BtNodeInfo* info = FindBtNode(op);
    s.kind = IsBtComposite(op) ? 1 : 2;
    s.title = info ? info->ko : op.substr(3);
    s.info = n.id;
    s.execIn = n.id != "root";
    if (IsBtComposite(op)) s.execOut = {"then"};
    if (info)
      for (const auto& [pin, def] : info->in) s.in.push_back(pin);
  } else if (op == "Branch") {
    s.kind = 1;
    s.execIn = true;
    s.execOut = {"true", "false"};
    s.in = {"cond"};
  } else if (op == "For") {
    s.kind = 1;
    s.execIn = true;
    s.execOut = {"body", "then"};
    s.in = {"from", "to"};
    s.info = n.id + ".index";
  } else if (op == "Set") {
    s.kind = 1;
    s.execIn = true;
    s.execOut = {"then"};
    s.in = {"var", "value"};
    if (const GraphNodeIn* v = n.Input("var"); v && !v->text.empty()) s.title = "Set " + v->text; // what it changes, from the title alone
  } else if (op == "Log") {
    s.kind = 1;
    s.execIn = true;
    s.execOut = {"then"};
    s.in = {"text"};
  } else if (const GraphOpInfo* oi = FindGraphOp(op)) { // an operator node: small, the symbol in the middle
    s.kind = 3;
    s.compact = true;
    s.symbol = oi->symbol;
    s.title = oi->name;
    s.in = oi->in;
    s.out = {"out"};
  } else if (const GraphApiInfo* api = FindGraphApi(op)) { // an easy-API node: the same names as C# and Lua
    s.kind = 2;
    s.title = api->name;
    s.execIn = !api->pure;
    if (!api->pure) s.execOut = {"then"};
    else s.kind = 3;
    for (const auto& [pin, def] : api->in) s.in.push_back(pin);
    static const char* const noOut[] = {"audio.stopall", "audio.volume", "destroy", "settings.set", "settings.apply", "settings.save", "subtitle.show", "subtitle.hide", "game.quit", "ui.close", "debug.line", "debug.ray", "debug.arrow", "debug.box", "debug.sphere", "debug.capsule", "debug.text"};
    bool none = false;
    for (const char* nm : noOut) none |= api->request == nm;
    if (!none) s.out = {"out"};
  } else if (op == "Expr") {
    s.kind = 3;
    s.plus = true;
    if (const GraphDoc* d = Doc(); d && n.in.size() == 1 && n.in[0].pin == n.in[0].text)
      for (const GraphVarDecl& v : d->graph->vars)
        if (v.name == n.in[0].text) s.title = "Get " + v.name; // the node "내 그래프" drops
    for (const GraphNodeIn& i : n.in) s.in.push_back(i.pin);
    s.out = s.in;
  } else if (const GraphNodeDesc* d = FindGraphNode(lib_, op)) {
    const bool value = d->kind == GraphNodeDesc::Kind::Pure || d->kind == GraphNodeDesc::Kind::Get;
    s.kind = value ? 3 : 2;
    s.execIn = !value;
    if (!value) s.execOut = {"then"};
    for (const GraphPin& p : d->inputs)
      if (p.type != "exec" && (p.type != "object" || n.Input(p.name))) s.in.push_back(p.name);
    for (const GraphPin& p : d->outputs)
      if (p.type != "exec") s.out.push_back(p.name);
  } else {
    s.execIn = true; // unknown op: shown red, with the pins it has
    s.execOut = {"then"};
  }
  for (const GraphNodeIn& i : n.in)
    if (std::find(s.in.begin(), s.in.end(), i.pin) == s.in.end()) s.in.push_back(i.pin);
  for (const std::string& p : s.in) s.inType.push_back(PinType(n, p, true));
  for (const std::string& p : s.out) s.outType.push_back(PinType(n, p, false));
  size_t longest = 0;
  for (const std::string& p : s.in) longest = std::max(longest, p.size());
  if (!s.compact && longest > 8) s.extraW = std::ceil((float)(longest - 8) * 6.5f);
  s.nameW = std::max(36.f, std::ceil((float)longest * 6.5f) + 10); // short names leave the value box more room
  if (!s.compact) { // output names share their rows with the value boxes: keep a column for them
    const bool header = s.execOut.size() == 1 && s.execOut[0] == "then";
    size_t names = 0;
    if (!header)
      for (const std::string& p : s.execOut) names = std::max(names, p.size());
    if (!(s.kind == 3 && s.plus))
      for (const std::string& p : s.out) names = std::max(names, p.size());
    if (names > 0) {
      s.outW = kLabel + std::ceil((float)names * 7.5f) + 4; // nodes keep their width: saved layouts stay as far apart as they were
    }
  }
  return s;
}

float GraphEditor::NodeWidth(const Spec& s) { return s.compact ? kOpW : kNodeW + s.extraW; }
void GraphEditor::FieldSpan(const Spec& s, float& left, float& right) {
  left = s.compact ? kInset + 10 : kLabel + s.nameW;
  right = s.compact ? 72.f : NodeWidth(s) - std::max(10.f, s.outW);
}

void GraphEditor::Refresh() {
  GraphDoc* d = Doc();
  if (!d) return;
  if (d->rev != seenRev_) {
    seenRev_ = d->rev;
    specs_.clear();
    catalog_.clear();
    routesDirty_ = true;
    if (!fn_.empty() && !d->graph->FindFunction(fn_)) EnterFunction({}); // undone away
    for (auto it = selected_.begin(); it != selected_.end();)
      it = d->graph->Find(*it) ? std::next(it) : selected_.erase(it);
  }
}

float GraphEditor::NodeHeight(const Spec& s, const GraphNode& n) const {
  if (s.compact) return 4 + kPad + (float)s.in.size() * kRow;
  const bool rightHeader = s.execOut.size() == 1 && s.execOut[0] == "then";
  const int rightRows = (int)((rightHeader ? 0 : s.execOut.size()) + (s.kind == 3 && s.plus ? 0 : s.out.size()));
  const int rows = std::max((int)s.in.size() + (s.plus ? 1 : 0), rightRows);
  return kHead + kPad + (float)rows * kRow + (n.error.empty() && n.warning.empty() ? 0.f : 16.f);
}

// a pin's place in graph units (a node being dragged is already where it is dragged to)
bool GraphEditor::PinGraph(const GraphNode& n, const Spec& s, PartKind kind, const std::string& pin, float& x, float& y) const {
  const bool moving = Moving(n.id);
  const float nx = n.x + (moving ? dragDx_ : 0), ny = n.y + (moving ? dragDy_ : 0);
  const float w = NodeWidth(s), head = s.compact ? 4.f : kHead;
  auto rowY = [&](int i) { return ny + head + kPad * 0.5f + (float)i * kRow + kRow * 0.5f; };
  const bool rightHeader = s.execOut.size() == 1 && s.execOut[0] == "then";
  switch (kind) {
    case PartKind::ExecIn:
      if (!s.execIn) return false;
      x = nx + kInset;
      y = ny + kHead * 0.5f;
      return true;
    case PartKind::ExecOut: {
      auto it = std::find(s.execOut.begin(), s.execOut.end(), pin);
      if (it == s.execOut.end()) return false;
      x = nx + w - kInset;
      y = rightHeader ? ny + kHead * 0.5f : rowY((int)(it - s.execOut.begin()));
      return true;
    }
    case PartKind::OutDot: {
      auto it = std::find(s.out.begin(), s.out.end(), pin);
      if (it == s.out.end()) return false;
      x = nx + w - kInset;
      if (s.compact) { y = ny + NodeHeight(s, n) * 0.5f; return true; }
      int row = (int)(it - s.out.begin());
      if (!(s.kind == 3 && s.plus)) row += rightHeader ? 0 : (int)s.execOut.size();
      y = rowY(row);
      return true;
    }
    case PartKind::InDot:
    case PartKind::InField: {
      auto it = std::find(s.in.begin(), s.in.end(), pin);
      if (it == s.in.end()) return false;
      float left, right;
      FieldSpan(s, left, right);
      x = kind == PartKind::InDot ? nx + kInset : nx + std::min(left + 30, (left + right) * 0.5f);
      y = rowY((int)(it - s.in.begin()));
      return true;
    }
    case PartKind::Plus:
      x = nx + kLabel;
      y = rowY((int)s.in.size());
      return s.plus;
    default: return false;
  }
}

void GraphEditor::Layout(const Widget& view) {
  if (!listUser_) listOpen = view.w >= 760;
  listX_ = view.x;
  listY_ = view.y + barH_;
  listW_ = listOpen ? kListW : 0;
  listH_ = view.h - barH_;
  viewX_ = view.x + listW_;
  viewY_ = view.y + barH_;
  viewW_ = view.w - listW_;
  viewH_ = view.h - barH_;
  Refresh();
  vis_.clear();
  notes_.clear();
  GraphDoc* d = Doc();
  if (!d) return;
  if (!fitted_ && viewW_ > 10) Fit(view);
  if (routesDirty_ || drag_ == Drag::Nodes) RebuildRoutes();
  for (const GraphNode& n : d->graph->nodes) {
    if (n.fn != fn_) continue;
    const bool moving = Moving(n.id);
    const float gx = n.x + (moving ? dragDx_ : 0), gy = n.y + (moving ? dragDy_ : 0);
    const float sx = viewX_ + panX + gx * zoom, sy = viewY_ + panY + gy * zoom;
    if (n.op == "Note" && n.raw.empty()) { // GX-1b: drawn behind everything, hit after the nodes
      float nw, nh;
      NoteSize(n, nw, nh);
      if (drag_ == Drag::NoteSize && sizing_ == n.id) { nw = sizeW_; nh = sizeH_; }
      if (sx < viewX_ + viewW_ && sy < viewY_ + viewH_ && sx + nw * zoom > viewX_ && sy + nh * zoom > viewY_) notes_.push_back({&n, sx, sy, nw * zoom, nh * zoom});
      continue;
    }
    // cheap cull before the spec (the widest node is kNodeW)
    if (sy > viewY_ + viewH_ || sx > viewX_ + viewW_ || sx + (kNodeW + 260) * zoom < viewX_) continue;
    const Spec& s = SpecOf(n);
    const float w = NodeWidth(s) * zoom, h = NodeHeight(s, n) * zoom;
    if (sy + h < viewY_ || sx + w < viewX_) continue;
    vis_.push_back({&n, &s, sx, sy, w, h, (int)s.in.size()});
  }
}

// screen position of a pin on a laid-out node
bool GraphEditor::PinScreen(const NL& l, const std::string& pin, PartKind kind, float& x, float& y) const {
  float gx, gy;
  if (!PinGraph(*l.node, *l.spec, kind, pin, gx, gy)) return false;
  x = viewX_ + panX + gx * zoom;
  y = viewY_ + panY + gy * zoom;
  return true;
}

GraphEditor::Hit GraphEditor::HitTest(float x, float y) const {
  const float r = std::max(6.f, 6.f * zoom);
  for (auto it = vis_.rbegin(); it != vis_.rend(); ++it) {
    const NL& l = *it;
    if (!In(x, y, l.x - r, l.y, l.w + 2 * r, l.h)) continue;
    const Spec& s = *l.spec;
    float px, py;
    auto near = [&](float ax, float ay) { return std::fabs(x - ax) <= r + 2 && std::fabs(y - ay) <= r + 2; };
    const float br = std::max(4.f, 6.f * zoom); // GX-1b: the top-left corner sets a breakpoint
    const bool execIn = PinScreen(l, "", PartKind::ExecIn, px, py);
    // (zoomed out, the exec input sits inside the corner's circle: whichever of the two the pointer is nearer to)
    if (trace && !IsGraphValueOp(l.node->op) && std::fabs(x - l.x) <= br && std::fabs(y - l.y) <= br &&
        !(execIn && std::hypot(x - px, y - py) <= std::hypot(x - l.x, y - l.y)))
      return {PartKind::Break, l.node->id, ""};
    if (execIn && near(px, py)) return {PartKind::ExecIn, l.node->id, ""};
    for (const std::string& p : s.execOut)
      if (PinScreen(l, p, PartKind::ExecOut, px, py) && near(px, py)) return {PartKind::ExecOut, l.node->id, p};
    for (const std::string& p : s.out)
      if (PinScreen(l, p, PartKind::OutDot, px, py) && near(px, py)) return {PartKind::OutDot, l.node->id, p};
    float left, right;
    FieldSpan(s, left, right);
    const float fx0 = l.x + left * zoom, fx1 = l.x + right * zoom;
    for (const std::string& p : s.in) {
      if (PinScreen(l, p, PartKind::InDot, px, py) && near(px, py)) return {PartKind::InDot, l.node->id, p};
      if (PinScreen(l, p, PartKind::InField, px, py) && x >= fx0 && x < fx1 && std::fabs(y - py) <= kRow * 0.5f * zoom) return {PartKind::InField, l.node->id, p};
    }
    if (s.plus && PinScreen(l, "", PartKind::Plus, px, py) && std::fabs(y - py) <= kRow * 0.5f * zoom && x < l.x + l.w) return {PartKind::Plus, l.node->id, ""};
    if (x >= l.x && x < l.x + l.w) return {!s.compact && y < l.y + kHead * zoom ? PartKind::Header : PartKind::Body, l.node->id, ""};
  }
  for (auto it = notes_.rbegin(); it != notes_.rend(); ++it) { // notes: the title bar and the corner; inside is the canvas
    const NoteL& n = *it;
    const float c = std::max(8.f, 12.f * zoom);
    if (In(x, y, n.x + n.w - c, n.y + n.h - c, c + 2, c + 2)) return {PartKind::NoteCorner, n.node->id, ""};
    if (In(x, y, n.x, n.y, n.w, 30 * zoom)) return {PartKind::NoteHead, n.node->id, ""};
  }
  return {};
}

// every wire of the graph, routed in graph units (once per change, and while nodes are being dragged)
void GraphEditor::RebuildRoutes() {
  routesDirty_ = false;
  routes_.clear();
  hoverRoute_ = -1;
  const GraphDoc* d = Doc();
  if (!d) return;
  const Graph& g = *d->graph;
  std::vector<WireEnds> ends;
  auto add = [&](const GraphNode& src, const std::string& srcPin, PartKind sk, const GraphNode& dst, const std::string& dstPin, PartKind dk) {
    Route r;
    r.src = src.id;
    r.srcPin = srcPin;
    r.dst = dst.id;
    r.dstPin = dstPin;
    if (dstPin.empty()) r.type = "exec";
    else { // what flows: the input's type, else the output's
      r.type = PinType(dst, dstPin, true);
      if (r.type == "any") r.type = PinType(src, srcPin, false);
    }
    WireEnds e;
    if (!PinGraph(src, SpecOf(src), sk, srcPin, e.x0, e.y0) || !PinGraph(dst, SpecOf(dst), dk, dstPin, e.x1, e.y1)) return;
    e.x0 += kInset; // the wire runs from node side to node side; the pins inside draw the last bit
    e.x1 -= kInset;
    routes_.push_back(std::move(r));
    ends.push_back(e);
  };
  for (const GraphNode& n : g.nodes) {
    if (!n.raw.empty() || n.fn != fn_) continue;
    if (!n.after.empty()) {
      const size_t dot = n.after.find('.');
      if (const GraphNode* src = g.Find(n.after.substr(0, dot)))
        add(*src, dot == std::string::npos ? "then" : n.after.substr(dot + 1), PartKind::ExecOut, n, "", PartKind::ExecIn);
    }
    for (const auto& [pin, id] : n.next)
      if (const GraphNode* dst = g.Find(id)) add(n, pin, PartKind::ExecOut, *dst, "", PartKind::ExecIn);
    for (const GraphNodeIn& in : n.in) {
      const size_t dot = in.text.find('.');
      const GraphNode* src = g.Find(in.text.substr(0, dot));
      if (!src || !src->raw.empty()) continue;
      const Spec& ss = SpecOf(*src);
      const std::string pin = dot == std::string::npos ? (ss.out.empty() ? "" : ss.out[0]) : in.text.substr(dot + 1);
      add(*src, pin, PartKind::OutDot, n, in.pin, PartKind::InDot);
    }
  }
  std::vector<WirePath> paths = RouteWires(ends);
  for (size_t i = 0; i < routes_.size(); ++i) routes_[i].path = std::move(paths[i]);
}

bool GraphEditor::PinIsBool(const std::string& node, const std::string& pin) {
  const GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(node) : nullptr;
  if (!n) return false;
  if (n->op == "Branch") return pin == "cond";
  if (n->op == "Op.And" || n->op == "Op.Or" || n->op == "Op.Not") return true;
  if (const GraphApiInfo* a = FindGraphApi(n->op)) return pin == "loop" && a->op == "Api.Audio.Play";
  if (const GraphNodeDesc* desc = FindGraphNode(lib_, n->op))
    for (const GraphPin& p : desc->inputs)
      if (p.name == pin) return p.type == "bool";
  return false;
}

bool GraphEditor::WireInfo(const std::string& dst, const std::string& dstPin, float& verticalX, float& midX, float& midY) const {
  for (const Route& r : routes_) {
    if (r.dst != dst || r.dstPin != dstPin || r.path.size() < 4) continue;
    auto sx = [&](float gx) { return viewX_ + panX + gx * zoom; };
    auto sy = [&](float gy) { return viewY_ + panY + gy * zoom; };
    const size_t k = r.path.size() == 4 ? 1 : 2; // the vertical run: points k and k + 1
    verticalX = sx(r.path[k].first);
    midX = sx((r.path[k].first + r.path[k + 1].first) * 0.5f);
    midY = sy((r.path[k].second + r.path[k + 1].second) * 0.5f);
    return true;
  }
  return false;
}
std::string GraphEditor::HoverWire() const { return hoverWire_; }
int GraphEditor::HotWires() const { return (int)hotRoutes_.size(); }

// ---------------- editing (every change is a command) ----------------
void GraphEditor::ApplyEdits(EditorModel& model, const std::string& label, const std::vector<std::pair<std::string, std::string>>& edits, int index, const std::string& varsJson, const std::string& functionsJson) {
  if (doc_.empty() || (edits.empty() && varsJson.empty() && functionsJson.empty())) return;
  model.bus.BeginGroup("Graph: " + label, "ui");
  if (!functionsJson.empty()) {
    std::string err;
    if (!model.bus.Execute(GraphDocs::EditFunctions(doc_, functionsJson), &err)) LogWarn("graph: {}", err);
  }
  if (!varsJson.empty()) {
    std::string err;
    if (!model.bus.Execute(GraphDocs::EditVars(doc_, varsJson), &err)) LogWarn("graph: {}", err);
  }
  for (const auto& [id, line] : edits) {
    std::string err;
    if (!model.bus.Execute(GraphDocs::Edit(doc_, id, line, index), &err)) LogWarn("graph: {}", err);
  }
  model.bus.EndGroup();
}

std::string GraphEditor::NewId(const std::string& base) const {
  const GraphDoc* d = Doc();
  std::string b;
  for (char c : base)
    if (std::isalnum((unsigned char)c)) b += (char)std::tolower((unsigned char)c);
    else if (!b.empty() && b.back() != '_') b += '_';
  if (b.empty()) b = "node";
  std::string id = b;
  for (int i = 2; d && d->graph->Find(id); ++i) id = std::format("{}{}", b, i);
  return id;
}

GraphNode GraphEditor::FreshNode(const std::string& op) const {
  GraphNode n;
  n.op = op;
  n.fn = fn_;
  std::string base = op.rfind("Event.", 0) == 0 ? op.substr(6) : IsMaterialOp(op) ? op.substr(4) : op;
  if (const size_t dot = base.find_last_of('.'); dot != std::string::npos) base = base.substr(dot + 1);
  if (const GraphOpInfo* oi = FindGraphOp(op)) base = oi->name;
  n.id = NewId(base);
  n.hasPos = true;
  auto in = [&](const char* pin, const char* text) {
    GraphNodeIn i;
    i.pin = pin;
    i.text = text;
    n.in.push_back(std::move(i));
  };
  if (op.rfind("Call.", 0) == 0) {
    const GraphDoc* d = Doc();
    if (const GraphFunctionDecl* f = d ? d->graph->FindFunction(op.substr(5)) : nullptr)
      for (const GraphVarDecl& v : f->in) in(v.name.c_str(), v.type == "string" ? "''" : v.type == "bool" ? "false" : v.type == "vec3" ? "vec3(0, 0, 0)" : "0");
  } else if (op == "Fn.Entry" || op == "Fn.Return") {
  } else if (IsMaterialOp(op)) {
    if (const MatNodeSpec* ms = FindMaterialNode(op.substr(4)))
      for (const MatNodeSpec::In& i : ms->in)
        if (i.type != MatType::Texture && !i.def.empty() && i.def != "uv" && i.def != "time") in(i.pin.c_str(), i.def.c_str());
  } else if (IsBtOp(op)) {
    if (const BtNodeInfo* info = FindBtNode(op))
      for (const auto& [pin, def] : info->in) in(pin, def);
  } else if (op == "Branch") in("cond", "true");
  else if (op == "For") { in("from", "0"); in("to", "3"); }
  else if (op == "Set") { in("var", "x"); in("value", "0"); }
  else if (op == "Log") in("text", "'hello'");
  else if (op == "Expr") in("v", "0");
  else if (const GraphApiInfo* api = FindGraphApi(op)) {
    for (const auto& [pin, def] : api->in) in(pin.c_str(), def.c_str());
  } else if (const GraphOpInfo* oi = FindGraphOp(op)) {
    for (const std::string& pin : oi->in) in(pin.c_str(), op == "Op.And" || op == "Op.Or" || op == "Op.Not" ? "false" : "0");
  } else if (const GraphNodeDesc* desc = FindGraphNode(lib_, op))
    for (const GraphPin& p : desc->inputs)
      if (p.type != "exec" && p.type != "object") in(p.name.c_str(), p.type == "string" ? "''" : p.type == "bool" ? "false" : "0");
  return n;
}

std::string GraphEditor::AddNode(EditorModel& model, const std::string& op, float gx, float gy, const std::string& linkNode, const std::string& linkPin) {
  GraphDoc* d = Doc();
  if (!d) return {};
  if (lib_.empty()) lib_ = BuildGraphNodeLibrary();
  GraphNode n = FreshNode(op);
  n.x = gx;
  n.y = gy;
  std::vector<std::pair<std::string, std::string>> edits = {{n.id, Graph::NodeLine(n)}};
  if (!linkNode.empty())
    if (const GraphNode* target = d->graph->Find(linkNode); target && target->raw.empty()) { // plugs in: the same undo step
      GraphNode c = *target;
      const Spec& ns = SpecOf(n);
      const std::string ref = ns.out.empty() || ns.out[0] == "out" || ns.out[0] == "result" ? n.id : n.id + "." + ns.out[0];
      auto it = std::find_if(c.in.begin(), c.in.end(), [&](const GraphNodeIn& i) { return i.pin == linkPin; });
      if (it == c.in.end()) {
        GraphNodeIn i;
        i.pin = linkPin;
        i.text = ref;
        c.in.push_back(std::move(i));
      } else it->text = ref;
      edits.emplace_back(linkNode, Graph::NodeLine(c));
    }
  ApplyEdits(model, "add " + n.id, edits);
  selected_ = {n.id};
  return n.id;
}

bool GraphEditor::SetInput(EditorModel& model, const std::string& id, const std::string& pin, const std::string& text) {
  GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(id) : nullptr;
  if (!n || !n->raw.empty()) return false;
  GraphNode c = *n;
  auto it = std::find_if(c.in.begin(), c.in.end(), [&](const GraphNodeIn& i) { return i.pin == pin; });
  if (text.empty()) {
    if (it == c.in.end()) return true;
    c.in.erase(it);
  } else if (it == c.in.end()) {
    GraphNodeIn i;
    i.pin = pin;
    i.text = text;
    c.in.push_back(std::move(i));
  } else it->text = text;
  ApplyEdits(model, std::format("{}.{}", id, pin), {{id, Graph::NodeLine(c)}});
  return true;
}

bool GraphEditor::Connect(EditorModel& model, const std::string& from, const std::string& fromPin, const std::string& to, const std::string& toPin) {
  GraphDoc* d = Doc();
  const GraphNode* src = d ? d->graph->Find(from) : nullptr;
  if (!src || from == to) return false;
  const Spec& s = SpecOf(*src);
  const std::string ref = s.out.empty() || s.out[0] == fromPin ? from : from + "." + fromPin;
  return SetInput(model, to, toPin, ref);
}

bool GraphEditor::ConnectExec(EditorModel& model, const std::string& from, const std::string& fromPin, const std::string& to) {
  GraphDoc* d = Doc();
  const GraphNode* dst = d ? d->graph->Find(to) : nullptr;
  if (!dst || !d->graph->Find(from) || from == to || IsGraphEventOp(dst->op) || !dst->raw.empty()) return false;
  GraphNode c = *dst;
  c.after = fromPin == "then" ? from : from + "." + fromPin;
  ApplyEdits(model, std::format("{} -> {}", from, to), {{to, Graph::NodeLine(c)}});
  return true;
}

void GraphEditor::DeleteSelected(EditorModel& model) {
  GraphDoc* d = Doc();
  if (!d || selected_.empty()) return;
  std::vector<std::pair<std::string, std::string>> edits;
  for (const GraphNode& n : d->graph->nodes) {
    if (selected_.count(n.id)) continue;
    if (!n.raw.empty()) continue;
    GraphNode c = n;
    bool changed = false;
    auto gone = [&](const std::string& ref) { return selected_.count(ref.substr(0, ref.find('.'))) > 0; };
    if (!c.after.empty() && gone(c.after)) { c.after.clear(); changed = true; }
    for (auto it = c.next.begin(); it != c.next.end();)
      if (selected_.count(it->second)) { it = c.next.erase(it); changed = true; } else ++it;
    for (auto it = c.in.begin(); it != c.in.end();)
      if (gone(it->text) && d->graph->Find(it->text.substr(0, it->text.find('.')))) { it = c.in.erase(it); changed = true; } else ++it;
    if (changed) edits.emplace_back(n.id, Graph::NodeLine(c));
  }
  for (const std::string& id : selected_) edits.emplace_back(id, "");
  const size_t count = selected_.size();
  ApplyEdits(model, std::format("delete {} node(s)", count), edits);
  selected_.clear();
}

void GraphEditor::Arrange(EditorModel& model) {
  GraphDoc* d = Doc();
  if (!d) return;
  Graph& g = *d->graph;
  std::map<std::string, int> depth;
  for (int pass = 0; pass < 128; ++pass) {
    bool changed = false;
    for (const GraphNode& n : g.nodes) {
      if (IsGraphEventOp(n.op) && !depth.count(n.id)) { depth[n.id] = 0; changed = true; }
      const int mine = depth.count(n.id) ? depth[n.id] : -1;
      auto push = [&](const std::string& id) {
        if (mine >= 0 && g.Find(id) && (!depth.count(id) || depth[id] < mine + 1) && !IsGraphEventOp(g.Find(id)->op)) { depth[id] = mine + 1; changed = true; }
      };
      for (const auto& [pin, id] : n.next) push(id);
      for (const GraphNode& m : g.nodes)
        if (!m.after.empty() && m.after.substr(0, m.after.find('.')) == n.id) push(m.id);
    }
    if (!changed) break;
  }
  for (const GraphNode& n : g.nodes) { // value nodes: left of the first reader
    if (depth.count(n.id)) continue;
    int least = 1000;
    for (const GraphNode& r : g.nodes)
      for (const GraphNodeIn& in : r.in)
        if (in.text == n.id || in.text.rfind(n.id + ".", 0) == 0) least = std::min(least, depth.count(r.id) ? depth[r.id] : 1);
    depth[n.id] = least == 1000 ? 0 : std::max(0, least - 1);
  }
  std::map<int, float> colY;
  std::vector<std::pair<std::string, std::string>> edits;
  for (const GraphNode& n : g.nodes) {
    if (!n.raw.empty() || n.op == "Note" || n.fn != fn_) continue; // a note stays where it was put
    GraphNode c = n;
    const int col = depth[n.id];
    c.x = (float)col * (kNodeW + 70);
    c.y = colY[col];
    const Spec& s = SpecOf(n);
    const int rows = std::max((int)s.in.size() + (s.plus ? 1 : 0), (int)s.execOut.size() + (int)s.out.size());
    colY[col] += kHead + kPad + rows * kRow + 28;
    c.hasPos = true;
    if (std::fabs(c.x - n.x) > 0.5f || std::fabs(c.y - n.y) > 0.5f || !n.hasPos) edits.emplace_back(n.id, Graph::NodeLine(c));
  }
  ApplyEdits(model, "arrange", edits);
  fitted_ = false;
}

void GraphEditor::Fit(const Widget& view) {
  const GraphDoc* d = Doc();
  fitted_ = true;
  if (!d || d->graph->nodes.empty()) { zoom = 1; panX = 24; panY = 24; return; }
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (const GraphNode& n : d->graph->nodes) {
    if (n.fn != fn_) continue;
    float w = kNodeW, h = kHead + kPad + 5 * kRow;
    if (n.op == "Note") NoteSize(n, w, h);
    x0 = std::min(x0, n.x);
    y0 = std::min(y0, n.y);
    x1 = std::max(x1, n.x + w);
    y1 = std::max(y1, n.y + h);
  }
  const float vw = std::max(view.w - (listOpen ? kListW : 0.f), 100.f) - 48, vh = std::max(view.h - barH_, 100.f) - 48;
  zoom = std::clamp(std::min(vw / std::max(x1 - x0, 1.f), vh / std::max(y1 - y0, 1.f)), kMinZoom, 1.f);
  panX = 24 - x0 * zoom;
  panY = 24 - y0 * zoom;
}

// ---------------- menus ----------------
void GraphEditor::OpenAddMenu(UIContext& ui, EditorModel& model, float x, float y, bool boolOnly, const std::string& linkNode, const std::string& linkPin) {
  if (!Doc()) return;
  lib_ = BuildGraphNodeLibrary();
  catalog_.clear();
  const float gx = (x - viewX_ - panX) / zoom, gy = (y - viewY_ - panY) / zoom;
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  if (Doc()->material || Doc()->behavior) { // a material graph or a behavior tree: its nodes by category (the link search and the node list use the same catalog)
    std::string cat;
    for (const Entry& e : Catalog()) {
      if (e.category != cat) { cat = e.category; items.push_back({cat, {}, true, false, "", true}); }
      const std::string op = e.op;
      items.push_back({e.label, [this, &model, op, gx, gy, linkNode, linkPin] { AddNode(model, op, gx, gy, linkNode, linkPin); }, true, false, "", false, e.desc, e.words});
    }
    UIContext::MenuGroups g;
    g.create = std::move(items);
    g.edit.push_back({"노드 정렬", [this, &model] { Arrange(model); }, true, false, {}});
    g.view.push_back({"화면에 맞추기", [this] { fitPending_ = true; }, true, false, "F"});
    ui.OpenGroupedMenu(x, y, std::move(g));
    return;
  }
  auto add = [&](const std::string& label, const std::string& op) { // GX-2: a line about it and its Korean name for the search
    std::string detail, words;
    for (const Entry& e : Catalog())
      if (e.op == op) { detail = e.desc; words = e.words; break; }
    items.push_back({label, [this, &model, op, gx, gy, linkNode, linkPin] { AddNode(model, op, gx, gy, linkNode, linkPin); }, true, false, "", false, detail, words});
  };
  auto head = [&](const char* title) { items.push_back({title, {}, true, false, "", true}); };
  const bool plain = linkNode.empty() && !boolOnly; // a link drag only offers nodes; a right click also edits and views
  if (!boolOnly && linkNode.empty())
    items.push_back({"메모 상자", [this, &model, gx, gy] { selected_.clear(); AddNote(model, "메모", gx, gy); }, true, false, "C"});
  if (!boolOnly) {
    head("이벤트");
    for (const char* op : {"Event.Start", "Event.Update", "Event.FixedUpdate", "Event.OnCollisionEnter", "Event.OnCollisionExit", "Event.OnTriggerEnter", "Event.OnTriggerExit", "Event.OnNavArrived", "Event.OnNavFailed", "Event.OnTargetSeen", "Event.OnTargetLost", "Event.OnNoiseHeard"}) add(op, op);
    head("흐름");
    for (const char* op : {"Branch", "For", "Set", "Log"}) add(op, op);
  }
  head(boolOnly ? "값 (true / false)" : "연산");
  for (const GraphOpInfo& o : GraphOps())
    if (!boolOnly || o.boolOut) add(o.Label(), o.op);
  if (!boolOnly) {
    head("값");
    add("Expr  (식)", "Expr");
  }
  head("쉬운 API (C#, Lua와 같은 이름)");
  for (const GraphApiInfo& a : GraphApiNodes()) {
    const bool boolOut = a.result == "pressed" || a.result == "released" || a.result == "down";
    if (!boolOnly || boolOut) add(a.name, a.op);
  }
  bool header = false;
  for (const GraphNodeDesc& n : lib_) {
    bool boolOut = false;
    for (const GraphPin& p : n.outputs) boolOut |= p.type == "bool";
    if (boolOnly && !boolOut) continue;
    if (!header) { head("컴포넌트 함수와 필드"); header = true; }
    add(n.id, n.id);
  }
  if (!plain) {
    ui.OpenMenu(x, y, std::move(items), true);
    return;
  }
  UIContext::MenuGroups g;
  g.create = std::move(items);
  EditorModel* m = &model;
  g.edit.push_back({"노드 정렬", [this, m] { Arrange(*m); }, true, false, {}});
  g.view.push_back({"화면에 맞추기", [this] { fitPending_ = true; }, true, false, "F"});
  ui.OpenGroupedMenu(x, y, std::move(g));
}

void GraphEditor::OpenFileMenu(UIContext& ui, EditorModel& model, float x, float y) {
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  if (model.assets) {
    for (const AssetRecord* r : model.assets->All()) {
      const std::string& p = r->path;
      const bool mat = p.size() > 9 && p.compare(p.size() - 9, 9, ".material") == 0; // a material is a graph too
      const bool tree = p.size() > 6 && p.compare(p.size() - 6, 6, ".btree") == 0;    // and a behavior tree (AI-2)
      if (!mat && !tree && (p.size() < 6 || p.compare(p.size() - 6, 6, ".graph") != 0 || (p.size() > 10 && p.compare(p.size() - 10, 10, ".animgraph") == 0))) continue;
      items.push_back({p, [this, &model, p] { Open(model, p); }, true, doc_ == p});
    }
    items.push_back({"새 그래프 만들기", [this, &model] {
      std::string name = "NewGraph.graph";
      for (int i = 2; model.assets->ByPath(name); ++i) name = std::format("NewGraph{}.graph", i);
      if (!Open(model, name, true)) return;
      Doc()->rev = 1; // a new file: Save writes it
      Doc()->savedRev = 0;
    }});
    items.push_back({"새 행동 트리 만들기", [this, &model] {
      std::string name = "NewTree.btree";
      for (int i = 2; model.assets->ByPath(name); ++i) name = std::format("NewTree{}.btree", i);
      if (!Open(model, name, true)) return;
      Doc()->rev = 1;
      Doc()->savedRev = 0;
    }});
  } else items.push_back({"열린 프로젝트가 없습니다", {}, false});
  ui.OpenMenu(x, y, std::move(items));
}

// ---------------- events ----------------
void GraphEditor::Commit(EditorModel& model) {
  if (!edit_.active) return;
  const Edit e = edit_;
  edit_ = {};
  SetInput(model, e.node, e.pin, e.text);
}

void GraphEditor::HandleEvents(std::vector<InputEvent>& events, const Widget& view, EditorModel& model, UIContext& ui) {
  if (fitPending_) { fitPending_ = false; Fit(view); } // asked by the right-click menu
  using T = InputEvent::Type;
  Layout(view);
  const bool open = Doc() != nullptr;
  for (size_t i = 0; i < events.size();) {
    const InputEvent& e = events[i];
    const bool mouse = e.type == T::MouseDown || e.type == T::MouseUp || e.type == T::MouseMove || e.type == T::Wheel;
    const bool overView = In(e.x, e.y, view.x, view.y, view.w, view.h);
    bool used = false;
    if (ui.MenuOpen() && mouse && drag_ == Drag::None) { ++i; continue; } // an open list owns the mouse
    if (open && ListEvent(e, view, model, ui)) { events.erase(events.begin() + (std::ptrdiff_t)i); continue; } // GX-2: the node list on the left
    if (open && mouse && ui.MenuOpen() == false && PreviewEvent(e)) { events.erase(events.begin() + (std::ptrdiff_t)i); continue; }
    if (open && mouse && ui.MenuOpen() == false) { // GX-3: the small map: a press or a drag in it moves the view
      const MiniMap mm = Mini();
      bool took = false;
      if (mm.on && mmDrag_ && e.type == T::MouseMove) { MinimapPan(e.x, e.y); took = true; }
      else if (mmDrag_ && e.type == T::MouseUp) { mmDrag_ = false; took = true; }
      else if (mm.on && e.type == T::MouseDown && e.button == 1 && drag_ == Drag::None && In(e.x, e.y, mm.x, mm.y, mm.w, mm.h)) { mmDrag_ = true; MinimapPan(e.x, e.y); took = true; }
      if (took) { events.erase(events.begin() + (std::ptrdiff_t)i); continue; }
    }
    if (mouse && !overView && drag_ == Drag::None) { ++i; continue; }
    switch (e.type) {
      case T::MouseMove: {
        const float dx = e.x - mouseX_, dy = e.y - mouseY_;
        mouseX_ = e.x;
        mouseY_ = e.y;
        if (drag_ == Drag::Pan) { panX += dx; panY += dy; }
        else if (drag_ == Drag::Nodes) { dragDx_ = (e.x - downX_) / zoom; dragDy_ = (e.y - downY_) / zoom; }
        else if (drag_ == Drag::NoteSize) {
          sizeW_ = std::max(140.f, std::round(sizeW0_ + (e.x - downX_) / zoom));
          sizeH_ = std::max(80.f, std::round(sizeH0_ + (e.y - downY_) / zoom));
        }
        used = drag_ != Drag::None;
        break;
      }
      case T::MouseDown: {
        used = true;
        mouseX_ = e.x;
        mouseY_ = e.y;
        downX_ = e.x;
        downY_ = e.y;
        const float bx = e.x, by = e.y;
        if (e.button == 1 && by >= view.y + barH_ && Doc()) { // a second click on a call, at once: into its function
          const Hit h = HitTest(bx, by);
          const GraphNode* n = h.kind == PartKind::Header || h.kind == PartKind::Body ? Doc()->graph->Find(h.node) : nullptr;
          const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
          if (n && n->op.rfind("Call.", 0) == 0 && clicked_ == n->id && now - clickedAt_ < 0.45) {
            if (edit_.active) Commit(model);
            const std::string callee = n->op.substr(5);
            clicked_.clear();
            EnterFunction(callee);
            break;
          }
          clicked_ = n ? n->id : std::string();
          clickedAt_ = now;
        }
        if (by < view.y + barH_) { // the toolbar
          if (edit_.active) Commit(model);
          for (const Control& c : controls_)
            if (In(bx, by, c.x, c.y, c.w, c.h)) {
              if (c.name == "file") OpenFileMenu(ui, model, c.x, c.y + c.h);
              else if (c.name == "save") Save(model);
              else if (c.name == "back") EnterFunction({});
              else if (c.name == "find" && open) OpenFindMenu(ui, model, c.x, c.y + c.h);
              else if (c.name == "fit") Fit(view);
              else if (c.name == "menu") OpenMoreMenu(ui, model, c.x, c.y + c.h);
              else if (c.name == "watch") OpenWatchMenu(ui, model, c.x, c.y + c.h); // GX-1b
              else if (c.name == "step" && history && history->step) history->step();
              else if (c.name == "continue" && history && history->resume) history->resume();
            }
          break;
        }
        if (!open) { OpenFileMenu(ui, model, bx, by); break; }
        if (e.button == 2 || (e.button == 1 && spaceHeld_)) { drag_ = Drag::Pan; break; }
        if (e.button == 3) { rightPan_ = true; drag_ = Drag::Pan; break; } // a right click without movement opens the menu on release
        if (e.button != 1) break;
        if (edit_.active) Commit(model);
        const Hit h = HitTest(bx, by);
        noteClick_.clear();
        if (h.kind == PartKind::Break) { ToggleBreakpoint(h.node); break; }
        if (h.kind == PartKind::NoteCorner) {
          if (const GraphNode* n = Doc()->graph->Find(h.node)) {
            NoteSize(*n, sizeW0_, sizeH0_);
            sizeW_ = sizeW0_;
            sizeH_ = sizeH0_;
            sizing_ = h.node;
            selected_ = {h.node};
            drag_ = Drag::NoteSize;
          }
          break;
        }
        if (h.kind == PartKind::NoteHead) { // the title: select, drag what is inside with it, a second click renames
          if (e.ctrl || e.shift) {
            if (!selected_.erase(h.node)) selected_.insert(h.node);
          } else if (selected_.size() == 1 && selected_.count(h.node)) noteClick_ = h.node;
          else selected_ = {h.node};
          drag_ = Drag::Nodes;
          dragDx_ = dragDy_ = 0;
          CarryInside();
          break;
        }
        if (h.kind == PartKind::OutDot || h.kind == PartKind::ExecOut) { drag_ = Drag::Wire; wireFrom_ = h; wireDetach_ = {}; break; }
        if (h.kind == PartKind::InDot || h.kind == PartKind::ExecIn) { // a connected input: pick the wire up
          const GraphNode* n = Doc()->graph->Find(h.node);
          bool connected = false;
          if (n && h.kind == PartKind::ExecIn && !n->after.empty()) {
            const std::string from = n->after.substr(0, n->after.find('.'));
            wireFrom_ = {PartKind::ExecOut, from, n->after.find('.') == std::string::npos ? "then" : n->after.substr(n->after.find('.') + 1)};
            connected = Doc()->graph->Find(from) != nullptr;
          } else if (n && h.kind == PartKind::InDot)
            if (const GraphNodeIn* in = n->Input(h.pin)) {
              const std::string from = in->text.substr(0, in->text.find('.'));
              if (const GraphNode* src = Doc()->graph->Find(from)) {
                const Spec& ss = SpecOf(*src);
                const std::string pin = in->text.find('.') == std::string::npos ? (ss.out.empty() ? "" : ss.out[0]) : in->text.substr(in->text.find('.') + 1);
                wireFrom_ = {PartKind::OutDot, from, pin};
                connected = true;
              }
            }
          if (connected) { drag_ = Drag::Wire; wireDetach_ = h; }
          else if (h.kind == PartKind::InDot || h.kind == PartKind::ExecIn) { drag_ = Drag::Wire; wireFrom_ = h; wireDetach_ = {}; } // from an input back to a node
          break;
        }
        if (h.kind == PartKind::InField) {
          const GraphNode* n = Doc()->graph->Find(h.node);
          const GraphNodeIn* in = n ? n->Input(h.pin) : nullptr;
          edit_ = {true, h.node, h.pin, in ? in->text : std::string()};
          selected_ = {h.node};
          break;
        }
        if (h.kind == PartKind::Plus) {
          const GraphNode* n = Doc()->graph->Find(h.node);
          if (n) {
            std::string pin = "v";
            for (int k = 2; n->Input(pin); ++k) pin = std::format("v{}", k);
            SetInput(model, h.node, pin, "0");
          }
          break;
        }
        if (h.kind == PartKind::Header || h.kind == PartKind::Body) {
          if (e.ctrl || e.shift) {
            if (!selected_.erase(h.node)) selected_.insert(h.node);
          } else if (!selected_.count(h.node)) selected_ = {h.node};
          drag_ = Drag::Nodes;
          dragDx_ = dragDy_ = 0;
          CarryInside();
          break;
        }
        if (!e.ctrl && !e.shift) selected_.clear();
        drag_ = Drag::Box;
        break;
      }
      case T::MouseUp: {
        used = drag_ != Drag::None;
        const float moved = std::fabs(e.x - downX_) + std::fabs(e.y - downY_);
        switch (drag_) {
          case Drag::Pan:
            if (rightPan_ && moved < 4) OpenAddMenu(ui, model, e.x, e.y);
            rightPan_ = false;
            break;
          case Drag::Nodes:
            if (moved >= 3) {
              std::vector<std::pair<std::string, std::string>> edits;
              std::set<std::string> all = selected_;
              all.insert(carried_.begin(), carried_.end());
              for (const std::string& id : all)
                if (const GraphNode* n = Doc()->graph->Find(id); n && n->raw.empty()) {
                  GraphNode c = *n;
                  c.x = std::round(n->x + dragDx_);
                  c.y = std::round(n->y + dragDy_);
                  c.hasPos = true;
                  edits.emplace_back(id, Graph::NodeLine(c));
                }
              drag_ = Drag::None; // the layout below must not add the offset again
              ApplyEdits(model, "move", edits);
            } else if (!noteClick_.empty()) { // a click on the title of the selected note: rename it
              const GraphNode* n = Doc()->graph->Find(noteClick_);
              const GraphNodeIn* in = n ? n->Input("text") : nullptr;
              edit_ = {true, noteClick_, "text", in ? in->text : std::string()};
            }
            dragDx_ = dragDy_ = 0;
            carried_.clear();
            noteClick_.clear();
            break;
          case Drag::NoteSize:
            if (moved >= 2)
              if (const GraphNode* n = Doc()->graph->Find(sizing_)) {
                GraphNode c = *n;
                for (const auto& [pin, v] : {std::pair<const char*, float>{"w", sizeW_}, {"h", sizeH_}}) {
                  auto it = std::find_if(c.in.begin(), c.in.end(), [&](const GraphNodeIn& i) { return i.pin == pin; });
                  if (it == c.in.end()) { c.in.push_back({}); it = c.in.end() - 1; it->pin = pin; }
                  it->text = std::format("{}", v);
                }
                drag_ = Drag::None;
                ApplyEdits(model, "resize " + sizing_, {{sizing_, Graph::NodeLine(c)}});
              }
            sizing_.clear();
            break;
          case Drag::Box: {
            const float x0 = std::min(downX_, e.x), x1 = std::max(downX_, e.x), y0 = std::min(downY_, e.y), y1 = std::max(downY_, e.y);
            if (moved >= 3) {
              for (const NL& l : vis_)
                if (l.x < x1 && l.x + l.w > x0 && l.y < y1 && l.y + l.h > y0) selected_.insert(l.node->id);
              for (const NoteL& n : notes_) // a note only when the box holds all of it
                if (n.x >= x0 && n.y >= y0 && n.x + n.w <= x1 && n.y + n.h <= y1) selected_.insert(n.node->id);
            }
            break;
          }
          case Drag::Wire: {
            const Hit t = HitTest(e.x, e.y);
            GraphDoc* d = Doc();
            std::map<std::string, GraphNode> changed; // node copies edited by this drop, in one undo step
            auto copy = [&](const std::string& id) -> GraphNode* {
              auto it = changed.find(id);
              if (it != changed.end()) return &it->second;
              const GraphNode* n = d->graph->Find(id);
              return n && n->raw.empty() ? &(changed[id] = *n) : nullptr;
            };
            if (wireDetach_.kind == PartKind::ExecIn) { if (GraphNode* n = copy(wireDetach_.node)) n->after.clear(); }
            if (wireDetach_.kind == PartKind::InDot)
              if (GraphNode* n = copy(wireDetach_.node))
                std::erase_if(n->in, [&](const GraphNodeIn& i) { return i.pin == wireDetach_.pin; });
            if (wireFrom_.kind == PartKind::InDot) { // a wire dragged out of an input: onto a value dot, or the empty canvas
              if (t.kind == PartKind::OutDot && t.node != wireFrom_.node) {
                if (const GraphNode* src = d->graph->Find(t.node))
                  if (GraphNode* n = copy(wireFrom_.node)) {
                    const Spec& ss = SpecOf(*src);
                    const std::string ref = ss.out.empty() || ss.out[0] == t.pin ? t.node : t.node + "." + t.pin;
                    auto it = std::find_if(n->in.begin(), n->in.end(), [&](const GraphNodeIn& i) { return i.pin == wireFrom_.pin; });
                    if (it == n->in.end()) {
                      GraphNodeIn in;
                      in.pin = wireFrom_.pin;
                      in.text = ref;
                      n->in.push_back(std::move(in));
                    } else it->text = ref;
                  }
              } else if (t.kind == PartKind::None) {
                const Hit from = wireFrom_;
                drag_ = Drag::None;
                wireFrom_ = wireDetach_ = {};
                OpenLinkMenu(ui, model, e.x, e.y, from.node, from.pin, LinkSide::In); // GX-2: only what can join this pin
                break;
              }
            } else if (wireFrom_.kind == PartKind::ExecIn) { // an exec input let go: onto an exec output, or the empty canvas
              if (t.kind == PartKind::ExecOut && t.node != wireFrom_.node) {
                if (GraphNode* n = copy(wireFrom_.node)) n->after = t.pin == "then" ? t.node : t.node + "." + t.pin;
              } else if (t.kind == PartKind::None) {
                const Hit from = wireFrom_;
                drag_ = Drag::None;
                wireFrom_ = wireDetach_ = {};
                OpenLinkMenu(ui, model, e.x, e.y, from.node, "", LinkSide::ExecIn);
                break;
              }
            } else if (wireFrom_.kind == PartKind::ExecOut) {
              const GraphNode* dst = t.node.empty() ? nullptr : d->graph->Find(t.node);
              const bool ok = dst && SpecOf(*dst).execIn && t.node != wireFrom_.node;
              if (ok) {
                if (GraphNode* n = copy(t.node)) n->after = wireFrom_.pin == "then" ? wireFrom_.node : wireFrom_.node + "." + wireFrom_.pin;
              } else if (t.kind == PartKind::None && wireDetach_.kind == PartKind::None) { // GX-2: a new wire let go on the empty canvas
                const Hit from = wireFrom_;
                drag_ = Drag::None;
                wireFrom_ = wireDetach_ = {};
                OpenLinkMenu(ui, model, e.x, e.y, from.node, from.pin, LinkSide::ExecOut);
                break;
              }
            } else if (wireFrom_.kind == PartKind::OutDot && t.kind == PartKind::None && wireDetach_.kind == PartKind::None) {
              const Hit from = wireFrom_;
              drag_ = Drag::None;
              wireFrom_ = wireDetach_ = {};
              OpenLinkMenu(ui, model, e.x, e.y, from.node, from.pin, LinkSide::Out);
              break;
            } else if (wireFrom_.kind == PartKind::OutDot && (t.kind == PartKind::InDot || t.kind == PartKind::InField) && t.node != wireFrom_.node) {
              if (const GraphNode* src = d->graph->Find(wireFrom_.node))
                if (GraphNode* n = copy(t.node)) {
                  const Spec& ss = SpecOf(*src);
                  const std::string ref = ss.out.empty() || ss.out[0] == wireFrom_.pin ? wireFrom_.node : wireFrom_.node + "." + wireFrom_.pin;
                  auto it = std::find_if(n->in.begin(), n->in.end(), [&](const GraphNodeIn& i) { return i.pin == t.pin; });
                  if (it == n->in.end()) {
                    GraphNodeIn in;
                    in.pin = t.pin;
                    in.text = ref;
                    n->in.push_back(std::move(in));
                  } else it->text = ref;
                }
            }
            std::vector<std::pair<std::string, std::string>> edits;
            for (const auto& [id, n] : changed) edits.emplace_back(id, Graph::NodeLine(n));
            drag_ = Drag::None;
            ApplyEdits(model, "wire", edits);
            wireFrom_ = wireDetach_ = {};
            break;
          }
          default: break;
        }
        drag_ = Drag::None;
        break;
      }
      case T::Wheel:
        if (open && overView && e.y >= view.y + barH_) {
          const float nz = std::clamp(zoom * std::pow(1.1f, e.wheel), kMinZoom, kMaxZoom);
          const float gx = (e.x - viewX_ - panX) / zoom, gy = (e.y - viewY_ - panY) / zoom;
          zoom = nz;
          panX = e.x - viewX_ - gx * nz;
          panY = e.y - viewY_ - gy * nz;
          used = true;
        }
        break;
      case T::Text:
        if (edit_.active) { edit_.text += e.text; used = true; }
        break;
      case T::KeyUp:
        if (e.key == Key::Space) { spaceHeld_ = false; used = true; }
        break;
      case T::KeyDown: {
        const bool inView = In(mouseX_, mouseY_, view.x, view.y, view.w, view.h);
        if (edit_.active) {
          used = true;
          if (e.key == Key::Enter) Commit(model);
          else if (e.key == Key::Escape) edit_ = {};
          else if (e.key == Key::Backspace) {
            while (!edit_.text.empty() && ((unsigned char)edit_.text.back() & 0xC0) == 0x80) edit_.text.pop_back();
            if (!edit_.text.empty()) edit_.text.pop_back();
          } else if (e.key == Key::V && e.ctrl) {
            std::string c = ui.Clipboard();
            if (const size_t nl = c.find_first_of("\r\n"); nl != std::string::npos) c.resize(nl);
            edit_.text += c;
          } else if (e.key == Key::Tab || e.key == Key::Left || e.key == Key::Right || e.key == Key::Up || e.key == Key::Down) used = true;
          else used = e.ctrl ? false : true;
          break;
        }
        if (!open || !inView) break;
        if (e.key == Key::S && e.ctrl) Save(model); // the scene saves too (the event stays for the shortcut)
        else if (e.key == Key::Space) { spaceHeld_ = true; used = true; }
        else if (e.key == Key::Delete && !selected_.empty()) { DeleteSelected(model); used = true; }
        else if (e.key == Key::A && e.ctrl) {
          for (const GraphNode& n : Doc()->graph->nodes)
            if (n.fn == fn_) selected_.insert(n.id);
          used = true;
        } else if (e.key == Key::F && !e.ctrl) { Fit(view); used = true; }
        else if (e.key == Key::C && !e.ctrl && !e.alt) { // GX-1b: a note around the selection (or at the pointer)
          AddNote(model, "메모", std::round((mouseX_ - viewX_ - panX) / zoom), std::round((mouseY_ - viewY_ - panY) / zoom));
          used = true;
        } else if (e.key == Key::F9 && !selected_.empty()) {
          for (const std::string& id : std::set<std::string>(selected_)) ToggleBreakpoint(id);
          used = true;
        }
        else if (e.key == Key::Escape && drag_ != Drag::None) { drag_ = Drag::None; dragDx_ = dragDy_ = 0; wireFrom_ = wireDetach_ = {}; carried_.clear(); sizing_.clear(); routesDirty_ = true; used = true; }
        break;
      }
      default: break;
    }
    if (used) events.erase(events.begin() + (std::ptrdiff_t)i);
    else ++i;
  }
  if (drag_ != Drag::None || edit_.active) Layout(view);
}

// ---------------- drawing ----------------
void GraphEditor::Draw(Widget& w, UIContext& ui, EditorModel& model) {
  const auto started = std::chrono::steady_clock::now();
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("label", 12);
  GraphDoc* d = Doc();
  // toolbar: the buttons are listed first, so the bar can take as many rows as a narrow view needs (nothing is cut off)
  struct Btn { std::string name, text; bool enabled, primary; };
  std::vector<Btn> btns;
  {
    const bool narrowBar = w.w < 520;
    std::string base = doc_;
    if (narrowBar) base = base.substr(base.find_last_of('/') == std::string::npos ? 0 : base.find_last_of('/') + 1);
    const std::string name = doc_.empty() ? std::string("그래프 선택 …") : "그래프 › " + base + (d && d->Dirty() ? " ●" : "") + " …"; // the path: what is open
    btns.push_back({"file", fn_.empty() ? name : name + "  › " + fn_, true, false});
    if (!fn_.empty()) btns.push_back({"back", "← 이벤트 그래프", true, false});
    btns.push_back({"save", "저장", d != nullptr, d && d->Dirty()});
    btns.push_back({"find", "찾기", d != nullptr, false});
    btns.push_back({"fit", "맞추기", d != nullptr, false});
    if (d && trace && !targets_.empty()) { // GX-1b: which object's run is drawn
      std::string watching;
      for (const auto& [id, nm] : targets_)
        if (id == trace->object) watching = nm;
      btns.push_back({"watch", watching.empty() ? std::string("볼 대상 ▼") : "보는 중: " + watching + " ▼", true, false});
    }
    if (held_) {
      btns.push_back({"step", "한 노드 F10", true, false});
      btns.push_back({"continue", "계속 F5", true, false});
    }
    btns.push_back({"menu", "메뉴 ▼", true, false});
  }
  int rows = 1;
  {
    float x = w.x + 8;
    for (const Btn& bt : btns) {
      const float bw = ui.Measure(fs, bt.text) + 20;
      if (x + bw > w.x + w.w - 6 && x > w.x + 8) { ++rows; x = w.x + 8; }
      x += bw + 6;
    }
  }
  barH_ = kBar * (float)rows;
  Layout(w);
  UpdateLive(model); // GX-1b: the played frame to draw, if this graph is the watched one
  taken_ = chips_ = chipsOver_ = ghosts_ = 0;
  wireChips_.clear();
  symbols_.clear();
  b.Rect(w.x, w.y, w.w, w.h, t.C("ground"));

  controls_.clear();
  b.Rect(w.x, w.y, w.w, barH_, t.C("panel"));
  b.Rect(w.x, w.y + barH_ - 1, w.w, 1, t.C("line"));
  float cx = w.x + 8, rowY = w.y;
  for (const Btn& bt : btns) {
    const float bw = ui.Measure(fs, bt.text) + 20, bh = 22;
    if (cx + bw > w.x + w.w - 6 && cx > w.x + 8) { cx = w.x + 8; rowY += kBar; }
    const float by = rowY + (kBar - bh) * 0.5f;
    const bool hot = bt.enabled && In(mouseX_, mouseY_, cx, by, bw, bh);
    b.Rect(cx, by, bw, bh, bt.primary && bt.enabled ? t.C("selection") : hot ? t.C("raise-hover") : t.C("raise"), t.N("radius-sm", 3), 1, bt.primary && bt.enabled ? t.C("accent") : hot ? t.C("fg-faint") : t.C("line-strong"));
    ui.Text(cx + 10, by + (bh - fs) * 0.5f - 1, fs, bt.enabled ? t.C("fg") : t.C("fg-dim"), bt.text); // (lit = something to save: light letters on the selection colour)
    controls_.push_back({bt.name, cx, by, bw, bh});
    cx += bw + 6;
  }
  if (d) { // the zoom and node count, if there is room on the last row
    const std::string info = std::format("{}%   노드 {}{}", (int)std::round(zoom * 100), d->graph->nodes.size(), ErrorNodes() ? std::format("   오류 {}", ErrorNodes()) : "");
    if (cx + 6 + ui.Measure(fs, info) < w.x + w.w - 6) ui.Text(cx + 6, rowY + (kBar - fs) * 0.5f - 1, fs, ErrorNodes() ? t.C("axis-x") : t.C("fg-dim"), info);
  }
  if (!error_.empty()) ui.Text(std::max(w.x + 8, w.x + w.w - ui.Measure(fs, error_) - 10), w.y + barH_ - kBar + (kBar - fs) * 0.5f - 1, fs, t.C("axis-x"), error_); // (the last row)

  b.PushClip(viewX_, viewY_, viewW_, viewH_);
  b.Rect(viewX_, viewY_, viewW_, viewH_, t.C("canvas"));
  if (!d) {
    const char* msg = "그래프 파일(.graph)을 열거나 새로 만드세요";
    ui.Text(w.x + (w.w - ui.Measure(fs + 2, msg)) * 0.5f, w.y + w.h * 0.5f - 10, fs + 2, t.C("fg-dim"), msg);
    b.PopClip();
    return;
  }
  // grid
  const float step = 24 * zoom;
  if (step > 6) {
    // Faint dots on a 24-unit lattice (design A): quieter than any wire.
    const Color g = A(t.C("line-strong"), 0.55f);
    for (float y = viewY_ + std::fmod(panY, step); y < viewY_ + viewH_; y += step)
      for (float x = viewX_ + std::fmod(panX, step); x < viewX_ + viewW_; x += step) b.Rect(x - 1, y - 1, 2, 2, g, 1);
  }
  DrawNotes(b, ui, t, std::max(6.f, fs * zoom)); // behind the wires and nodes
  // wires: routed once per change (RebuildRoutes); the one under the pointer, and the ones touching a hovered pin or node, are bright
  wires_ = 0;
  auto find = [&](const std::string& id) -> const NL* {
    for (const NL& l : vis_)
      if (l.node->id == id) return &l;
    return nullptr;
  };
  const float th = std::max(1.f, 2.f * zoom);
  auto toX = [&](float gx) { return viewX_ + panX + gx * zoom; };
  auto toY = [&](float gy) { return viewY_ + panY + gy * zoom; };
  hoverRoute_ = -1;
  hoverWire_.clear();
  hoverNodes_.clear();
  const bool canHover = drag_ == Drag::None && !ui.MenuOpen() && !edit_.active && In(mouseX_, mouseY_, viewX_, viewY_, viewW_, viewH_);
  const Hit hh = canHover ? HitTest(mouseX_, mouseY_) : Hit{};
  if (canHover && hh.kind == PartKind::None) { // the wire under the pointer: bounding box first, then the distance to each run
    float best = 6.f;
    for (size_t i = 0; i < routes_.size(); ++i) {
      const WirePath& pa = routes_[i].path;
      float lx = 1e9f, hx = -1e9f, ly = 1e9f, hy = -1e9f;
      for (const auto& pt : pa) { lx = std::min(lx, pt.first); hx = std::max(hx, pt.first); ly = std::min(ly, pt.second); hy = std::max(hy, pt.second); }
      if (mouseX_ < toX(lx) - 6 || mouseX_ > toX(hx) + 6 || mouseY_ < toY(ly) - 6 || mouseY_ > toY(hy) + 6) continue;
      for (size_t k = 1; k < pa.size(); ++k) { // axis-aligned runs: the distance is simple
        const float ax = toX(pa[k - 1].first), ay = toY(pa[k - 1].second), bx = toX(pa[k].first), by = toY(pa[k].second);
        const float qx = std::clamp(mouseX_, std::min(ax, bx), std::max(ax, bx)), qy = std::clamp(mouseY_, std::min(ay, by), std::max(ay, by));
        const float dist = std::hypot(mouseX_ - qx, mouseY_ - qy);
        if (dist < best) { best = dist; hoverRoute_ = (int)i; }
      }
    }
    if (hoverRoute_ >= 0) {
      const Route& r = routes_[(size_t)hoverRoute_];
      hoverNodes_ = {r.src, r.dst};
      hoverWire_ = r.src + "->" + r.dst;
    }
  }
  hotRoutes_.clear();
  std::vector<char> hot(routes_.size(), 0);
  for (size_t i = 0; i < routes_.size(); ++i) {
    const Route& r = routes_[i];
    bool h = (int)i == hoverRoute_;
    switch (hh.kind) {
      case PartKind::OutDot:
      case PartKind::ExecOut: h |= r.src == hh.node && r.srcPin == hh.pin; break;
      case PartKind::InDot: h |= r.dst == hh.node && r.dstPin == hh.pin; break;
      case PartKind::ExecIn: h |= r.dst == hh.node && r.dstPin.empty(); break;
      case PartKind::Header:
      case PartKind::Body: h |= r.src == hh.node || r.dst == hh.node; break;
      default: break;
    }
    hot[i] = h;
    if (h) hotRoutes_.insert(std::format("{}|{}|{}|{}", r.src, r.srcPin, r.dst, r.dstPin));
  }
  for (int pass = 0; pass < 2; ++pass) // the bright ones last, on top
    for (size_t i = 0; i < routes_.size(); ++i) {
      if ((hot[i] != 0) != (pass == 1)) continue;
      const Route& r = routes_[i];
      const bool exec = r.dstPin.empty();
      // design A: the colour of what flows; GX-1b: while live, the exec lines of the shown frame thick, the rest grey
      const bool ran = exec && live_ && live_->Took(r.src, r.srcPin, r.dst);
      taken_ += ran ? 1 : 0;
      float thick = (exec ? th * 1.4f : th) * (hot[i] ? 1.8f : 1.f);
      Color c = TypeColor(r.type);
      if (live_ && exec) {
        if (ran) thick = std::max(thick, th * 2.6f);
        else c = Color{0x5a / 255.f, 0x5a / 255.f, 0x5a / 255.f, 1};
      }
      if (hot[i]) c = {c.r + (1 - c.r) * 0.35f, c.g + (1 - c.g) * 0.35f, c.b + (1 - c.b) * 0.35f, 1};
      const WirePath& pa = r.path;
      bool onScreen = false;
      std::vector<std::pair<float, float>> sp;
      sp.reserve(pa.size());
      for (const auto& q : pa) sp.push_back({toX(q.first), toY(q.second)});
      float lx = 1e9f, hx = -1e9f, ly = 1e9f, hy = -1e9f;
      for (const auto& [qx, qy] : sp) { lx = std::min(lx, qx); hx = std::max(hx, qx); ly = std::min(ly, qy); hy = std::max(hy, qy); }
      onScreen = hx >= viewX_ && lx <= viewX_ + viewW_ && hy >= viewY_ && ly <= viewY_ + viewH_;
      if (onScreen) { // only the runs inside the view: a long wire of a big graph is mostly outside it
        sp = nodestyle::RoundedPath(sp, 24.f * zoom);
        std::vector<std::pair<float, float>> part;
        for (size_t k = 1; k < sp.size(); ++k) {
          const auto [ax, ay] = sp[k - 1];
          const auto [bx, by] = sp[k];
          if (std::max(ax, bx) >= viewX_ && std::min(ax, bx) <= viewX_ + viewW_ && std::max(ay, by) >= viewY_ && std::min(ay, by) <= viewY_ + viewH_) {
            if (part.empty()) part.push_back(sp[k - 1]);
            part.push_back(sp[k]);
          } else if (!part.empty()) {
            nodestyle::Wire(b, part, 0, thick, c);
            part.clear();
          }
        }
        if (!part.empty()) nodestyle::Wire(b, part, 0, thick, c);
      }
      wires_ += onScreen ? 1 : 0;
      if (live_ && !exec && onScreen && zoom >= 0.35f) { // the value that went along it, half way
        const std::string* v = live_->Value(r.dst + "." + r.dstPin);
        if (!v) v = live_->Value(r.src + "." + r.srcPin);
        if (!v) v = live_->Value(r.src);
        if (v) {
          float total = 0;
          for (size_t k = 1; k < sp.size(); ++k) total += std::hypot(sp[k].first - sp[k - 1].first, sp[k].second - sp[k - 1].second);
          float half = total * 0.5f;
          for (size_t k = 1; k < sp.size(); ++k) {
            const float len = std::hypot(sp[k].first - sp[k - 1].first, sp[k].second - sp[k - 1].second);
            if (half <= len && len > 0) {
              const float u = half / len;
              std::string chip = GraphValueChip(*v);
              if (r.type == "bool" && (chip == "1" || chip == "0")) chip = chip == "1" ? "True" : "False";
              wireChips_.push_back({sp[k - 1].first + (sp[k].first - sp[k - 1].first) * u, sp[k - 1].second + (sp[k].second - sp[k - 1].second) * u, chip});
              break;
            }
            half -= len;
          }
        }
      }
    }
  // nodes
  running_.clear(); // while playing: the branch the tree of this file is running (the selected object's, else the first one's)
  if (const BtWorld* trees = d->behavior && model.playing ? BtWorld::Current() : nullptr) running_ = trees->RunningIn(doc_, model.Selected());
  const bool lod = !nodestyle::ShowLabels(zoom);
  const float nfs = std::max(6.f, nodestyle::LabelSize(ui, zoom));
  // what is connected, looked up once: asking every node for every pin is slow in a big graph
  std::unordered_set<std::string> ids, execFrom, readFrom;
  if (!lod)
    for (const GraphNode& m : d->graph->nodes) {
      ids.insert(m.id);
      if (!m.after.empty()) execFrom.insert(m.after);
      for (const GraphNodeIn& in : m.in) readFrom.insert(in.text);
    }
  for (const NL& l : vis_) {
    const GraphNode& n = *l.node;
    const Spec& s = *l.spec;
    const bool sel = selected_.count(n.id) > 0, bad = !n.error.empty();
    nodestyle::Marks marks{sel, hoverNodes_.count(n.id) > 0, bad,
                           d->behavior && std::find(running_.begin(), running_.end(), n.id) != running_.end()}; // the running tree branch (AI-2)
    const nodestyle::Kind kind = n.op == "Mat.Output" || n.op == "Mat.Particle" ? nodestyle::Kind::Output : s.kind == 0 ? nodestyle::Kind::Event
                                 : s.kind == 1 ? nodestyle::Kind::Flow : s.kind == 3 ? nodestyle::Kind::Value : nodestyle::Kind::Function;
    // an operator node is small: only a thin strip of its colour, its symbol says what it is
    const float header = s.compact ? 4 * zoom : kHead * zoom;
    const float execPad = s.execIn ? kLabel : 8;                                                  // room for the exec pin in the header
    const bool thenPin = s.execOut.size() == 1 && s.execOut[0] == "then";
    nodestyle::Node(b, ui, l.x, l.y, l.w, l.h, header, zoom, kind, {}, {}, marks);
    if (!s.compact && nodestyle::ShowTitle(zoom)) {
      const float ts = nodestyle::TitleSize(ui, zoom), is = std::max(6.f, nfs - 1);
      const float left = l.x + execPad * zoom, right = l.x + l.w - (thenPin ? kLabel : 8) * zoom;
      const float infoW = s.info.empty() || lod ? 0.f : ui.Measure(is, s.info);
      const float titleW = right - left - (infoW > 0 ? infoW + 8 * zoom : 0);
      b.PushClip(l.x, l.y, l.w, std::max(header, ts + 2));
      ui.Text(left, l.y + (header - ts) * 0.5f - 1, ts, t.C("fg"), nodestyle::Fit(ui, s.title, ts, std::max(titleW, ui.Measure(ts, s.title) <= right - left ? right - left : titleW)));
      if (infoW > 0 && ui.Measure(ts, s.title) + infoW + 8 * zoom <= right - left) ui.Text(right - infoW, l.y + (header - is) * 0.5f, is, A(t.C("fg"), 0.6f), s.info);
      b.PopClip();
    }
    if (lod) continue; // zoomed out: the box and its title; pins and values would be too small to read
    float px, py;
    const float dr = std::max(3.f, nodestyle::kPinSize * 0.5f * zoom);
    const Color grey{0x5a / 255.f, 0x5a / 255.f, 0x5a / 255.f, 1};
    auto execDot = [&](float x, float y, bool linked, bool dim = false) {
      const bool left = x < l.x + l.w * 0.5f;
      nodestyle::Pin(b, ui, x, y, left ? l.x : l.x + l.w, zoom, nodestyle::PinShape::Exec, dim ? grey : t.C("fg"), linked);
    };
    auto dataDot = [&](float x, float y, bool linked, const std::string& type) {
      const bool left = x < l.x + l.w * 0.5f;
      nodestyle::Pin(b, ui, x, y, left ? l.x : l.x + l.w, zoom, nodestyle::PinShape::Value, TypeColor(type), linked);
    };
    if (PinScreen(l, "", PartKind::ExecIn, px, py)) execDot(px, py, !n.after.empty());
    for (const std::string& p : s.execOut)
      if (PinScreen(l, p, PartKind::ExecOut, px, py)) {
        bool linked = execFrom.count(p == "then" ? n.id : n.id + "." + p) > 0;
        for (const auto& [pin, id] : n.next) linked |= pin == p;
        const bool dim = live_ && live_->Ran(n.id) && !live_->Took(n.id, p); // GX-1b: the side not taken (Branch's False)
        execDot(px, py, linked, dim);
        if (!lod && !thenPin) ui.Text(px - dr - 6 - ui.Measure(nfs, p), py - nfs * 0.5f - 1, nfs, dim ? grey : t.C("fg-dim"), p);
      }
    for (size_t pi = 0; pi < s.out.size(); ++pi)
      if (const std::string& p = s.out[pi]; PinScreen(l, p, PartKind::OutDot, px, py)) {
        const bool linked = readFrom.count(n.id + "." + p) > 0 || (!s.out.empty() && s.out[0] == p && readFrom.count(n.id) > 0);
        dataDot(px, py, linked, pi < s.outType.size() ? s.outType[pi] : "any");
        if (!lod && !(s.kind == 3 && s.plus) && !s.compact) ui.Text(px - dr - 6 - ui.Measure(nfs, p), py - nfs * 0.5f - 1, nfs, t.C("fg-dim"), p);
      }
    for (size_t pi = 0; pi < s.in.size(); ++pi) {
      const std::string& p = s.in[pi];
      if (!PinScreen(l, p, PartKind::InDot, px, py)) continue;
      const GraphNodeIn* in = n.Input(p);
      const bool wired = in && ids.count(in->text.substr(0, in->text.find('.'))) > 0;
      dataDot(px, py, wired, pi < s.inType.size() ? s.inType[pi] : "any");
      if (!lod && !s.compact) ui.Text(l.x + kLabel * zoom, py - nfs * 0.5f - 1, nfs, t.C("fg-dim"), p);
      float left, right;
      FieldSpan(s, left, right);
      const float fx = l.x + left * zoom, fw = (right - left) * zoom;
      if (wired || lod) continue;
      const bool editing = edit_.active && edit_.node == n.id && edit_.pin == p;
      symbols_.push_back({fx, py - kRow * 0.5f * zoom + 2, fw, (kRow - 4) * zoom}); // no value chip may cover it
      b.Rect(fx, py - kRow * 0.5f * zoom + 2, fw, (kRow - 4) * zoom, t.C("sunk"), 2 * zoom, 1, editing ? t.C("focus") : t.C("line-input"));
      b.PushClip(fx + 2, py - kRow * 0.5f * zoom, fw - 4, kRow * zoom);
      const std::string shown = editing ? edit_.text : in ? in->text : "";
      float tx = fx + 4 * zoom;
      if (shown.empty()) ui.Text(tx, py - nfs * 0.5f - 1, nfs, t.C("fg-faint"), "—");
      else {
        const float tw = ui.Measure(nfs, shown);
        if (editing && tw > fw - 12) tx -= tw - (fw - 12); // the end stays in view
        ui.Text(tx, py - nfs * 0.5f - 1, nfs, in && (in->expr.Ok() || d->material || d->behavior) ? t.C("fg") : t.C("axis-x"), shown);
        if (editing) b.Rect(tx + tw + 1, py - nfs * 0.5f - 1, 1, nfs + 2, t.C("focus"));
      }
      b.PopClip();
    }
    if (!lod && s.plus && PinScreen(l, "", PartKind::Plus, px, py)) ui.Text(px, py - nfs * 0.5f - 1, nfs, t.C("fg-faint"), "+ 값 추가");
    if (s.compact) { // the operator, large, in the middle (right of the inputs)
      // a word ("max", "clamp") is set smaller, so that it stays right of the value boxes
      const float room = (kOpW - 72.f - kInset - 8) * zoom, full = nfs * 1.9f;
      const float big = std::min(full, full * room / std::max(1.f, ui.Measure(full, s.symbol))), tw = ui.Measure(big, s.symbol), cxm = l.x + (72.f + (kOpW - 72.f - kInset * 2) * 0.5f) * zoom;
      ui.Text(cxm - tw * 0.5f, l.y + l.h * 0.5f - big * 0.5f - 1, big, bad ? t.C("axis-x") : t.C("fg"), s.symbol);
      symbols_.push_back({cxm - tw * 0.5f, l.y + l.h * 0.5f - big * 0.5f - 1, tw, big});
    }
    if (!n.warning.empty()) { // runs, but: an amber mark on the corner and why at the foot
      const Color amber{0.95f, 0.72f, 0.25f, 1};
      b.Rect(l.x, l.y, l.w, l.h, {0, 0, 0, 0}, std::max(2.f, nodestyle::kRadius * zoom), 1.5f, amber);
      if (!lod) {
        b.PushClip(l.x, l.y, l.w, l.h);
        const float ws = std::max(6.f, nfs - 1);
        ui.Text(l.x + 6 * zoom, l.y + l.h - 14 * zoom, ws, amber, nodestyle::Fit(ui, "⚠ " + n.warning, ws, l.w - 12 * zoom));
        b.PopClip();
      }
    }
    if (bad && !lod) {
      b.PushClip(l.x, l.y, l.w, l.h);
      ui.Text(l.x + 6 * zoom, l.y + l.h - 14 * zoom, nfs - 1, t.C("axis-x"), n.error);
      b.PopClip();
    }
  }
  DrawLive(b, ui, t, nfs); // GX-1b: breakpoints, values, where it stopped
  DrawMinimap(b, ui, t);    // GX-3: the small map
  DrawPreview(b, ui, t, ui.Scale()); // 5-2b: the material on a sphere / cube
  DrawGhost(b, ui, t, nfs); // GX-2: where the hot item of the link list (or a row dragged from the node list) will land
  // a wire being dragged, and the selection box
  if (drag_ == Drag::Wire) {
    const NL* s = find(wireFrom_.node);
    float x0, y0;
    if (s && PinScreen(*s, wireFrom_.pin, wireFrom_.kind, x0, y0)) {
      const bool exec = wireFrom_.kind == PartKind::ExecOut || wireFrom_.kind == PartKind::ExecIn;
      const Color c = exec ? t.C("fg") : t.C("prefab");
      if (wireFrom_.kind == PartKind::InDot || wireFrom_.kind == PartKind::ExecIn) nodestyle::Curve(b, mouseX_, mouseY_, x0 - kInset * zoom, y0, th, c); // from an input back to a node
      else nodestyle::Curve(b, x0 + kInset * zoom, y0, mouseX_, mouseY_, th, c);
    }
  }
  if (hoverRoute_ >= 0) { // rings on the two pins of the wire under the pointer
    const Route& r = routes_[(size_t)hoverRoute_];
    for (const auto& [pt, inward] : {std::pair{r.path.front(), -kInset}, std::pair{r.path.back(), kInset}}) { // the pins are inside the sides
      const float rr = std::max(5.f, 7.f * zoom);
      b.Rect(toX(pt.first + inward) - rr, toY(pt.second) - rr, rr * 2, rr * 2, {0, 0, 0, 0}, rr, 2, t.C("fg"));
    }
  }
  if (drag_ == Drag::Box) {
    const float x0 = std::min(downX_, mouseX_), y0 = std::min(downY_, mouseY_);
    b.Rect(x0, y0, std::fabs(mouseX_ - downX_), std::fabs(mouseY_ - downY_), A(t.C("focus"), 0.12f), 0, 1, t.C("focus"));
  }
  b.PopClip();
  DrawList(b, ui, t, w); // GX-2: the node list on the left
  drawMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count();
}

// ---------------- test hooks ----------------
int GraphEditor::Clashes(const UIContext& ui) const {
  if (!nodestyle::ShowLabels(zoom)) return 0;
  const float size = std::max(6.f, nodestyle::LabelSize(ui, zoom)), dr = nodestyle::kPinSize * 0.5f * zoom;
  const GraphDoc* d = Doc();
  int count = 0;
  for (const NL& l : vis_) {
    const Spec& s = *l.spec;
    float left, right;
    FieldSpan(s, left, right);
    const float fieldR = l.x + right * zoom, fieldL = l.x + left * zoom;
    const bool header = s.execOut.size() == 1 && s.execOut[0] == "then";
    for (const std::string& p : s.in) { // an input's name ends before its box; the box before the output names of its row
      float px, py;
      if (!PinScreen(l, p, PartKind::InDot, px, py)) continue;
      if (!s.compact && l.x + nodestyle::kLabelGap * zoom + ui.Measure(size, p) > fieldL + 1) ++count;
      const GraphNodeIn* in = l.node->Input(p);
      if (in && d && d->graph->Find(in->text.substr(0, in->text.find('.')))) continue; // wired: no box
      auto row = [&](const std::string& name, PartKind kind) {
        float ox, oy;
        if (PinScreen(l, name, kind, ox, oy) && std::fabs(oy - py) < 2 && !s.compact && ox - dr - 6 - ui.Measure(size, name) < fieldR - 1) ++count;
      };
      if (!header)
        for (const std::string& o : s.execOut) row(o, PartKind::ExecOut);
      if (!(s.kind == 3 && s.plus))
        for (const std::string& o : s.out) row(o, PartKind::OutDot);
    }
  }
  return count;
}

bool GraphEditor::NodeRect(const std::string& id, float& x, float& y, float& w, float& h) const {
  for (const NL& l : vis_)
    if (l.node->id == id) { x = l.x; y = l.y; w = l.w; h = l.h; return true; }
  return false;
}
bool GraphEditor::PinPos(const std::string& id, const std::string& pin, const std::string& kind, float& x, float& y) const {
  const PartKind k = kind == "in" ? PartKind::InDot : kind == "out" ? PartKind::OutDot : kind == "exec-in" ? PartKind::ExecIn : PartKind::ExecOut;
  for (const NL& l : vis_)
    if (l.node->id == id) return PinScreen(l, pin, k, x, y);
  return false;
}
bool GraphEditor::FieldPos(const std::string& id, const std::string& pin, float& x, float& y) const {
  for (const NL& l : vis_)
    if (l.node->id == id) {
      if (!PinScreen(l, pin, PartKind::InField, x, y)) return false;
      return true;
    }
  return false;
}
bool GraphEditor::ControlCenter(const std::string& name, float& x, float& y) const {
  for (const Control& c : controls_)
    if (c.name == name) { x = c.x + c.w * 0.5f; y = c.y + c.h * 0.5f; return true; }
  return false;
}

} // namespace bdg
