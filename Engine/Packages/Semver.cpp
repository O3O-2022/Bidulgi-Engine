#include "Packages/Semver.h"
#include <algorithm>
#include <cctype>
#include <format>
#include <sstream>

namespace bdg {
namespace {
std::string Trim(std::string s) {
  while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
  size_t i = 0;
  while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
  return s.substr(i);
}
bool IsWild(const std::string& p) { return p == "x" || p == "X" || p == "*"; }
} // namespace

std::optional<Semver> Semver::Parse(const std::string& text) {
  std::string t = Trim(text);
  if (!t.empty() && (t[0] == 'v' || t[0] == 'V')) t = t.substr(1);
  if (const size_t plus = t.find('+'); plus != std::string::npos) t = t.substr(0, plus);
  Semver v;
  if (const size_t dash = t.find('-'); dash != std::string::npos) {
    v.pre = t.substr(dash + 1);
    t = t.substr(0, dash);
    if (v.pre.empty()) return std::nullopt;
  }
  int parts[3] = {0, 0, 0};
  int n = 0;
  size_t at = 0;
  while (at <= t.size() && n < 3) {
    size_t dot = t.find('.', at);
    if (dot == std::string::npos) dot = t.size();
    const std::string p = t.substr(at, dot - at);
    if (p.empty() || !std::all_of(p.begin(), p.end(), [](char c) { return std::isdigit((unsigned char)c); }) || p.size() > 9) return std::nullopt;
    parts[n++] = std::stoi(p);
    at = dot + 1;
    if (dot == t.size()) break;
  }
  if (n == 0 || at < t.size()) return std::nullopt;
  v.major = parts[0];
  v.minor = parts[1];
  v.patch = parts[2];
  return v;
}

std::string Semver::ToString() const {
  return std::format("{}.{}.{}{}{}", major, minor, patch, pre.empty() ? "" : "-", pre);
}

int Semver::Compare(const Semver& o) const {
  if (major != o.major) return major < o.major ? -1 : 1;
  if (minor != o.minor) return minor < o.minor ? -1 : 1;
  if (patch != o.patch) return patch < o.patch ? -1 : 1;
  if (pre == o.pre) return 0;
  if (pre.empty()) return 1; // a release is above its prereleases
  if (o.pre.empty()) return -1;
  // dot-separated identifiers: numbers by value and below words
  std::stringstream a(pre), b(o.pre);
  std::string x, y;
  while (true) {
    const bool ha = (bool)std::getline(a, x, '.'), hb = (bool)std::getline(b, y, '.');
    if (!ha || !hb) return ha == hb ? 0 : (ha ? 1 : -1);
    const bool nx = !x.empty() && std::all_of(x.begin(), x.end(), ::isdigit), ny = !y.empty() && std::all_of(y.begin(), y.end(), ::isdigit);
    if (nx && ny) {
      const long long lx = std::stoll(x), ly = std::stoll(y);
      if (lx != ly) return lx < ly ? -1 : 1;
    } else if (nx != ny) return nx ? -1 : 1;
    else if (x != y) return x < y ? -1 : 1;
  }
}

std::optional<SemverRange> SemverRange::Parse(const std::string& text, std::string* error) {
  SemverRange r;
  r.text_ = Trim(text);
  auto fail = [&](const std::string& why) -> std::optional<SemverRange> {
    if (error) *error = std::format("\"{}\" is not a version range ({}): use 1.2.0, ^1.2.0, ~1.2.0, >=1.0 <2.0, 1.x or *", text, why);
    return std::nullopt;
  };
  std::string rest = r.text_;
  while (true) {
    const size_t bar = rest.find("||");
    const std::string alt = Trim(rest.substr(0, bar));
    std::vector<Cmp> all;
    std::stringstream ss(alt);
    std::string tok;
    std::vector<std::string> toks;
    while (ss >> tok) toks.push_back(tok);
    // ">= 1.0" written with a space: join the operator to its version
    for (size_t i = 0; i + 1 < toks.size(); ++i)
      if (toks[i] == ">=" || toks[i] == "<=" || toks[i] == ">" || toks[i] == "<" || toks[i] == "=" || toks[i] == "^" || toks[i] == "~") {
        toks[i] += toks[i + 1];
        toks.erase(toks.begin() + (ptrdiff_t)i + 1);
      }
    for (std::string t : toks) {
      if (t == "*" || IsWild(t)) continue;
      std::string op;
      while (!t.empty() && (t[0] == '<' || t[0] == '>' || t[0] == '=' || t[0] == '^' || t[0] == '~')) {
        op += t[0];
        t = t.substr(1);
      }
      // wildcards and partial versions: 1.x, 1.2.*, 1, 1.2
      std::vector<std::string> parts;
      {
        std::string core = t.substr(0, t.find_first_of("-+"));
        std::stringstream ps(core);
        std::string p;
        while (std::getline(ps, p, '.')) parts.push_back(p);
      }
      int given = 0;
      for (const std::string& p : parts) {
        if (IsWild(p)) break;
        ++given;
      }
      if (parts.empty() || parts.size() > 3) return fail("bad version");
      std::optional<Semver> v = Semver::Parse(given == (int)parts.size() ? t : t.substr(0, 0) + [&] {
        std::string s;
        for (int i = 0; i < given; ++i) s += (i ? "." : "") + parts[(size_t)i];
        return s.empty() ? std::string("0") : s;
      }());
      if (!v) return fail("bad version \"" + t + "\"");
      const bool partial = given < 3 && (given < (int)parts.size() || parts.size() < 3);
      auto upper = [&](int level) { // the next version after the given prefix
        Semver u;
        if (level <= 1) u.major = v->major + 1;
        else if (level == 2) { u.major = v->major; u.minor = v->minor + 1; }
        return u;
      };
      if (op == "^") {
        Semver u;
        if (v->major > 0 || given == 1) u.major = v->major + 1;
        else if (v->minor > 0 || given == 2) u.minor = v->minor + 1;
        else u.patch = v->patch + 1;
        all.push_back({Cmp::Ge, *v});
        all.push_back({Cmp::Lt, u});
      } else if (op == "~") {
        all.push_back({Cmp::Ge, *v});
        all.push_back({Cmp::Lt, upper(given <= 1 ? 1 : 2)});
      } else if (op.empty() || op == "=") {
        if (given == 0) continue; // "x": any
        if (partial) {
          all.push_back({Cmp::Ge, *v});
          all.push_back({Cmp::Lt, upper(given)});
        } else all.push_back({Cmp::Eq, *v});
      } else if (op == ">=") all.push_back({Cmp::Ge, *v});
      else if (op == ">") all.push_back(partial ? Cmp{Cmp::Ge, upper(given)} : Cmp{Cmp::Gt, *v});
      else if (op == "<=") all.push_back(partial ? Cmp{Cmp::Lt, upper(given)} : Cmp{Cmp::Le, *v});
      else if (op == "<") all.push_back({Cmp::Lt, *v});
      else return fail("unknown operator \"" + op + "\"");
    }
    r.any_.push_back(std::move(all));
    if (bar == std::string::npos) break;
    rest = rest.substr(bar + 2);
  }
  return r;
}

bool SemverRange::Satisfies(const Semver& v) const {
  for (const std::vector<Cmp>& all : any_) {
    bool ok = true, preAllowed = v.pre.empty();
    for (const Cmp& c : all) {
      const int k = v.Compare(c.v);
      switch (c.op) {
        case Cmp::Eq: ok = ok && k == 0; break;
        case Cmp::Lt: ok = ok && k < 0; break;
        case Cmp::Le: ok = ok && k <= 0; break;
        case Cmp::Gt: ok = ok && k > 0; break;
        case Cmp::Ge: ok = ok && k >= 0; break;
      }
      if (!c.v.pre.empty() && c.v.major == v.major && c.v.minor == v.minor && c.v.patch == v.patch) preAllowed = true;
    }
    if (ok && preAllowed) return true;
  }
  return false;
}

std::optional<Semver> SemverRange::Best(const std::vector<Semver>& versions) const {
  std::optional<Semver> best;
  for (const Semver& v : versions)
    if (Satisfies(v) && (!best || *best < v)) best = v;
  return best;
}

} // namespace bdg
