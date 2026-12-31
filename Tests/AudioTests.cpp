// Audio (queue 6-3): miniaudio without an output device; the mixed level is measured, so the tests hear the
// sound: it plays, gets quieter with distance, follows group volumes, pauses and stops.
#include "Audio/Audio.h"
#include "Audio/AudioDsp.h"
#include "Audio/AudioRunner.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "bdg_test.h"
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
// A mono 16-bit WAV with a sine tone (what the checks play).
void WriteToneWav(const fs::path& p, int rate, double seconds, double hz) {
  const uint32_t frames = (uint32_t)(rate * seconds);
  std::vector<int16_t> pcm(frames);
  for (uint32_t i = 0; i < frames; ++i) pcm[i] = (int16_t)(std::sin(6.283185307 * hz * i / rate) * 16000);
  std::ofstream f(p, std::ios::binary);
  auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  f.write("RIFF", 4); u32(36 + frames * 2); f.write("WAVE", 4);
  f.write("fmt ", 4); u32(16); u16(1); u16(1); u32((uint32_t)rate); u32((uint32_t)rate * 2); u16(2); u16(16);
  f.write("data", 4); u32(frames * 2);
  f.write(reinterpret_cast<const char*>(pcm.data()), (std::streamsize)pcm.size() * 2);
}
std::string S(const fs::path& p) {
  const std::u8string u = p.generic_u8string();
  return std::string(u.begin(), u.end());
}
} // namespace

TEST_CASE("audio: sounds play, fade with distance, follow mixer groups, pause and stop (queue 6-3)") {
  const fs::path d = fs::temp_directory_path() / "bdg_audio";
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d / "Sounds");
  WriteToneWav(d / "Sounds" / "Beep.wav", 48000, 2.0, 440);
  AudioSystem& a = AudioSystem::Instance();
  std::string err;
  CHECK(a.Init(48000, false, &err)); // no device: mixed and measured
  CHECK(!a.HasDevice() && a.SampleRate() == 48000);
  a.SetSearchFolders({S(d)});
  CHECK(a.ResolveClip("Sounds/Beep.wav").ends_with("Sounds/Beep.wav"));
  CHECK(a.ResolveClip("Beep.wav").ends_with("Sounds/Beep.wav")); // a bare file name is found too
  CHECK(a.Play({"Nope.wav"}, &err) == 0 && err.find("Nope.wav") != std::string::npos);
  a.SetListener({0, 0, 0}, {0, 0, -1}, {0, 1, 0});

  // 2D: full level
  AudioPlay p;
  p.clip = "Beep.wav";
  const uint32_t flat = a.Play(p, &err);
  CHECK(flat != 0 && a.IsPlaying(flat));
  a.Pump(0.1);
  const float loud = a.Stats().rms;
  CHECK(loud > 0.1f);
  a.Stop(flat);
  CHECK(!a.IsPlaying(flat));
  a.Pump(0.05); // (the mixer's buffered tail)
  a.Pump(0.05);
  CHECK(a.Stats().rms < 1e-4f);

  // 3D: the same sound at 1 m and at 30 m in front of the listener
  p.spatial = true;
  p.loop = true;
  p.position = {0, 0, -1};
  const uint32_t s3 = a.Play(p, &err);
  a.Pump(0.1);
  const float near = a.Stats().rms;
  a.SetPosition(s3, {0, 0, -30});
  a.Pump(0.1);
  a.Pump(0.1); // (the spatializer smooths the change)
  const float far = a.Stats().rms;
  std::printf("  audio levels: flat %.3f, near %.3f, far %.3f\n", loud, near, far);
  CHECK(near > 0.05f && far < near * 0.2f && far > 0.f);

  // mixer groups: Effects at 0 silences it, back to 1 brings it back; unknown groups are refused
  a.SetPosition(s3, {0, 0, -1});
  CHECK(a.SetGroupVolume("Effects", 0.f) && a.GroupVolume("Effects") == 0.f);
  a.Pump(0.1);
  a.Pump(0.1);
  CHECK(a.Stats().rms < 1e-3f);
  CHECK(a.SetGroupVolume("Effects", 1.f));
  CHECK(!a.SetGroupVolume("Nothing", 1.f) && a.GroupVolume("Nothing") < 0);
  a.SetGroups({{"Footsteps", "Effects", 0.5f}});
  CHECK(a.GroupVolume("Footsteps") == 0.5f);

  // pause keeps the sound, resume continues it; StopAll ends everything
  a.SetPaused(true);
  a.Pump(0.05);
  a.Pump(0.05);
  CHECK(a.Stats().rms < 1e-4f && a.IsPlaying(s3));
  a.SetPaused(false);
  a.Pump(0.1);
  CHECK(a.Stats().rms > 0.05f);
  // a short sound ends by itself and is forgotten
  p.loop = false;
  p.spatial = false;
  const uint32_t once = a.Play(p, &err);
  a.Pump(2.1);
  a.Update();
  CHECK(!a.IsPlaying(once));
  a.StopAll();
  CHECK(a.Stats().playing == 0 && a.Stats().started >= 3);
  a.Shutdown();
  fs::remove_all(d, ec);
}

// ---- AUD-1: occlusion and reverb, measured on rendered samples ----
namespace {
// Deterministic white noise in -amp..amp (a linear congruential generator: the same samples on every machine).
std::vector<float> Noise(size_t frames, float amp) {
  std::vector<float> v(frames * 2);
  uint32_t state = 12345u;
  for (float& x : v) {
    state = state * 1664525u + 1013904223u;
    x = ((float)(state >> 8) / 8388608.f - 1.f) * amp;
  }
  return v;
}
// "Brightness": the energy of the sample-to-sample difference over the energy of the signal. White noise is high, a low-passed
// one is low, a pure low tone is tiny.
double Brightness(const std::vector<float>& x, size_t from = 0) {
  double d = 0, e = 1e-12;
  for (size_t i = from + 2; i < x.size(); i += 2) {
    const double diff = (double)x[i] - x[i - 2];
    d += diff * diff;
    e += (double)x[i] * x[i];
  }
  return d / e;
}
double Rms(const std::vector<float>& x, size_t from, size_t to) {
  double e = 0;
  size_t n = 0;
  for (size_t i = from; i < std::min(to, x.size()); ++i, ++n) e += (double)x[i] * x[i];
  return n ? std::sqrt(e / (double)n) : 0.0;
}
// The reverb time RT60 (seconds), the standard way: Schroeder's backward integration of the energy of the left channel gives
// the decay curve; the time it takes to fall from -5 dB to -25 dB, times three.
double TailSeconds(const std::vector<float>& x, int rate) {
  const size_t n = x.size() / 2;
  std::vector<double> edc(n);
  double acc = 0;
  for (size_t i = n; i-- > 0;) {
    acc += (double)x[i * 2] * x[i * 2];
    edc[i] = acc;
  }
  if (acc <= 0) return 0;
  size_t t5 = 0, t25 = 0;
  for (size_t i = 0; i < n; ++i) {
    const double db = 10.0 * std::log10(std::max(edc[i] / acc, 1e-12));
    if (!t5 && db <= -5.0) t5 = i;
    if (!t25 && db <= -25.0) { t25 = i; break; }
  }
  return t25 > t5 ? 3.0 * (double)(t25 - t5) / rate : 0.0;
}
double MaxStep(const std::vector<float>& x, size_t from) {
  double m = 0;
  for (size_t i = from + 2; i < x.size(); ++i) m = std::max(m, (double)std::fabs(x[i] - x[i - 2]));
  return m;
}
void WriteNoiseWav(const fs::path& p, int rate, double seconds, float amp) {
  const uint32_t frames = (uint32_t)(rate * seconds);
  const std::vector<float> n = Noise(frames, amp);
  std::vector<int16_t> pcm(frames);
  for (uint32_t i = 0; i < frames; ++i) pcm[i] = (int16_t)(n[i * 2] * 32000);
  std::ofstream f(p, std::ios::binary);
  auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  f.write("RIFF", 4); u32(36 + frames * 2); f.write("WAVE", 4);
  f.write("fmt ", 4); u32(16); u16(1); u16(1); u32((uint32_t)rate); u32((uint32_t)rate * 2); u16(2); u16(16);
  f.write("data", 4); u32(frames * 2);
  f.write(reinterpret_cast<const char*>(pcm.data()), (std::streamsize)pcm.size() * 2);
}
// A 10 ms burst of noise followed by silence: what a reverb tail is measured with.
void WriteClickWav(const fs::path& p, int rate, double seconds) {
  const uint32_t frames = (uint32_t)(rate * seconds), burst = (uint32_t)(rate * 0.01);
  const std::vector<float> n = Noise(frames, 1.f);
  std::vector<int16_t> pcm(frames, 0);
  for (uint32_t i = 0; i < burst; ++i) pcm[i] = (int16_t)(n[i * 2] * 28000);
  std::ofstream f(p, std::ios::binary);
  auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  f.write("RIFF", 4); u32(36 + frames * 2); f.write("WAVE", 4);
  f.write("fmt ", 4); u32(16); u16(1); u16(1); u32((uint32_t)rate); u32((uint32_t)rate * 2); u16(2); u16(16);
  f.write("data", 4); u32(frames * 2);
  f.write(reinterpret_cast<const char*>(pcm.data()), (std::streamsize)pcm.size() * 2);
}
} // namespace

TEST_CASE("audio filters: behind a wall the high frequencies are gone and the volume drops; a change never clicks (AUD-1)") {
  const int rate = 48000;
  const std::vector<float> noise = Noise((size_t)rate, 0.5f);
  auto run = [&](float occlusion) {
    audio::OcclusionFilter f(rate);
    f.SetOcclusion(occlusion);
    std::vector<float> dry(noise.size());
    // let the smoothing settle on the first half second, measure the second
    for (size_t at = 0; at < noise.size(); at += 1024) f.Process(&noise[at], &dry[at], nullptr, (uint32_t)std::min<size_t>(512, (noise.size() - at) / 2));
    return dry;
  };
  const std::vector<float> clear = run(0.f), walled = run(1.f);
  CHECK(Brightness(clear, noise.size() / 2) > 0.8 * Brightness(noise, noise.size() / 2)); // nothing cut: still bright noise
  CHECK(Brightness(walled, noise.size() / 2) < 0.1 * Brightness(clear, noise.size() / 2)); // a wall: a tenth of the highs or less
  CHECK(Rms(walled, noise.size() / 2, noise.size()) < Rms(clear, noise.size() / 2, noise.size()));

  // no click: a 440 Hz tone, the occlusion jumps from 0 to 1 in the middle; the largest step between two samples stays that of
  // the tone itself (0.5 * 2 pi * 440 / 48000 = 0.029), while a hard switch to another level would jump by far more
  std::vector<float> tone((size_t)rate * 2), out(tone.size());
  for (size_t i = 0; i < tone.size() / 2; ++i) tone[i * 2] = tone[i * 2 + 1] = 0.5f * std::sin(6.283185307f * 440.f * (float)i / (float)rate);
  audio::OcclusionFilter f(rate);
  f.SetOcclusion(0.f);
  const size_t half = tone.size() / 2;
  for (size_t at = 0; at < tone.size(); at += 512) {
    if (at == half) f.SetOcclusion(1.f);
    f.Process(&tone[at], &out[at], nullptr, (uint32_t)std::min<size_t>(256, (tone.size() - at) / 2));
  }
  CHECK(MaxStep(out, 2) < 0.06);
}

TEST_CASE("audio filters: a larger room rings longer, damping and wet shape it, no reverb without wet, changes never click (AUD-1)") {
  const int rate = 48000;
  auto tail = [&](float room, float wet) {
    audio::Reverb r(rate);
    r.Set(room, wet, 0.5f);
    const size_t lead = (size_t)rate * 2; // a second of silence first: the room setting settles (it is smoothed) before the click
    std::vector<float> in((size_t)rate * 2 * 8, 0.f), out(in.size());
    const std::vector<float> burst = Noise(480, 0.9f);
    for (size_t i = 0; i < 480; ++i) { in[lead + i * 2] = burst[i * 2]; in[lead + i * 2 + 1] = burst[i * 2 + 1]; } // a 10 ms noise burst
    for (size_t at = 0; at < in.size(); at += 1024) r.Process(&in[at], &out[at], (uint32_t)std::min<size_t>(512, (in.size() - at) / 2));
    return std::vector<float>(out.begin() + (std::ptrdiff_t)lead, out.end());
  };
  const std::vector<float> small = tail(0.1f, 0.5f), large = tail(0.9f, 0.5f), dry = tail(0.9f, 0.f);
  const double tSmall = TailSeconds(small, rate), tLarge = TailSeconds(large, rate);
  std::printf("  reverb time RT60: small room %.2f s, large room %.2f s\n", tSmall, tLarge);
  CHECK(tSmall > 0.2 && tSmall < 1.5);
  CHECK(tLarge > 2.5 * tSmall); // the big room rings far longer
  CHECK(Rms(dry, 0, dry.size()) < 1e-6); // wet 0 = nothing
  CHECK(audio::Reverb::Rt60(0.9f) > 2.5f * audio::Reverb::Rt60(0.1f));
  // no click when the room changes under a running sound: a quiet tone through the reverb while the size jumps
  audio::Reverb r(rate);
  r.Set(0.1f, 0.5f, 0.5f);
  std::vector<float> tone((size_t)rate * 2 * 2), out(tone.size());
  for (size_t i = 0; i < tone.size() / 2; ++i) tone[i * 2] = tone[i * 2 + 1] = 0.3f * std::sin(6.283185307f * 330.f * (float)i / (float)rate);
  for (size_t at = 0; at < tone.size(); at += 512) {
    if (at == tone.size() / 2) r.Set(0.95f, 0.5f, 0.5f);
    r.Process(&tone[at], &out[at], 256);
  }
  CHECK(MaxStep(out, (size_t)rate / 2) < 0.1);
}

TEST_CASE("audio system: occlusion and reverb change the mixed sound; sends and filters leave 2D sounds alone (AUD-1)") {
  const fs::path d = fs::temp_directory_path() / "bdg_audio_aud1";
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  WriteNoiseWav(d / "Noise.wav", 48000, 4.0, 0.5f);
  WriteClickWav(d / "Click.wav", 48000, 4.0);
  AudioSystem& a = AudioSystem::Instance();
  CHECK(a.Init(48000, false));
  a.SetSearchFolders({S(d)});
  a.SetListener({0, 0, 0}, {0, 0, -1}, {0, 1, 0});
  a.SetReverb(0.f, 0.f, 0.5f);
  AudioPlay p;
  p.clip = "Noise.wav";
  p.spatial = true;
  p.position = {0, 0, -2};
  p.loop = true;
  const uint32_t id = a.Play(p);
  CHECK(id != 0);
  std::vector<float> clear, walled;
  a.Render(0.5, clear); // settle
  a.Render(0.5, clear);
  a.SetOcclusion(id, 1.f);
  a.Render(0.7, walled); // the smoothing takes ~60 ms; measure after it
  a.Render(0.5, walled);
  CHECK(Brightness(walled) < 0.1 * Brightness(clear));
  CHECK(Rms(walled, 0, walled.size()) < Rms(clear, 0, clear.size()));
  CHECK(MaxStep(walled, 0) < 0.8); // the mixed signal stays a smooth fade, no spike at the change
  a.Stop(id);

  // the tail: a click in a small and in a large room
  auto tailIn = [&](float room) {
    AudioPlay c;
    c.clip = "Click.wav";
    c.spatial = true;
    c.position = {0, 0, -1};
    a.SetReverb(room, 0.6f, 0.5f);
    a.Render(1.0, clear); // the room settles (its setting is smoothed) before the click
    const uint32_t cid = a.Play(c);
    CHECK(cid != 0);
    std::vector<float> x;
    a.Render(6.0, x);
    a.StopAll();
    x.erase(x.begin(), x.begin() + 48000 / 10 * 2); // without the dry burst itself (the first 100 ms): the tail is what is measured
    return TailSeconds(x, 48000);
  };
  const double small = tailIn(0.1f), large = tailIn(0.9f);
  std::printf("  mixed click, RT60: small room %.2f s, large room %.2f s\n", small, large);
  CHECK(large > 2.0 * small);

  // the reverb follows the mixer group: Effects at 0 leaves no tail, at 0.5 half of it (the dry sound is measured separately)
  {
    auto tailEnergy = [&](float groupVolume) {
      a.SetGroupVolume("Effects", 1.f);
      a.SetReverb(0.9f, 0.6f, 0.5f);
      a.Render(1.0, clear);
      AudioPlay c;
      c.clip = "Click.wav";
      c.spatial = true;
      c.position = {0, 0, -1};
      c.volume = 1.f;
      const uint32_t cid = a.Play(c);
      std::vector<float> x;
      a.SetGroupVolume("Effects", groupVolume);
      a.Render(5.0, x);
      a.StopAll();
      double e = 0;
      for (size_t i = (size_t)48000 / 5 * 2; i < x.size(); ++i) e += (double)x[i] * x[i]; // after the dry click: the tail
      (void)cid;
      return e;
    };
    const double full = tailEnergy(1.f), half = tailEnergy(0.5f), none = tailEnergy(0.f);
    std::printf("  reverb tail energy by Effects volume: 1 -> %.4g, 0.5 -> %.4g, 0 -> %.4g\n", full, half, none);
    CHECK(none < full * 1e-6);                                // the player turned Effects off: no reverb left
    CHECK(half > full * 0.15 && half < full * 0.35);          // half the volume: half the send, and half the dry path before it = a quarter of the energy
    a.SetGroupVolume("Effects", 1.f);
  }
  // a 2D sound (music, UI) has no filter and no send: the reverb leaves it untouched
  AudioPlay flat;
  flat.clip = "Noise.wav";
  flat.loop = true;
  a.SetReverb(0.9f, 1.f, 0.5f);
  const uint32_t fid = a.Play(flat);
  std::vector<float> f1, f2;
  a.Render(0.5, f1);
  a.SetReverb(0.f, 0.f, 0.5f);
  a.Render(0.5, f1);
  a.Render(0.5, f2);
  CHECK(std::fabs(Rms(f1, 0, f1.size()) - Rms(f2, 0, f2.size())) < 0.02);
  a.Stop(fid);
  a.Shutdown();
}

TEST_CASE("audio runner: physics rays muffle a sound behind a wall, the room around the listener sets the reverb, a zone overrides it (AUD-1)") {
  const fs::path d = fs::temp_directory_path() / "bdg_audio_aud1_runner";
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  WriteNoiseWav(d / "Noise.wav", 48000, 2.0, 0.5f);
  const std::string clip = S(d / "Noise.wav");
  auto box = [&](Scene& s, const char* id, Vec3 pos, Vec3 size) {
    s.Create(id, id);
    auto* t = static_cast<Transform*>(s.AddComponent(id, Transform::StaticType()));
    t->position = pos;
    s.AddComponent(id, Rigidbody::StaticType(), R"({"type":"Static"})");
    s.AddComponent(id, Collider::StaticType(), std::string(R"({"shape":"Box","size":[)") + std::to_string(size.x) + "," + std::to_string(size.y) + "," + std::to_string(size.z) + "]}");
  };
  auto world = [&](Scene& s, float roomHalf) { // a closed room around the listener; sound source at +x inside it
    s.Create("ear", "Ear");
    s.AddComponent("ear", Transform::StaticType());
    s.AddComponent("ear", AudioListener::StaticType());
    s.Create("src", "Src");
    static_cast<Transform*>(s.AddComponent("src", Transform::StaticType()))->position = {roomHalf * 0.6f, 0, 0};
    s.AddComponent("src", AudioSource::StaticType(), std::string(R"({"clip":")") + clip + R"(","loop":true,"spatial":true})");
    const float w = roomHalf * 2;
    box(s, "floor", {0, -roomHalf, 0}, {w, 0.5f, w});
    box(s, "ceil", {0, roomHalf, 0}, {w, 0.5f, w});
    box(s, "left", {-roomHalf, 0, 0}, {0.5f, w, w});
    box(s, "right", {roomHalf, 0, 0}, {0.5f, w, w});
    box(s, "front", {0, 0, -roomHalf}, {w, w, 0.5f});
    box(s, "back", {0, 0, roomHalf}, {w, w, 0.5f});
  };
  auto settle = [&](Scene& s, AudioRunner& r, PhysicsWorld& w) {
    w.Step(s, 1.f / 60.f);
    for (int i = 0; i < 20; ++i) r.Frame(s, 0.1); // 2 s of game time: every source measured, the room estimated
  };
  AudioSystem& a = AudioSystem::Instance();
  a.Shutdown();
  _putenv_s("BDG_AUDIO_NULL", "1");
  float smallWet = 0, smallSize = 0;
  {
    Scene s;
    world(s, 3.f); // a 6 m room
    PhysicsWorld w;
    w.Begin(s, {}, nullptr);
    AudioRunner r;
    r.Begin(s);
    settle(s, r, w);
    CHECK(r.CurrentRoom().hits == r.CurrentRoom().rays && r.CurrentRoom().rays == 16); // every ray hits a wall
    CHECK(r.CurrentRoom().wet > 0.25f && !r.CurrentRoom().zone);
    CHECK(r.OcclusionOf("src") == 0.f); // nothing between the listener and the source
    smallWet = r.CurrentRoom().wet;
    smallSize = r.CurrentRoom().roomSize;
    r.End();
    w.End();
  }
  {
    Scene s;
    world(s, 18.f); // a 36 m hall
    PhysicsWorld w;
    w.Begin(s, {}, nullptr);
    AudioRunner r;
    r.Begin(s);
    settle(s, r, w);
    CHECK(r.CurrentRoom().roomSize > smallSize + 0.3f); // a bigger room rings longer
    CHECK(r.CurrentRoom().wet > 0.2f);
    r.End();
    w.End();
  }
  {
    Scene s;
    world(s, 18.f);
    box(s, "wall", {2.f, 0, 0}, {0.5f, 6.f, 6.f}); // between the listener and the source (at x = 10.8)
    PhysicsWorld w;
    w.Begin(s, {}, nullptr);
    AudioRunner r;
    r.Begin(s);
    settle(s, r, w);
    CHECK(r.OcclusionOf("src") > 0.9f); // behind the wall: all five rays blocked
    r.End();
    w.End();
  }
  {
    Scene s;
    world(s, 3.f);
    s.Create("zone", "Zone");
    s.AddComponent("zone", Transform::StaticType());
    s.AddComponent("zone", AudioZone::StaticType(), R"({"size":[20,20,20],"roomSize":0.95,"wet":0.5,"damping":0.2})");
    PhysicsWorld w;
    w.Begin(s, {}, nullptr);
    AudioRunner r;
    r.Begin(s);
    settle(s, r, w);
    CHECK(r.CurrentRoom().zone && std::fabs(r.CurrentRoom().roomSize - 0.95f) < 1e-4f && std::fabs(r.CurrentRoom().wet - 0.5f) < 1e-4f);
    float room = 0, wet = 0, damp = 0;
    AudioSystem::Instance().ReverbSettings(room, wet, damp);
    CHECK(std::fabs(room - 0.95f) < 1e-4f && std::fabs(damp - 0.2f) < 1e-4f);
    r.End();
    w.End();
  }
  CHECK(smallWet > 0.25f);
  a.Shutdown();
}
