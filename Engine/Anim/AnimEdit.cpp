#include "Anim/AnimEdit.h"
#include <yyjson.h>
#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <memory>
#include <set>

namespace bdg {
namespace {
std::string Quote(std::string_view s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (c == '\n') { o += "\\n"; continue; }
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
bool Vec(yyjson_val* a, float* out, size_t n) {
  if (!yyjson_is_arr(a) || yyjson_arr_size(a) < n) return false;
  for (size_t i = 0; i < n; ++i) out[i] = (float)yyjson_get_num(yyjson_arr_get(a, i));
  return true;
}
using Doc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
Doc Read(std::string_view json) { return Doc(yyjson_read(json.data(), json.size(), 0), yyjson_doc_free); }
bool Fail(std::string* e, std::string m) {
  if (e) *e = std::move(m);
  return false;
}
} // namespace

// ---- notifies ----
const char* NotifyKindName(AnimNotify::Kind k) {
  switch (k) {
    case AnimNotify::Kind::Sound: return "sound";
    case AnimNotify::Kind::Effect: return "effect";
    case AnimNotify::Kind::Window: return "window";
    default: return "event";
  }
}
bool ParseNotifyKind(std::string_view s, AnimNotify::Kind& out) {
  for (AnimNotify::Kind k : {AnimNotify::Kind::Event, AnimNotify::Kind::Sound, AnimNotify::Kind::Effect, AnimNotify::Kind::Window})
    if (s == NotifyKindName(k)) {
      out = k;
      return true;
    }
  return false;
}
const char* NotifyPhaseName(NotifyFire::Phase p) {
  switch (p) {
    case NotifyFire::Phase::Begin: return "begin";
    case NotifyFire::Phase::Tick: return "tick";
    case NotifyFire::Phase::End: return "end";
    default: return "point";
  }
}
std::string AnimNotify::Label() const {
  if (!name.empty()) return name;
  if (!asset.empty()) {
    const size_t slash = asset.find_last_of("/\\");
    return slash == std::string::npos ? asset : asset.substr(slash + 1);
  }
  return NotifyKindName(kind);
}

bool NotifyTracker::Active(int index) const { return std::find(active_.begin(), active_.end(), index) != active_.end(); }

void NotifyTracker::Advance(const std::vector<AnimNotify>& list, float from, float to, bool first, float dt, std::vector<NotifyFire>& out) {
  if (to < from) std::swap(from, to);
  struct Timed { float at; int order; NotifyFire f; };
  std::vector<Timed> fires;
  int order = 0;
  for (size_t i = 0; i < list.size(); ++i) {
    const AnimNotify& n = list[i];
    const int idx = (int)i;
    if (!n.IsState()) {
      if ((n.time > from || (first && n.time >= from)) && n.time <= to) fires.push_back({n.time, order++, {NotifyFire::Phase::Point, idx, 0}});
      continue;
    }
    const float s = n.time, e = n.End();
    const bool was = Active(idx);
    const bool touched = s <= to && e > from; // the step overlaps [s, e)
    const bool inside = s <= to && to < e;
    if (!was && touched) {
      fires.push_back({std::max(s, from), order++, {NotifyFire::Phase::Begin, idx, 0}});
      if (inside) active_.push_back(idx);
      else fires.push_back({e, order++, {NotifyFire::Phase::End, idx, 0}});
    } else if (was && inside) {
      fires.push_back({to, order++, {NotifyFire::Phase::Tick, idx, dt}});
    } else if (was) {
      fires.push_back({std::clamp(e, from, to), order++, {NotifyFire::Phase::End, idx, 0}});
      std::erase(active_, idx);
    }
  }
  std::stable_sort(fires.begin(), fires.end(), [](const Timed& a, const Timed& b) { return a.at < b.at; });
  for (Timed& t : fires) out.push_back(t.f);
}

void NotifyTracker::EndAll(std::vector<NotifyFire>& out) {
  for (auto it = active_.rbegin(); it != active_.rend(); ++it) out.push_back({NotifyFire::Phase::End, *it, 0});
  active_.clear();
}

// ---- key layers ----
void AnimKeyTrack::Set(const AnimKey& k, float eps) {
  for (AnimKey& x : keys)
    if (std::fabs(x.time - k.time) <= eps) {
      x = k;
      return;
    }
  keys.insert(std::upper_bound(keys.begin(), keys.end(), k.time, [](float t, const AnimKey& a) { return t < a.time; }), k);
}
bool AnimKeyTrack::Remove(float time, float eps) {
  return std::erase_if(keys, [&](const AnimKey& k) { return std::fabs(k.time - time) <= eps; }) > 0;
}
void AnimKeyTrack::Sample(float time, glm::vec3& t, glm::quat& r) const {
  t = glm::vec3(0.f);
  r = glm::quat(1, 0, 0, 0);
  if (keys.empty()) return;
  if (time <= keys.front().time) { t = keys.front().t; r = keys.front().r; return; }
  if (time >= keys.back().time) { t = keys.back().t; r = keys.back().r; return; }
  const size_t i = (size_t)(std::upper_bound(keys.begin(), keys.end(), time, [](float x, const AnimKey& a) { return x < a.time; }) - keys.begin()) - 1;
  const AnimKey &a = keys[i], &b = keys[i + 1];
  const float span = b.time - a.time, f = span > 0 ? (time - a.time) / span : 0.f;
  t = glm::mix(a.t, b.t, f);
  r = glm::normalize(glm::slerp(a.r, glm::dot(a.r, b.r) < 0 ? -b.r : b.r, f));
}

AnimKeyTrack* AnimKeyLayer::Track(std::string_view bone, bool create) {
  for (AnimKeyTrack& t : tracks)
    if (t.bone == bone) return &t;
  if (!create) return nullptr;
  tracks.push_back({std::string(bone), {}});
  return &tracks.back();
}
const AnimKeyTrack* AnimKeyLayer::Track(std::string_view bone) const { return const_cast<AnimKeyLayer*>(this)->Track(bone, false); }
size_t AnimKeyLayer::KeyCount() const {
  size_t n = 0;
  for (const AnimKeyTrack& t : tracks) n += t.keys.size();
  return n;
}

glm::quat QuatPow(glm::quat q, float e) {
  q = glm::normalize(q);
  if (q.w < 0) q = -q;
  const float half = std::acos(std::clamp(q.w, -1.f, 1.f));
  const float s = std::sin(half);
  if (s < 1e-6f) return glm::quat(1, 0, 0, 0);
  const glm::vec3 axis = glm::vec3(q.x, q.y, q.z) / s;
  return glm::angleAxis(2.f * half * e, axis);
}

void ApplyKeyLayers(const Skeleton& sk, const std::vector<AnimKeyLayer>& layers, float time, LocalPose& pose, int upTo) {
  const size_t n = upTo < 0 ? layers.size() : std::min((size_t)upTo, layers.size());
  for (size_t l = 0; l < n; ++l) {
    const AnimKeyLayer& L = layers[l];
    if (L.mute || L.weight <= 0.f) continue;
    for (const AnimKeyTrack& tr : L.tracks) {
      const int j = sk.Find(tr.bone);
      if (j < 0 || (size_t)j >= pose.Size() || tr.keys.empty()) continue;
      glm::vec3 dt;
      glm::quat dr;
      tr.Sample(time, dt, dr);
      pose.t[j] += dt * L.weight;
      pose.r[j] = glm::normalize(pose.r[j] * (L.weight == 1.f ? dr : QuatPow(dr, L.weight)));
    }
  }
}

void SampleEdited(const Skeleton& sk, const AnimClip& clip, const AnimClipEdit* edit, float time, LocalPose& pose) {
  RestPose(sk, pose);
  SampleClip(clip, time, pose);
  if (edit) ApplyKeyLayers(sk, edit->layers, time, pose);
}

AnimKey SolveLayerKey(const Skeleton& sk, const AnimClip& clip, const std::vector<AnimKeyLayer>& layers, int layer, int joint, float time,
                      const glm::vec3& targetT, const glm::quat& targetR) {
  AnimKey k;
  k.time = time;
  if (joint < 0 || (size_t)joint >= sk.joints.size() || layer < 0 || (size_t)layer >= layers.size()) return k;
  LocalPose before;
  RestPose(sk, before);
  SampleClip(clip, time, before);
  ApplyKeyLayers(sk, layers, time, before, layer);
  // what the layers after this one add at `time`
  glm::vec3 afterT(0.f);
  glm::quat afterR(1, 0, 0, 0);
  const std::string& bone = sk.joints[joint].name;
  for (size_t l = (size_t)layer + 1; l < layers.size(); ++l) {
    const AnimKeyLayer& L = layers[l];
    const AnimKeyTrack* tr = L.mute || L.weight <= 0 ? nullptr : L.Track(bone);
    if (!tr || tr->keys.empty()) continue;
    glm::vec3 t;
    glm::quat r;
    tr->Sample(time, t, r);
    afterT += t * L.weight;
    afterR = afterR * QuatPow(r, L.weight);
  }
  const float w = layers[layer].weight > 1e-3f ? layers[layer].weight : 1.f;
  k.t = (targetT - before.t[joint] - afterT) / w;
  const glm::quat need = glm::normalize(glm::inverse(before.r[joint]) * glm::normalize(targetR) * glm::inverse(afterR));
  k.r = w == 1.f ? need : QuatPow(need, 1.f / w);
  if (k.r.w < 0) k.r = -k.r;
  return k;
}

AnimClip BakeKeyLayers(const Skeleton& sk, const AnimClip& src, const std::vector<AnimKeyLayer>& layers, float fps, const std::string& name) {
  AnimClip out;
  out.name = name;
  out.duration = src.duration;
  std::set<int> joints, scaled;
  for (const AnimChannel& c : src.channels) {
    if (c.joint < 0) continue;
    joints.insert(c.joint);
    if (c.path == AnimChannel::Scale) scaled.insert(c.joint);
  }
  for (const AnimKeyLayer& L : layers)
    if (!L.mute)
      for (const AnimKeyTrack& t : L.tracks)
        if (const int j = sk.Find(t.bone); j >= 0 && !t.keys.empty()) joints.insert(j);
  fps = std::max(fps, 1.f);
  std::vector<float> times;
  const int frames = (int)std::floor(src.duration * fps + 1e-4f);
  for (int f = 0; f <= frames; ++f) times.push_back((float)f / fps);
  if (times.empty() || times.back() < src.duration - 1e-4f) times.push_back(src.duration);
  std::map<int, size_t> tIdx, rIdx, sIdx;
  for (int j : joints) {
    tIdx[j] = out.channels.size();
    out.channels.push_back({j, AnimChannel::Translation, false, times, {}});
    rIdx[j] = out.channels.size();
    out.channels.push_back({j, AnimChannel::Rotation, false, times, {}});
    if (scaled.count(j)) {
      sIdx[j] = out.channels.size();
      out.channels.push_back({j, AnimChannel::Scale, false, times, {}});
    }
  }
  LocalPose p;
  for (float t : times) {
    RestPose(sk, p);
    SampleClip(src, t, p);
    ApplyKeyLayers(sk, layers, t, p);
    for (int j : joints) {
      out.channels[tIdx[j]].values.push_back(glm::vec4(p.t[j], 0.f));
      const glm::quat q = p.r[j];
      out.channels[rIdx[j]].values.push_back(glm::vec4(q.x, q.y, q.z, q.w));
      if (auto it = sIdx.find(j); it != sIdx.end()) out.channels[it->second].values.push_back(glm::vec4(p.s[j], 0.f));
    }
  }
  return out;
}

// ---- files ----
bool ParseNotifies(const void* arrayPtr, std::vector<AnimNotify>& out) {
  yyjson_val* arr = (yyjson_val*)const_cast<void*>(arrayPtr);
  if (!yyjson_is_arr(arr)) return false;
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(arr, i, n, v) {
    AnimNotify a;
    ParseNotifyKind(Str(v, "kind"), a.kind);
    a.name = Str(v, "name");
    a.asset = Str(v, "asset");
    a.bone = Str(v, "bone");
    a.time = Flt(v, "t", 0);
    a.duration = std::max(Flt(v, "dur", 0), 0.f);
    a.volume = Flt(v, "volume", 1);
    a.track = (int)Flt(v, "track", 0);
    out.push_back(std::move(a));
  }
  return true;
}

std::string WriteNotifies(const std::vector<AnimNotify>& list) {
  std::string o = "[";
  for (size_t i = 0; i < list.size(); ++i) {
    const AnimNotify& n = list[i];
    o += (i ? ",\n   " : "") + std::format("{{\"kind\":\"{}\", \"t\":{}", NotifyKindName(n.kind), Num(n.time));
    if (n.duration > 0) o += ", \"dur\":" + Num(n.duration);
    if (!n.name.empty()) o += ", \"name\":" + Quote(n.name);
    if (!n.asset.empty()) o += ", \"asset\":" + Quote(n.asset);
    if (!n.bone.empty()) o += ", \"bone\":" + Quote(n.bone);
    if (n.volume != 1.f) o += ", \"volume\":" + Num(n.volume);
    if (n.track) o += std::format(", \"track\":{}", n.track);
    o += "}";
  }
  return o + "]";
}

void ParseTrackNames(const void* arrayPtr, std::vector<std::string>& out) {
  yyjson_val* arr = (yyjson_val*)const_cast<void*>(arrayPtr);
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(arr, i, n, v) out.push_back(yyjson_get_str(v) ? yyjson_get_str(v) : "");
}
std::string WriteTrackNames(const std::vector<std::string>& names) {
  if (names.empty()) return {};
  std::string o = ", \"tracks\":[";
  for (size_t i = 0; i < names.size(); ++i) o += (i ? "," : "") + Quote(names[i]);
  return o + "]";
}

bool ParseAnimEdit(std::string_view json, AnimClipEdit& out, std::string* error) {
  Doc doc = Read(json);
  yyjson_val* root = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  if (!yyjson_is_obj(root)) return Fail(error, "not a JSON object");
  out = {};
  out.model = Str(root, "model");
  out.clip = Str(root, "clip");
  size_t i, n;
  yyjson_val* lv;
  yyjson_arr_foreach(yyjson_obj_get(root, "layers"), i, n, lv) {
    AnimKeyLayer L;
    L.name = Str(lv, "name");
    if (L.name.empty()) L.name = std::format("Layer {}", i + 1);
    L.weight = std::clamp(Flt(lv, "weight", 1), 0.f, 1.f);
    L.mute = yyjson_get_bool(yyjson_obj_get(lv, "mute"));
    size_t ti, tn;
    yyjson_val* tv;
    yyjson_arr_foreach(yyjson_obj_get(lv, "tracks"), ti, tn, tv) {
      AnimKeyTrack tr;
      tr.bone = Str(tv, "bone");
      size_t ki, kn;
      yyjson_val* kv;
      yyjson_arr_foreach(yyjson_obj_get(tv, "keys"), ki, kn, kv) {
        AnimKey k;
        k.time = Flt(kv, "t", 0);
        float p[3] = {0, 0, 0}, q[4] = {0, 0, 0, 1};
        Vec(yyjson_obj_get(kv, "pos"), p, 3);
        Vec(yyjson_obj_get(kv, "rot"), q, 4);
        k.t = {p[0], p[1], p[2]};
        k.r = glm::quat(q[3], q[0], q[1], q[2]);
        if (std::fabs(glm::length(k.r) - 1.f) > 1e-3f) k.r = glm::normalize(k.r); // written values stay bit-exact
        tr.Set(k);
      }
      if (!tr.bone.empty()) L.tracks.push_back(std::move(tr));
    }
    out.layers.push_back(std::move(L));
  }
  ParseNotifies(yyjson_obj_get(root, "notifies"), out.notifies);
  ParseTrackNames(yyjson_obj_get(root, "tracks"), out.trackNames);
  size_t ci, cn;
  yyjson_val* cv;
  yyjson_arr_foreach(yyjson_obj_get(root, "curves"), ci, cn, cv) {
    AnimCurve c;
    if (const char* nm = yyjson_get_str(yyjson_obj_get(cv, "name"))) c.name = nm;
    size_t ki, kn;
    yyjson_val* kv;
    yyjson_arr_foreach(yyjson_obj_get(cv, "keys"), ki, kn, kv) {
      if (yyjson_arr_size(kv) >= 2) c.keys.push_back({(float)yyjson_get_num(yyjson_arr_get(kv, 0)), (float)yyjson_get_num(yyjson_arr_get(kv, 1))});
    }
    std::sort(c.keys.begin(), c.keys.end(), [](const glm::vec2& a, const glm::vec2& b) { return a.x < b.x; });
    if (!c.name.empty()) out.curves.push_back(std::move(c));
  }
  return true;
}

float AnimCurve::Sample(float time) const {
  if (keys.empty()) return 0.f;
  if (time <= keys.front().x) return keys.front().y;
  if (time >= keys.back().x) return keys.back().y;
  for (size_t i = 1; i < keys.size(); ++i)
    if (time <= keys[i].x) {
      const float span = keys[i].x - keys[i - 1].x;
      return span > 1e-6f ? glm::mix(keys[i - 1].y, keys[i].y, (time - keys[i - 1].x) / span) : keys[i].y;
    }
  return keys.back().y;
}

const AnimCurve* AnimClipEdit::Curve(std::string_view name) const {
  for (const AnimCurve& c : curves)
    if (c.name == name) return &c;
  return nullptr;
}

std::string WriteAnimEdit(const AnimClipEdit& e) {
  std::string o = "{\"v\":1, \"model\":" + Quote(e.model) + ", \"clip\":" + Quote(e.clip) + ",\n \"layers\":[";
  for (size_t l = 0; l < e.layers.size(); ++l) {
    const AnimKeyLayer& L = e.layers[l];
    o += (l ? ",\n  " : "\n  ") + std::format("{{\"name\":{}, \"weight\":{}, \"mute\":{}, \"tracks\":[", Quote(L.name), Num(L.weight), L.mute ? "true" : "false");
    for (size_t t = 0; t < L.tracks.size(); ++t) {
      const AnimKeyTrack& tr = L.tracks[t];
      o += (t ? ",\n    " : "\n    ") + std::string("{\"bone\":") + Quote(tr.bone) + ", \"keys\":[";
      for (size_t k = 0; k < tr.keys.size(); ++k) {
        const AnimKey& K = tr.keys[k];
        o += std::format("{}{{\"t\":{}, \"pos\":[{},{},{}], \"rot\":[{},{},{},{}]}}", k ? ", " : "", Num(K.time), Num(K.t.x), Num(K.t.y), Num(K.t.z), Num(K.r.x),
                         Num(K.r.y), Num(K.r.z), Num(K.r.w));
      }
      o += "]}";
    }
    o += "]}";
  }
  o += "],\n \"notifies\":" + WriteNotifies(e.notifies) + WriteTrackNames(e.trackNames);
  if (!e.curves.empty()) {
    o += ",\n \"curves\":[";
    for (size_t c = 0; c < e.curves.size(); ++c) {
      o += std::string(c ? ", " : "") + "{\"name\":" + Quote(e.curves[c].name) + ", \"keys\":[";
      for (size_t k = 0; k < e.curves[c].keys.size(); ++k) o += std::format("{}[{},{}]", k ? "," : "", Num(e.curves[c].keys[k].x), Num(e.curves[c].keys[k].y));
      o += "]}";
    }
    o += "]";
  }
  o += "}\n";
  return o;
}

bool ParseAnimClipFile(std::string_view json, const Skeleton& sk, AnimClip& out, std::string* model, std::string* error) {
  Doc doc = Read(json);
  yyjson_val* root = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  if (!yyjson_is_obj(root)) return Fail(error, "not a JSON object");
  out = {};
  out.name = Str(root, "name");
  out.duration = Flt(root, "duration", 0);
  if (model) *model = Str(root, "model");
  size_t i, n;
  yyjson_val* cv;
  yyjson_arr_foreach(yyjson_obj_get(root, "channels"), i, n, cv) {
    AnimChannel c;
    const std::string path = Str(cv, "path");
    c.path = path == "rotation" ? AnimChannel::Rotation : path == "scale" ? AnimChannel::Scale : AnimChannel::Translation;
    c.joint = sk.Find(Str(cv, "bone"));
    if (c.joint < 0) continue; // a bone this skeleton does not have
    const size_t comps = c.path == AnimChannel::Rotation ? 4 : 3;
    size_t ti, tn;
    yyjson_val* tv;
    yyjson_arr_foreach(yyjson_obj_get(cv, "times"), ti, tn, tv) c.times.push_back((float)yyjson_get_num(tv));
    yyjson_arr_foreach(yyjson_obj_get(cv, "values"), ti, tn, tv) {
      float v[4] = {0, 0, 0, 0};
      Vec(tv, v, comps);
      c.values.push_back({v[0], v[1], v[2], v[3]});
    }
    if (c.values.size() < c.times.size()) return Fail(error, "a channel has fewer values than times");
    out.duration = std::max(out.duration, c.times.empty() ? 0.f : c.times.back());
    out.channels.push_back(std::move(c));
  }
  return true;
}

std::string WriteAnimClipFile(const AnimClip& clip, const Skeleton& sk, const std::string& model) {
  std::string o = std::format("{{\"v\":1, \"model\":{}, \"name\":{}, \"duration\":{},\n \"channels\":[", Quote(model), Quote(clip.name), Num(clip.duration));
  bool firstC = true;
  for (const AnimChannel& c : clip.channels) {
    if (c.joint < 0 || (size_t)c.joint >= sk.joints.size()) continue;
    const char* path = c.path == AnimChannel::Rotation ? "rotation" : c.path == AnimChannel::Scale ? "scale" : "translation";
    o += (firstC ? "\n  " : ",\n  ") + std::format("{{\"bone\":{}, \"path\":\"{}\", \"times\":[", Quote(sk.joints[c.joint].name), path);
    firstC = false;
    for (size_t i = 0; i < c.times.size(); ++i) o += (i ? "," : "") + Num(c.times[i]);
    o += "], \"values\":[";
    for (size_t i = 0; i < c.values.size(); ++i) {
      const glm::vec4& v = c.values[i];
      o += c.path == AnimChannel::Rotation ? std::format("{}[{},{},{},{}]", i ? "," : "", Num(v.x), Num(v.y), Num(v.z), Num(v.w))
                                           : std::format("{}[{},{},{}]", i ? "," : "", Num(v.x), Num(v.y), Num(v.z));
    }
    o += "]}";
  }
  return o + "]}\n";
}
}
