#include "Graph/GraphTrace.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <format>

namespace bdg {

const std::string* GraphTraceFrame::Value(const std::string& name) const {
  for (const auto& [k, v] : values)
    if (k == name) return &v;
  return nullptr;
}

bool GraphTraceFrame::Ran(const std::string& node) const { return std::find(nodes.begin(), nodes.end(), node) != nodes.end(); }

bool GraphTraceFrame::Took(const std::string& from, const std::string& pin) const {
  for (const GraphTraceEdge& e : edges)
    if (e.from == from && e.pin == pin) return true;
  return false;
}

bool GraphTraceFrame::Took(const std::string& from, const std::string& pin, const std::string& to) const {
  for (const GraphTraceEdge& e : edges)
    if (e.from == from && e.pin == pin && e.to == to) return true;
  return false;
}

namespace {
std::string Cut(std::string s, size_t maxChars) { // UTF-8: count code points, cut on one
  size_t count = 0, i = 0;
  for (; i < s.size(); ++i) {
    if (((unsigned char)s[i] & 0xC0) == 0x80) continue;
    if (count == maxChars) break;
    ++count;
  }
  if (i >= s.size()) return s;
  // room for the "…": drop one more code point
  size_t j = i;
  do --j; while (j > 0 && ((unsigned char)s[j] & 0xC0) == 0x80);
  return s.substr(0, j) + "…";
}
std::string Number(const std::string& t) {
  char* end = nullptr;
  const double v = std::strtod(t.c_str(), &end);
  if (end == t.c_str()) return t;
  if (std::fabs(v) >= 1e6 || (v != 0 && std::fabs(v) < 1e-3)) return std::format("{:.3g}", v);
  std::string o = std::format("{:.2f}", v);
  while (!o.empty() && o.back() == '0') o.pop_back();
  if (!o.empty() && o.back() == '.') o.pop_back();
  return o == "-0" ? "0" : o;
}
} // namespace

std::string GraphValueChip(const std::string& json, size_t maxChars) {
  std::string j = json;
  while (!j.empty() && std::isspace((unsigned char)j.front())) j.erase(j.begin());
  while (!j.empty() && std::isspace((unsigned char)j.back())) j.pop_back();
  if (j.empty()) return "—";
  if (j == "true") return "True";
  if (j == "false") return "False";
  if (j == "null") return "없음";
  if (j.front() == '"') { // a string: its text (escapes kept simple)
    std::string t;
    for (size_t i = 1; i + 1 < j.size(); ++i) {
      if (j[i] == '\\' && i + 2 < j.size()) { ++i; t += j[i] == 'n' ? ' ' : j[i]; }
      else t += j[i];
    }
    return Cut("\"" + t + "\"", maxChars);
  }
  if (j.front() == '[') { // numbers: (1, 0, 2.5)
    std::string o = "(", cur;
    bool first = true, simple = true;
    for (size_t i = 1; i < j.size(); ++i) {
      const char c = j[i];
      if (c == ',' || c == ']') {
        if (!cur.empty()) { o += (first ? "" : ", ") + Number(cur); first = false; }
        cur.clear();
      } else if (c == '[' || c == '{' || c == '"') { simple = false; break; }
      else if (!std::isspace((unsigned char)c)) cur += c;
    }
    return Cut(simple ? o + ")" : std::string("[…]"), maxChars);
  }
  if (j.front() == '{') return "{…}";
  return Cut(Number(j), maxChars);
}

GraphTraceFrame& GraphTrace::Cur() {
  if (frames_.empty()) BeginFrame(0, 0); // a run outside a frame (a physics event before the first Update)
  return frames_.back();
}

void GraphTrace::BeginFrame(int frame, double time) {
  while (capacity > 0 && frames_.size() >= capacity) frames_.pop_front();
  GraphTraceFrame f;
  f.frame = frame;
  f.time = time;
  frames_.push_back(std::move(f));
}

void GraphTrace::EndFrame(std::string vars) {
  if (!frames_.empty()) frames_.back().vars = std::move(vars);
}

void GraphTrace::Edge(const std::string& from, const std::string& pin, const std::string& to) {
  GraphTraceFrame& f = Cur();
  if (f.edges.size() >= kMaxEdges) { f.cut = true; return; }
  f.edges.push_back({from, pin, to});
}

std::string GraphTraceFrame::PathText(size_t maxNodes) const {
  std::string out, open; // open = the call whose bracket is not closed yet
  const size_t n = std::min(nodes.size(), maxNodes);
  for (size_t i = 0; i < n; ++i) {
    const std::string& call = i < calls.size() ? calls[i] : std::string();
    if (call != open) {
      if (!open.empty()) out += "]";
      if (i) out += " → ";
      if (!call.empty()) out += call + " 안[";
      open = call;
    } else if (i) out += " → ";
    out += nodes[i];
  }
  if (!open.empty()) out += "]";
  if (nodes.size() > n) out += " …";
  return out;
}

void GraphTrace::Node(const std::string& id, const std::string& call) {
  GraphTraceFrame& f = Cur();
  if (f.nodes.size() >= kMaxNodes) { f.cut = true; return; }
  f.nodes.push_back(id);
  f.calls.push_back(call);
}

void GraphTrace::Value(const std::string& name, std::string json) {
  GraphTraceFrame& f = Cur();
  for (auto& [k, v] : f.values)
    if (k == name) { v = std::move(json); return; }
  if (f.values.size() >= kMaxValues) { f.cut = true; return; }
  f.values.emplace_back(name, std::move(json));
}

void GraphTrace::Stop(const std::string& node) {
  stoppedAt_ = node;
  hit_ = true;
}

std::vector<const GraphTraceEdge*> GraphTrace::PathTo(const std::string& node) const {
  std::vector<const GraphTraceEdge*> path; // walk back: the last edge into each node
  const GraphTraceFrame* f = Last();
  if (!f) return path;
  std::string at = node;
  for (int guard = 0; guard < 64; ++guard) {
    const GraphTraceEdge* in = nullptr;
    for (const GraphTraceEdge& e : f->edges)
      if (e.to == at) in = &e;
    if (!in) break;
    path.push_back(in);
    at = in->from;
  }
  std::reverse(path.begin(), path.end());
  return path;
}

std::string GraphTrace::Why(const std::string& node) const {
  const std::vector<const GraphTraceEdge*> path = PathTo(node);
  if (path.empty()) return {};
  const GraphTraceFrame* f = Last();
  std::string s = path.front()->from;
  for (const GraphTraceEdge* e : path) {
    if (e->pin == "true" || e->pin == "false") {
      const std::string* c = f->Value(e->from + ".cond");
      s += ": cond = " + (c ? *c : std::string("?")) + " → " + e->pin;
    } else if (e->pin != "then") s += " → " + e->pin;
    s += " → " + e->to;
  }
  return s;
}

const GraphTraceEdge* GraphTrace::LastBranch(const std::string& node) const {
  const std::vector<const GraphTraceEdge*> path = PathTo(node);
  for (auto it = path.rbegin(); it != path.rend(); ++it)
    if ((*it)->pin == "true" || (*it)->pin == "false") return *it;
  return nullptr;
}

void GraphTrace::Clear() {
  frames_.clear();
  stoppedAt_.clear();
  hit_ = false;
}

} // namespace bdg
