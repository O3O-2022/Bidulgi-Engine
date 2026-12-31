#include "Audio/AudioDsp.h"
#include <algorithm>
#include <cmath>

namespace bdg::audio {
namespace {
constexpr float kPi = 3.14159265358979f;
// one-pole smoothing: the share of the way to the target covered per sample, for a time constant in seconds
float Smoothing(float seconds, int rate) { return 1.f - std::exp(-1.f / (seconds * (float)rate)); }
}

float OcclusionCutoff(float occlusion) {
  occlusion = std::clamp(occlusion, 0.f, 1.f);
  return 22000.f * std::pow(700.f / 22000.f, occlusion); // 22 kHz (nothing cut) down to 700 Hz, even steps in octaves
}
float OcclusionGain(float occlusion) { return 1.f - 0.45f * std::clamp(occlusion, 0.f, 1.f); }

OcclusionFilter::OcclusionFilter(int sampleRate) : rate_(std::max(sampleRate, 8000)) { Coefficients(cutoff_); }

void OcclusionFilter::SetOcclusion(float occlusion) {
  targetCutoff_.store(OcclusionCutoff(occlusion), std::memory_order_relaxed);
  targetGain_.store(OcclusionGain(occlusion), std::memory_order_relaxed);
}
void OcclusionFilter::SetSendGain(float send) { targetSend_.store(std::clamp(send, 0.f, 4.f), std::memory_order_relaxed); }

void OcclusionFilter::Coefficients(float cutoff) {
  const float fc = std::clamp(cutoff, 20.f, (float)rate_ * 0.45f);
  const float w = 2.f * kPi * fc / (float)rate_, cw = std::cos(w), alpha = std::sin(w) / (2.f * 0.70710678f);
  const float a0 = 1.f + alpha;
  b0_ = (1.f - cw) * 0.5f / a0;
  b1_ = (1.f - cw) / a0;
  b2_ = b0_;
  a1_ = -2.f * cw / a0;
  a2_ = (1.f - alpha) / a0;
}

void OcclusionFilter::Process(const float* in, float* dry, float* wet, uint32_t frames) {
  const float k = Smoothing(0.06f, rate_); // ~60 ms to follow a change
  const float tc = targetCutoff_.load(std::memory_order_relaxed), tg = targetGain_.load(std::memory_order_relaxed), ts = targetSend_.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < frames; ++i) {
    cutoff_ += (tc - cutoff_) * k * 1.f; // smoothed in the log domain would be nicer; the steps per sample are tiny either way
    gain_ += (tg - gain_) * k;
    send_ += (ts - send_) * k;
    if ((i & 31u) == 0) Coefficients(cutoff_); // the biquad's coefficients follow every 32 samples; its state carries on: no click
    for (int c = 0; c < 2; ++c) {
      const float x = in[i * 2 + c];
      const float y = b0_ * x + z1_[c];
      z1_[c] = b1_ * x - a1_ * y + z2_[c];
      z2_[c] = b2_ * x - a2_ * y;
      const float v = y * gain_;
      dry[i * 2 + c] = v;
      if (wet) wet[i * 2 + c] = v * send_;
    }
  }
}

namespace {
constexpr int kCombTunings[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617}; // samples at 44.1 kHz (Freeverb)
constexpr int kAllpassTunings[4] = {556, 441, 341, 225};
constexpr int kStereoSpread = 23;
float Feedback(float room) { return 0.72f + 0.255f * std::clamp(room, 0.f, 1.f); } // 0.72 (a small room) .. 0.975 (a hall)
}

Reverb::Reverb(int sampleRate) : rate_(std::max(sampleRate, 8000)) {
  const float scale = (float)rate_ / 44100.f;
  for (int side = 0; side < 2; ++side) {
    for (int i = 0; i < 8; ++i) combs_[(size_t)side][(size_t)i].buf.assign((size_t)std::max(1.f, (kCombTunings[i] + side * kStereoSpread) * scale), 0.f);
    for (int i = 0; i < 4; ++i) allpass_[(size_t)side][(size_t)i].buf.assign((size_t)std::max(1.f, (kAllpassTunings[i] + side * kStereoSpread) * scale), 0.f);
  }
}

void Reverb::Set(float roomSize, float wet, float damping) {
  targetRoom_.store(std::clamp(roomSize, 0.f, 1.f), std::memory_order_relaxed);
  targetWet_.store(std::clamp(wet, 0.f, 1.f), std::memory_order_relaxed);
  targetDamp_.store(std::clamp(damping, 0.f, 1.f), std::memory_order_relaxed);
}

float Reverb::Rt60(float roomSize) {
  const float fb = Feedback(roomSize), delay = 0.0295f; // a comb of ~1300 samples at 44.1 kHz
  return 3.f * delay / -std::log10(fb);
}

void Reverb::Process(const float* in, float* out, uint32_t frames) {
  const float k = Smoothing(0.08f, rate_);
  const float tr = targetRoom_.load(std::memory_order_relaxed), tw = targetWet_.load(std::memory_order_relaxed), td = targetDamp_.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < frames; ++i) {
    room_ += (tr - room_) * k;
    wet_ += (tw - wet_) * k;
    damp_ += (td - damp_) * k;
    const float fb = Feedback(room_), d1 = damp_ * 0.4f, d2 = 1.f - d1;
    const float input = (in[i * 2] + in[i * 2 + 1]) * 0.015f; // Freeverb's fixed input gain
    for (int side = 0; side < 2; ++side) {
      float sum = 0;
      for (Comb& c : combs_[(size_t)side]) {
        const float v = c.buf[c.pos];
        c.store = v * d2 + c.store * d1;
        c.buf[c.pos] = input + c.store * fb;
        if (++c.pos >= c.buf.size()) c.pos = 0;
        sum += v;
      }
      for (Allpass& a : allpass_[(size_t)side]) {
        const float v = a.buf[a.pos], o = -sum + v;
        a.buf[a.pos] = sum + v * 0.5f;
        if (++a.pos >= a.buf.size()) a.pos = 0;
        sum = o;
      }
      out[i * 2 + side] = sum * wet_ * 3.f;
    }
  }
}
} // namespace bdg::audio
