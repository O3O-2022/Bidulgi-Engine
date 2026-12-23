#include "Graph/GraphTrace.h"
#include <algorithm>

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

void GraphTrace::Node(const std::string& id) {
  GraphTraceFrame& f = Cur();
  if (f.nodes.size() >= kMaxNodes) { f.cut = true; return; }
  f.nodes.push_back(id);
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

std::string GraphTrace::Why(const std::string& node) const {
  const GraphTraceFrame* f = Last();
  if (!f) return {};
  std::vector<const GraphTraceEdge*> path; // walk back: the last edge into each node
  std::string at = node;
  for (int guard = 0; guard < 64; ++guard) {
    const GraphTraceEdge* in = nullptr;
    for (const GraphTraceEdge& e : f->edges)
      if (e.to == at) in = &e;
    if (!in) break;
    path.push_back(in);
    at = in->from;
  }
  if (path.empty()) return {};
  std::reverse(path.begin(), path.end());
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

void GraphTrace::Clear() {
  frames_.clear();
  stoppedAt_.clear();
  hit_ = false;
}

} // namespace bdg
