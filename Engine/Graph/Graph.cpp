#include "Graph/Graph.h"
#include "Core/Log.h"
#include "Scene/GraphLibrary.h"
#include <functional>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <span>
#include <cstdlib>
#include <cstring>
#include <format>
#include <set>
#include <string_view>
#include <unordered_map>
#include <yyjson.h>

namespace bdg {

namespace {
std::string Quote(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
        else o += (char)c;
    }
  }
  return o + "\"";
}
std::string NumText(double v) {
  if (std::isnan(v) || std::isinf(v)) return "0";
  if (v == std::floor(v) && std::fabs(v) < 1e15) return std::format("{}", (long long)v);
  return std::format("{}", v);
}
// "[1,2,3]" -> components (false when it is not a number array)
bool ParseVec(const std::string& json, std::vector<double>& out) {
  out.clear();
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  if (!d) return false;
  yyjson_val* r = yyjson_doc_get_root(d);
  bool ok = yyjson_is_arr(r);
  if (ok) {
    size_t i, n;
    yyjson_val* v;
    yyjson_arr_foreach(r, i, n, v) {
      if (!yyjson_is_num(v)) { ok = false; break; }
      out.push_back(yyjson_get_num(v));
    }
  }
  yyjson_doc_free(d);
  return ok && !out.empty();
}
GValue MakeVec(const std::vector<double>& v) {
  std::string s = "[";
  for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + NumText(v[i]);
  return GValue::Json(s + "]");
}
bool IsLiteral(const std::string& t) { // a JSON number or bool: written bare
  if (t == "true" || t == "false") return true;
  if (t.empty()) return false;
  yyjson_doc* d = yyjson_read(t.data(), t.size(), 0);
  if (!d) return false;
  const bool num = yyjson_is_num(yyjson_doc_get_root(d));
  yyjson_doc_free(d);
  return num;
}
} // namespace

// ---------------- values ----------------
GValue GValue::FromJson(const std::string& json) {
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  if (!d) return Json(json);
  yyjson_val* r = yyjson_doc_get_root(d);
  GValue g;
  if (yyjson_is_num(r)) g = Num(yyjson_get_num(r));
  else if (yyjson_is_bool(r)) g = Num(yyjson_get_bool(r) ? 1 : 0);
  else if (yyjson_is_str(r)) g = Str(yyjson_get_str(r));
  else if (yyjson_is_null(r)) g = Num(0);
  else g = Json(json);
  yyjson_doc_free(d);
  return g;
}
bool GValue::Truthy() const { return kind == Kind::Num ? n != 0 : !s.empty(); }
std::string GValue::ToJson() const { return kind == Kind::Num ? NumText(n) : kind == Kind::Str ? Quote(s) : s; }
std::string GValue::ToText() const { return kind == Kind::Num ? NumText(n) : s; }

// ---------------- expressions ----------------
struct ENode {
  enum class T { Num, Str, Name, Unary, Binary, Call } t = T::Num;
  double n = 0;
  std::string s; // string literal / name / function / operator
  std::vector<std::unique_ptr<ENode>> kids;
};
class GraphExpr {
public:
  std::unique_ptr<ENode> root;
};

namespace {
struct Parser {
  const std::string& src;
  size_t p = 0;
  int depth = 0; // nesting of ( ) and unary signs: a file cannot overflow the stack with "((((..."
  std::string err;
  explicit Parser(const std::string& s) : src(s) {}
  void Ws() { while (p < src.size() && std::isspace((unsigned char)src[p])) ++p; }
  bool Eat(const char* t) {
    Ws();
    const size_t n = std::strlen(t);
    if (src.compare(p, n, t) != 0) return false;
    p += n;
    return true;
  }
  std::unique_ptr<ENode> Make(ENode::T t, std::string s = {}) {
    auto n = std::make_unique<ENode>();
    n->t = t;
    n->s = std::move(s);
    return n;
  }
  std::unique_ptr<ENode> Bin(std::string op, std::unique_ptr<ENode> a, std::unique_ptr<ENode> b) {
    auto n = Make(ENode::T::Binary, std::move(op));
    n->kids.push_back(std::move(a));
    n->kids.push_back(std::move(b));
    return n;
  }
  std::unique_ptr<ENode> Or() {
    auto a = And();
    while (a && Eat("||")) { auto b = And(); if (!b) return nullptr; a = Bin("||", std::move(a), std::move(b)); }
    return a;
  }
  std::unique_ptr<ENode> And() {
    auto a = Eq();
    while (a && Eat("&&")) { auto b = Eq(); if (!b) return nullptr; a = Bin("&&", std::move(a), std::move(b)); }
    return a;
  }
  std::unique_ptr<ENode> Eq() {
    auto a = Rel();
    while (a) {
      std::string op = Eat("==") ? "==" : Eat("!=") ? "!=" : "";
      if (op.empty()) break;
      auto b = Rel();
      if (!b) return nullptr;
      a = Bin(op, std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<ENode> Rel() {
    auto a = Add();
    while (a) {
      std::string op = Eat("<=") ? "<=" : Eat(">=") ? ">=" : Eat("<") ? "<" : Eat(">") ? ">" : "";
      if (op.empty()) break;
      auto b = Add();
      if (!b) return nullptr;
      a = Bin(op, std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<ENode> Add() {
    auto a = Mul();
    while (a) {
      Ws();
      char c = p < src.size() ? src[p] : 0;
      if (c != '+' && c != '-') break;
      ++p;
      auto b = Mul();
      if (!b) return nullptr;
      a = Bin(std::string(1, c), std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<ENode> Mul() {
    auto a = Unary();
    while (a) {
      Ws();
      char c = p < src.size() ? src[p] : 0;
      if (c != '*' && c != '/' && c != '%') break;
      ++p;
      auto b = Unary();
      if (!b) return nullptr;
      a = Bin(std::string(1, c), std::move(a), std::move(b));
    }
    return a;
  }
  struct Nest {
    Parser& ps;
    bool ok;
    explicit Nest(Parser& q) : ps(q), ok(++q.depth <= 48) { if (!ok) ps.err = "the expression is nested too deeply"; }
    ~Nest() { --ps.depth; }
  };
  std::unique_ptr<ENode> Unary() {
    Ws();
    if (p < src.size() && (src[p] == '-' || (src[p] == '!' && !(p + 1 < src.size() && src[p + 1] == '=')))) {
      const char c = src[p++];
      Nest nest(*this);
      if (!nest.ok) return nullptr;
      auto k = Unary();
      if (!k) return nullptr;
      auto n = Make(ENode::T::Unary, std::string(1, c));
      n->kids.push_back(std::move(k));
      return n;
    }
    return Primary();
  }
  std::unique_ptr<ENode> Primary() {
    Ws();
    if (p >= src.size()) { err = "the expression ends too early"; return nullptr; }
    const char c = src[p];
    if (c == '(') {
      ++p;
      Nest nest(*this);
      if (!nest.ok) return nullptr;
      auto e = Or();
      if (!e) return nullptr;
      if (!Eat(")")) { err = "missing )"; return nullptr; }
      return e;
    }
    if (std::isdigit((unsigned char)c) || c == '.') {
      size_t q = p;
      while (q < src.size() && (std::isdigit((unsigned char)src[q]) || src[q] == '.')) ++q;
      if (q < src.size() && (src[q] == 'e' || src[q] == 'E')) {
        size_t r = q + 1;
        if (r < src.size() && (src[r] == '+' || src[r] == '-')) ++r;
        if (r < src.size() && std::isdigit((unsigned char)src[r])) {
          q = r;
          while (q < src.size() && std::isdigit((unsigned char)src[q])) ++q;
        }
      }
      auto n = Make(ENode::T::Num);
      try { n->n = std::stod(src.substr(p, q - p)); } catch (...) { err = "bad number"; return nullptr; }
      p = q;
      return n;
    }
    if (c == '"' || c == '\'') {
      ++p;
      std::string s;
      while (p < src.size() && src[p] != c) {
        if (src[p] == '\\' && p + 1 < src.size()) ++p;
        s += src[p++];
      }
      if (p >= src.size()) { err = "string not closed"; return nullptr; }
      ++p;
      return Make(ENode::T::Str, s);
    }
    if (std::isalpha((unsigned char)c) || c == '_') {
      size_t q = p;
      while (q < src.size() && (std::isalnum((unsigned char)src[q]) || src[q] == '_' || src[q] == '.')) ++q;
      std::string name = src.substr(p, q - p);
      p = q;
      Ws();
      if (p < src.size() && src[p] == '(') { // a function call
        ++p;
        Nest nest(*this);
        if (!nest.ok) return nullptr;
        auto call = Make(ENode::T::Call, name);
        if (!Eat(")")) {
          do {
            auto a = Or();
            if (!a) return nullptr;
            call->kids.push_back(std::move(a));
          } while (Eat(","));
          if (!Eat(")")) { err = "missing ) after the arguments of " + name; return nullptr; }
        }
        return call;
      }
      return Make(ENode::T::Name, name);
    }
    err = std::format("unexpected '{}'", c);
    return nullptr;
  }
};

bool Lookup(GraphEnv& env, const std::string& name, GValue& out) {
  if (env.Lookup(name, out)) return true;
  const size_t dot = name.find_last_of('.'); // "pos.x": a component of a vector value
  if (dot == std::string::npos) return false;
  GValue base;
  if (!Lookup(env, name.substr(0, dot), base) || base.kind != GValue::Kind::Json) return false;
  const std::string c = name.substr(dot + 1);
  const int idx = c == "x" || c == "r" ? 0 : c == "y" || c == "g" ? 1 : c == "z" || c == "b" ? 2 : c == "w" || c == "a" ? 3 : -1;
  std::vector<double> v;
  if (idx < 0 || !ParseVec(base.s, v) || idx >= (int)v.size()) return false;
  out = GValue::Num(v[(size_t)idx]);
  return true;
}

bool EvalNode(const ENode& n, GraphEnv& env, GValue& out, std::string& err);

bool Arith(const std::string& op, const GValue& a, const GValue& b, GValue& out, std::string& err) {
  if (op == "+" && (a.kind == GValue::Kind::Str || b.kind == GValue::Kind::Str)) { out = GValue::Str(a.ToText() + b.ToText()); return true; }
  const bool av = a.kind == GValue::Kind::Json, bv = b.kind == GValue::Kind::Json;
  if (av || bv) { // vectors: a + b, a - b, a * k, k * a, a / k
    std::vector<double> x, y;
    if ((av && !ParseVec(a.s, x)) || (bv && !ParseVec(b.s, y))) { err = "a vector expected"; return false; }
    if (av && bv) {
      if ((op != "+" && op != "-") || x.size() != y.size()) { err = "vectors of the same size can be added or subtracted"; return false; }
      for (size_t i = 0; i < x.size(); ++i) x[i] = op == "+" ? x[i] + y[i] : x[i] - y[i];
      out = MakeVec(x);
      return true;
    }
    const bool vecLeft = av;
    std::vector<double>& v = vecLeft ? x : y;
    const GValue& s = vecLeft ? b : a;
    if (s.kind != GValue::Kind::Num) { err = "a number and a vector expected"; return false; }
    if (op == "*") for (double& c : v) c *= s.n;
    else if (op == "/" && vecLeft && s.n != 0) for (double& c : v) c /= s.n;
    else { err = "only vector * number and vector / number"; return false; }
    out = MakeVec(v);
    return true;
  }
  if (a.kind != GValue::Kind::Num || b.kind != GValue::Kind::Num) { err = "numbers expected for " + op; return false; }
  double r = 0;
  if (op == "+") r = a.n + b.n;
  else if (op == "-") r = a.n - b.n;
  else if (op == "*") r = a.n * b.n;
  else if (op == "/") { if (b.n == 0) { err = "divided by zero"; return false; } r = a.n / b.n; }
  else if (op == "%") { if (b.n == 0) { err = "divided by zero"; return false; } r = std::fmod(a.n, b.n); }
  out = GValue::Num(r);
  return true;
}

bool CallFn(const std::string& fn, std::span<const GValue> a, GValue& out, std::string& err) {
  auto num = [&](size_t i) { return i < a.size() && a[i].kind == GValue::Kind::Num ? a[i].n : std::nan(""); };
  auto need = [&](size_t n) {
    if (a.size() != n) { err = std::format("{} takes {} argument(s)", fn, n); return false; }
    return true;
  };
  auto num1 = [&](double (*f)(double)) {
    if (!need(1)) return false;
    if (a[0].kind != GValue::Kind::Num) { err = fn + " needs a number"; return false; }
    out = GValue::Num(f(a[0].n));
    return true;
  };
  if (fn == "sin") return num1([](double v) { return std::sin(v); });
  if (fn == "cos") return num1([](double v) { return std::cos(v); });
  if (fn == "tan") return num1([](double v) { return std::tan(v); });
  if (fn == "asin") return num1([](double v) { return std::asin(v); });
  if (fn == "acos") return num1([](double v) { return std::acos(v); });
  if (fn == "atan") return num1([](double v) { return std::atan(v); });
  if (fn == "abs") return num1([](double v) { return std::fabs(v); });
  if (fn == "sqrt") return num1([](double v) { return v < 0 ? 0.0 : std::sqrt(v); });
  if (fn == "floor") return num1([](double v) { return std::floor(v); });
  if (fn == "ceil") return num1([](double v) { return std::ceil(v); });
  if (fn == "round") return num1([](double v) { return std::round(v); });
  if (fn == "sign") return num1([](double v) { return v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0; });
  if (fn == "fract") return num1([](double v) { return v - std::floor(v); });
  if (fn == "min" || fn == "max" || fn == "pow" || fn == "atan2") {
    if (!need(2)) return false;
    const double x = num(0), y = num(1);
    if (std::isnan(x) || std::isnan(y)) { err = fn + " needs numbers"; return false; }
    out = GValue::Num(fn == "min" ? std::min(x, y) : fn == "max" ? std::max(x, y) : fn == "pow" ? std::pow(x, y) : std::atan2(x, y));
    return true;
  }
  if (fn == "clamp" || fn == "lerp") {
    if (!need(3)) return false;
    const double x = num(0), y = num(1), z = num(2);
    if (std::isnan(x) || std::isnan(y) || std::isnan(z)) { err = fn + " needs numbers"; return false; }
    out = GValue::Num(fn == "clamp" ? std::clamp(x, std::min(y, z), std::max(y, z)) : x + (y - x) * z);
    return true;
  }
  if (fn == "vec2" || fn == "vec3" || fn == "vec4") {
    const size_t n = (size_t)(fn[3] - '0');
    if (!need(n)) return false;
    std::vector<double> v;
    for (size_t i = 0; i < n; ++i) {
      if (std::isnan(num(i))) { err = fn + " needs numbers"; return false; }
      v.push_back(num(i));
    }
    out = MakeVec(v);
    return true;
  }
  if (fn == "len" || fn == "distance" || fn == "dot") {
    if (!need(fn == "len" ? 1 : 2)) return false;
    std::vector<double> x, y;
    if (!ParseVec(a[0].s, x) || (fn != "len" && (!ParseVec(a[1].s, y) || y.size() != x.size()))) { err = fn + " needs vectors of the same size"; return false; }
    double r = 0;
    for (size_t i = 0; i < x.size(); ++i) r += fn == "len" ? x[i] * x[i] : fn == "dot" ? x[i] * y[i] : (x[i] - y[i]) * (x[i] - y[i]);
    out = GValue::Num(fn == "dot" ? r : std::sqrt(r));
    return true;
  }
  if (fn == "x" || fn == "y" || fn == "z" || fn == "w") {
    if (!need(1)) return false;
    std::vector<double> v;
    const size_t i = fn == "x" ? 0 : fn == "y" ? 1 : fn == "z" ? 2 : 3;
    if (!ParseVec(a[0].s, v) || i >= v.size()) { err = fn + " needs a vector with that component"; return false; }
    out = GValue::Num(v[i]);
    return true;
  }
  if (fn == "str") { if (!need(1)) return false; out = GValue::Str(a[0].ToText()); return true; }
  if (fn == "num") {
    if (!need(1)) return false;
    try { out = GValue::Num(a[0].kind == GValue::Kind::Num ? a[0].n : std::stod(a[0].s)); } catch (...) { out = GValue::Num(0); }
    return true;
  }
  err = "unknown function " + fn;
  return false;
}

bool EvalNode(const ENode& n, GraphEnv& env, GValue& out, std::string& err) {
  switch (n.t) {
    case ENode::T::Num: out = GValue::Num(n.n); return true;
    case ENode::T::Str: out = GValue::Str(n.s); return true;
    case ENode::T::Name:
      if (n.s == "true") { out = GValue::Num(1); return true; }
      if (n.s == "false") { out = GValue::Num(0); return true; }
      if (n.s == "pi") { out = GValue::Num(3.14159265358979323846); return true; }
      if (!Lookup(env, n.s, out)) { err = "unknown name \"" + n.s + "\""; return false; }
      return true;
    case ENode::T::Unary: {
      GValue v;
      if (!EvalNode(*n.kids[0], env, v, err)) return false;
      if (n.s == "!") { out = GValue::Num(v.Truthy() ? 0 : 1); return true; }
      if (v.kind == GValue::Kind::Num) { out = GValue::Num(-v.n); return true; }
      return Arith("*", v, GValue::Num(-1), out, err);
    }
    case ENode::T::Binary: {
      GValue a, b;
      if (!EvalNode(*n.kids[0], env, a, err)) return false;
      if (n.s == "&&" || n.s == "||") { // short circuit
        if ((n.s == "&&") != a.Truthy()) { out = GValue::Num(a.Truthy() ? 1 : 0); return true; }
        if (!EvalNode(*n.kids[1], env, b, err)) return false;
        out = GValue::Num(b.Truthy() ? 1 : 0);
        return true;
      }
      if (!EvalNode(*n.kids[1], env, b, err)) return false;
      if (n.s == "==" || n.s == "!=") {
        const bool same = a.kind == b.kind && (a.kind == GValue::Kind::Num ? a.n == b.n : a.s == b.s);
        out = GValue::Num((n.s == "==") == same ? 1 : 0);
        return true;
      }
      if (n.s == "<" || n.s == ">" || n.s == "<=" || n.s == ">=") {
        if (a.kind != b.kind || a.kind == GValue::Kind::Json) { err = "compare two numbers or two texts"; return false; }
        const int c = a.kind == GValue::Kind::Num ? (a.n < b.n ? -1 : a.n > b.n ? 1 : 0) : a.s.compare(b.s);
        out = GValue::Num((n.s == "<" ? c < 0 : n.s == ">" ? c > 0 : n.s == "<=" ? c <= 0 : c >= 0) ? 1 : 0);
        return true;
      }
      return Arith(n.s, a, b, out, err);
    }
    case ENode::T::Call: {
      std::vector<GValue> args;
      for (const auto& k : n.kids) {
        GValue v;
        if (!EvalNode(*k, env, v, err)) return false;
        args.push_back(std::move(v));
      }
      return CallFn(n.s, args, out, err);
    }
  }
  return false;
}

// ---- GX-P: the lowered form (the same rules as EvalNode, with codes instead of texts) ----
enum Code { cNum, cStr, cName, cNot, cNeg, cAnd, cOr, cEq, cNe, cLt, cGt, cLe, cGe, cAdd, cSub, cMul, cDiv, cMod, cCall };

int LowerNode(const ENode& n, GraphCode& code, const std::function<int(const std::string&)>& slotOf) {
  GraphCode::Node g;
  switch (n.t) {
    case ENode::T::Num: g.code = cNum; g.n = n.n; break;
    case ENode::T::Str:
      g.code = cStr;
      g.str = (int)code.strs.size();
      code.strs.push_back(n.s);
      break;
    case ENode::T::Name: {
      if (n.s == "true" || n.s == "false" || n.s == "pi") { g.code = cNum; g.n = n.s == "true" ? 1 : n.s == "false" ? 0 : 3.14159265358979323846; break; }
      // the entry for a name, and for each name before a '.' (Lookup's fallback: "pos.x" is component x of pos)
      std::function<int(const std::string&)> entry = [&](const std::string& name) -> int {
        GraphCode::Name e;
        e.slot = slotOf(name);
        e.text = (int)code.strs.size();
        code.strs.push_back(name);
        if (const size_t dot = name.find_last_of('.'); dot != std::string::npos) {
          const std::string c = name.substr(dot + 1);
          e.comp = c == "x" || c == "r" ? 0 : c == "y" || c == "g" ? 1 : c == "z" || c == "b" ? 2 : c == "w" || c == "a" ? 3 : -1;
          e.base = entry(name.substr(0, dot));
        }
        code.names.push_back(e);
        return (int)code.names.size() - 1;
      };
      g.code = cName;
      g.a = entry(n.s);
      break;
    }
    case ENode::T::Unary:
      g.code = n.s == "!" ? cNot : cNeg;
      g.a = LowerNode(*n.kids[0], code, slotOf);
      break;
    case ENode::T::Binary: {
      static const std::pair<const char*, int> ops[] = {{"&&", cAnd}, {"||", cOr}, {"==", cEq}, {"!=", cNe}, {"<", cLt}, {">", cGt}, {"<=", cLe},
                                                        {">=", cGe}, {"+", cAdd}, {"-", cSub}, {"*", cMul}, {"/", cDiv}, {"%", cMod}};
      g.code = -1;
      for (const auto& [t, c] : ops)
        if (n.s == t) g.code = c;
      if (g.code < 0) { g.code = cAdd; g.str = (int)code.strs.size(); code.strs.push_back(n.s); } // another operator: Arith says so
      g.a = LowerNode(*n.kids[0], code, slotOf);
      g.b = LowerNode(*n.kids[1], code, slotOf);
      break;
    }
    case ENode::T::Call: {
      g.code = cCall;
      g.str = (int)code.strs.size();
      code.strs.push_back(n.s);
      std::vector<int> kids;
      for (const auto& k : n.kids) kids.push_back(LowerNode(*k, code, slotOf));
      g.first = (int)code.args.size();
      g.argc = (int)kids.size();
      code.args.insert(code.args.end(), kids.begin(), kids.end());
      break;
    }
  }
  code.nodes.push_back(g);
  return (int)code.nodes.size() - 1;
}

void CollectNames(const ENode& n, std::vector<std::string>& out) {
  if (n.t == ENode::T::Name && n.s != "true" && n.s != "false" && n.s != "pi") out.push_back(n.s);
  for (const auto& k : n.kids) CollectNames(*k, out);
}
} // namespace

bool GraphExprPtr::Compile(const std::string& text, std::string* error) {
  expr_.reset();
  if (text.size() > 4000) { // a left-deep chain of thousands of terms would recurse that deep when it runs
    if (error) *error = "the expression is too long (more than 4000 characters)";
    return false;
  }
  Parser ps(text);
  auto root = ps.Or();
  if (root) {
    ps.Ws();
    if (ps.p < text.size()) { ps.err = std::format("unexpected '{}'", text[ps.p]); root.reset(); }
  }
  if (!root) {
    if (error) *error = ps.err.empty() ? "empty expression" : ps.err;
    return false;
  }
  auto e = std::make_shared<GraphExpr>();
  e->root = std::move(root);
  expr_ = std::move(e);
  return true;
}
bool GraphExprPtr::Eval(GraphEnv& env, GValue& out, std::string* error) const {
  if (!expr_) { if (error) *error = "not compiled"; return false; }
  std::string err;
  if (EvalNode(*expr_->root, env, out, err)) return true;
  if (error) *error = err;
  return false;
}
void GraphExprPtr::Names(std::vector<std::string>& out) const {
  if (expr_) CollectNames(*expr_->root, out);
}
int GraphExprPtr::Lower(GraphCode& code, const std::function<int(const std::string&)>& slotOf) const {
  return expr_ ? LowerNode(*expr_->root, code, slotOf) : -1;
}

bool GraphCode::Name1(int name, GraphSlotEnv& env, GValue& out) const { // Lookup(): the name, else a component of the name before '.'
  const Name& e = names[(size_t)name];
  if (env.Load(e.slot, out)) return true;
  if (e.base < 0) return false;
  GValue base;
  if (!Name1(e.base, env, base) || base.kind != GValue::Kind::Json) return false;
  std::vector<double> v;
  if (e.comp < 0 || !ParseVec(base.s, v) || e.comp >= (int)v.size()) return false;
  out = GValue::Num(v[(size_t)e.comp]);
  return true;
}

bool GraphCode::Eval(int root, GraphSlotEnv& env, GValue& out, std::string& err) const {
  const Node& n = nodes[(size_t)root];
  switch (n.code) {
    case cNum: out = GValue::Num(n.n); return true;
    case cStr: out = GValue::Str(strs[(size_t)n.str]); return true;
    case cName:
      if (!Name1(n.a, env, out)) { err = "unknown name \"" + strs[(size_t)names[(size_t)n.a].text] + "\""; return false; }
      return true;
    case cNot:
    case cNeg: {
      GValue v;
      if (!Eval(n.a, env, v, err)) return false;
      if (n.code == cNot) { out = GValue::Num(v.Truthy() ? 0 : 1); return true; }
      if (v.kind == GValue::Kind::Num) { out = GValue::Num(-v.n); return true; }
      return Arith("*", v, GValue::Num(-1), out, err);
    }
    case cCall: {
      GValue small[4];
      std::vector<GValue> many;
      GValue* a = small;
      if (n.argc > 4) { many.resize((size_t)n.argc); a = many.data(); }
      for (int i = 0; i < n.argc; ++i)
        if (!Eval(args[(size_t)(n.first + i)], env, a[i], err)) return false;
      return CallFn(strs[(size_t)n.str], std::span<const GValue>(a, (size_t)n.argc), out, err);
    }
    default: break;
  }
  GValue a, b;
  if (!Eval(n.a, env, a, err)) return false;
  if (n.code == cAnd || n.code == cOr) { // short circuit
    if ((n.code == cAnd) != a.Truthy()) { out = GValue::Num(a.Truthy() ? 1 : 0); return true; }
    if (!Eval(n.b, env, b, err)) return false;
    out = GValue::Num(b.Truthy() ? 1 : 0);
    return true;
  }
  if (!Eval(n.b, env, b, err)) return false;
  if (n.code == cEq || n.code == cNe) {
    const bool same = a.kind == b.kind && (a.kind == GValue::Kind::Num ? a.n == b.n : a.s == b.s);
    out = GValue::Num((n.code == cEq) == same ? 1 : 0);
    return true;
  }
  if (n.code >= cLt && n.code <= cGe) {
    if (a.kind != b.kind || a.kind == GValue::Kind::Json) { err = "compare two numbers or two texts"; return false; }
    const int c = a.kind == GValue::Kind::Num ? (a.n < b.n ? -1 : a.n > b.n ? 1 : 0) : a.s.compare(b.s);
    out = GValue::Num((n.code == cLt ? c < 0 : n.code == cGt ? c > 0 : n.code == cLe ? c <= 0 : c >= 0) ? 1 : 0);
    return true;
  }
  if (n.str < 0 && a.kind == GValue::Kind::Num && b.kind == GValue::Kind::Num) { // numbers: Arith's last part, without its texts
    double r = 0;
    switch (n.code) {
      case cAdd: r = a.n + b.n; break;
      case cSub: r = a.n - b.n; break;
      case cMul: r = a.n * b.n; break;
      case cDiv: if (b.n == 0) { err = "divided by zero"; return false; } r = a.n / b.n; break;
      default: if (b.n == 0) { err = "divided by zero"; return false; } r = std::fmod(a.n, b.n); break;
    }
    out = GValue::Num(r);
    return true;
  }
  static const char* const sym[] = {"+", "-", "*", "/", "%"};
  return Arith(n.str >= 0 ? strs[(size_t)n.str] : std::string(sym[n.code - cAdd]), a, b, out, err);
}

// ---------------- the graph ----------------
const std::vector<GraphOpInfo>& GraphOps() {
  static const std::vector<GraphOpInfo> ops = {
      {"Op.<", "<", "Less", {"a", "b"}, true},           {"Op.<=", "<=", "Less Equal", {"a", "b"}, true},
      {"Op.>", ">", "Greater", {"a", "b"}, true},        {"Op.>=", ">=", "Greater Equal", {"a", "b"}, true},
      {"Op.==", "==", "Equal", {"a", "b"}, true},        {"Op.!=", "!=", "Not Equal", {"a", "b"}, true},
      {"Op.And", "AND", "And", {"a", "b"}, true},        {"Op.Or", "OR", "Or", {"a", "b"}, true},
      {"Op.Not", "NOT", "Not", {"a"}, true},             {"Op.+", "+", "Add", {"a", "b"}, false},
      {"Op.-", "-", "Subtract", {"a", "b"}, false},      {"Op.*", "*", "Multiply", {"a", "b"}, false},
      {"Op./", "/", "Divide", {"a", "b"}, false},        {"Op.%", "%", "Modulo", {"a", "b"}, false},
      {"Op.Min", "min", "Min", {"a", "b"}, false},       {"Op.Max", "max", "Max", {"a", "b"}, false},
      {"Op.Abs", "abs", "Abs", {"a"}, false},            {"Op.Clamp", "clamp", "Clamp", {"a", "lo", "hi"}, false},
  };
  return ops;
}
const GraphOpInfo* FindGraphOp(const std::string& op) {
  for (const GraphOpInfo& i : GraphOps())
    if (i.op == op) return &i;
  return nullptr;
}
bool ApplyGraphOp(const std::string& op, const std::vector<GValue>& a, GValue& out, std::string* error) {
  const GraphOpInfo* info = FindGraphOp(op);
  std::string err;
  auto fail = [&](const std::string& why) {
    if (error) *error = why;
    return false;
  };
  if (!info) return fail("unknown operator " + op);
  if (a.size() != info->in.size()) return fail(std::format("{} takes {} input(s)", info->name, info->in.size()));
  const std::string sym = op.substr(3);
  if (sym == "And") { out = GValue::Num(a[0].Truthy() && a[1].Truthy() ? 1 : 0); return true; }
  if (sym == "Or") { out = GValue::Num(a[0].Truthy() || a[1].Truthy() ? 1 : 0); return true; }
  if (sym == "Not") { out = GValue::Num(a[0].Truthy() ? 0 : 1); return true; }
  if (sym == "==" || sym == "!=") {
    const bool same = a[0].kind == a[1].kind && (a[0].kind == GValue::Kind::Num ? a[0].n == a[1].n : a[0].s == a[1].s);
    out = GValue::Num((sym == "==") == same ? 1 : 0);
    return true;
  }
  if (sym == "<" || sym == ">" || sym == "<=" || sym == ">=") {
    if (a[0].kind != a[1].kind || a[0].kind == GValue::Kind::Json) return fail("compare two numbers or two texts");
    const int c = a[0].kind == GValue::Kind::Num ? (a[0].n < a[1].n ? -1 : a[0].n > a[1].n ? 1 : 0) : a[0].s.compare(a[1].s);
    out = GValue::Num((sym == "<" ? c < 0 : sym == ">" ? c > 0 : sym == "<=" ? c <= 0 : c >= 0) ? 1 : 0);
    return true;
  }
  if (sym == "+" || sym == "-" || sym == "*" || sym == "/" || sym == "%") {
    if (!Arith(sym, a[0], a[1], out, err)) return fail(err);
    return true;
  }
  if (!CallFn(sym == "Min" ? "min" : sym == "Max" ? "max" : sym == "Abs" ? "abs" : "clamp", a, out, err)) return fail(err);
  return true;
}

bool ApplyGraphOpInfo(const GraphOpInfo& info, std::span<const GValue> a, GValue& out, std::string* error) {
  // ApplyGraphOp after its lookup; numbers go straight through (what Arith / CallFn would give them)
  const std::string& sym = info.symbol;
  auto num = [&](size_t i) { return a[i].kind == GValue::Kind::Num && !std::isnan(a[i].n); };
  if (sym == "AND") { out = GValue::Num(a[0].Truthy() && a[1].Truthy() ? 1 : 0); return true; }
  if (sym == "OR") { out = GValue::Num(a[0].Truthy() || a[1].Truthy() ? 1 : 0); return true; }
  if (sym == "NOT") { out = GValue::Num(a[0].Truthy() ? 0 : 1); return true; }
  if (sym == "==" || sym == "!=") {
    const bool same = a[0].kind == a[1].kind && (a[0].kind == GValue::Kind::Num ? a[0].n == a[1].n : a[0].s == a[1].s);
    out = GValue::Num((sym == "==") == same ? 1 : 0);
    return true;
  }
  if (sym == "abs" && num(0)) { out = GValue::Num(std::fabs(a[0].n)); return true; }
  if (a.size() == 2 && num(0) && num(1)) {
    const double x = a[0].n, y = a[1].n;
    const char c = sym[0];
    if (sym.size() == 1 && c == '+') { out = GValue::Num(x + y); return true; }
    if (sym.size() == 1 && c == '-') { out = GValue::Num(x - y); return true; }
    if (sym.size() == 1 && c == '*') { out = GValue::Num(x * y); return true; }
    if (sym.size() == 1 && c == '<') { out = GValue::Num(x < y ? 1 : 0); return true; }
    if (sym.size() == 1 && c == '>') { out = GValue::Num(x > y ? 1 : 0); return true; }
    if (sym == "<=") { out = GValue::Num(x <= y ? 1 : 0); return true; }
    if (sym == ">=") { out = GValue::Num(x >= y ? 1 : 0); return true; }
    if (sym.size() == 1 && c == '/' && y != 0) { out = GValue::Num(x / y); return true; }
    if (sym.size() == 1 && c == '%' && y != 0) { out = GValue::Num(std::fmod(x, y)); return true; }
    if (sym == "min") { out = GValue::Num(std::min(x, y)); return true; }
    if (sym == "max") { out = GValue::Num(std::max(x, y)); return true; }
  }
  std::vector<GValue> list(a.begin(), a.end()); // the rest (texts, vectors, errors): as ApplyGraphOp does it
  return ApplyGraphOp(info.op, list, out, error);
}

const std::vector<GraphApiInfo>& GraphApiNodes() {
  static const std::vector<GraphApiInfo> nodes = {
      {"Api.Game.Find", "Game.Find", "find", {{"name", "''"}}, true, ""},
      {"Api.Game.Spawn", "Game.Spawn", "spawn", {{"name", "'Object'"}, {"position", "vec3(0, 0, 0)"}}, false, ""},
      {"Api.Game.Destroy", "Game.Destroy", "destroy", {{"target", "self"}}, false, ""},
      {"Api.Game.SpawnDecal", "Game.SpawnDecal", "decal.spawn", {{"position", "vec3(0, 0, 0)"}, {"normal", "vec3(0, 1, 0)"}, {"size", "0.5"}, {"material", "''"}, {"lifetime", "0"}}, false, ""},
      {"Api.Audio.Play", "Audio.Play", "audio.play", {{"clip", "''"}, {"volume", "1"}, {"pitch", "1"}, {"group", "'Effects'"}, {"loop", "false"}}, false, ""},
      {"Api.Vfx.Play", "Vfx.Play", "vfx.play", {{"effect", "'Spark'"}, {"at", "vec3(0, 0, 0)"}}, false, ""},
      {"Api.Vfx.Set", "Vfx.Set", "vfx.set", {{"effect", "self"}, {"name", "'rate'"}, {"value", "1"}}, false, ""},
      {"Api.Audio.StopAll", "Audio.StopAll", "audio.stopall", {}, false, ""},
      {"Api.Audio.SetGroupVolume", "Audio.SetGroupVolume", "audio.volume", {{"group", "'Music'"}, {"volume", "1"}}, false, ""},
      {"Api.Nav.MoveTo", "Nav.MoveTo", "nav.moveto", {{"target", "self"}, {"position", "vec3(0, 0, 0)"}}, false, ""},
      {"Api.Nav.Follow", "Nav.Follow", "nav.follow", {{"target", "self"}, {"other", "'Player'"}}, false, ""},
      {"Api.Nav.Stop", "Nav.Stop", "nav.stop", {{"target", "self"}}, false, ""},
      {"Api.Nav.Status", "Nav.Status", "nav.status", {{"target", "self"}}, true, "status"},
      {"Api.Nav.Remaining", "Nav.Remaining", "nav.remaining", {{"target", "self"}}, true, "remaining"},
      {"Api.BT.Get", "BT.Get", "bt.get", {{"target", "self"}, {"key", "'target'"}}, true, "value"},
      {"Api.BT.Set", "BT.Set", "bt.set", {{"target", "self"}, {"key", "'target'"}, {"value", "0"}}, false, ""},
      {"Api.BT.Finish", "BT.Finish", "bt.finish", {{"target", "self"}, {"success", "true"}}, false, ""},
      {"Api.AI.MakeNoise", "AI.MakeNoise", "ai.noise", {{"position", "vec3(0, 0, 0)"}, {"loudness", "1"}, {"source", "self"}}, false, ""},
      {"Api.AI.CanSee", "AI.CanSee", "ai.cansee", {{"target", "self"}, {"other", "'Player'"}}, true, "value"},
      {"Api.AI.Target", "AI.Target", "ai.target", {{"target", "self"}}, true, "value"},
      {"Api.Physics.Raycast", "Physics.Raycast", "raycast", {{"origin", "vec3(0, 0, 0)"}, {"dir", "vec3(0, -1, 0)"}, {"max", "100"}}, true, "distance"},
      {"Api.Physics.OverlapSphere", "Physics.OverlapSphere", "overlap", {{"center", "vec3(0, 0, 0)"}, {"radius", "1"}}, true, "count"},
      {"Api.Debug.DrawLine", "Debug.DrawLine", "debug.line", {{"from", "vec3(0, 0, 0)"}, {"to", "vec3(0, 2, 0)"}, {"duration", "0"}}, false, ""},
      {"Api.Debug.DrawRay", "Debug.DrawRay", "debug.ray", {{"origin", "vec3(0, 0, 0)"}, {"dir", "vec3(0, 0, -1)"}, {"length", "10"}, {"duration", "0"}}, false, ""},
      {"Api.Debug.DrawArrow", "Debug.DrawArrow", "debug.arrow", {{"from", "vec3(0, 0, 0)"}, {"to", "vec3(0, 2, 0)"}, {"duration", "0"}}, false, ""},
      {"Api.Debug.DrawBox", "Debug.DrawBox", "debug.box", {{"center", "vec3(0, 0, 0)"}, {"size", "vec3(1, 1, 1)"}, {"duration", "0"}}, false, ""},
      {"Api.Debug.DrawSphere", "Debug.DrawSphere", "debug.sphere", {{"center", "vec3(0, 0, 0)"}, {"radius", "0.5"}, {"duration", "0"}}, false, ""},
      {"Api.Debug.DrawCapsule", "Debug.DrawCapsule", "debug.capsule", {{"from", "vec3(0, 0, 0)"}, {"to", "vec3(0, 1, 0)"}, {"radius", "0.3"}, {"duration", "0"}}, false, ""},
      {"Api.Debug.DrawText", "Debug.DrawText", "debug.text", {{"at", "vec3(0, 1, 0)"}, {"text", "'debug'"}, {"duration", "0"}}, false, ""},
      {"Api.Settings.Get", "Settings.Get", "settings.get", {{"key", "'audio.master'"}}, true, ""},
      {"Api.Settings.Set", "Settings.Set", "settings.set", {{"key", "'audio.master'"}, {"value", "1"}}, false, ""},
      {"Api.Settings.Apply", "Settings.Apply", "settings.apply", {}, false, ""},
      {"Api.Settings.Save", "Settings.Save", "settings.save", {}, false, ""},
      {"Api.Settings.IsSupported", "Settings.IsSupported", "settings.supported", {{"key", "'graphics.rayShadows'"}}, true, ""},
      {"Api.Subtitle.Show", "Subtitle.Show", "subtitle.show", {{"text", "'Hello'"}, {"seconds", "3"}}, false, ""},
      {"Api.Subtitle.Hide", "Subtitle.Hide", "subtitle.hide", {}, false, ""},
      {"Api.Game.Quit", "Game.Quit", "game.quit", {}, false, ""},
      {"Api.UI.Open", "UI.Open", "ui.open", {{"name", "'MainMenu'"}}, false, ""},
      {"Api.UI.Close", "UI.Close", "ui.close", {{"name", "'MainMenu'"}}, false, ""},
      {"Api.Input.Pressed", "Input.Pressed", "input", {{"action", "'Jump'"}}, true, "pressed"},
      {"Api.Input.Released", "Input.Released", "input", {{"action", "'Jump'"}}, true, "released"},
      {"Api.Input.Down", "Input.Down", "input", {{"action", "'Jump'"}}, true, "down"},
      // 4-6b: latent nodes (Unreal's Delay): the exec line stops here and goes on from "then" when the wait is over
      {"Api.Game.Wait", "Game.Wait", "wait.time", {{"seconds", "1"}}, false, ""},
      {"Api.Game.WaitUntil", "Game.WaitUntil", "wait.until", {{"condition", "true"}}, false, ""},
      {"Api.Game.NextFrame", "Game.NextFrame", "wait.frame", {}, false, ""},
      {"Api.Game.WaitForEvent", "Game.WaitForEvent", "wait.event", {{"name", "'Ping'"}}, false, ""},
      {"Api.Events.Emit", "Events.Emit", "events.emit", {{"name", "'Ping'"}}, false, ""},
      {"Api.Ragdoll.Enable", "Ragdoll.Enable", "ragdoll.enable", {{"target", "self"}}, false, ""},
      {"Api.Ragdoll.Disable", "Ragdoll.Disable", "ragdoll.disable", {{"target", "self"}}, false, ""},
      {"Api.Ragdoll.BlendTo", "Ragdoll.BlendTo", "ragdoll.blend", {{"target", "self"}, {"weight", "1"}, {"seconds", "0.2"}}, false, ""},
      {"Api.Ragdoll.Hit", "Ragdoll.Hit", "ragdoll.hit", {{"target", "self"}, {"bone", "'Spine'"}, {"impulse", "vec3(0, 0, 30)"}}, false, ""},
  };
  return nodes;
}
const GraphApiInfo* FindGraphApi(const std::string& op) {
  for (const GraphApiInfo& i : GraphApiNodes())
    if (i.op == op) return &i;
  return nullptr;
}

bool IsGraphEventOp(const std::string& op) { return op.rfind("Event.", 0) == 0; }
bool IsGraphValueOp(const std::string& op) {
  if (op == "Expr" || op.rfind("Op.", 0) == 0) return true;
  const GraphApiInfo* a = FindGraphApi(op);
  return a && a->pure;
}
bool IsBuiltinGraphOp(const std::string& op) {
  static const std::set<std::string> ops = {"Event.Start", "Event.Update", "Event.FixedUpdate", "Event.OnCollisionEnter", "Event.OnCollisionExit",
                                            "Event.OnTriggerEnter", "Event.OnTriggerExit", "Branch", "For", "Set", "Log", "Expr", "Note"};
  // any "Event.Name" is a custom event (a UI button's onClick "Object:Name" sends one)
  return ops.count(op) > 0 || op.rfind("Event.", 0) == 0 || op == "Fn.Entry" || op == "Fn.Return" || op.rfind("Call.", 0) == 0 || FindGraphOp(op) != nullptr || FindGraphApi(op) != nullptr;
}
std::vector<std::string> GraphExecPins(const std::string& op) {
  if (op == "Branch") return {"true", "false"};
  if (op == "For") return {"body", "then"};
  if (IsGraphValueOp(op)) return {};
  if (op == "Note" || op == "Fn.Return") return {};
  return {"then"};
}

const GraphNodeIn* GraphNode::Input(const std::string& pin) const {
  for (const GraphNodeIn& i : in)
    if (i.pin == pin) return &i;
  return nullptr;
}
const GraphFunctionDecl* Graph::FindFunction(const std::string& name) const {
  for (const GraphFunctionDecl& f : functions)
    if (f.name == name) return &f;
  return nullptr;
}

std::string RenameIdentifiers(const std::string& text, const std::map<std::string, std::string>& map) {
  std::string out;
  auto part = [](unsigned char c) { return std::isalnum(c) || c == '_' || c >= 0x80; };
  char quote = 0;
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = (unsigned char)text[i];
    if (quote || c == '\'' || c == '"') {
      if (quote && c == (unsigned char)quote) quote = 0;
      else if (!quote) quote = (char)c;
      out += text[i++];
      continue;
    }
    if (!part(c)) {
      out += text[i++];
      continue;
    }
    size_t j = i;
    while (j < text.size() && part((unsigned char)text[j])) ++j;
    const std::string word = text.substr(i, j - i);
    const auto it = i > 0 && text[i - 1] == '.' ? map.end() : map.find(word);
    out += it == map.end() ? word : it->second;
    i = j;
  }
  return out;
}

std::shared_ptr<Graph> Graph::Expanded() const {
  auto out = std::make_shared<Graph>(*this);
  if (functions.empty()) return out;
  std::vector<GraphNode> todo; // nodes still to place: the event graph's, then the copies calls bring in
  out->nodes.clear();
  for (const GraphNode& n : nodes)
    if (n.fn.empty()) todo.push_back(n);
  auto value = [](const std::string& pin, const std::string& text) {
    GraphNodeIn in;
    in.pin = pin;
    in.text = text;
    std::string err;
    in.expr.Compile(text, &err);
    return in;
  };
  auto literal = [](const GraphVarDecl& v) { // a parameter's default as an expression
    if (v.defaultJson.size() > 1 && v.defaultJson.front() == '"') return "'" + v.defaultJson.substr(1, v.defaultJson.size() - 2) + "'";
    if (!v.defaultJson.empty() && v.defaultJson.front() == '[') return "vec3(" + v.defaultJson.substr(1, v.defaultJson.size() - 2) + ")";
    return v.defaultJson;
  };
  constexpr int kMaxDepth = 32;         // calls inside calls
  constexpr size_t kMaxNodes = 20000;   // the whole expanded graph
  std::vector<int> depth(todo.size(), 0);
  for (size_t at = 0; at < todo.size(); ++at) {
    GraphNode call = todo[at];
    depth.resize(todo.size(), 0);
    const GraphFunctionDecl* f = call.op.rfind("Call.", 0) == 0 && call.error.empty() && call.raw.empty() ? FindFunction(call.op.substr(5)) : nullptr;
    const GraphNode* entry = nullptr;
    if (f)
      for (const GraphNode& n : nodes)
        if (n.fn == f->name && n.op == "Fn.Entry" && n.error.empty()) { entry = &n; break; }
    if (!f || !entry) continue;
    if (depth[at] >= kMaxDepth || todo.size() > kMaxNodes) {
      todo[at].error = depth[at] >= kMaxDepth ? "calls nested too deep" : "the functions expand to too many nodes";
      LogWarn("graph function {}: {}", f->name, todo[at].error);
      continue;
    }
    const int inside = depth[at] + 1;
    const size_t added = todo.size();
    const std::string pre = call.id + "__";
    // what came after the call now comes after the function returns
    std::vector<std::string> then;
    for (const auto& [pin, id] : call.next)
      if (pin == "then") then.push_back(id);
    for (GraphNode& n : todo)
      if (n.after == call.id || n.after == call.id + ".then") then.push_back(n.id), n.after.clear();
    // names inside the copy: parameters become variables of this call, nodes get the call's prefix
    std::map<std::string, std::string> names;
    for (const GraphVarDecl& v : f->in) names[v.name] = pre + v.name, out->vars.push_back({pre + v.name, v.type, v.defaultJson});
    for (const GraphVarDecl& v : f->locals) names[v.name] = pre + v.name, out->vars.push_back({pre + v.name, v.type, v.defaultJson});
    for (const GraphNode& n : nodes)
      if (n.fn == f->name && !n.id.empty()) names[n.id] = pre + n.id;
    // the call's outputs, read by the nodes beside it
    std::map<std::string, std::string> outs;
    for (const GraphVarDecl& v : f->out) out->vars.push_back({pre + "r_" + v.name, v.type, v.defaultJson}), outs[v.name] = pre + "r_" + v.name;
    auto readsCall = [&](const std::string& text) {
      std::string t = text;
      for (const auto& [name, var] : outs)
        for (size_t p = t.find(call.id + "." + name); p != std::string::npos; p = t.find(call.id + "." + name, p + var.size())) t.replace(p, call.id.size() + 1 + name.size(), var);
      if (!f->out.empty()) t = RenameIdentifiers(t, {{call.id, outs[f->out[0].name]}});
      return t;
    };
    for (GraphNode& n : todo)
      if (n.id != call.id)
        for (GraphNodeIn& in : n.in)
          if (const std::string t = readsCall(in.text); t != in.text) in = value(in.pin, t);
    // the call: pass the arguments, then the entry
    std::vector<GraphNode> chain;
    auto set = [&](const std::string& id, const std::string& var, const GraphNodeIn& from) {
      GraphNode s;
      s.id = id;
      s.op = "Set";
      s.hidden = true;
      s.traceAs = call.traceAs.empty() ? call.id : call.traceAs;
      s.in.push_back(value("var", var));
      s.in.push_back(from);
      s.in.back().pin = "value";
      chain.push_back(std::move(s));
    };
    for (const GraphVarDecl& v : f->in) {
      const GraphNodeIn* arg = call.Input(v.name);
      set(pre + "arg_" + v.name, pre + v.name, arg ? *arg : value(v.name, literal(v)));
    }
    for (const GraphVarDecl& v : f->locals) set(pre + "local_" + v.name, pre + v.name, value("value", literal(v)));
    GraphNode pass = call;
    pass.op = "Fn.Pass";
    pass.in.clear();
    pass.next.clear();
    if (pass.traceAs.empty()) pass.traceAs = call.id;
    pass.next.emplace_back("then", chain.empty() ? pre + entry->id : chain.front().id);
    for (size_t k = 0; k + 1 < chain.size(); ++k) chain[k].next.emplace_back("then", chain[k + 1].id);
    if (!chain.empty()) chain.back().next.emplace_back("then", pre + entry->id);
    todo[at] = std::move(pass);
    for (GraphNode& s : chain) todo.push_back(std::move(s));
    // the body
    for (const GraphNode& n : nodes) {
      if (n.fn != f->name || !n.raw.empty() || n.op == "Note") continue;
      GraphNode c = n;
      c.id = pre + n.id;
      c.fn.clear();
      c.traceAs = n.id;
      c.calls = call.calls.empty() ? (call.traceAs.empty() ? call.id : call.traceAs) : call.calls + " › " + (call.traceAs.empty() ? call.id : call.traceAs);
      if (!c.after.empty()) c.after = pre + c.after;
      for (auto& [pin, id] : c.next) id = pre + id;
      for (GraphNodeIn& in : c.in) {
        std::string read = in.text; // "entry.amount" (a wire from the entry's pin) is the parameter itself
        for (const GraphVarDecl& v : f->in) {
          const std::string wired = entry->id + "." + v.name;
          for (size_t p = read.find(wired); p != std::string::npos; p = read.find(wired)) read.replace(p, wired.size(), v.name);
        }
        const std::string t = n.op == "Set" && in.pin == "var" && names.count(read) ? names.at(read) : RenameIdentifiers(read, names);
        if (t != in.text) in = value(in.pin, t);
      }
      if (c.op == "Fn.Entry") c.op = "Fn.Pass";
      if (c.op == "Fn.Return") { // store the outputs, then go on after the call
        std::vector<GraphNode> back;
        for (const GraphVarDecl& v : f->out) {
          const GraphNodeIn* r = c.Input(v.name);
          GraphNode s;
          s.id = c.id + "__" + v.name;
          s.op = "Set";
          s.hidden = true;
          s.traceAs = call.traceAs.empty() ? call.id : call.traceAs;
          s.in.push_back(value("var", pre + "r_" + v.name));
          s.in.push_back(r ? *r : value("value", literal(v)));
          s.in.back().pin = "value";
          back.push_back(std::move(s));
        }
        GraphNode done;
        done.id = c.id + "__done";
        done.op = "Fn.Pass";
        done.hidden = true;
        done.traceAs = call.traceAs.empty() ? call.id : call.traceAs;
        for (const std::string& id : then) done.next.emplace_back("then", id);
        back.push_back(std::move(done));
        c.op = "Fn.Pass";
        c.in.clear();
        c.next.clear();
        c.next.emplace_back("then", back.front().id);
        for (size_t k = 0; k + 1 < back.size(); ++k) back[k].next.emplace_back("then", back[k + 1].id);
        for (GraphNode& s : back) todo.push_back(std::move(s));
      }
      todo.push_back(std::move(c));
    }
    depth.resize(added, 0);
    depth.resize(todo.size(), inside);
  }
  out->nodes = std::move(todo);
  out->functions.clear();
  return out;
}

const GraphNode* Graph::ReturnOf(const std::string& fn) const {
  for (const GraphNode& n : nodes)
    if (n.fn == fn && n.op == "Fn.Return") return &n;
  return nullptr;
}

GraphNode* Graph::Find(const std::string& id) {
  for (GraphNode& n : nodes)
    if (n.id == id) return &n;
  return nullptr;
}
const GraphNode* Graph::Find(const std::string& id) const {
  for (const GraphNode& n : nodes)
    if (n.id == id) return &n;
  return nullptr;
}

std::vector<const GraphNode*> Graph::Next(const GraphNode& from, const std::string& pin) const {
  std::vector<const GraphNode*> out;
  for (const auto& [p, id] : from.next)
    if (p == pin)
      if (const GraphNode* n = Find(id)) out.push_back(n);
  for (const GraphNode& n : nodes) { // "after":"id" follows the default pin ("then"), "after":"id.pin" a named one
    if (n.after.empty() || !n.error.empty()) continue;
    const size_t dot = n.after.find('.');
    const std::string id = dot == std::string::npos ? n.after : n.after.substr(0, dot);
    const std::string p = dot == std::string::npos ? "then" : n.after.substr(dot + 1);
    if (id == from.id && p == pin && std::find(out.begin(), out.end(), &n) == out.end()) out.push_back(&n);
  }
  return out;
}

std::shared_ptr<Graph> Graph::Parse(const std::string& fileText) {
  auto g = std::make_shared<Graph>();
  // a UTF-8 byte order mark (Notepad adds one) is not part of the first line
  const std::string_view text = fileText.compare(0, 3, "\xEF\xBB\xBF") == 0 ? std::string_view(fileText).substr(3) : std::string_view(fileText);
  if (text.find('\0') != std::string_view::npos) g->problems.push_back("file: contains binary data, this is probably not a graph file");
  size_t pos = 0, lineNo = 0;
  bool first = true;
  while (pos <= text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string line(text.substr(pos, end - pos));
    pos = end + 1;
    ++lineNo;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
    const size_t f = line.find_first_not_of(" \t");
    if (f == std::string::npos || line.compare(f, 2, "//") == 0) continue;
    auto bad = [&](const std::string& why) {
      GraphNode n;
      n.raw = line;
      n.id = std::format("line{}", lineNo);
      n.op = "?";
      n.error = why;
      g->problems.push_back(std::format("line {}: {}", lineNo, why));
      g->nodes.push_back(std::move(n));
    };
    if (line.size() > (1u << 20)) { // a node line is a few hundred bytes; this is a damaged or foreign file
      bad("the line is longer than 1 MB");
      first = false;
      continue;
    }
    yyjson_doc* d = yyjson_read(line.data(), line.size(), 0);
    yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
    if (!r || !yyjson_is_obj(r)) {
      bad(d ? "not a JSON object" : lineNo > 1 && pos > text.size() ? "not valid JSON (the file ends in the middle of this line?)" : "not valid JSON");
      if (d) yyjson_doc_free(d);
      first = false;
      continue;
    }
    const bool isNode = yyjson_obj_get(r, "op") || yyjson_obj_get(r, "id");
    if (first && !isNode) { // the header
      first = false;
      g->headerRaw = line;
      if (yyjson_val* v = yyjson_obj_get(r, "v")) {
        if (!yyjson_is_int(v)) g->problems.push_back(std::format("line {}: \"v\" is not a number", lineNo));
        else if (yyjson_get_int(v) > 1) g->problems.push_back(std::format("line {}: written by a newer version (v{}), unknown parts are kept as they are", lineNo, (int)yyjson_get_int(v)));
        g->version = (int)yyjson_get_int(v);
      }
      if (yyjson_val* v = yyjson_obj_get(r, "class")) g->cls = yyjson_get_str(v) ? yyjson_get_str(v) : "";
      if (yyjson_val* v = yyjson_obj_get(r, "parent")) g->parent = yyjson_get_str(v) ? yyjson_get_str(v) : "";
      if (yyjson_val* vars = yyjson_obj_get(r, "vars"); vars && yyjson_is_obj(vars)) {
        size_t i, n;
        yyjson_val *k, *v;
        yyjson_obj_foreach(vars, i, n, k, v) {
          GraphVarDecl decl;
          decl.name = yyjson_get_str(k);
          if (yyjson_is_obj(v)) {
            if (yyjson_val* t = yyjson_obj_get(v, "type"); t && yyjson_is_str(t)) decl.type = yyjson_get_str(t);
            if (yyjson_val* df = yyjson_obj_get(v, "default")) {
              char* w = yyjson_val_write(df, 0, nullptr);
              if (w) { decl.defaultJson = w; std::free(w); }
            }
          }
          g->vars.push_back(std::move(decl));
        }
      }
      if (yyjson_val* fns = yyjson_obj_get(r, "functions"); fns && yyjson_is_obj(fns)) {
        size_t i, n;
        yyjson_val *k, *v;
        yyjson_obj_foreach(fns, i, n, k, v) {
          GraphFunctionDecl decl2;
          decl2.name = yyjson_get_str(k);
          auto params = [&](const char* side, std::vector<GraphVarDecl>& out) {
            yyjson_val* o = yyjson_is_obj(v) ? yyjson_obj_get(v, side) : nullptr;
            if (!o || !yyjson_is_obj(o)) return;
            size_t j, m;
            yyjson_val *pk, *pv;
            yyjson_obj_foreach(o, j, m, pk, pv) {
              GraphVarDecl decl;
              decl.name = yyjson_get_str(pk);
              if (yyjson_val* t = yyjson_is_obj(pv) ? yyjson_obj_get(pv, "type") : nullptr; t && yyjson_is_str(t)) decl.type = yyjson_get_str(t);
              if (yyjson_val* df = yyjson_is_obj(pv) ? yyjson_obj_get(pv, "default") : nullptr)
                if (char* w = yyjson_val_write(df, 0, nullptr)) decl.defaultJson = w, std::free(w);
              out.push_back(std::move(decl));
            }
          };
          params("in", decl2.in);
          params("out", decl2.out);
          params("locals", decl2.locals);
          g->functions.push_back(std::move(decl2));
        }
      }
      yyjson_doc_free(d);
      g->headerGen = g->HeaderLine();
      continue;
    }
    first = false;
    GraphNode n;
    n.raw = line;
    bool ok = true;
    std::string why; // the first wrong type
    size_t i, cnt;
    yyjson_val *k, *v;
    yyjson_obj_foreach(r, i, cnt, k, v) {
      const std::string key = yyjson_get_str(k);
      auto wrong = [&](const char* what) { ok = false; if (why.empty()) why = std::format("\"{}\" must be {}", key, what); };
      if (key == "id" || key == "op" || key == "after" || key == "fn") {
        if (!yyjson_is_str(v)) wrong("text");
        else (key == "id" ? n.id : key == "op" ? n.op : key == "fn" ? n.fn : n.after) = yyjson_get_str(v);
      } else if (key == "pos") {
        if (!yyjson_is_arr(v) || yyjson_arr_size(v) != 2 || !yyjson_is_num(yyjson_arr_get(v, 0)) || !yyjson_is_num(yyjson_arr_get(v, 1))) wrong("[x, y]");
        else {
          n.x = (float)yyjson_get_num(yyjson_arr_get(v, 0));
          n.y = (float)yyjson_get_num(yyjson_arr_get(v, 1));
          n.hasPos = true;
        }
      } else if (key == "in") {
        if (!yyjson_is_obj(v)) { wrong("an object of inputs"); continue; }
        size_t j, m;
        yyjson_val *pk, *pv;
        yyjson_obj_foreach(v, j, m, pk, pv) {
          GraphNodeIn in;
          in.pin = yyjson_get_str(pk);
          if (yyjson_is_str(pv)) in.text = yyjson_get_str(pv);
          else if (yyjson_is_num(pv) || yyjson_is_bool(pv)) {
            char* w = yyjson_val_write(pv, 0, nullptr);
            if (w) { in.text = w; std::free(w); }
          } else { ok = false; if (why.empty()) why = std::format("input \"{}\" is not a number, bool or text", in.pin); }
          n.in.push_back(std::move(in));
        }
      } else if (yyjson_is_str(v)) n.next.emplace_back(key, yyjson_get_str(v)); // then / true / false / body
      else wrong("the id of a node (text)");
    }
    yyjson_doc_free(d);
    if (!ok || n.id.empty() || n.op.empty()) {
      GraphNode b;
      b.raw = line;
      b.id = n.id.empty() ? std::format("line{}", lineNo) : n.id;
      b.op = n.op.empty() ? "?" : n.op;
      b.error = !ok ? why : n.id.empty() ? "no \"id\"" : "no \"op\"";
      g->problems.push_back(std::format("line {}: {}", lineNo, b.error));
      g->nodes.push_back(std::move(b));
      continue;
    }
    n.raw.clear();
    g->nodes.push_back(std::move(n));
  }
  if (!g->nodes.empty() && std::all_of(g->nodes.begin(), g->nodes.end(), [](const GraphNode& n) { return !n.raw.empty(); }) && g->headerRaw.empty())
    g->problems.push_back("file: no line of it is a graph node, this is probably not a graph file");
  g->Validate();
  return g;
}

std::string Graph::HeaderLine() const {
  std::string o = std::format("{{\"v\":{}", version);
  if (!cls.empty()) o += ",\"class\":" + Quote(cls);
  if (!parent.empty()) o += ",\"parent\":" + Quote(parent);
  if (!vars.empty()) {
    o += ",\"vars\":{";
    for (size_t i = 0; i < vars.size(); ++i)
      o += std::format("{}{}:{{\"type\":{},\"default\":{}}}", i ? "," : "", Quote(vars[i].name), Quote(vars[i].type), vars[i].defaultJson);
    o += "}";
  }
  if (!functions.empty()) o += ",\"functions\":" + FunctionsJson();
  return o + "}";
}

std::string Graph::FunctionsJson() const {
  auto params = [](const std::vector<GraphVarDecl>& list) {
    std::string p = "{";
    for (size_t i = 0; i < list.size(); ++i)
      p += std::format("{}{}:{{\"type\":{},\"default\":{}}}", i ? "," : "", Quote(list[i].name), Quote(list[i].type), list[i].defaultJson);
    return p + "}";
  };
  std::string o = "{";
  for (size_t i = 0; i < functions.size(); ++i)
    o += std::format("{}{}:{{\"in\":{},\"out\":{}{}}}", i ? "," : "", Quote(functions[i].name), params(functions[i].in), params(functions[i].out),
                     functions[i].locals.empty() ? std::string() : ",\"locals\":" + params(functions[i].locals));
  return o + "}";
}

void Graph::Validate() {
  // problems from Parse stay; Validate adds its own (and is safe to call again after an edit)
  std::erase_if(problems, [](const std::string& s) { return s.rfind("node ", 0) == 0; });
  const std::vector<GraphNodeDesc> lib = BuildGraphNodeLibrary();
  std::set<std::string> seen;
  for (GraphNode& n : nodes) {
    if (!n.raw.empty()) continue; // unreadable line: already marked
    n.error.clear();
    auto fail = [&](std::string why) {
      if (!n.error.empty()) return;
      n.error = std::move(why);
      problems.push_back(std::format("node {}: {}", n.id, n.error));
    };
    if (!seen.insert(n.id).second) fail("the id is used twice");
    const bool material = n.op.rfind("Mat.", 0) == 0; // a material graph node (Render3D/MaterialGraphDoc): its inputs are texts of the material language
    const bool tree = n.op.rfind("Bt.", 0) == 0; // a behavior tree node (AI/BtGraphDoc checks those)
    const GraphNodeDesc* desc = IsBuiltinGraphOp(n.op) || material || tree ? nullptr : FindGraphNode(lib, n.op);
    if (!IsBuiltinGraphOp(n.op) && !desc && !material && !tree) fail("unknown op \"" + n.op + "\"");
    if (material || tree) continue;
    if (!n.fn.empty() && !FindFunction(n.fn)) fail("\"fn\" names a function that is not declared: " + n.fn);
    if ((n.op == "Fn.Entry" || n.op == "Fn.Return") && n.fn.empty()) fail(n.op + " belongs in a function");
    if (IsGraphEventOp(n.op) && !n.fn.empty()) fail("an event cannot be inside a function");
    if (n.op.rfind("Call.", 0) == 0) {
      const GraphFunctionDecl* f = FindFunction(n.op.substr(5));
      if (!f) fail("there is no function \"" + n.op.substr(5) + "\"");
      else
        for (const GraphNodeIn& in : n.in)
          if (std::none_of(f->in.begin(), f->in.end(), [&](const GraphVarDecl& v) { return v.name == in.pin; })) fail("\"" + in.pin + "\" is not an input of " + f->name);
    }
    if (n.op == "Note") { // GX-1b: a box with a title that groups nodes; its inputs are text and size, not expressions
      if (!n.after.empty() || !n.next.empty()) fail("a note is not run: it has no exec pins");
      continue;
    }
    for (GraphNodeIn& in : n.in) {
      std::string err;
      if (!in.expr.Compile(in.text, &err)) fail(std::format("input {}: {}", in.pin, err));
      else if (desc) {
        const auto it = std::find_if(desc->inputs.begin(), desc->inputs.end(), [&](const GraphPin& p) { return p.name == in.pin && p.type != "exec"; });
        if (it == desc->inputs.end()) fail("input \"" + in.pin + "\" does not exist on " + desc->id);
      }
    }
    if (!n.after.empty()) {
      const size_t dot = n.after.find('.');
      const GraphNode* from = Find(dot == std::string::npos ? n.after : n.after.substr(0, dot));
      if (!from) fail("\"after\" names a node that is not there: " + n.after);
      else if (IsGraphValueOp(from->op)) fail("\"after\" names a value node (it has no exec pin)");
      else if (from->op == "Note") fail("\"after\" names a note (it has no exec pin)");
      else if (IsGraphEventOp(n.op)) fail("an event starts a run: it has no \"after\"");
    }
    for (const auto& [pin, id] : n.next) {
      const auto pins = GraphExecPins(n.op);
      if (std::find(pins.begin(), pins.end(), pin) == pins.end() && !desc) fail("\"" + pin + "\" is not an exec pin of " + n.op);
      else if (!Find(id)) fail("\"" + pin + "\" names a node that is not there: " + id);
    }
  }
  // functions: exec lines and values stay inside one function; a function that reaches a call of itself is refused
  {
    std::unordered_map<std::string, const GraphNode*> byId;
    for (const GraphNode& n : nodes) byId.emplace(n.id, &n);
    auto other = [&](const GraphNode& a, const std::string& ref) {
      const auto it = byId.find(ref.substr(0, ref.find('.')));
      return it != byId.end() && it->second->fn != a.fn;
    };
    std::map<std::string, std::set<std::string>> calls; // function -> the functions it calls
    for (const GraphNode& n : nodes)
      if (!n.fn.empty() && n.op.rfind("Call.", 0) == 0) calls[n.fn].insert(n.op.substr(5));
    std::function<bool(const std::string&, const std::string&, std::set<std::string>&)> reaches = [&](const std::string& from, const std::string& to, std::set<std::string>& done) {
      if (from == to) return true;
      if (!done.insert(from).second) return false;
      for (const std::string& next : calls[from])
        if (reaches(next, to, done)) return true;
      return false;
    };
    for (GraphNode& n : nodes) {
      if (!n.raw.empty() || n.op.rfind("Mat.", 0) == 0 || n.op.rfind("Bt.", 0) == 0 || n.op == "Note") continue;
      std::string why;
      if (!n.after.empty() && other(n, n.after)) why = "\"after\" crosses into another function";
      for (const auto& [pin, id] : n.next)
        if (other(n, id)) why = "\"" + pin + "\" leads into another function";
      std::vector<std::string> names;
      for (const GraphNodeIn& in : n.in)
        if (in.expr.Ok()) in.expr.Names(names);
      for (const std::string& name : names)
        if (other(n, name)) why = "reads a node of another function: " + name;
      std::set<std::string> done;
      if (!n.fn.empty() && n.op.rfind("Call.", 0) == 0 && reaches(n.op.substr(5), n.fn, done))
        why = "함수 " + n.fn + "은(는) 자기 자신을 부를 수 없습니다 (다른 함수를 거쳐도). 이 호출은 실행되지 않습니다";
      if (!why.empty() && n.error.empty()) {
        n.error = why;
        problems.push_back(std::format("node {}: {}", n.id, why));
      }
    }
  }
  // warnings: the graph runs, but probably not as meant
  warnings.clear();
  for (GraphNode& n : nodes) n.warning.clear(), n.deadPin.clear();
  auto warn = [&](GraphNode& n, const std::string& why, const std::string& pin) {
    if (!n.warning.empty() || !n.error.empty()) return;
    n.warning = why;
    n.deadPin = pin;
    warnings.push_back(std::format("node {}: {}", n.id, why));
  };
  if (!functions.empty()) {
    // a caller goes on only past Fn.Return: an exec line of a function that ends elsewhere stops the caller too
    // (the end of a loop body is how a loop goes round: not one)
    for (const GraphFunctionDecl& f : functions) {
      std::vector<std::pair<const GraphNode*, bool>> todo; // node, inside a loop body
      std::set<std::pair<const GraphNode*, bool>> walked;
      for (const GraphNode& n : nodes)
        if (n.fn == f.name && n.op == "Fn.Entry") todo.push_back({&n, false});
      for (size_t k = 0; k < todo.size() && k < 100000; ++k) {
        const auto [n, loop] = todo[k];
        if (n->op == "Fn.Return" || !n->error.empty()) continue;
        for (const std::string& pin : GraphExecPins(n->op)) {
          const bool body = n->op == "For" && pin == "body";
          const auto next = Next(*n, pin);
          if (next.empty() && !loop && !body)
            warn(*Find(n->id), "여기서 실행이 끝납니다. 반환에 닿지 않으면 함수를 부른 쪽이 이어지지 않습니다", pin);
          for (const GraphNode* to : next)
            if (walked.insert({to, loop || body}).second) todo.push_back({to, loop || body});
        }
      }
    }
    // how many calls deep each function goes (recursive ones are errors above and not followed)
    std::map<std::string, int> depth;
    std::function<int(const std::string&, int)> below = [&](const std::string& fn, int guard) {
      if (const auto it = depth.find(fn); it != depth.end()) return it->second;
      int d = 0;
      if (guard < 64)
        for (const GraphNode& n : nodes)
          if (n.fn == fn && n.error.empty() && n.op.rfind("Call.", 0) == 0) d = std::max(d, 1 + below(n.op.substr(5), guard + 1));
      return depth[fn] = d;
    };
    for (GraphNode& n : nodes)
      if (n.fn.empty() && n.op.rfind("Call.", 0) == 0 && n.error.empty() && 1 + below(n.op.substr(5), 0) > 32)
        warn(n, "함수 호출이 32단계보다 깊습니다. 그 아래 호출은 실행되지 않습니다", {});
  }
  // circles (5-1b): an "after" chain that leads back to itself never starts (nothing in it is an event); value nodes that read
  // each other have no value. Both are marked on the nodes that are in the circle; a loop through Branch / For is fine (a run is cut).
  std::unordered_map<std::string, size_t> index;
  for (size_t i = 0; i < nodes.size(); ++i) index.emplace(nodes[i].id, i);
  auto baseOf = [](const std::string& ref) { return ref.substr(0, ref.find('.')); };
  auto mark = [&](GraphNode& n, const char* why) {
    if (!n.error.empty() || !n.raw.empty()) return;
    n.error = why;
    problems.push_back(std::format("node {}: {}", n.id, n.error));
  };
  std::vector<int> state(nodes.size(), 0); // 0 new, 1 on the current walk, 2 done
  for (size_t start = 0; start < nodes.size(); ++start) {
    std::vector<size_t> walk;
    size_t cur = start;
    bool moved = false;
    while (state[cur] == 0) {
      state[cur] = 1;
      walk.push_back(cur);
      moved = false;
      if (!nodes[cur].raw.empty() || nodes[cur].after.empty()) break;
      const auto it = index.find(baseOf(nodes[cur].after));
      if (it == index.end()) break;
      cur = it->second;
      moved = true;
    }
    if (moved && state[cur] == 1) // came back to a node of this walk
      for (auto w = std::find(walk.begin(), walk.end(), cur); w != walk.end(); ++w) mark(nodes[*w], "\"after\" leads back to this node (a circle: nothing in it ever starts)");
    for (size_t w : walk) state[w] = 2;
  }
  std::vector<std::vector<size_t>> reads(nodes.size());
  for (size_t i = 0; i < nodes.size(); ++i) {
    if (!nodes[i].raw.empty() || !IsGraphValueOp(nodes[i].op)) continue;
    std::vector<std::string> names;
    for (const GraphNodeIn& in : nodes[i].in)
      if (in.expr.Ok()) in.expr.Names(names);
    for (const std::string& nm : names)
      if (const auto it = index.find(baseOf(nm)); it != index.end() && nodes[it->second].raw.empty() && IsGraphValueOp(nodes[it->second].op)) reads[i].push_back(it->second);
  }
  std::fill(state.begin(), state.end(), 0);
  for (size_t start = 0; start < nodes.size(); ++start) { // iterative DFS: a long chain must not recurse
    if (state[start]) continue;
    std::vector<std::pair<size_t, size_t>> stack{{start, 0}};
    state[start] = 1;
    while (!stack.empty()) {
      auto& [v, k] = stack.back();
      if (k < reads[v].size()) {
        const size_t to = reads[v][k++];
        if (state[to] == 1) {
          bool in = false;
          for (const auto& [sv, sk] : stack) {
            in = in || sv == to;
            if (in) mark(nodes[sv], "values that read each other in a circle");
          }
        } else if (state[to] == 0) {
          state[to] = 1;
          stack.push_back({to, 0});
        }
      } else {
        state[v] = 2;
        stack.pop_back();
      }
    }
  }
}

std::vector<std::string> Graph::Repair() {
  std::vector<std::string> log;
  Validate();
  std::set<std::string> seen;
  for (GraphNode& n : nodes) {
    if (!n.raw.empty()) continue;
    if (!seen.insert(n.id).second) {
      std::string fresh;
      for (int k = 2; fresh.empty() || seen.count(fresh) || Find(fresh); ++k) fresh = n.id + "_" + std::to_string(k);
      log.push_back(std::format("node {}: the id was used twice, renamed to {}", n.id, fresh));
      n.id = fresh;
      seen.insert(fresh);
    }
  }
  Validate();
  for (GraphNode& n : nodes) {
    if (!n.raw.empty()) continue;
    if (!n.after.empty() && (n.error.find("\"after\"") != std::string::npos)) {
      log.push_back(std::format("node {}: dropped \"after\":\"{}\" ({})", n.id, n.after, n.error));
      n.after.clear();
      n.error.clear();
    }
    for (size_t i = 0; i < n.next.size();) {
      if (!Find(n.next[i].second)) {
        log.push_back(std::format("node {}: dropped \"{}\":\"{}\" (no such node)", n.id, n.next[i].first, n.next[i].second));
        n.next.erase(n.next.begin() + (long)i);
      } else ++i;
    }
  }
  Validate();
  return log;
}

std::string Graph::NodeLine(const GraphNode& n) {
  if (!n.raw.empty()) return n.raw;
  std::string o = "{\"id\":" + Quote(n.id) + ",\"op\":" + Quote(n.op);
  if (!n.fn.empty()) o += ",\"fn\":" + Quote(n.fn);
  if (!n.after.empty()) o += ",\"after\":" + Quote(n.after);
  if (!n.in.empty()) {
    o += ",\"in\":{";
    for (size_t i = 0; i < n.in.size(); ++i)
      o += (i ? "," : "") + Quote(n.in[i].pin) + ":" + (IsLiteral(n.in[i].text) ? n.in[i].text : Quote(n.in[i].text));
    o += "}";
  }
  for (const auto& [pin, id] : n.next) o += "," + Quote(pin) + ":" + Quote(id);
  if (n.hasPos) o += std::format(",\"pos\":[{},{}]", NumText(n.x), NumText(n.y));
  return o + "}";
}

GraphNode Graph::ParseNode(const std::string& line) {
  auto g = Parse(line);
  if (!g->nodes.empty()) return g->nodes[0];
  GraphNode bad;
  bad.raw = line;
  bad.id = "line";
  bad.op = "?";
  bad.error = "not a node line";
  return bad;
}

std::string Graph::Write() const {
  const std::string gen = HeaderLine(); // a header the editor did not change is written as it was read (unknown keys survive)
  std::string o = (!headerRaw.empty() && gen == headerGen ? headerRaw : gen) + "\n";
  for (const GraphNode& n : nodes) o += NodeLine(n) + "\n";
  return o;
}

} // namespace bdg
