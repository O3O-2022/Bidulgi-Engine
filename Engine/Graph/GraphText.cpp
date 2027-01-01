#include "Graph/GraphText.h"
#include "Scene/GraphLibrary.h"
#include <algorithm>
#include <format>
#include <set>

namespace bdg {

namespace {
struct Cmp {
  const char* op;
  const char* symbol;
  const char* words; // after "{a} 가 {b}": the kind of comparison
};
const Cmp kCompare[] = {
    {"Op.<", "<", "보다 작으면"},   {"Op.<=", "<=", "이하이면"},   {"Op.>", ">", "보다 크면"},
    {"Op.>=", ">=", "이상이면"},    {"Op.==", "==", "와 같으면"}, {"Op.!=", "!=", "와 다르면"},
};
struct Arith {
  const char* op;
  const char* symbol;
};
const Arith kArith[] = {{"Op.+", "+"}, {"Op.-", "−"}, {"Op.*", "×"}, {"Op./", "÷"}, {"Op.%", "나머지"}, {"Op.And", "그리고"}, {"Op.Or", "또는"}};
const Cmp* FindCmp(const std::string& op) {
  for (const Cmp& c : kCompare)
    if (op == c.op) return &c;
  return nullptr;
}
const Arith* FindArith(const std::string& op) {
  for (const Arith& a : kArith)
    if (op == a.op) return &a;
  return nullptr;
}
const char* Fn1(const std::string& op) { // functions of one value
  if (op == "Op.Abs") return "절댓값";
  if (op == "Op.Not") return "아닌 것";
  return nullptr;
}

class Maker {
public:
  explicit Maker(const Graph& g) : g_(g) {}
  std::vector<SentenceLine> Make() {
    for (const GraphNode& n : g_.nodes) { // events in file order
      if (!n.raw.empty() || !n.error.empty() || !g_.IsEvent(n)) continue;
      used_.insert(n.id);
      SentenceLine h;
      h.header = true;
      h.node = n.id;
      h.segs.push_back({SentenceSeg::Text, GraphEventTitle(n.op), "", ""});
      out_.push_back(std::move(h));
      Chain(n, "then", 1);
    }
    for (const GraphFunctionDecl& f : g_.functions) { // then each function: what it takes and gives, and its line
      SentenceLine h;
      h.header = true;
      std::string title = "함수 " + f.name + "(";
      for (size_t i = 0; i < f.in.size(); ++i) title += (i ? ", " : "") + f.in[i].name;
      title += ")";
      for (size_t i = 0; i < f.out.size(); ++i) title += (i ? ", " : " → ") + f.out[i].name;
      h.segs.push_back(Text(title));
      for (const GraphNode& n : g_.nodes)
        if (n.fn == f.name && n.op == "Fn.Entry" && n.raw.empty() && n.error.empty()) {
          used_.insert(n.id);
          h.node = n.id;
          out_.push_back(std::move(h));
          Chain(n, "then", 1);
          break;
        }
    }
    std::vector<const GraphNode*> loose; // exec nodes nothing reaches, value nodes nobody reads
    for (const GraphNode& n : g_.nodes)
      if (!used_.count(n.id) && n.op != "Note") loose.push_back(&n);
    if (!loose.empty()) {
      SentenceLine h;
      h.header = true;
      h.segs.push_back({SentenceSeg::Text, "이어지지 않은 노드", "", ""});
      out_.push_back(std::move(h));
      for (const GraphNode* n : loose) {
        if (used_.count(n->id)) continue; // reached through an earlier loose chain
        if (IsValue(*n)) { // a value nobody reads: "값 hit = a × b"
          SentenceLine l;
          l.indent = 1;
          l.node = n->id;
          l.segs.push_back(Text("값 " + n->id + " ="));
          Inline(*n, l.segs, 0, false);
          out_.push_back(std::move(l));
          continue;
        }
        Exec(*n, 1);
      }
    }
    for (const GraphNode& n : g_.nodes) // notes: kept as words
      if (n.op == "Note" && n.raw.empty()) {
        const GraphNodeIn* t = n.Input("text");
        SentenceLine l;
        l.indent = 1;
        l.node = n.id;
        l.segs.push_back({SentenceSeg::Text, "메모: " + (t ? t->text : std::string()), "", ""});
        out_.push_back(std::move(l));
        used_.insert(n.id);
      }
    return std::move(out_);
  }

private:
  const Graph& g_;
  std::vector<SentenceLine> out_;
  std::set<std::string> used_;
  std::vector<GraphNodeDesc> lib_;

  static SentenceSeg Text(std::string s) { return {SentenceSeg::Text, std::move(s), "", ""}; }
  bool IsValue(const GraphNode& n) {
    if (!n.raw.empty() || !n.error.empty()) return false;
    if (n.op == "Expr" || FindGraphOp(n.op)) return true;
    if (const GraphApiInfo* a = FindGraphApi(n.op)) return a->pure;
    if (lib_.empty()) lib_ = BuildGraphNodeLibrary();
    const GraphNodeDesc* d = FindGraphNode(lib_, n.op);
    return d && (d->kind == GraphNodeDesc::Kind::Pure || d->kind == GraphNodeDesc::Kind::Get);
  }
  bool IsVar(const std::string& name) const {
    for (const GraphVarDecl& v : g_.vars)
      if (v.name == name) return true;
    return false;
  }
  const GraphNode* Source(const std::string& text) const { // the value node an input reads, if it is exactly one
    const GraphNode* n = g_.Find(text.substr(0, text.find('.')));
    return n && n->raw.empty() && n->error.empty() ? n : nullptr;
  }
  void Link(std::vector<SentenceSeg>& segs, const GraphNode& n, const char* why) {
    segs.push_back(Text(std::format("{} ({}) {}", n.id, n.op, why)));
    segs.push_back({SentenceSeg::Link, "그래프에서 보기", n.id, ""});
  }

  // The words of one input (node.pin): a chip for what is written, or the value node it reads said inline.
  void ValueOf(const GraphNode& owner, const std::string& pin, std::vector<SentenceSeg>& segs, int depth) {
    const GraphNodeIn* in = owner.Input(pin);
    if (!in || in->text.empty()) {
      segs.push_back({SentenceSeg::Value, "—", owner.id, pin});
      return;
    }
    const GraphNode* src = depth < 6 ? Source(in->text) : nullptr;
    // (a call's output or a function's input is said by its name: "a.sum", "in.amount")
    if (src && src->id != owner.id && !g_.IsEvent(*src) && src->op != "Fn.Entry" && src->op.rfind("Call.", 0) != 0) {
      Inline(*src, segs, depth + 1, false);
      return;
    }
    const bool var = IsVar(in->text);
    segs.push_back({var ? SentenceSeg::Var : SentenceSeg::Value, in->text, owner.id, pin});
  }
  // A value node said as part of a sentence. cond: it is the condition of a Branch (comparisons end in "…이면").
  void Inline(const GraphNode& n, std::vector<SentenceSeg>& segs, int depth, bool cond) {
    used_.insert(n.id);
    if (const Cmp* c = FindCmp(n.op)) {
      ValueOf(n, "a", segs, depth);
      if (cond) {
        segs.push_back(Text("가"));
        ValueOf(n, "b", segs, depth);
        segs.push_back({SentenceSeg::Compare, c->words, n.id, ""});
      } else {
        segs.push_back({SentenceSeg::Compare, c->symbol, n.id, ""});
        ValueOf(n, "b", segs, depth);
      }
      return;
    }
    if (const Arith* a = FindArith(n.op)) {
      ValueOf(n, "a", segs, depth);
      segs.push_back({SentenceSeg::Compare, a->symbol, n.id, ""});
      ValueOf(n, "b", segs, depth);
      return;
    }
    if (const char* f = Fn1(n.op)) {
      segs.push_back(Text(f));
      segs.push_back(Text("("));
      ValueOf(n, "a", segs, depth);
      segs.push_back(Text(")"));
      return;
    }
    if (n.op == "Op.Min" || n.op == "Op.Max" || n.op == "Op.Clamp") {
      segs.push_back(Text(n.op == "Op.Min" ? "작은 쪽(" : n.op == "Op.Max" ? "큰 쪽(" : "범위 안으로("));
      bool first = true;
      for (const char* pin : {"a", "b", "lo", "hi"}) {
        if (!n.Input(pin)) continue;
        if (!first) segs.push_back(Text(","));
        first = false;
        ValueOf(n, pin, segs, depth);
      }
      segs.push_back(Text(")"));
      return;
    }
    if (n.op == "Expr") {
      bool first = true;
      for (const GraphNodeIn& i : n.in) {
        if (!first) segs.push_back(Text(","));
        first = false;
        ValueOf(n, i.pin, segs, depth);
      }
      if (first) segs.push_back(Text("(빈 식)"));
      return;
    }
    // any other value node (a component's value, an API call that answers): its name and its inputs
    std::string name = n.op.rfind("Api.", 0) == 0 ? n.op.substr(4) : n.op;
    segs.push_back(Text(name));
    if (!n.in.empty()) {
      segs.push_back(Text("("));
      bool first = true;
      for (const GraphNodeIn& i : n.in) {
        if (!first) segs.push_back(Text(","));
        first = false;
        segs.push_back(Text(i.pin + "="));
        ValueOf(n, i.pin, segs, depth);
      }
      segs.push_back(Text(")"));
    }
  }

  void Chain(const GraphNode& from, const std::string& pin, int indent) {
    for (const GraphNode* n : g_.Next(from, pin)) Exec(*n, indent);
  }

  void Exec(const GraphNode& n, int indent) {
    SentenceLine l;
    l.indent = indent;
    l.node = n.id;
    if (!n.raw.empty() || !n.error.empty()) {
      used_.insert(n.id);
      Link(l.segs, n, n.raw.empty() ? "— 문장으로 나타낼 수 없습니다:" : "— 읽을 수 없는 줄:");
      out_.push_back(std::move(l));
      return;
    }
    if (used_.count(n.id)) { // reached a second way: it is said once, above
      l.segs.push_back(Text("→"));
      l.segs.push_back({SentenceSeg::Link, n.id + " (위에서 이어짐)", n.id, ""});
      out_.push_back(std::move(l));
      return;
    }
    used_.insert(n.id);
    if (n.op == "Branch") {
      l.segs.push_back(Text("만약"));
      const GraphNodeIn* cond = n.Input("cond");
      const GraphNode* src = cond ? Source(cond->text) : nullptr;
      if (src && FindCmp(src->op) && src->id != n.id) Inline(*src, l.segs, 1, true);
      else {
        ValueOf(n, "cond", l.segs, 1);
        l.segs.push_back(Text("이면"));
      }
      out_.push_back(std::move(l));
      Chain(n, "true", indent + 1);
      if (!g_.Next(n, "false").empty()) {
        SentenceLine e;
        e.indent = indent;
        e.node = n.id;
        e.segs.push_back(Text("아니면"));
        out_.push_back(std::move(e));
        Chain(n, "false", indent + 1);
      }
      return;
    }
    if (n.op == "For") {
      ValueOf(n, "from", l.segs, 1);
      l.segs.push_back(Text("부터"));
      ValueOf(n, "to", l.segs, 1);
      l.segs.push_back(Text(std::format("전까지 반복 (번호는 {}.index)", n.id)));
      out_.push_back(std::move(l));
      Chain(n, "body", indent + 1);
      Chain(n, "then", indent);
      return;
    }
    if (n.op == "Fn.Return" || n.op.rfind("Call.", 0) == 0) {
      const bool ret = n.op == "Fn.Return";
      l.segs.push_back(Text(ret ? "돌려주기" : "함수 " + n.op.substr(5) + " 실행"));
      for (const GraphNodeIn& i : n.in) {
        l.segs.push_back(Text(", " + i.pin + "는"));
        ValueOf(n, i.pin, l.segs, 1);
      }
      out_.push_back(std::move(l));
      if (!ret) Chain(n, "then", indent);
      return;
    }
    if (n.op == "Set") {
      l.segs.push_back(Text("변수"));
      const GraphNodeIn* var = n.Input("var");
      l.segs.push_back({SentenceSeg::Var, var ? var->text : "—", n.id, "var"});
      l.segs.push_back(Text("를"));
      ValueOf(n, "value", l.segs, 1);
      l.segs.push_back(Text("로 정하기"));
    } else if (n.op == "Log") {
      ValueOf(n, "text", l.segs, 1);
      l.segs.push_back(Text("를 로그에 남기기"));
    } else if (g_.IsEvent(n)) {
      l.segs.push_back(Text(GraphEventTitle(n.op)));
    } else {
      // a call: "Player.Flee 를 실행, speed는 …"
      const std::string name = n.op.rfind("Api.", 0) == 0 ? n.op.substr(4) : n.op;
      l.segs.push_back(Text(name + " 를 실행"));
      for (const GraphNodeIn& i : n.in) {
        l.segs.push_back(Text(", " + i.pin + "는"));
        ValueOf(n, i.pin, l.segs, 1);
      }
    }
    out_.push_back(std::move(l));
    Chain(n, "then", indent);
  }
};
} // namespace

std::string GraphEventTitle(const std::string& op) {
  if (op == "Event.Start") return "시작할 때";
  if (op == "Event.Update") return "매 프레임";
  if (op == "Event.FixedUpdate") return "고정 간격마다";
  if (op == "Event.OnCollisionEnter") return "부딪힐 때";
  if (op == "Event.OnCollisionExit") return "떨어질 때";
  if (op == "Event.OnTriggerEnter") return "영역에 들어갈 때";
  if (op == "Event.OnTriggerExit") return "영역에서 나갈 때";
  if (op == "Event.OnNavArrived") return "목적지에 도착할 때";
  if (op == "Event.OnNavFailed") return "길이 없을 때";
  if (op == "Event.OnTargetSeen") return "대상이 보일 때";
  if (op == "Event.OnTargetLost") return "대상을 잊을 때";
  if (op == "Event.OnNoiseHeard") return "소리를 들을 때";
  return op.rfind("Event.", 0) == 0 ? op.substr(6) + " 이벤트" : op;
}

std::vector<SentenceLine> GraphSentences(const Graph& g) { return Maker(g).Make(); }

std::string SentenceText(const SentenceLine& line) {
  std::string s;
  for (const SentenceSeg& seg : line.segs) {
    if (!s.empty() && seg.text.rfind(",", 0) != 0 && seg.text != ")" && s.back() != '(') s += " ";
    s += seg.text;
  }
  return s;
}

std::vector<CompareChoice> GraphCompareChoices(const std::string& op) {
  std::vector<CompareChoice> out;
  if (FindCmp(op)) {
    for (const Cmp& c : kCompare) out.push_back({c.op, c.symbol, c.words});
  } else if (FindArith(op)) {
    const bool logic = op == "Op.And" || op == "Op.Or";
    for (const Arith& a : kArith)
      if (std::string(a.op) == "Op.And" || std::string(a.op) == "Op.Or" ? logic : !logic) out.push_back({a.op, a.symbol, a.symbol});
  }
  return out;
}

std::vector<OverviewRow> GraphOverview(const Graph& g) {
  std::vector<OverviewRow> rows;
  for (const GraphNode& n : g.nodes) {
    if (!n.raw.empty() || !g.IsEvent(n)) continue;
    std::set<std::string> seen;
    std::vector<const GraphNode*> stack = {&n};
    while (!stack.empty()) { // everything the event starts, by exec lines
      const GraphNode* c = stack.back();
      stack.pop_back();
      for (const char* pin : {"then", "true", "false", "body"})
        for (const GraphNode* x : g.Next(*c, pin))
          if (seen.insert(x->id).second) stack.push_back(x);
    }
    OverviewRow r;
    r.kind = "event";
    r.node = n.id;
    r.title = GraphEventTitle(n.op);
    r.detail = "노드 " + std::to_string(seen.size() + 1);
    r.count = (int)seen.size() + 1;
    rows.push_back(std::move(r));
  }
  for (const GraphVarDecl& v : g.vars) {
    OverviewRow r;
    r.kind = "var";
    r.title = v.name;
    r.detail = v.defaultJson;
    rows.push_back(std::move(r));
  }
  return rows;
}

} // namespace bdg
