#include "Audio/Audio.h"
#include "Core/Log.h"
#include "Audio/AudioDsp.h"
#include "Core/Utf8Path.h"
#include <miniaudio.h>
#include <yyjson.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>

namespace bdg {
namespace fs = std::filesystem;

namespace {
// A spatial sound's own filter node: one stereo input, two outputs (0 = the filtered sound for its mixer group, 1 = the share
// the reverb gets).
struct SpatialFx {
  ma_node_base base{};
  audio::OcclusionFilter filter;
  explicit SpatialFx(int rate) : filter(rate) {}
};
void SpatialFxProcess(ma_node* node, const float** in, ma_uint32* inCount, float** out, ma_uint32* outCount) {
  SpatialFx* fx = static_cast<SpatialFx*>(node);
  const ma_uint32 n = std::min(*inCount, *outCount);
  fx->filter.Process(in[0], out[0], out[1], n);
  *inCount = n;
  *outCount = n; // one count for all output buses (not an array like the inputs')
}
// The shared room: every spatial sound sends into it, its output joins the Master group.
struct ReverbFx {
  ma_node_base base{};
  audio::Reverb reverb;
  std::vector<float> silence;
  explicit ReverbFx(int rate) : reverb(rate) {}
};
void ReverbProcess(ma_node* node, const float** in, ma_uint32* inCount, float** out, ma_uint32* outCount) {
  ReverbFx* fx = static_cast<ReverbFx*>(node);
  const ma_uint32 n = outCount[0];
  const float* src = in ? in[0] : nullptr; // (the whole array is null when nothing feeds the node)
  if (!src || *inCount < n) {
    fx->silence.assign((size_t)n * 2, 0.f);
    if (src) std::copy(src, src + (size_t)*inCount * 2, fx->silence.begin());
    src = fx->silence.data();
  }
  fx->reverb.Process(src, out[0], n);
  *inCount = n;
}
ma_node_vtable gSpatialVtable = {SpatialFxProcess, nullptr, 1, 2, 0};
ma_node_vtable gReverbVtable = {ReverbProcess, nullptr, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT};
} // namespace

struct AudioSystem::Impl {
  ma_engine engine{};
  bool device = false;
  int rate = 48000;
  float master = 1.f, listener = 1.f;
  bool muted = false;
  struct Group {
    std::string name, parent;
    std::unique_ptr<ma_sound_group> g;
  };
  std::vector<Group> groups; // parents before children (Master first)
  struct Sound {
    std::unique_ptr<ma_sound> s;
    bool pausedByUs = false;
    std::unique_ptr<SpatialFx> fx; // spatial sounds only
    std::string group;             // its mixer group (the reverb send follows the group volumes)
  };
  static void ReleaseSound(Sound& snd) { // the sound first (it feeds the filter), then the filter node
    if (snd.s) ma_sound_uninit(snd.s.get());
    snd.s.reset();
    if (snd.fx) ma_node_uninit(&snd.fx->base, nullptr);
    snd.fx.reset();
  }
  // The reverb send of every spatial sound = the volumes of its group and the groups above it (Master applies after the room
  // joins it). The filter node smooths the change, so a volume move never clicks.
  void RefreshSends() {
    for (auto& [id, snd] : sounds) {
      if (!snd.fx) continue;
      float v = 1.f;
      for (std::string name = snd.group; !name.empty() && name != "Master";) {
        const Group* found = nullptr;
        for (const Group& g : groups)
          if (g.name == name) { found = &g; break; }
        if (!found) break;
        v *= ma_sound_group_get_volume(found->g.get());
        name = found->parent;
      }
      snd.fx->filter.SetSendGain(v);
    }
  }
  std::unique_ptr<ReverbFx> reverbFx;
  float reverbRoom = 0.f, reverbWet = 0.f, reverbDamp = 0.5f;
  std::map<uint32_t, Sound> sounds;
  uint32_t next = 1;
  bool paused = false;
  std::vector<std::string> folders;
  mutable std::map<std::string, std::string> nameIndex; // file name -> path (lazy, per folder scan)
  mutable bool indexed = false;
  AudioStats stats;

  ma_sound_group* FindGroup(const std::string& name) {
    for (Group& g : groups)
      if (g.name == name) return g.g.get();
    return nullptr;
  }
  void ApplyMaster() { ma_engine_set_volume(&engine, muted ? 0.f : master * listener); }
  ~Impl() {
    for (auto& kv : sounds) ReleaseSound(kv.second);
    sounds.clear();
    if (reverbFx) ma_node_uninit(&reverbFx->base, nullptr);
    reverbFx.reset();
    for (auto it = groups.rbegin(); it != groups.rend(); ++it) ma_sound_group_uninit(it->g.get());
    groups.clear();
    ma_engine_uninit(&engine);
  }
};

namespace {
const std::vector<AudioGroupDef> kBuiltinGroups = {
    {"Music", "Master", 1.f}, {"Effects", "Master", 1.f}, {"Voice", "Master", 1.f}, {"UI", "Master", 1.f}, {"Ambient", "Master", 1.f}};
} // namespace

AudioSystem& AudioSystem::Instance() {
  static AudioSystem s;
  return s;
}

AudioSystem::~AudioSystem() { Shutdown(); }

bool AudioSystem::Init(int sampleRate, bool device, std::string* error) {
  if (impl_) return true;
  auto impl = std::make_unique<Impl>();
  impl->rate = std::clamp(sampleRate, 8000, 192000);
  ma_engine_config cfg = ma_engine_config_init();
  cfg.sampleRate = (ma_uint32)impl->rate;
  cfg.channels = 2;
  cfg.listenerCount = 1;
  ma_result r = MA_ERROR;
  if (device) {
    r = ma_engine_init(&cfg, &impl->engine);
    if (r == MA_SUCCESS) impl->device = true;
    else LogWarn("audio: no output device ({}); sound is mixed silently", ma_result_description(r));
  }
  if (!impl->device) {
    cfg.noDevice = MA_TRUE;
    r = ma_engine_init(&cfg, &impl->engine);
    if (r != MA_SUCCESS) {
      if (error) *error = std::string("audio engine: ") + ma_result_description(r);
      return false;
    }
  }
  // Master + built-in groups
  impl->groups.push_back({"Master", "", std::make_unique<ma_sound_group>()});
  ma_sound_group_init(&impl->engine, 0, nullptr, impl->groups.back().g.get());
  { // the shared room: its output joins the Master group
    impl->reverbFx = std::make_unique<ReverbFx>(impl->rate);
    ma_uint32 inCh[1] = {2}, outCh[1] = {2};
    ma_node_config nc = ma_node_config_init();
    nc.vtable = &gReverbVtable;
    nc.pInputChannels = inCh;
    nc.pOutputChannels = outCh;
    if (ma_node_init(ma_engine_get_node_graph(&impl->engine), &nc, nullptr, &impl->reverbFx->base) == MA_SUCCESS)
      ma_node_attach_output_bus(&impl->reverbFx->base, 0, reinterpret_cast<ma_node*>(impl->groups[0].g.get()), 0);
    else impl->reverbFx.reset();
  }
  impl_ = std::move(impl);
  SetGroups({});
  ma_engine_listener_set_world_up(&impl_->engine, 0, 0, 1, 0);
  LogInfo("audio: miniaudio {} — {} Hz, {}", MA_VERSION_STRING, impl_->rate, impl_->device ? "output device" : "no device (mixed silently)");
  return true;
}

void AudioSystem::Shutdown() { impl_.reset(); }
bool AudioSystem::Running() const { return impl_ != nullptr; }
bool AudioSystem::HasDevice() const { return impl_ && impl_->device; }
int AudioSystem::SampleRate() const { return impl_ ? impl_->rate : 0; }

void AudioSystem::SetMasterVolume(float v) {
  if (!impl_) return;
  impl_->master = std::clamp(v, 0.f, 2.f);
  impl_->ApplyMaster();
}

void AudioSystem::SetMuted(bool muted) {
  if (!impl_ || impl_->muted == muted) return;
  impl_->muted = muted;
  impl_->ApplyMaster();
}

void AudioSystem::SetGroups(const std::vector<AudioGroupDef>& extra) {
  if (!impl_) return;
  std::vector<AudioGroupDef> all = kBuiltinGroups;
  for (const AudioGroupDef& d : extra) {
    auto it = std::find_if(all.begin(), all.end(), [&](const AudioGroupDef& a) { return a.name == d.name; });
    if (it != all.end()) *it = d;
    else all.push_back(d);
  }
  for (const AudioGroupDef& d : all) {
    if (d.name == "Master") { ma_sound_group_set_volume(impl_->groups[0].g.get(), std::max(d.volume, 0.f)); continue; }
    if (ma_sound_group* g = impl_->FindGroup(d.name)) { ma_sound_group_set_volume(g, std::max(d.volume, 0.f)); continue; }
    ma_sound_group* parent = impl_->FindGroup(d.parent.empty() ? "Master" : d.parent);
    if (!parent) {
      LogWarn("audio: group {}: no parent group {} (uses Master)", d.name, d.parent);
      parent = impl_->groups[0].g.get();
    }
    Impl::Group g{d.name, d.parent, std::make_unique<ma_sound_group>()};
    if (ma_sound_group_init(&impl_->engine, 0, parent, g.g.get()) != MA_SUCCESS) { LogWarn("audio: group {} failed", d.name); continue; }
    ma_sound_group_set_volume(g.g.get(), std::max(d.volume, 0.f));
    impl_->groups.push_back(std::move(g));
  }
}

bool AudioSystem::LoadMixer(const std::string& path, std::string* error) {
  std::string text;
  if (!ReadTextU8(path, text)) return true; // optional file
  yyjson_doc* d = yyjson_read(text.data(), text.size(), 0);
  if (!d) {
    if (error) *error = path + ": not JSON";
    return false;
  }
  std::vector<AudioGroupDef> defs;
  size_t i, n;
  yyjson_val* g;
  yyjson_arr_foreach(yyjson_obj_get(yyjson_doc_get_root(d), "groups"), i, n, g) {
    AudioGroupDef def;
    const char* name = yyjson_get_str(yyjson_obj_get(g, "name"));
    if (!name || !*name) continue;
    def.name = name;
    if (const char* p = yyjson_get_str(yyjson_obj_get(g, "parent"))) def.parent = p;
    if (yyjson_val* v = yyjson_obj_get(g, "volume"); yyjson_is_num(v)) def.volume = (float)yyjson_get_num(v);
    defs.push_back(std::move(def));
  }
  yyjson_doc_free(d);
  SetGroups(defs);
  return true;
}

bool AudioSystem::SetGroupVolume(const std::string& group, float volume) {
  ma_sound_group* g = impl_ ? impl_->FindGroup(group) : nullptr;
  if (!g) return false;
  ma_sound_group_set_volume(g, std::clamp(volume, 0.f, 4.f));
  return true;
}

float AudioSystem::GroupVolume(const std::string& group) const {
  ma_sound_group* g = impl_ ? impl_->FindGroup(group) : nullptr;
  return g ? ma_sound_group_get_volume(g) : -1.f;
}

std::vector<std::string> AudioSystem::Groups() const {
  std::vector<std::string> out;
  if (impl_)
    for (const Impl::Group& g : impl_->groups) out.push_back(g.name);
  return out;
}

void AudioSystem::SetSearchFolders(std::vector<std::string> folders) {
  if (!impl_) return;
  impl_->folders = std::move(folders);
  impl_->nameIndex.clear();
  impl_->indexed = false;
}

std::string AudioSystem::ResolveClip(const std::string& clip) const {
  if (clip.empty()) return {};
  std::error_code ec;
  const fs::path p = PathU8(clip);
  if (p.is_absolute()) return fs::exists(p, ec) ? clip : std::string();
  if (!impl_) return {};
  if (p.has_parent_path() && fs::exists(p, ec)) return clip; // relative to the project (working folder)
  for (const std::string& f : impl_->folders) {
    const fs::path c = PathU8(f) / p;
    if (fs::exists(c, ec)) {
      const std::u8string u = c.generic_u8string();
      return std::string(u.begin(), u.end());
    }
  }
  if (!impl_->indexed) { // a bare file name: look it up anywhere under the folders (once)
    impl_->indexed = true;
    for (const std::string& f : impl_->folders)
      for (const auto& e : fs::recursive_directory_iterator(PathU8(f), ec))
        if (e.is_regular_file()) {
          const std::u8string name = e.path().filename().u8string(), full = e.path().generic_u8string();
          impl_->nameIndex.emplace(std::string(name.begin(), name.end()), std::string(full.begin(), full.end()));
        }
  }
  auto it = impl_->nameIndex.find(clip);
  return it == impl_->nameIndex.end() ? std::string() : it->second;
}

uint32_t AudioSystem::Play(const AudioPlay& p, std::string* error) {
  if (!impl_) {
    if (error) *error = "audio is not running";
    return 0;
  }
  const std::string file = ResolveClip(p.clip);
  if (file.empty()) {
    if (error) *error = p.clip.empty() ? std::string("no clip") : std::format("no sound file \"{}\"", p.clip);
    return 0;
  }
  ma_sound_group* group = impl_->FindGroup(p.group);
  if (!group) group = impl_->FindGroup("Effects");
  auto s = std::make_unique<ma_sound>();
  std::error_code ec;
  const uintmax_t size = fs::file_size(PathU8(file), ec);
  const ma_uint32 flags = (size > 4u * 1024 * 1024 ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE) | (p.spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION);
  const std::wstring wide = PathU8(file).wstring();
  const ma_result r = ma_sound_init_from_file_w(&impl_->engine, wide.c_str(), flags, group, nullptr, s.get());
  if (r != MA_SUCCESS) {
    if (error) *error = std::format("cannot play \"{}\": {}", p.clip, ma_result_description(r));
    return 0;
  }
  ma_sound_set_volume(s.get(), std::max(p.volume, 0.f));
  ma_sound_set_pitch(s.get(), std::clamp(p.pitch, 0.05f, 8.f));
  ma_sound_set_looping(s.get(), p.loop);
  if (p.spatial) {
    ma_sound_set_position(s.get(), p.position.x, p.position.y, p.position.z);
    ma_sound_set_attenuation_model(s.get(), p.rolloff == 1 ? ma_attenuation_model_linear : p.rolloff == 2 ? ma_attenuation_model_exponential : ma_attenuation_model_inverse);
    ma_sound_set_min_distance(s.get(), std::max(p.minDistance, 0.001f));
    ma_sound_set_max_distance(s.get(), std::max(p.maxDistance, p.minDistance));
    ma_sound_set_rolloff(s.get(), std::max(p.rolloffFactor, 0.f));
    ma_sound_set_doppler_factor(s.get(), 0.f);
  }
  std::unique_ptr<SpatialFx> fx;
  if (p.spatial && impl_->reverbFx) { // sound -> filter -> its mixer group (dry) and the shared room (send)
    fx = std::make_unique<SpatialFx>(impl_->rate);
    ma_uint32 inCh[1] = {2}, outCh[2] = {2, 2};
    ma_node_config nc = ma_node_config_init();
    nc.vtable = &gSpatialVtable;
    nc.pInputChannels = inCh;
    nc.pOutputChannels = outCh;
    if (ma_node_init(ma_engine_get_node_graph(&impl_->engine), &nc, nullptr, &fx->base) == MA_SUCCESS) {
      fx->filter.SetSendGain(1.f);
      ma_node_attach_output_bus(reinterpret_cast<ma_node*>(s.get()), 0, &fx->base, 0);
      ma_node_attach_output_bus(&fx->base, 0, reinterpret_cast<ma_node*>(group), 0);
      ma_node_attach_output_bus(&fx->base, 1, &impl_->reverbFx->base, 0);
    } else fx.reset();
  }
  if (impl_->paused) {
    impl_->sounds[impl_->next] = {std::move(s), true, std::move(fx), p.group};
  } else {
    ma_sound_start(s.get());
    impl_->sounds[impl_->next] = {std::move(s), false, std::move(fx), p.group};
  }
  ++impl_->stats.started;
  return impl_->next++;
}

void AudioSystem::Stop(uint32_t id) {
  if (!impl_) return;
  auto it = impl_->sounds.find(id);
  if (it == impl_->sounds.end()) return;
  Impl::ReleaseSound(it->second);
  impl_->sounds.erase(it);
}

void AudioSystem::StopAll() {
  if (!impl_) return;
  for (auto& [id, s] : impl_->sounds) Impl::ReleaseSound(s);
  impl_->sounds.clear();
}

bool AudioSystem::IsPlaying(uint32_t id) const {
  if (!impl_) return false;
  auto it = impl_->sounds.find(id);
  return it != impl_->sounds.end() && (it->second.pausedByUs || (ma_sound_is_playing(it->second.s.get()) && !ma_sound_at_end(it->second.s.get())));
}

void AudioSystem::SetPosition(uint32_t id, const Vec3& p) {
  if (!impl_) return;
  if (auto it = impl_->sounds.find(id); it != impl_->sounds.end()) ma_sound_set_position(it->second.s.get(), p.x, p.y, p.z);
}
void AudioSystem::SetVolume(uint32_t id, float v) {
  if (!impl_) return;
  if (auto it = impl_->sounds.find(id); it != impl_->sounds.end()) ma_sound_set_volume(it->second.s.get(), std::max(v, 0.f));
}
void AudioSystem::SetPitch(uint32_t id, float p) {
  if (!impl_) return;
  if (auto it = impl_->sounds.find(id); it != impl_->sounds.end()) ma_sound_set_pitch(it->second.s.get(), std::clamp(p, 0.05f, 8.f));
}

void AudioSystem::SetPaused(bool paused) {
  if (!impl_ || impl_->paused == paused) return;
  impl_->paused = paused;
  for (auto& [id, s] : impl_->sounds) {
    if (paused && ma_sound_is_playing(s.s.get())) {
      ma_sound_stop(s.s.get());
      s.pausedByUs = true;
    } else if (!paused && s.pausedByUs) {
      ma_sound_start(s.s.get());
      s.pausedByUs = false;
    }
  }
}

void AudioSystem::SetOcclusion(uint32_t id, float occlusion) {
  if (!impl_) return;
  if (auto it = impl_->sounds.find(id); it != impl_->sounds.end() && it->second.fx) it->second.fx->filter.SetOcclusion(occlusion);
}

void AudioSystem::SetReverb(float roomSize, float wet, float damping) {
  if (!impl_) return;
  impl_->reverbRoom = roomSize;
  impl_->reverbWet = wet;
  impl_->reverbDamp = damping;
  if (impl_->reverbFx) impl_->reverbFx->reverb.Set(roomSize, wet, damping);
}

void AudioSystem::ReverbSettings(float& roomSize, float& wet, float& damping) const {
  roomSize = impl_ ? impl_->reverbRoom : 0.f;
  wet = impl_ ? impl_->reverbWet : 0.f;
  damping = impl_ ? impl_->reverbDamp : 0.5f;
}

void AudioSystem::SetListener(const Vec3& position, const Vec3& forward, const Vec3& up, float volume) {
  if (!impl_) return;
  ma_engine_listener_set_position(&impl_->engine, 0, position.x, position.y, position.z);
  ma_engine_listener_set_direction(&impl_->engine, 0, forward.x, forward.y, forward.z);
  ma_engine_listener_set_world_up(&impl_->engine, 0, up.x, up.y, up.z);
  if (std::fabs(impl_->listener - volume) > 1e-6f) {
    impl_->listener = std::max(volume, 0.f);
    impl_->ApplyMaster();
  }
}

void AudioSystem::Update() {
  if (!impl_) return;
  impl_->RefreshSends();
  for (auto it = impl_->sounds.begin(); it != impl_->sounds.end();) {
    ma_sound* s = it->second.s.get();
    if (!it->second.pausedByUs && !ma_sound_is_looping(s) && ma_sound_at_end(s)) {
      Impl::ReleaseSound(it->second);
      it = impl_->sounds.erase(it);
    } else {
      ++it;
    }
  }
}

namespace {
// Mixes `seconds` of the no-device engine; the level goes to the stats, the samples to `capture` when given.
void MixNoDevice(ma_engine& engine, int rate, double seconds, AudioStats& stats, std::vector<float>* capture) {
  ma_uint64 frames = (ma_uint64)std::llround(seconds * rate);
  if (capture) capture->clear();
  std::vector<float> buf(4096 * 2);
  double sum = 0;
  float peak = 0;
  ma_uint64 total = 0;
  while (frames > 0) {
    const ma_uint64 n = std::min<ma_uint64>(frames, 4096);
    ma_uint64 read = 0;
    ma_engine_read_pcm_frames(&engine, buf.data(), n, &read);
    if (read == 0) break;
    for (ma_uint64 i = 0; i < read * 2; ++i) {
      sum += (double)buf[i] * buf[i];
      peak = std::max(peak, std::fabs(buf[i]));
    }
    if (capture) capture->insert(capture->end(), buf.begin(), buf.begin() + (std::ptrdiff_t)(read * 2));
    total += read;
    frames -= read;
  }
  stats.framesMixed += total;
  stats.rms = total ? (float)std::sqrt(sum / (double)(total * 2)) : 0.f;
  stats.peak = peak;
}
} // namespace

void AudioSystem::Pump(double seconds) {
  if (!impl_ || impl_->device || seconds <= 0) return;
  impl_->RefreshSends();
  MixNoDevice(impl_->engine, impl_->rate, seconds, impl_->stats, nullptr);
}

bool AudioSystem::Render(double seconds, std::vector<float>& samples) {
  samples.clear();
  if (!impl_ || impl_->device || seconds <= 0) return false;
  impl_->RefreshSends();
  MixNoDevice(impl_->engine, impl_->rate, seconds, impl_->stats, &samples);
  return true;
}

AudioStats AudioSystem::Stats() const {
  if (!impl_) return {};
  AudioStats s = impl_->stats;
  s.playing = 0;
  for (const auto& [id, snd] : impl_->sounds)
    if (snd.pausedByUs || (ma_sound_is_playing(snd.s.get()) && !ma_sound_at_end(snd.s.get()))) ++s.playing;
  return s;
}

} // namespace bdg
