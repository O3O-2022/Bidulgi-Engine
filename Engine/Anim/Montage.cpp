#include "Anim/Montage.h"
#include <yyjson.h>
#include <algorithm>
#include <cmath>
#include <format>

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
} // namespace

const std::vector<AnimNotify> MontageInstance::empty_;

int MontageDef::FindSection(std::string_view name) const {
  for (size_t i = 0; i < sections.size(); ++i)
    if (sections[i].name == name) return (int)i;
  return -1;
}
int MontageDef::SectionAt(float t) const {
  int s = 0;
  for (size_t i = 0; i < sections.size(); ++i)
    if (sections[i].time <= t + 1e-6f) s = (int)i;
  return s;
}
float MontageDef::SectionEnd(int i) const {
  if (i >= 0 && (size_t)i + 1 < sections.size()) return sections[i + 1].time;
  return std::max(length, sections.empty() ? 0.f : sections.back().time);
}
void MontageDef::Normalize() {
  if (sections.empty()) sections.push_back({"Default", 0, ""});
  for (Section& s : sections) s.time = std::max(s.time, 0.f);
  std::stable_sort(sections.begin(), sections.end(), [](const Section& a, const Section& b) { return a.time < b.time; });
  if (rate <= 0) rate = 1;
  blendIn = std::max(blendIn, 0.f);
  blendOut = std::max(blendOut, 0.f);
  if (slot.empty()) slot = "DefaultSlot";
}

bool ParseMontage(std::string_view json, MontageDef& out, std::string* error) {
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
  yyjson_val* root = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  if (!yyjson_is_obj(root)) {
    if (error) *error = "not a JSON object";
    return false;
  }
  out = {};
  out.model = Str(root, "model");
  out.clip = Str(root, "clip");
  if (const std::string s = Str(root, "slot"); !s.empty()) out.slot = s;
  out.fromBone = Str(root, "fromBone");
  out.start = Flt(root, "start", 0);
  out.end = Flt(root, "end", -1);
  out.blendIn = Flt(root, "blendIn", 0.2f);
  out.blendOut = Flt(root, "blendOut", 0.2f);
  out.rate = Flt(root, "rate", 1);
  size_t i, n;
  yyjson_val* sv;
  yyjson_arr_foreach(yyjson_obj_get(root, "sections"), i, n, sv) out.sections.push_back({Str(sv, "name"), Flt(sv, "t", 0), Str(sv, "next")});
  ParseNotifies(yyjson_obj_get(root, "notifies"), out.notifies);
  ParseTrackNames(yyjson_obj_get(root, "tracks"), out.trackNames);
  out.Normalize();
  if (out.clip.empty()) {
    if (error) *error = "no \"clip\"";
    return false;
  }
  return true;
}

std::string WriteMontage(const MontageDef& m) {
  std::string o = std::format("{{\"v\":1, \"model\":{}, \"clip\":{}, \"start\":{}, \"end\":{},\n \"slot\":{}, \"fromBone\":{}, \"blendIn\":{}, \"blendOut\":{}, \"rate\":{},\n \"sections\":[",
                              Quote(m.model), Quote(m.clip), Num(m.start), Num(m.end), Quote(m.slot), Quote(m.fromBone), Num(m.blendIn), Num(m.blendOut), Num(m.rate));
  for (size_t i = 0; i < m.sections.size(); ++i) {
    const MontageDef::Section& s = m.sections[i];
    o += std::format("{}{{\"name\":{}, \"t\":{}", i ? ", " : "", Quote(s.name), Num(s.time));
    if (!s.next.empty()) o += ", \"next\":" + Quote(s.next);
    o += "}";
  }
  return o + "],\n \"notifies\":" + WriteNotifies(m.notifies) + WriteTrackNames(m.trackNames) + "}\n";
}

// ---- runtime ----
bool MontageInstance::Start(std::shared_ptr<const MontageDef> def, std::string name, float playRate, const std::string& section) {
  def_ = std::move(def);
  name_ = std::move(name);
  tracker_ = {};
  next_.clear();
  if (!def_ || def_->sections.empty()) {
    state_ = State::Done;
    return false;
  }
  for (const MontageDef::Section& s : def_->sections) next_.push_back(s.next);
  rate = playRate > 0 ? playRate : 1.f;
  const int s = section.empty() ? 0 : def_->FindSection(section);
  section_ = std::max(s, 0);
  pos_ = def_->sections[section_].time;
  first_ = true;
  interrupted_ = false;
  blendT_ = 0;
  blendDur_ = def_->blendIn;
  weight_ = blendDur_ > 0 ? 0.f : 1.f;
  state_ = blendDur_ > 0 ? State::BlendingIn : State::Playing;
  return s >= 0;
}

std::string MontageInstance::SectionName() const {
  return def_ && (size_t)section_ < def_->sections.size() ? def_->sections[section_].name : std::string();
}

bool MontageInstance::SetNextSection(const std::string& from, const std::string& to) {
  const int f = def_ ? def_->FindSection(from) : -1;
  if (f < 0 || (!to.empty() && def_->FindSection(to) < 0)) return false;
  next_[f] = to;
  return true;
}

void MontageInstance::BeginBlendOut(float seconds, bool interrupted, std::vector<Event>& events) {
  if (state_ == State::BlendingOut || state_ == State::Done) return;
  interrupted_ = interrupted;
  state_ = State::BlendingOut;
  blendT_ = 0;
  blendDur_ = std::max(seconds, 0.f);
  blendFrom_ = weight_;
  events.push_back({Event::Kind::BlendingOut, interrupted});
}

void MontageInstance::Finish(std::vector<Event>& events, std::vector<NotifyFire>& fires) {
  if (state_ == State::Done) return;
  if (state_ != State::BlendingOut) events.push_back({Event::Kind::BlendingOut, interrupted_});
  tracker_.EndAll(fires);
  state_ = State::Done;
  weight_ = 0;
  events.push_back({Event::Kind::Ended, interrupted_});
}

void MontageInstance::Stop(float blendOut, std::vector<Event>& events, std::vector<NotifyFire>& fires, bool interrupted) {
  if (state_ == State::Done || !def_) return;
  const float seconds = blendOut < 0 ? def_->blendOut : blendOut;
  tracker_.EndAll(fires); // states end the moment the montage lets go
  if (state_ == State::BlendingOut) {
    interrupted_ = interrupted_ || interrupted;
    blendDur_ = std::min(blendDur_ - blendT_, seconds);
    blendT_ = 0;
    blendFrom_ = weight_;
  } else BeginBlendOut(seconds, interrupted, events);
  if (seconds <= 0) Finish(events, fires);
}

bool MontageInstance::JumpToSection(const std::string& section, std::vector<NotifyFire>& fires) {
  const int s = def_ ? def_->FindSection(section) : -1;
  if (s < 0 || state_ == State::Done) return false;
  tracker_.EndAll(fires);
  section_ = s;
  pos_ = def_->sections[s].time;
  first_ = true;
  return true;
}

void MontageInstance::Advance(float dt, std::vector<Event>& events, std::vector<NotifyFire>& fires, bool notifies) {
  const std::vector<AnimNotify>& list = def_->notifies;
  const float r = rate * def_->rate;
  if (r <= 0 || dt <= 0) {
    if (notifies && dt > 0) tracker_.Advance(list, pos_, pos_, false, dt, fires); // paused: ticks only
    return;
  }
  float from = pos_, to = pos_ + dt * r;
  for (int guard = 0; guard < 32; ++guard) {
    const float end = def_->SectionEnd(section_);
    const bool last = def_->FindSection(next_[section_]) < 0;
    if (last && state_ != State::BlendingOut && (end - from) / r <= def_->blendOut) // auto blend out, ending at the end
      BeginBlendOut((end - from) / r, false, events);
    if (to < end) {
      if (notifies) tracker_.Advance(list, from, to, first_, dt, fires);
      first_ = false;
      pos_ = to;
      if (last && state_ != State::BlendingOut && (end - to) / r <= def_->blendOut) BeginBlendOut((end - to) / r, false, events);
      return;
    }
    if (notifies) tracker_.Advance(list, from, end, first_, dt, fires);
    first_ = false;
    const int next = def_->FindSection(next_[section_]);
    if (next < 0) { // the montage is over
      pos_ = end;
      Finish(events, fires);
      return;
    }
    const float over = to - end;
    if (next != section_ + 1 || std::fabs(def_->sections[next].time - end) > 1e-5f) { // a jump (or a loop): states end
      tracker_.EndAll(fires);
      first_ = true;
    }
    section_ = next;
    from = def_->sections[next].time;
    to = from + over;
  }
  pos_ = std::min(to, def_->SectionEnd(section_));
}

void MontageInstance::Update(float dt, std::vector<Event>& events, std::vector<NotifyFire>& fires) {
  if (state_ == State::Done || !def_) return;
  if (state_ == State::BlendingIn) {
    blendT_ += dt;
    weight_ = blendDur_ > 0 ? std::min(blendT_ / blendDur_, 1.f) : 1.f;
    if (weight_ >= 1.f) state_ = State::Playing;
  } else if (state_ == State::BlendingOut) {
    blendT_ += dt;
    weight_ = blendDur_ > 0 ? std::max(blendFrom_ * (1.f - blendT_ / blendDur_), 0.f) : 0.f;
  }
  const bool notifies = !(state_ == State::BlendingOut && interrupted_);
  Advance(dt, events, fires, notifies);
  if (state_ == State::BlendingOut) {
    weight_ = blendDur_ > 0 ? std::max(blendFrom_ * (1.f - blendT_ / blendDur_), 0.f) : 0.f;
    if (weight_ <= 0.f) Finish(events, fires);
  }
}
}
