#pragma once
// GX-1: what the graph of one watched object did, for the graph editor. Only the editor makes one and hands it to
// GraphRunner::trace; with no trace (or no object picked) a run costs one pointer check per run, and a built game
// never makes one. Per play frame it keeps the exec lines taken, the nodes run and the values that flowed (each
// node input "id.pin", each node output "id" / "id.pin"), in a fixed number of frames with a cap on each list, so the
// memory stays bounded however long the game plays. Breakpoints are node ids of the watched object's graph: the line
// that reaches one stops there (GraphRunner holds it) and Hit() turns true until the editor reads it.
#include <cstddef>
#include <deque>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bdg {

struct GraphTraceEdge {
  std::string from, pin, to;
};

struct GraphTraceFrame {
  int frame = 0;
  double time = 0;
  std::vector<GraphTraceEdge> edges;                        // exec lines, in the order they ran
  std::vector<std::string> nodes;                           // nodes run, in order (a loop body once per pass)
  std::vector<std::string> calls;                           // for each of nodes: the calls it ran in ("a › inner"), "" outside
  std::vector<std::pair<std::string, std::string>> values;  // name -> JSON, the last value of the frame
  std::string vars;                                         // the object's variables after the frame (JSON)
  bool cut = false;                                         // a list reached its cap
  const std::string* Value(const std::string& name) const;
  bool Ran(const std::string& node) const;
  // The nodes run, joined by arrows; what ran inside one call is set apart as "a 안[add → ret]". At most maxNodes.
  std::string PathText(size_t maxNodes) const;
  bool Took(const std::string& from, const std::string& pin) const;
  bool Took(const std::string& from, const std::string& pin, const std::string& to) const; // that exact line
};

// GX-1b: a recorded value (JSON) as the short text a chip on a wire shows: 6.75, True, "hi", (1, 0, 2.5); at most
// maxChars characters (UTF-8 aware, "…" when cut).
std::string GraphValueChip(const std::string& json, size_t maxChars = 16);

class GraphTrace {
public:
  static constexpr size_t kMaxEdges = 256, kMaxNodes = 256, kMaxValues = 256;
  std::string object;               // the watched object's id; empty = nothing is recorded
  std::set<std::string> breakpoints; // node ids
  size_t capacity = 120;            // frames kept (2 s at 60 fps)

  // called by GraphRunner
  void BeginFrame(int frame, double time);
  void EndFrame(std::string vars);
  void Edge(const std::string& from, const std::string& pin, const std::string& to);
  void Node(const std::string& id, const std::string& call = {});
  void Value(const std::string& name, std::string json);
  void Stop(const std::string& node); // a line stopped at a breakpoint (or after one F10 step)

  const std::deque<GraphTraceFrame>& History() const { return frames_; }
  const GraphTraceFrame* Last() const { return frames_.empty() ? nullptr : &frames_.back(); }
  bool Hit() { const bool h = hit_; hit_ = false; return h; } // a breakpoint was reached since the last call
  const std::string& StoppedAt() const { return stoppedAt_; }
  std::string stoppedCall; // when it stopped inside a function: the calls it went through ("a › inner")
  // Why the line came to this node in the last frame: the exec lines back to its event, with each Branch's condition
  // ("이벤트 Update → br: cond = 0 → false → hit"). Empty if the node did not run or was not reached.
  std::string Why(const std::string& node) const;
  // The last Branch line on that way (its "true" / "false" edge), for "why this side"; null = no Branch on the way.
  const GraphTraceEdge* LastBranch(const std::string& node) const;
  void Clear();

private:
  GraphTraceFrame& Cur();
  std::vector<const GraphTraceEdge*> PathTo(const std::string& node) const; // the exec lines into it, event first
  std::deque<GraphTraceFrame> frames_;
  std::string stoppedAt_;
  bool hit_ = false;
};

} // namespace bdg
