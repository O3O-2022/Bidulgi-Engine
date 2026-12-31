#include "AI/BtGraphDoc.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <yyjson.h>

namespace bdg {
namespace {
std::string Quote(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += (char)c;
    else if (c == '\n') o += "\\n";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
bool ValidJson(const std::string& t) {
  yyjson_doc* d = yyjson_read(t.data(), t.size(), 0);
  if (d) yyjson_doc_free(d);
  return d != nullptr;
}
// An input as the file writes it: numbers, true / false, lists and objects stay; the rest is a string.
std::string JsonValue(const std::string& t) {
  if (t == "true" || t == "false") return t;
  if (!t.empty() && (t.front() == '[' || t.front() == '{') && ValidJson(t)) return t;
  char* e = nullptr;
  const double v = std::strtod(t.c_str(), &e);
  if (!t.empty() && e && *e == 0 && std::isfinite(v) && ValidJson(t)) return t;
  return Quote(t);
}
std::string TextOf(yyjson_val* v) {
  if (yyjson_is_str(v)) return yyjson_get_str(v);
  char* w = yyjson_val_write(v, 0, nullptr);
  std::string s = w ? w : "";
  std::free(w);
  return s;
}
std::string Parent(const GraphNode& n) { return n.after.substr(0, n.after.find('.')); }
} // namespace

bool IsBtOp(const std::string& op) { return op.rfind("Bt.", 0) == 0; }
bool IsBtComposite(const std::string& op) { return op == "Bt.Selector" || op == "Bt.Sequence"; }

const std::vector<BtNodeInfo>& BtNodes() {
  static const std::vector<BtNodeInfo> nodes = {
      {"Bt.Selector", "선택 (Selector)", "위에서부터 해 보고, 하나가 성공하면 끝냅니다.", {}},
      {"Bt.Sequence", "순서대로 (Sequence)", "위에서부터 모두 하고, 하나가 실패하면 그만둡니다.", {}},
      {"Bt.MoveTo", "이동", "블랙보드 key(물체나 위치)로 NavAgent를 보냅니다.", {{"key", "target"}, {"acceptance", "1"}}},
      {"Bt.FaceTarget", "바라보기", "key가 가리키는 쪽으로 돕니다.", {{"key", "target"}, {"speed", "360"}}},
      {"Bt.PlayAnimation", "애니메이션 재생", "clip을 재생하고 seconds 동안 기다립니다.", {{"clip", "Attack"}, {"seconds", "1"}}},
      {"Bt.Wait", "기다리기", "seconds초 (+ random초까지) 기다립니다.", {{"seconds", "1"}, {"random", "0"}}},
      {"Bt.Script", "스크립트 작업", "name 이벤트를 보내고 BT.Finish를 기다립니다.", {{"name", "Attack"}}},
      {"Bt.Set", "블랙보드에 넣기", "key에 value를 넣습니다.", {{"key", "flag"}, {"value", "true"}}},
  };
  return nodes;
}
const BtNodeInfo* FindBtNode(const std::string& op) {
  for (const BtNodeInfo& i : BtNodes())
    if (op == i.op) return &i;
  return nullptr;
}

std::shared_ptr<Graph> BtTextToGraph(const std::string& text, std::string* preamble) {
  auto g = std::make_shared<Graph>();
  std::string pre;
  size_t at = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    std::string line = text.substr(at, nl - at);
    at = nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find_first_not_of(" \t") == std::string::npos) continue;
    yyjson_doc* d = yyjson_read(line.data(), line.size(), 0);
    yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
    if (yyjson_is_obj(r) && yyjson_obj_get(r, "v")) pre += line + "\n";
    else if (yyjson_is_obj(r) && yyjson_is_str(yyjson_obj_get(r, "id")) && yyjson_is_str(yyjson_obj_get(r, "type"))) {
      GraphNode n;
      n.id = yyjson_get_str(yyjson_obj_get(r, "id"));
      n.op = std::string("Bt.") + yyjson_get_str(yyjson_obj_get(r, "type"));
      size_t i, m;
      yyjson_val *k, *v;
      yyjson_obj_foreach(r, i, m, k, v) {
        const std::string key = yyjson_get_str(k);
        if (key == "id" || key == "type") continue;
        if (key == "parent") n.after = TextOf(v);
        else if (key == "pos" && yyjson_is_arr(v) && yyjson_arr_size(v) >= 2) {
          n.x = (float)yyjson_get_num(yyjson_arr_get(v, 0));
          n.y = (float)yyjson_get_num(yyjson_arr_get(v, 1));
          n.hasPos = true;
        } else n.in.push_back({key, TextOf(v), {}});
      }
      g->nodes.push_back(std::move(n));
    } else { // not a node: kept, shown red
      GraphNode bad;
      bad.raw = line;
      bad.id = std::format("line{}", g->nodes.size() + 1);
      bad.op = "?";
      bad.error = "not a behavior tree node";
      g->nodes.push_back(std::move(bad));
    }
    if (d) yyjson_doc_free(d);
  }
  // lines without a position: the depth goes right, the order goes down
  float row = 0;
  std::set<std::string> placed;
  std::function<float(GraphNode&, int)> place = [&](GraphNode& n, int depth) -> float {
    placed.insert(n.id);
    float first = -1, last = -1;
    for (GraphNode& c : g->nodes)
      if (c.raw.empty() && Parent(c) == n.id && !placed.count(c.id)) {
        const float y = place(c, depth + 1);
        if (first < 0) first = y;
        last = y;
      }
    const float y = first < 0 ? (row += 150) - 150 : (first + last) * 0.5f;
    if (!n.hasPos) n.x = depth * 280.f, n.y = y, n.hasPos = true;
    return y;
  };
  for (GraphNode& n : g->nodes)
    if (n.raw.empty() && n.after.empty() && !placed.count(n.id)) place(n, 0);
  for (GraphNode& n : g->nodes)
    if (n.raw.empty() && !n.hasPos) n.x = 0, n.y = (row += 150) - 150, n.hasPos = true;
  if (preamble) *preamble = pre;
  return g;
}

std::string GraphToBtText(const Graph& g, const std::string& preamble) {
  std::string o = preamble;
  if (o.empty()) o = "{\"v\":1}\n";
  if (o.back() != '\n') o += '\n';
  std::map<std::string, std::vector<const GraphNode*>> children;
  std::vector<const GraphNode*> roots;
  for (const GraphNode& n : g.nodes) {
    if (!n.raw.empty() || !IsBtOp(n.op)) continue;
    if (n.after.empty()) roots.push_back(&n);
    else children[Parent(n)].push_back(&n);
  }
  // the root first: "root", else the first parentless node that has children
  std::stable_sort(roots.begin(), roots.end(), [&](const GraphNode* a, const GraphNode* b) {
    const auto rank = [&](const GraphNode* n) { return n->id == "root" ? 0 : children.count(n->id) ? 1 : 2; };
    return rank(a) < rank(b);
  });
  std::set<const GraphNode*> done;
  std::function<void(const GraphNode&)> write = [&](const GraphNode& n) {
    if (!done.insert(&n).second) return;
    o += std::format("{{\"id\":{},\"type\":{}", Quote(n.id), Quote(n.op.substr(3)));
    if (!n.after.empty()) o += ",\"parent\":" + Quote(Parent(n));
    for (const GraphNodeIn& in : n.in) o += "," + Quote(in.pin) + ":" + JsonValue(in.text);
    if (n.hasPos) o += std::format(",\"pos\":[{},{}]", (int)std::lround(n.x), (int)std::lround(n.y));
    o += "}\n";
    auto& list = children[n.id];
    std::stable_sort(list.begin(), list.end(), [](const GraphNode* a, const GraphNode* b) { return a->y != b->y ? a->y < b->y : a->x < b->x; });
    for (const GraphNode* c : list) write(*c);
  };
  for (const GraphNode* r : roots) write(*r);
  for (const GraphNode& n : g.nodes) { // circles and unreadable lines are not lost
    if (!n.raw.empty()) o += n.raw + "\n";
    else if (IsBtOp(n.op)) write(n);
  }
  return o;
}

int CheckBtGraph(Graph& g) {
  std::erase_if(g.problems, [](const std::string& s) { return s.rfind("node ", 0) == 0; });
  int count = 0;
  const auto fail = [&](GraphNode& n, const std::string& why) {
    if (!n.error.empty()) return;
    n.error = why;
    g.problems.push_back(std::format("node {}: {}", n.id, why));
    ++count;
  };
  std::set<std::string> ids;
  int roots = 0;
  for (GraphNode& n : g.nodes) {
    if (!n.raw.empty()) continue;
    n.error.clear();
    if (!ids.insert(n.id).second) fail(n, "같은 id가 두 번 있습니다");
    if (!IsBtOp(n.op)) {
      fail(n, "행동 트리의 노드가 아닙니다");
      continue;
    }
    bool circle = false;
    const GraphNode* up = &n;
    for (size_t steps = 0; up && !up->after.empty() && !circle; ++steps) {
      up = g.Find(Parent(*up));
      circle = up == &n || steps > g.nodes.size();
    }
    if (circle) fail(n, "부모를 따라가면 자기 자신으로 돌아옵니다");
    if (n.after.empty()) {
      if (++roots > 1) fail(n, "부모가 없습니다: 트리의 뿌리는 하나입니다");
    } else if (const GraphNode* from = g.Find(Parent(n)); !from) fail(n, "부모 노드가 없습니다");
    else if (!IsBtComposite(from->op)) fail(n, "부모는 Selector나 Sequence여야 합니다");
    for (const GraphNodeIn& in : n.in)
      if ((in.pin == "if" || in.pin == "services") && (in.text.empty() || in.text.front() != '[' || !ValidJson(in.text)))
        fail(n, in.pin + "는 JSON 목록이어야 합니다: [{\"type\":...}]");
  }
  return count;
}
} // namespace bdg
