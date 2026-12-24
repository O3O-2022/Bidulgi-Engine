#include "Sequencer/Sequence.h"
#include <yyjson.h>
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <memory>

namespace bdg {
namespace {
std::string Quote(std::string_view s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o + "\"";
}
std::string Num(float v) { return std::format("{}", std::fabs(v) < 1e-7f ? 0.f : v); }
std::string Str(yyjson_val* o, const char* k) {
  const char* s = yyjson_get_str(yyjson_obj_get(o, k));
  return s ? s : "";
}
float Flt(yyjson_val* o, const char* k, float def) {
  yyjson_val* v = yyjson_obj_get(o, k);
  return yyjson_is_num(v) ? (float)yyjson_get_num(v) : def;
}
using Doc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
const char* const kTransformCh[9] = {"pos.x", "pos.y", "pos.z", "rot.x", "rot.y", "rot.z", "scl.x", "scl.y", "scl.z"};
const char* const kTransformPath[3] = {"Transform.position", "Transform.rotation", "Transform.scale"};
} // namespace

const char* InterpName(KeyInterp k) {
  switch (k) {
    case KeyInterp::Linear: return "linear";
    case KeyInterp::Constant: return "constant";
    case KeyInterp::Bezier: return "bezier";
    default: return "auto";
  }
}
bool ParseInterp(std::string_view s, KeyInterp& out) {
  for (KeyInterp k : {KeyInterp::Auto, KeyInterp::Linear, KeyInterp::Constant, KeyInterp::Bezier})
    if (s == InterpName(k)) {
      out = k;
      return true;
    }
  return false;
}

// ---- curves ----
void Curve::Set(CurveKey k, float eps) {
  for (CurveKey& x : keys)
    if (std::fabs(x.t - k.t) <= eps) {
      x.v = k.v;
      AutoTangents();
      return;
    }
  keys.insert(std::upper_bound(keys.begin(), keys.end(), k.t, [](float t, const CurveKey& a) { return t < a.t; }), k);
  AutoTangents();
}
bool Curve::Remove(float t, float eps) {
  const bool any = std::erase_if(keys, [&](const CurveKey& k) { return std::fabs(k.t - t) <= eps; }) > 0;
  AutoTangents();
  return any;
}
void Curve::AutoTangents() {
  const size_t n = keys.size();
  for (size_t i = 0; i < n; ++i) {
    CurveKey& k = keys[i];
    if (k.interp != KeyInterp::Auto) continue;
    float m = 0;
    if (i > 0 && i + 1 < n) {
      const CurveKey &a = keys[i - 1], &b = keys[i + 1];
      const bool peak = (k.v - a.v) * (b.v - k.v) <= 0; // a local extremum (or flat): flat tangent, no overshoot
      if (!peak && b.t > a.t) {
        m = (b.v - a.v) / (b.t - a.t);
        // clamp so the segment never leaves the range of its two keys (monotone, like Unreal's clamped auto)
        const float l = 3.f * (k.v - a.v) / std::max(k.t - a.t, 1e-6f), r = 3.f * (b.v - k.v) / std::max(b.t - k.t, 1e-6f);
        if (m > 0) m = std::min({m, l, r});
        else m = std::max({m, l, r});
      }
    }
    k.inTan = k.outTan = m;
  }
}
float Curve::Eval(float t) const {
  if (keys.empty()) return 0;
  if (t <= keys.front().t) return keys.front().v;
  if (t >= keys.back().t) return keys.back().v;
  const size_t i = (size_t)(std::upper_bound(keys.begin(), keys.end(), t, [](float x, const CurveKey& a) { return x < a.t; }) - keys.begin()) - 1;
  const CurveKey &a = keys[i], &b = keys[i + 1];
  const float dt = b.t - a.t;
  if (dt <= 0) return b.v;
  const float s = (t - a.t) / dt;
  switch (a.interp) {
    case KeyInterp::Constant: return a.v;
    case KeyInterp::Linear: return a.v + (b.v - a.v) * s;
    default: { // cubic Hermite with the keys' tangents
      const float s2 = s * s, s3 = s2 * s;
      const float h00 = 2 * s3 - 3 * s2 + 1, h10 = s3 - 2 * s2 + s, h01 = -2 * s3 + 3 * s2, h11 = s3 - s2;
      return h00 * a.v + h10 * dt * a.outTan + h01 * b.v + h11 * dt * b.inTan;
    }
  }
}

// ---- tracks ----
const char* TrackKindName(SeqTrack::Kind k) {
  switch (k) {
    case SeqTrack::Kind::Field: return "field";
    case SeqTrack::Kind::Anim: return "anim";
    case SeqTrack::Kind::Audio: return "audio";
    case SeqTrack::Kind::Effect: return "effect";
    case SeqTrack::Kind::Camera: return "camera";
    case SeqTrack::Kind::Event: return "event";
    case SeqTrack::Kind::Sub: return "sub";
    case SeqTrack::Kind::Path: return "path";
    default: return "transform";
  }
}
bool ParseTrackKind(std::string_view s, SeqTrack::Kind& out) {
  using K = SeqTrack::Kind;
  for (K k : {K::Transform, K::Field, K::Anim, K::Audio, K::Effect, K::Camera, K::Event, K::Sub, K::Path})
    if (s == TrackKindName(k)) {
      out = k;
      return true;
    }
  return false;
}

SeqTrack MakeTransformTrack(const std::string& object) {
  SeqTrack t;
  t.kind = SeqTrack::Kind::Transform;
  t.object = object;
  for (const char* c : kTransformCh) t.channels.push_back(c);
  t.curves.resize(9);
  return t;
}

std::vector<float> JsonNumbers(std::string_view json) {
  std::vector<float> out;
  Doc d(yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
  yyjson_val* v = d ? yyjson_doc_get_root(d.get()) : nullptr;
  if (yyjson_is_num(v)) out.push_back((float)yyjson_get_num(v));
  else if (yyjson_is_bool(v)) out.push_back(yyjson_get_bool(v) ? 1.f : 0.f);
  else if (yyjson_is_arr(v)) {
    size_t i, n;
    yyjson_val* x;
    yyjson_arr_foreach(v, i, n, x) out.push_back(yyjson_is_num(x) ? (float)yyjson_get_num(x) : 0.f);
  } else if (yyjson_is_obj(v)) { // {"x":..,"y":..} / {"r":..} value types
    size_t i, n;
    yyjson_val *k, *x;
    yyjson_obj_foreach(v, i, n, k, x) out.push_back(yyjson_is_num(x) ? (float)yyjson_get_num(x) : 0.f);
  }
  return out;
}

std::string JsonFromNumbers(const std::vector<float>& v, const std::string& kind) {
  if (kind == "bool") return !v.empty() && v[0] >= 0.5f ? "true" : "false";
  if (kind == "number") return v.empty() ? "0" : Num(v[0]);
  std::string o = "[";
  for (size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + Num(v[i]);
  return o + "]";
}

SeqTrack MakeFieldTrack(const std::string& object, const std::string& field, const std::string& currentJson) {
  SeqTrack t;
  t.kind = SeqTrack::Kind::Field;
  t.object = object;
  t.field = field;
  const std::string_view j = currentJson;
  const bool isBool = j == "true" || j == "false";
  const size_t n = JsonNumbers(currentJson).size();
  t.value = isBool ? "bool" : (j.size() && (j[0] == '[' || j[0] == '{')) ? "array" : "number";
  static const char* const names[] = {"x", "y", "z", "w", "e5", "e6", "e7", "e8"};
  if (t.value == "array")
    for (size_t i = 0; i < std::min<size_t>(n, 8); ++i) t.channels.push_back(names[i]);
  else t.channels.push_back("value");
  t.curves.resize(t.channels.size());
  return t;
}

// ---- files ----
bool ParseSequence(std::string_view text, SequenceDef& out, std::string* error) {
  out = {};
  size_t pos = 0;
  int line = 0;
  bool header = false;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string_view::npos) nl = text.size();
    std::string_view l = text.substr(pos, nl - pos);
    pos = nl + 1;
    ++line;
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
    if (l.empty()) continue;
    Doc d(yyjson_read(l.data(), l.size(), 0), yyjson_doc_free);
    yyjson_val* o = d ? yyjson_doc_get_root(d.get()) : nullptr;
    if (!yyjson_is_obj(o)) {
      if (error) *error = std::format("line {}: not a JSON object", line);
      return false;
    }
    if (yyjson_obj_get(o, "sequence")) {
      out.length = std::max(Flt(o, "length", 5), 0.01f);
      out.fps = std::max(Flt(o, "fps", 30), 1.f);
      header = true;
      continue;
    }
    SeqTrack t;
    if (!ParseTrackKind(Str(o, "track"), t.kind)) {
      if (error) *error = std::format("line {}: unknown track \"{}\"", line, Str(o, "track"));
      return false;
    }
    t.object = Str(o, "object");
    t.field = Str(o, "field");
    t.name = Str(o, "name");
    if (const std::string v = Str(o, "value"); !v.empty()) t.value = v;
    t.mute = yyjson_get_bool(yyjson_obj_get(o, "mute"));
    if (t.kind == SeqTrack::Kind::Transform) t = [&] { SeqTrack x = MakeTransformTrack(t.object); x.name = t.name; x.mute = t.mute; return x; }();
    size_t i, n;
    yyjson_val* cv;
    yyjson_arr_foreach(yyjson_obj_get(o, "channels"), i, n, cv) {
      const std::string ch = Str(cv, "ch");
      auto it = std::find(t.channels.begin(), t.channels.end(), ch);
      size_t idx;
      if (it != t.channels.end()) idx = (size_t)(it - t.channels.begin());
      else {
        t.channels.push_back(ch);
        t.curves.emplace_back();
        idx = t.channels.size() - 1;
      }
      Curve& c = t.curves[idx];
      size_t ki, kn;
      yyjson_val* kv;
      yyjson_arr_foreach(yyjson_obj_get(cv, "keys"), ki, kn, kv) {
        CurveKey k;
        k.t = (float)yyjson_get_num(yyjson_arr_get(kv, 0));
        k.v = (float)yyjson_get_num(yyjson_arr_get(kv, 1));
        if (const char* m = yyjson_get_str(yyjson_arr_get(kv, 2))) ParseInterp(m, k.interp);
        k.inTan = (float)yyjson_get_num(yyjson_arr_get(kv, 3));
        k.outTan = (float)yyjson_get_num(yyjson_arr_get(kv, 4));
        c.keys.insert(std::upper_bound(c.keys.begin(), c.keys.end(), k.t, [](float x, const CurveKey& a) { return x < a.t; }), k);
      }
      c.AutoTangents();
    }
    yyjson_val* sv;
    yyjson_arr_foreach(yyjson_obj_get(o, "sections"), i, n, sv) {
      SeqSection s;
      s.start = Flt(sv, "start", 0);
      s.end = std::max(Flt(sv, "end", s.start), s.start);
      s.asset = Str(sv, "asset");
      s.name = Str(sv, "name");
      s.target = Str(sv, "target");
      s.blend = std::max(Flt(sv, "blend", 0), 0.f);
      s.offset = Flt(sv, "offset", 0);
      t.sections.push_back(std::move(s));
    }
    std::stable_sort(t.sections.begin(), t.sections.end(), [](const SeqSection& a, const SeqSection& b) { return a.start < b.start; });
    out.tracks.push_back(std::move(t));
  }
  if (!header && error) *error = "no {\"sequence\":1} line (defaults used)";
  return true;
}

std::string WriteSequence(const SequenceDef& s) {
  std::string o = std::format("{{\"sequence\":1, \"length\":{}, \"fps\":{}}}\n", Num(s.length), Num(s.fps));
  for (const SeqTrack& t : s.tracks) {
    o += std::format("{{\"track\":\"{}\"", TrackKindName(t.kind));
    if (!t.object.empty()) o += ", \"object\":" + Quote(t.object);
    if (t.kind == SeqTrack::Kind::Field) o += ", \"field\":" + Quote(t.field) + ", \"value\":" + Quote(t.value);
    if (!t.name.empty()) o += ", \"name\":" + Quote(t.name);
    if (t.mute) o += ", \"mute\":true";
    if (t.Keyed()) {
      o += ", \"channels\":[";
      bool first = true;
      for (size_t c = 0; c < t.channels.size() && c < t.curves.size(); ++c) {
        if (t.curves[c].Empty() && t.kind == SeqTrack::Kind::Transform) continue; // a field keeps all its channels (their order)
        o += (first ? "" : ", ") + std::string("{\"ch\":") + Quote(t.channels[c]) + ", \"keys\":[";
        first = false;
        for (size_t k = 0; k < t.curves[c].keys.size(); ++k) {
          const CurveKey& K = t.curves[c].keys[k];
          o += std::format("{}[{},{},\"{}\"", k ? "," : "", Num(K.t), Num(K.v), InterpName(K.interp));
          if (K.interp == KeyInterp::Bezier) o += std::format(",{},{}", Num(K.inTan), Num(K.outTan));
          o += "]";
        }
        o += "]}";
      }
      o += "]";
    } else {
      o += ", \"sections\":[";
      for (size_t i = 0; i < t.sections.size(); ++i) {
        const SeqSection& x = t.sections[i];
        o += std::format("{}{{\"start\":{}, \"end\":{}", i ? ", " : "", Num(x.start), Num(x.end));
        if (!x.asset.empty()) o += ", \"asset\":" + Quote(x.asset);
        if (!x.name.empty()) o += ", \"name\":" + Quote(x.name);
        if (!x.target.empty()) o += ", \"target\":" + Quote(x.target);
        if (x.blend > 0) o += ", \"blend\":" + Num(x.blend);
        if (x.offset != 0) o += ", \"offset\":" + Num(x.offset);
        o += "}";
      }
      o += "]";
    }
    o += "}\n";
  }
  return o;
}

// ---- evaluation ----
void EvalKeyed(const SequenceDef& s, float t, const std::function<std::string(const std::string&, const std::string&)>& current,
               std::vector<SeqWrite>& out, const SequenceLoader& load, int depth) {
  for (const SeqTrack& tr : s.tracks) {
    if (tr.mute) continue;
    if (tr.kind == SeqTrack::Kind::Sub && load && depth < 4) {
      for (const SeqSection& sec : tr.sections)
        if (t >= sec.start && t < sec.end)
          if (const SequenceDef* sub = load(sec.asset)) EvalKeyed(*sub, t - sec.start + sec.offset, current, out, load, depth + 1);
      continue;
    }
    if (!tr.Keyed() || tr.object.empty()) continue;
    if (tr.kind == SeqTrack::Kind::Transform) {
      for (int part = 0; part < 3; ++part) {
        bool any = false;
        for (int c = 0; c < 3; ++c) any = any || !tr.curves[part * 3 + c].Empty();
        if (!any) continue;
        std::vector<float> v = current ? JsonNumbers(current(tr.object, kTransformPath[part])) : std::vector<float>{};
        v.resize(3, part == 2 ? 1.f : 0.f);
        for (int c = 0; c < 3; ++c)
          if (!tr.curves[part * 3 + c].Empty()) v[c] = tr.curves[part * 3 + c].Eval(t);
        out.push_back({tr.object, kTransformPath[part], JsonFromNumbers(v, "array")});
      }
      continue;
    }
    bool any = false;
    for (const Curve& c : tr.curves) any = any || !c.Empty();
    if (!any) continue;
    std::vector<float> v = current ? JsonNumbers(current(tr.object, tr.field)) : std::vector<float>{};
    v.resize(tr.curves.size(), 0.f);
    for (size_t c = 0; c < tr.curves.size(); ++c)
      if (!tr.curves[c].Empty()) v[c] = tr.curves[c].Eval(t);
    out.push_back({tr.object, tr.field, JsonFromNumbers(v, tr.value)});
  }
}

SeqCut EvalCamera(const SequenceDef& s, float t, const SequenceLoader& load, int depth) {
  for (const SeqTrack& tr : s.tracks) {
    if (tr.mute) continue;
    if (tr.kind == SeqTrack::Kind::Sub && load && depth < 4) {
      for (const SeqSection& sec : tr.sections)
        if (t >= sec.start && t < sec.end)
          if (const SequenceDef* sub = load(sec.asset)) {
            SeqCut c = EvalCamera(*sub, t - sec.start + sec.offset, load, depth + 1);
            if (c.Valid()) return c;
          }
      continue;
    }
    if (tr.kind != SeqTrack::Kind::Camera) continue;
    // the cut that started last; a gap after a cut keeps it, the last cut holds to the end
    int at = -1;
    for (size_t i = 0; i < tr.sections.size(); ++i)
      if (tr.sections[i].start <= t) at = (int)i;
    if (at >= 0) {
      const size_t i = (size_t)at;
      const SeqSection& sec = tr.sections[i];
      SeqCut c;
      c.camera = sec.target;
      if (i > 0 && sec.blend > 0) {
        c.from = tr.sections[i - 1].target;
        c.blend = std::clamp((t - sec.start) / sec.blend, 0.f, 1.f);
        if (c.blend >= 1.f) c.from.clear();
      }
      return c;
    }
  }
  return {};
}

void CrossedSections(const SequenceDef& s, float t0, float t1, bool first, std::vector<SeqFire>& out, const SequenceLoader& load, int depth, float shift) {
  for (const SeqTrack& tr : s.tracks) {
    if (tr.mute || tr.Keyed() || tr.kind == SeqTrack::Kind::Camera || tr.kind == SeqTrack::Kind::Path) continue;
    for (const SeqSection& sec : tr.sections) {
      if (tr.kind == SeqTrack::Kind::Sub) {
        if (!load || depth >= 4 || sec.end <= t0 || sec.start > t1) continue;
        if (const SequenceDef* sub = load(sec.asset)) {
          const float a = std::max(t0, sec.start), b = std::min(t1, sec.end);
          CrossedSections(*sub, a - sec.start + sec.offset, b - sec.start + sec.offset, first || a > t0 || sec.start >= t0, out, load, depth + 1,
                          shift + sec.start - sec.offset);
        }
        continue;
      }
      if ((sec.start > t0 || (first && sec.start >= t0)) && sec.start <= t1) {
        SeqFire f{tr.kind, tr.object, sec};
        f.section.start += shift;
        f.section.end += shift;
        out.push_back(std::move(f));
      }
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const SeqFire& a, const SeqFire& b) { return a.section.start < b.section.start; });
}

void EvalAnims(const SequenceDef& s, float t, std::vector<SeqAnimAt>& out, const SequenceLoader& load, int depth) {
  for (const SeqTrack& tr : s.tracks) {
    if (tr.mute) continue;
    for (const SeqSection& sec : tr.sections) {
      if (t < sec.start || t >= sec.end) continue;
      if (tr.kind == SeqTrack::Kind::Sub && load && depth < 4) {
        if (const SequenceDef* sub = load(sec.asset)) EvalAnims(*sub, t - sec.start + sec.offset, out, load, depth + 1);
      } else if (tr.kind == SeqTrack::Kind::Anim && !tr.object.empty())
        out.push_back({tr.object, sec.asset, t - sec.start + sec.offset});
    }
  }
}

void EvalPaths(const SequenceDef& s, float t, std::vector<SeqPathAt>& out, const SequenceLoader& load, int depth) {
  for (const SeqTrack& tr : s.tracks) {
    if (tr.mute) continue;
    if (tr.kind == SeqTrack::Kind::Sub && load && depth < 4) {
      for (const SeqSection& sec : tr.sections)
        if (t >= sec.start && t < sec.end)
          if (const SequenceDef* sub = load(sec.asset)) EvalPaths(*sub, t - sec.start + sec.offset, out, load, depth + 1);
      continue;
    }
    if (tr.kind != SeqTrack::Kind::Path || tr.object.empty()) continue;
    const SeqSection* at = nullptr; // the last section started
    for (const SeqSection& sec : tr.sections)
      if (sec.start <= t) at = &sec;
    if (!at || at->target.empty()) continue;
    const float len = at->end - at->start;
    out.push_back({tr.object, at->target, len > 0 ? std::clamp((t - at->start) / len, 0.f, 1.f) : 1.f});
  }
}
}
