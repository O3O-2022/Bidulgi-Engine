#pragma once
// Sound filters of the occlusion and reverb work (queue AUD-1), plain C++ with no audio library: the engine's audio system wraps
// them in miniaudio nodes, the tests feed them sample buffers directly. Every parameter is atomic (set from the game thread,
// read by the audio thread) and every change is smoothed per sample, so a change never clicks.
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace bdg::audio {

// Maps how much a sound is blocked (0 = clear, 1 = behind a wall) to the low-pass cutoff (Hz) and the volume factor.
float OcclusionCutoff(float occlusion);
float OcclusionGain(float occlusion);

// Stereo low-pass (biquad, Butterworth) with a smoothed cutoff and gain: the "behind a wall" sound.
class OcclusionFilter {
public:
  explicit OcclusionFilter(int sampleRate = 48000);
  void SetOcclusion(float occlusion); // 0..1, thread-safe
  void SetSendGain(float send);       // the share of the filtered sound sent to the reverb, thread-safe
  // in -> dry (filtered, with the gain) and wet (the same times the send gain); interleaved stereo, frames frames. wet may be null.
  void Process(const float* in, float* dry, float* wet, uint32_t frames);
  float Cutoff() const { return cutoff_; }

private:
  void Coefficients(float cutoff);
  int rate_;
  std::atomic<float> targetCutoff_{22000.f}, targetGain_{1.f}, targetSend_{0.f};
  float cutoff_ = 22000.f, gain_ = 1.f, send_ = 0.f;
  float b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
  float z1_[2] = {0, 0}, z2_[2] = {0, 0};
};

// Freeverb style room: eight parallel combs and four all-pass filters per side. The room size sets how long it rings,
// damping how fast the high frequencies die, wet the level of the reverb in the output (the input is the "send": the dry sound
// is mixed elsewhere).
class Reverb {
public:
  explicit Reverb(int sampleRate = 48000);
  void Set(float roomSize, float wet, float damping); // 0..1 each, thread-safe
  void Process(const float* in, float* out, uint32_t frames); // interleaved stereo, adds nothing: out = the wet signal
  static float Rt60(float roomSize);                 // nominal seconds to fall by 60 dB from the feedback alone (the damping makes the real tail shorter)

private:
  struct Comb { std::vector<float> buf; size_t pos = 0; float store = 0; };
  struct Allpass { std::vector<float> buf; size_t pos = 0; };
  int rate_;
  std::array<std::array<Comb, 8>, 2> combs_;
  std::array<std::array<Allpass, 4>, 2> allpass_;
  std::atomic<float> targetRoom_{0.5f}, targetWet_{0.f}, targetDamp_{0.5f};
  float room_ = 0.5f, wet_ = 0.f, damp_ = 0.5f;
};

} // namespace bdg::audio
