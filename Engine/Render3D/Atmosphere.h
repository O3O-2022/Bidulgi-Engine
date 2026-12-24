#pragma once
// GFX-1: the sky, the sun and the moon from one number, the hour of the day. Pure functions (no GL), so the scene view, the
// editor tests and the unit tests all see the same values. Every output changes smoothly with the hour (no jumps: a day
// cycled at any speed does not flicker); the only discontinuity is the light's direction, which flips from the sun to the
// moon at a moment when both give no light.
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace bdg {

struct AtmosphereSky {
  glm::vec3 toLight{0, 1, 0};   // the direction towards the sun (day) or the moon (night)
  glm::vec3 lightColor{1, 1, 1}; // linear, brightest channel 1
  float lightScale = 1.f;       // times the sun's own intensity (1 at noon); the moon: a fixed small share, see moonIntensity
  bool moon = false;
  float sunElevation = 0.f;     // sine of the sun's height above the horizon (negative at night)
  glm::vec3 zenith, horizon, ground; // linear sky colours
};

inline float SmoothStep(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

// hours: 0..24 (any value is wrapped). 6 = sunrise, 12 = noon, 18 = sunset.
inline AtmosphereSky EvaluateAtmosphere(float hours) {
  constexpr float kPi = 3.14159265f;
  const float h = std::fmod(std::fmod(hours, 24.f) + 24.f, 24.f);
  const float a = (h - 6.f) / 12.f * kPi; // 0 at sunrise, pi/2 at noon, pi at sunset
  const glm::vec3 sun = glm::normalize(glm::vec3(std::cos(a), 0.92f * std::sin(a), 0.38f * std::sin(a)));
  const float s = sun.y;                   // sin of the sun's elevation
  AtmosphereSky out;
  out.sunElevation = s;

  // Sunlight through the air: the longer the path (the lower the sun), the more blue is scattered out of it.
  const float deg = std::asin(std::clamp(s, -1.f, 1.f)) * 180.f / kPi;
  const float airmass = 1.f / (std::max(s, 0.f) + 0.15f * std::pow(std::max(deg, 0.f) + 3.885f, -1.253f));
  const glm::vec3 T = glm::exp(-glm::vec3(0.05f, 0.10f, 0.20f) * airmass);
  const float Tmax = std::max({T.x, T.y, T.z, 1e-6f});
  const float sunFade = SmoothStep(-0.02f, 0.12f, s);
  const float moonFade = SmoothStep(0.10f, 0.30f, -s);
  if (s >= -0.02f) { // the sun (still on the horizon's other side by a hair: its fade is 0 there)
    out.toLight = sun;
    out.lightColor = T / Tmax;
    out.lightScale = Tmax / 0.951f * sunFade;
    out.moon = false;
  } else {            // the moon, opposite the sun
    out.toLight = -sun;
    out.lightColor = glm::vec3(0.55f, 0.65f, 1.f);
    out.lightScale = moonFade; // scaled by kMoonIntensity by the caller
    out.moon = true;
  }

  // The sky's colours: night, twilight (orange horizon), day.
  const glm::vec3 nightZ(0.012f, 0.02f, 0.05f), nightH(0.03f, 0.04f, 0.08f); // enough to read a moonlit scene
  const glm::vec3 duskZ(0.07f, 0.11f, 0.28f), duskH(0.95f, 0.42f, 0.16f);
  const glm::vec3 dayZ(0.16f, 0.32f, 0.62f), dayH(0.62f, 0.70f, 0.80f);
  const float toDusk = SmoothStep(-0.25f, -0.02f, s), toDay = SmoothStep(0.0f, 0.35f, s);
  out.zenith = glm::mix(glm::mix(nightZ, duskZ, toDusk), dayZ, toDay);
  out.horizon = glm::mix(glm::mix(nightH, duskH, toDusk), dayH, toDay);
  out.ground = glm::vec3(0.2f, 0.18f, 0.16f) * (0.12f + 0.88f * SmoothStep(-0.1f, 0.35f, s));
  return out;
}

constexpr float kMoonIntensity = 0.35f; // the moon's light on the ground, in the units of the sun's intensity
}
