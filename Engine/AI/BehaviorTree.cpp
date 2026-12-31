#include "AI/BehaviorTree.h"
#include <algorithm>
#include <format>
#include <yyjson.h>

namespace bdg::bt {
namespace {
bool Composite(const Node& n) { return n.type == "Selector" || n.type == "Sequence"; }

Value ValueOf(yyjson_val* v) {
  if (yyjson_is_bool(v)) return Value::Of(yyjson_get_bool(v));
  if (yyjson_is_num(v)) return Value::Of(yyjson_get_num(v));
  if (yyjson_is_str(v)) return Value::Of(std::string(yyjson_get_str(v)));
  if (yyjson_is_arr(v) && yyjson_arr_size(v) == 3)
    return Value::Of(glm::vec3((float)yyjson_get_num(yyjson_arr_get(v, 0)), (float)yyjson_get_num(yyjson_arr_get(v, 1)),
                               (float)yyjson_get_num(yyjson_arr_get(v, 2))));
  return {};
}
double NumberIn(const Params& p, const char* name, double fallback) {
  const auto it = p.find(name);
  return it != p.end() && (it->second.type == Value::Type::Number || it->second.type == Value::Type::Bool) ? it->second.number : fallback;
}
std::string TextIn(const Params& p, const char* name, const std::string& fallback) {
  const auto it = p.find(name);
  return it != p.end() && it->second.type == Value::Type::Text ? it->second.text : fallback;
}
std::string Str(yyjson_val* o, const char* key) {
  const char* s = yyjson_get_str(yyjson_obj_get(o, key));
  return s ? s : "";
}
Params ParamsOf(yyjson_val* o, std::initializer_list<const char*> skip) {
  Params out;
  size_t i, n;
  yyjson_val *k, *v;
  yyjson_obj_foreach(o, i, n, k, v) {
    const std::string key = yyjson_get_str(k);
    if (std::none_of(skip.begin(), skip.end(), [&](const char* s) { return key == s; })) out[key] = ValueOf(v);
  }
  return out;
}

bool Compare(const Blackboard& board, const Params& p) {
  const auto it = board.find(TextIn(p, "key", ""));
  const Value v = it == board.end() ? Value{} : it->second;
  const std::string op = TextIn(p, "op", "set");
  if (op == "set") return v.Set();
  if (op == "unset") return !v.Set();
  const auto w = p.find("value");
  const Value want = w == p.end() ? Value{} : w->second;
  if (op == "==" || op == "!=") {
    bool same;
    if (want.type == Value::Type::Text) same = v.text == want.text;
    else if (want.type == Value::Type::Vec3) same = v.vec == want.vec;
    else same = v.number == want.number;
    return (op == "==") == same;
  }
  if (op == "<") return v.number < want.number;
  if (op == "<=") return v.number <= want.number;
  if (op == ">") return v.number > want.number;
  if (op == ">=") return v.number >= want.number;
  return false;
}
} // namespace

std::string Value::Show() const {
  switch (type) {
    case Type::Bool: return number != 0 ? "true" : "false";
    case Type::Number: return std::format("{}", number);
    case Type::Text: return text;
    case Type::Vec3: return std::format("{}, {}, {}", vec.x, vec.y, vec.z);
    default: return "";
  }
}

double Node::Number(const char* name, double fallback) const { return NumberIn(params, name, fallback); }
std::string Node::Text(const char* name, const std::string& fallback) const { return TextIn(params, name, fallback); }

int Tree::Find(const std::string& id) const {
  for (size_t i = 0; i < nodes.size(); ++i)
    if (nodes[i].id == id) return int(i);
  return -1;
}

Tree Tree::Parse(const std::string& text) {
  Tree t;
  size_t pos = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
  int line = 0;
  const auto problem = [&](const std::string& what) { t.problems.push_back(std::format("line {}: {}", line, what)); };
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    const std::string_view one(text.data() + pos, end - pos);
    pos = end + 1;
    ++line;
    if (one.find_first_not_of(" \t\r") == std::string_view::npos) continue;
    yyjson_doc* doc = yyjson_read(one.data(), one.size(), 0);
    yyjson_val* r = doc ? yyjson_doc_get_root(doc) : nullptr;
    if (!yyjson_is_obj(r)) {
      problem("not a JSON object");
    } else if (yyjson_obj_get(r, "v")) {
      yyjson_val* keys = yyjson_obj_get(r, "keys");
      size_t i, n;
      yyjson_val *k, *v;
      if (yyjson_is_obj(keys))
        yyjson_obj_foreach(keys, i, n, k, v) {
          Value value = ValueOf(yyjson_obj_get(v, "value"));
          if (value.type == Value::Type::None) {
            const std::string type = Str(v, "type");
            value = type == "number" ? Value::Of(0.0) : type == "bool" ? Value::Of(false) : type == "vec3" ? Value::Of(glm::vec3(0)) : Value::Of(std::string());
            if (type == "vec3") value.type = Value::Type::None; // a position nobody has given yet
          }
          t.defaults[yyjson_get_str(k)] = value;
        }
    } else {
      Node node;
      node.id = Str(r, "id");
      node.type = Str(r, "type");
      node.parent = Str(r, "parent");
      if (node.id.empty() || node.type.empty()) {
        problem("a node needs \"id\" and \"type\"");
      } else if (t.Find(node.id) >= 0) {
        problem("the id \"" + node.id + "\" is used twice");
      } else {
        node.params = ParamsOf(r, {"id", "type", "parent", "if", "services", "pos"});
        size_t i, n;
        yyjson_val* v;
        yyjson_val* list = yyjson_obj_get(r, "if");
        yyjson_arr_foreach(list, i, n, v) {
          Decorator d;
          d.type = Str(v, "type").empty() ? "Blackboard" : Str(v, "type");
          const std::string abort = Str(v, "abort");
          d.abort = abort == "self" ? Abort::Self : abort == "lower" ? Abort::Lower : abort == "both" ? Abort::Both : Abort::None;
          d.params = ParamsOf(v, {"type", "abort"});
          static const char* known[] = {"Blackboard", "Invert", "Succeed", "Loop", "Cooldown", "TimeLimit"};
          if (std::none_of(std::begin(known), std::end(known), [&](const char* s) { return d.type == s; }))
            problem("unknown decorator \"" + d.type + "\"");
          node.decorators.push_back(std::move(d));
        }
        list = yyjson_obj_get(r, "services");
        yyjson_arr_foreach(list, i, n, v) {
          Service s;
          s.type = Str(v, "type");
          s.params = ParamsOf(v, {"type", "interval"});
          s.interval = std::max((float)NumberIn(ParamsOf(v, {"type"}), "interval", 0.5), 0.f);
          node.services.push_back(std::move(s));
        }
        t.nodes.push_back(std::move(node));
      }
    }
    if (doc) yyjson_doc_free(doc);
  }
  for (size_t i = 0; i < t.nodes.size(); ++i) {
    Node& n = t.nodes[i];
    if (n.parent.empty()) {
      if (t.root < 0) t.root = int(i);
      else t.problems.push_back("node \"" + n.id + "\": a tree has one root (this one has no parent either)");
      continue;
    }
    const int up = t.Find(n.parent);
    if (up < 0) t.problems.push_back("node \"" + n.id + "\": no node \"" + n.parent + "\" to be its parent");
    else if (!Composite(t.nodes[up])) t.problems.push_back("node \"" + n.id + "\": its parent is a task, not a Selector or Sequence");
    else {
      n.up = up;
      t.nodes[up].children.push_back(int(i));
    }
  }
  if (t.root < 0 && !t.nodes.empty()) t.problems.push_back("no root: one node must have no parent");
  return t;
}

void Runner::Begin(const Tree& tree) {
  board_ = tree.defaults;
  memory_.assign(tree.nodes.size(), {});
  active_ = -1;
  time_ = 0;
}

bool Runner::Passes(const Node& node, int index, bool conditionsOnly) const {
  for (const Decorator& d : node.decorators) {
    if (d.type == "Blackboard" && !Compare(board_, d.params)) return false;
    if (!conditionsOnly && d.type == "Cooldown" && time_ < memory_[index].readyAt - 1e-6) return false;
  }
  return true;
}

void Runner::Serve(const Tree& tree, Host& host, int index) {
  const Node& node = tree.nodes[index];
  Memory& m = memory_[index];
  m.served.resize(node.services.size(), 0);
  for (size_t k = 0; k < node.services.size(); ++k)
    if (time_ >= m.served[k] - 1e-6) {
      host.Serve(node, node.services[k], board_);
      m.served[k] = time_ + node.services[k].interval;
    }
}

// Runs the node from its start (again, for a loop).
Result Runner::RunComposite(const Tree& tree, Host& host, int index) {
  const Node& node = tree.nodes[index];
  const bool selector = node.type == "Selector";
  while (memory_[index].child < int(node.children.size())) {
    const Result r = Enter(tree, host, node.children[memory_[index].child]);
    if (r == Result::Running) return r;
    if (selector == (r == Result::Success)) return Finish(tree, host, index, r);
    ++memory_[index].child;
  }
  return Finish(tree, host, index, selector ? Result::Failure : Result::Success);
}

Result Runner::Enter(const Tree& tree, Host& host, int index) {
  const Node& node = tree.nodes[index];
  Memory& m = memory_[index];
  const bool passes = Passes(node, index, false);
  m.inside = Passes(node, index, true); // what the "lower" abort last saw
  if (!passes) {
    for (const Decorator& d : node.decorators)
      if (d.type == "Succeed") return Result::Success;
    return Result::Failure;
  }
  m.entered = time_;
  m.loops = 0;
  m.child = 0;
  m.served.assign(node.services.size(), 0);
  Serve(tree, host, index);
  if (Composite(node)) return RunComposite(tree, host, index);
  Result r;
  if (node.type == "Wait") {
    random_ ^= random_ << 13, random_ ^= random_ >> 17, random_ ^= random_ << 5;
    m.wait = float(node.Number("seconds", 1) + node.Number("random", 0) * (random_ % 1000) / 999.0);
    r = m.wait > 0 ? Result::Running : Result::Success;
  } else if (node.type == "Set") {
    const auto v = node.params.find("value");
    board_[node.Text("key")] = v == node.params.end() ? Value{} : v->second;
    r = Result::Success;
  } else {
    r = host.Start(node, board_);
  }
  if (r == Result::Running) {
    active_ = index;
    return r;
  }
  return Finish(tree, host, index, r);
}

Result Runner::Finish(const Tree& tree, Host& host, int index, Result result) {
  const Node& node = tree.nodes[index];
  Memory& m = memory_[index];
  for (const Decorator& d : node.decorators)
    if (d.type == "Loop" && result == Result::Success && ++m.loops < std::clamp((int)NumberIn(d.params, "count", 2), 1, 100)) {
      m.child = 0;
      if (Composite(node)) return RunComposite(tree, host, index);
      const Result again = node.type == "Wait" || node.type == "Set" ? Result::Success : host.Start(node, board_);
      if (again == Result::Running) {
        active_ = index;
        return again;
      }
      return Finish(tree, host, index, again);
    }
  for (const Decorator& d : node.decorators) {
    if (d.type == "Cooldown") m.readyAt = time_ + NumberIn(d.params, "seconds", 1);
    if (d.type == "Invert") result = result == Result::Success ? Result::Failure : Result::Success;
    if (d.type == "Succeed") result = Result::Success;
  }
  return result;
}

// The node at `index` ended with `childResult`: its parents go on from there.
Result Runner::Resume(const Tree& tree, Host& host, int index, Result result) {
  for (int up = tree.nodes[index].up; up >= 0 && result != Result::Running; up = tree.nodes[up].up) {
    if ((tree.nodes[up].type == "Selector") == (result == Result::Success)) result = Finish(tree, host, up, result);
    else {
      ++memory_[up].child;
      result = RunComposite(tree, host, up);
    }
  }
  return result;
}

// Stops the running task; the nodes below `stopAt` that it was inside start their cooldowns.
void Runner::AbortDown(const Tree& tree, Host& host, int stopAt) {
  if (active_ < 0) return;
  const Node& task = tree.nodes[active_];
  if (task.type != "Wait") host.Abort(task, board_);
  for (int i = active_; i >= 0 && i != stopAt; i = tree.nodes[i].up)
    for (const Decorator& d : tree.nodes[i].decorators)
      if (d.type == "Cooldown") memory_[i].readyAt = time_ + NumberIn(d.params, "seconds", 1);
  active_ = -1;
}

// Decorators of the running branch: conditions that no longer hold, time limits, and higher branches that now may run.
bool Runner::Watch(const Tree& tree, Host& host) {
  std::vector<int> path;
  for (int i = active_; i >= 0; i = tree.nodes[i].up) path.push_back(i);
  std::reverse(path.begin(), path.end());
  for (size_t k = 0; k < path.size(); ++k) {
    const int i = path[k];
    const Node& node = tree.nodes[i];
    bool fail = false;
    for (const Decorator& d : node.decorators) {
      if (d.type == "Blackboard" && (d.abort == Abort::Self || d.abort == Abort::Both) && !Compare(board_, d.params)) fail = true;
      if (d.type == "TimeLimit" && time_ - memory_[i].entered > NumberIn(d.params, "seconds", 5) + 1e-6) fail = true;
    }
    if (fail) {
      AbortDown(tree, host, tree.nodes[i].up);
      memory_[i].inside = Passes(node, i, true);
      Result r = Result::Failure;
      for (const Decorator& d : node.decorators)
        if (d.type == "Succeed") r = Result::Success;
      Resume(tree, host, i, r);
      return true;
    }
    if (node.type != "Selector" || k + 1 >= path.size()) continue;
    for (int c = 0; c < memory_[i].child && c < int(node.children.size()); ++c) {
      const int s = node.children[c];
      const Node& sibling = tree.nodes[s];
      bool watches = false;
      for (const Decorator& d : sibling.decorators)
        watches = watches || (d.type == "Blackboard" && (d.abort == Abort::Lower || d.abort == Abort::Both));
      if (!watches) continue;
      const bool now = Passes(sibling, s, true), before = memory_[s].inside;
      memory_[s].inside = now;
      if (now && !before && Passes(sibling, s, false)) { // the condition has just turned true
        AbortDown(tree, host, i);
        memory_[i].child = c;
        const Result r = RunComposite(tree, host, i);
        Resume(tree, host, i, r);
        return true;
      }
    }
  }
  return false;
}

void Runner::Tick(const Tree& tree, Host& host, float dt) {
  if (tree.root < 0 || memory_.size() != tree.nodes.size()) return;
  time_ += dt;
  if (active_ >= 0 && Watch(tree, host)) return;
  if (active_ < 0) {
    Enter(tree, host, tree.root);
    return;
  }
  for (int i = active_; i >= 0; i = tree.nodes[i].up) Serve(tree, host, i);
  const Node& task = tree.nodes[active_];
  Result r;
  if (task.type == "Wait") r = (memory_[active_].wait -= dt) <= 1e-6f ? Result::Success : Result::Running;
  else r = host.Tick(task, board_, dt);
  if (r == Result::Running) return;
  const int done = active_;
  active_ = -1;
  Resume(tree, host, done, Finish(tree, host, done, r));
}

void Runner::Stop(const Tree& tree, Host& host) {
  if (memory_.size() == tree.nodes.size()) AbortDown(tree, host, -1);
  active_ = -1;
}

std::vector<std::string> Runner::ActivePath(const Tree& tree) const {
  std::vector<std::string> out;
  if (active_ < 0 || active_ >= int(tree.nodes.size())) return out;
  for (int i = active_; i >= 0; i = tree.nodes[i].up) out.push_back(tree.nodes[i].id);
  std::reverse(out.begin(), out.end());
  return out;
}

} // namespace bdg::bt
