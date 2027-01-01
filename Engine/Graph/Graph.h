#pragma once
// Graph text format (queue 5-1, Docs/features/visual-scripting.md): a .graph file is JSONL, one node per line, so git
// diffs and merges work per node and an AI can write one without a tool.
//
//   {"v":1,"class":"Goblin","vars":{"speed":{"type":"float","default":2}}}        header (first line)
//   {"id":"upd","op":"Event.Update"}                                              an event: where a run starts
//   {"id":"y","op":"Expr","in":{"v":"speed*dt"}}                                  a value node (pure): "y" or "y.v"
//   {"id":"mv","op":"Transform.Set position","after":"upd","in":{"value":"vec3(0,y,0)"}}   a library node (reflection)
//   {"id":"br","op":"Branch","after":"mv","in":{"cond":"hp<=0"},"true":"die","false":"hit"}
//   {"id":"n1","op":"Note","in":{"text":"체력이 낮으면 도망","w":400,"h":260},"pos":[0,-40]}   a note box (not run)
//
// Every input is an expression text (numbers, "a*2+b", names of variables / event values / other nodes, functions);
// a JSON number or bool is its own text. Execution: "after":"id" (or "id.pin") follows that node's exec pin ("then" by
// default), or a node names its next ones itself ("then"/"true"/"false"/"body":"id"). Load safety (5-1b): a line that
// cannot be read, or a node that does not check out, is kept as it is, shown red, and skipped; the rest still runs.
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace bdg {

// A value flowing on a wire: number (bool is 0/1), text, or raw JSON (vectors, objects) passed through untouched.
struct GValue {
  enum class Kind { Num, Str, Json } kind = Kind::Num;
  double n = 0;
  std::string s;
  static GValue Num(double v) { GValue g; g.n = v; return g; }
  static GValue Str(std::string v) { GValue g; g.kind = Kind::Str; g.s = std::move(v); return g; }
  static GValue Json(std::string v) { GValue g; g.kind = Kind::Json; g.s = std::move(v); return g; }
  static GValue FromJson(const std::string& json); // 5 -> Num, true -> Num 1, "a" -> Str, [..] / {..} -> Json
  bool Truthy() const;
  std::string ToJson() const; // what a Callable argument gets
  std::string ToText() const; // for logs and string joins
};

class GraphExpr; // compiled expression (Graph.cpp)
struct GraphEnv {
  virtual ~GraphEnv() = default;
  virtual bool Lookup(const std::string& name, GValue& out) = 0;
};
// GX-P: expressions lowered for the runner: names are slot numbers (the runner's own table), operators and functions
// are codes. Many expressions share one GraphCode; each is a root index into it. Evaluating allocates nothing unless a
// value is a text or a vector (or an error is made).
struct GraphSlotEnv {
  virtual ~GraphSlotEnv() = default;
  virtual bool Load(int slot, GValue& out) = 0;
};
struct GraphCode {
  struct Node {
    int code = 0;
    int a = -1, b = -1, c = -1; // kids (or for a name: its entry in names)
    int argc = 0, first = -1;   // a function call: kids are args[first .. first + argc)
    double n = 0;
    int str = -1;               // a text literal / a function's name, in strs
  };
  struct Name {
    int slot = -1, base = -1, comp = -1; // "pos.x": base = the entry for "pos", comp = 0 (x / r)
    int text = -1;                       // the full name, in strs (for "unknown name")
  };
  std::vector<Node> nodes;
  std::vector<int> args;
  std::vector<std::string> strs;
  std::vector<Name> names;
  bool Eval(int root, GraphSlotEnv& env, GValue& out, std::string& err) const;
private:
  bool Name1(int name, GraphSlotEnv& env, GValue& out) const;
};
class GraphExprPtr {
public:
  bool Compile(const std::string& text, std::string* error);
  bool Ok() const { return expr_ != nullptr; }
  bool Eval(GraphEnv& env, GValue& out, std::string* error) const;
  void Names(std::vector<std::string>& out) const; // identifiers the expression reads
  // GX-P: appends this expression to code (slotOf gives each name read, and each "a" of "a.x", its slot); the root, or -1
  int Lower(GraphCode& code, const std::function<int(const std::string&)>& slotOf) const;
private:
  std::shared_ptr<const GraphExpr> expr_;
};

struct GraphNodeIn {
  std::string pin, text; // text = the expression as written
  GraphExprPtr expr;
};
struct GraphNode {
  std::string id, op;
  std::vector<GraphNodeIn> in;
  std::string after;                                   // "id" or "id.pin": whose exec pin leads here
  std::vector<std::pair<std::string, std::string>> next; // exec pin -> node id (then / true / false / body)
  float x = 0, y = 0;
  bool hasPos = false;
  std::string error; // load problem: shown red, not run
  std::string raw;   // a line that could not be read at all: written back unchanged
  std::string fn;    // the function this node is part of ("" = the event graph)
  std::string warning; // not an error (it runs): a line in a function that never reaches its Return, calls too deep
  std::string deadPin; // the exec pin that warning is about: connecting it to the Return clears it
  std::string calls;   // only in an expanded graph: the call nodes this copy was reached through ("a › inner")
  std::string traceAs; // only in an expanded graph: the file's node this one is recorded as (breakpoints, run history)
  bool hidden = false; // only in an expanded graph: passes values into or out of a function, not a node of the file
  const GraphNodeIn* Input(const std::string& pin) const;
};
struct GraphVarDecl {
  std::string name, type = "float", defaultJson = "0";
};

// A function of the graph: its nodes carry "fn":"Name", start at "Fn.Entry" (which gives the inputs by name), and end at
// "Fn.Return" (which takes the outputs); "Call.Name" runs it. Declared in the header:
//   {"v":1,"functions":{"Heal":{"in":{"amount":{"type":"float","default":1}},"out":{"left":{"type":"float"}}}}}
struct GraphFunctionDecl {
  std::string name;
  std::vector<GraphVarDecl> in, out;
  std::vector<GraphVarDecl> locals; // "locals": variables of one call, set to their defaults each time; they hide graph variables
};

struct Graph {
  int version = 1;
  std::string cls, parent;
  std::vector<GraphVarDecl> vars;
  std::vector<GraphFunctionDecl> functions;
  const GraphFunctionDecl* FindFunction(const std::string& name) const;
  std::string FunctionsJson() const; // the header's "functions" object ("{}" without any)
  // For running: every call replaced by a copy of the function's nodes (a function cannot call itself, so this ends).
  // Waits, breakpoints and single steps then work inside functions as anywhere else.
  std::shared_ptr<Graph> Expanded() const;
  std::vector<GraphNode> nodes;
  std::string headerRaw, headerGen; // the header line as read, and what HeaderLine() made of it then: unchanged = written back as read
  std::string HeaderLine() const;
  std::vector<std::string> problems; // everything Parse / Validate reported ("line 4: ...")
  std::vector<std::string> warnings; // Validate: "node x: ..." for the nodes with a warning

  static std::shared_ptr<Graph> Parse(const std::string& text);
  std::string Write() const;
  static std::string NodeLine(const GraphNode& n);       // one node as its file line (an unreadable one: as it was)
  static GraphNode ParseNode(const std::string& line);   // one node line (a bad one comes back with error + raw)
  // 5-1b: what `bdg validate --fix` does to a graph whose nodes are readable: dropped links to nothing, duplicate ids renamed,
  // "after" circles broken. Returns one message per change; unreadable lines and bad expressions are only reported.
  std::vector<std::string> Repair();
  void Validate(); // unknown ops, duplicate ids, links to nothing, bad expressions: sets node.error, fills problems
  GraphNode* Find(const std::string& id);
  const GraphNode* Find(const std::string& id) const;
  // The nodes an exec pin of `from` leads to, in file order. pin: "then", "true", "false", "body".
  std::vector<const GraphNode*> Next(const GraphNode& from, const std::string& pin) const;
  // The first Return of a function (nullptr: none).
  const GraphNode* ReturnOf(const std::string& fn) const;
  bool IsEvent(const GraphNode& n) const { return n.op.rfind("Event.", 0) == 0; }
};

// `text` with every identifier that `map` names replaced: not inside '…' / "…", not a member ("a.x" keeps x).
std::string RenameIdentifiers(const std::string& text, const std::map<std::string, std::string>& map);

// Operator nodes (Unreal-style math nodes): "Op.>" with inputs a, b and output "out". Comparison and logic give 0 / 1.
//   Op.< <= > >= == !=   Op.And Or Not   Op.+ - * / %   Op.Min Max Abs Clamp(a, lo, hi)
// They are ordinary value nodes in the file: {"id":"big","op":"Op.>","in":{"a":"time","b":2}}, read as "big".
struct GraphOpInfo {
  std::string op, symbol, name; // "Op.>=", ">=", "Greater Equal"
  std::vector<std::string> in;
  bool boolOut = false;
  std::string Label() const { return name + "  " + symbol; } // what the node search lists (finds the symbol and the name)
};
const std::vector<GraphOpInfo>& GraphOps();
const GraphOpInfo* FindGraphOp(const std::string& op);
bool ApplyGraphOp(const std::string& op, const std::vector<GValue>& args, GValue& out, std::string* error);
// GX-P: the same as ApplyGraphOp for an op found once (its arguments already the right count)
bool ApplyGraphOpInfo(const GraphOpInfo& info, std::span<const GValue> args, GValue& out, std::string* error);

// Easy-API nodes (queue 5-3b): the same names as the C# / Lua API ("Api.Game.Spawn", "Api.Audio.Play", ...), run through the
// script request channel (Scripting/ScriptApi.h), so an edit is a command like any other. pure = a value node (no exec pins).
struct GraphApiInfo {
  std::string op, name;                                      // "Api.Game.Spawn", "Game.Spawn"
  std::string request;                                       // the channel's "op"
  std::vector<std::pair<std::string, std::string>> in;       // pin (= the request's key) and the text a new node starts with
  bool pure = false;
  std::string result;                                        // how the answer becomes the output: "" as is, "distance", "count", "pressed", "released", "down"
};
const std::vector<GraphApiInfo>& GraphApiNodes();
const GraphApiInfo* FindGraphApi(const std::string& op);

// Built-in ops (not from reflection): Event.*, Branch, For, Set, Log, Expr, Op.*, Api.*.
bool IsBuiltinGraphOp(const std::string& op);
bool IsGraphEventOp(const std::string& op);
// Pure value ops: nothing to execute, only a value to read ("Expr").
bool IsGraphValueOp(const std::string& op);
// The exec pins a node offers: then; Branch: true / false; For: body + then
std::vector<std::string> GraphExecPins(const std::string& op);

} // namespace bdg
