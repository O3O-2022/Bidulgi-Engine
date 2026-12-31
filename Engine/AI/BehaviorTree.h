#pragma once
// Behavior trees (AI-2, Docs/features/behavior-tree.md). A .btree file is JSONL: a header with the blackboard keys,
// then one line per node; a node's children run in the order their lines appear.
//
//   {"v":1,"keys":{"target":{"type":"object"},"home":{"type":"vec3","value":[0,0,0]}}}
//   {"id":"root","type":"Selector"}
//   {"id":"fight","type":"Sequence","parent":"root","if":[{"type":"Blackboard","key":"target","op":"set","abort":"both"}]}
//   {"id":"go","type":"MoveTo","parent":"fight","key":"target","acceptance":1.5}
//
// Composites: Selector (the first child that succeeds), Sequence (all, until one fails). Decorators ("if"):
// Blackboard {key, op: set|unset|==|!=|<|<=|>|>=, value, abort: none|self|lower|both}, Invert, Succeed, Loop {count},
// Cooldown {seconds}, TimeLimit {seconds}. Services ("services": [{type, interval, ...}]) run while their node does.
// Tasks: Wait {seconds, random} and Set {key, value} are built in; every other type is the host's (MoveTo,
// FaceTarget, PlayAnimation, Script ...). Pure: no scene, no scripts; the host does the world's part.
#include <glm/glm.hpp>
#include <map>
#include <string>
#include <vector>

namespace bdg::bt {

enum class Result { Success, Failure, Running };

struct Value {
  enum class Type { None, Bool, Number, Text, Vec3 };
  Type type = Type::None;
  double number = 0; // Bool: 0 / 1
  std::string text;  // Text; object keys hold the object id
  glm::vec3 vec{0};

  static Value Of(bool v) { return {Type::Bool, v ? 1.0 : 0.0, {}, {}}; }
  static Value Of(double v) { return {Type::Number, v, {}, {}}; }
  static Value Of(const std::string& v) { return {Type::Text, 0, v, {}}; }
  static Value Of(const glm::vec3& v) { return {Type::Vec3, 0, {}, v}; }
  bool Set() const { return type == Type::Vec3 || (type == Type::Text ? !text.empty() : type != Type::None && number != 0); }
  std::string Show() const;
};
using Blackboard = std::map<std::string, Value>;
using Params = std::map<std::string, Value>;

enum class Abort { None, Self, Lower, Both };

struct Decorator {
  std::string type = "Blackboard";
  Params params;
  Abort abort = Abort::None;
};
struct Service {
  std::string type;
  Params params;
  float interval = 0.5f;
};
struct Node {
  std::string id, type, parent;
  Params params;
  std::vector<Decorator> decorators;
  std::vector<Service> services;
  std::vector<int> children;
  int up = -1; // parent index

  double Number(const char* name, double fallback) const;
  std::string Text(const char* name, const std::string& fallback = {}) const;
};

struct Tree {
  std::vector<Node> nodes; // file order
  int root = -1;
  Blackboard defaults;
  std::vector<std::string> problems;
  int Find(const std::string& id) const;
  static Tree Parse(const std::string& text);
};

// What the tree cannot do by itself. `node` identifies the running task (Tick and Abort follow its Start).
class Host {
public:
  virtual ~Host() = default;
  virtual Result Start(const Node& node, Blackboard& board) = 0;
  virtual Result Tick(const Node& node, Blackboard& board, float dt) = 0;
  virtual void Abort(const Node& node, Blackboard& board) = 0;
  virtual void Serve(const Node& node, const Service& service, Blackboard& board) { (void)node, (void)service, (void)board; }
};

class Runner {
public:
  void Begin(const Tree& tree); // the blackboard gets the defaults
  // One frame: running decorators are watched, then the tree goes on until a task is still running. A tree that
  // finishes starts again on the next tick.
  void Tick(const Tree& tree, Host& host, float dt);
  void Stop(const Tree& tree, Host& host); // aborts the running task

  Blackboard& Board() { return board_; }
  const Blackboard& Board() const { return board_; }
  // Ids from the root to the running task (empty: nothing is running), for the editor's marks.
  std::vector<std::string> ActivePath(const Tree& tree) const;
  int Active() const { return active_; }

private:
  struct Memory {
    int child = 0;        // composites: the child being run
    int loops = 0;        // Loop
    double entered = 0;   // TimeLimit
    double readyAt = 0;   // Cooldown
    std::vector<double> served; // next time of each service
    float wait = 0;       // Wait task
    bool inside = false;
  };
  Blackboard board_;
  std::vector<Memory> memory_;
  int active_ = -1; // the running task
  double time_ = 0;
  uint32_t random_ = 0x9e3779b9u;

  bool Passes(const Node& node, int index, bool conditionsOnly) const;
  Result Enter(const Tree& tree, Host& host, int index);
  Result Finish(const Tree& tree, Host& host, int index, Result result);
  Result Resume(const Tree& tree, Host& host, int index, Result childResult);
  Result RunComposite(const Tree& tree, Host& host, int index);
  void AbortDown(const Tree& tree, Host& host, int stopAt);
  bool Watch(const Tree& tree, Host& host);
  void Serve(const Tree& tree, Host& host, int index);
};

} // namespace bdg::bt
