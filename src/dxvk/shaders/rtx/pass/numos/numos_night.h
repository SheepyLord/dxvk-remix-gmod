// SPDX-License-Identifier: MIT
#pragma once

#include "rtx/pass/atmosphere/night_sky_visibility.h"
#include "rtx/utility/shader_types.h"

static const uint kNumosNightStars = 1u;
static const uint kNumosNightConstellations = 2u;
static const uint kNumosNightGalaxy = 4u;
static const uint kNumosNightNebula = 8u;
static const uint kNumosNightImage = 16u;
static const uint kNumosFiniteGround = 32u;
static const uint kNumosNoHorizon = 128u;

// Solid-angle means in fractions of the reference sun's illuminance per steradian:
// Gaia 1.1319039114e-9 / the default NightSky HD band 4.0827687348e-4.
static const float kNumosNightImageScale = 2.772392915e-6f;
// The NIGHT2 PoC bracket matched Standard's look between +5 and +7 stops.
// Apply the selected +6 stops to the authored image and its meteors in both star modes.
static const float kNumosNightLookGain = 64.f;

struct NumosNightArgs {
  vec4 weight;       // stars, constellations, galaxy, nebula
  vec4 saturation;
  float ceiling;
  float brightness;
  float shootingChance;
  float shootingBrightness;
  float moonGlow;
  float coronaBrightness;
  float eclipseCoverage;
  uint flags;
  float starFade;
  float deepFade;
  float moonFade;
  float eclipseStarFade;
  vec3 fullSun;          // Uneclipsed Sun in NUMOS's current pre-exposure, including at zero daylight.
  float totalityStarGain;
  vec3 groundAlbedo;     // The plain below the horizon (rtx.atmosphere.numos.groundColor), linear, 0 to 1.
  float groundPadding;
};

// The plain's albedo per channel, from rtx.atmosphere.numos.groundColor: each channel held to 0 to 1, as the
// library holds its own grey groundAlbedo, which still sets the light the ground returns to the air and cloud bases.
inline vec3 numosGroundAlbedo(vec3 color) {
  return vec3(color.x < 0.f ? 0.f : (color.x > 1.f ? 1.f : color.x),
              color.y < 0.f ? 0.f : (color.y > 1.f ? 1.f : color.y),
              color.z < 0.f ? 0.f : (color.z > 1.f ? 1.f : color.z));
}

inline float numosNightFade(float start, float full, float depth) {
  const float f = (depth - start) / (full - start);
  const float t = f <= 0.f ? 0.f : (f >= 1.f ? 1.f : f);
  return t * t * (3.f - 2.f * t);
}

inline vec2 numosNightTwilight(float sunY, float daylight) {
  const float totality = 1.f - numosNightFade(.001f, kNightSkyEclipseFadeStart, daylight);
  const float early = numosNightFade(kNightSkyStarFadeStart, .15f, -sunY);
  const float deep = numosNightFade(.14f, .30f, -sunY);
  return vec2(early > totality ? early : totality, deep > totality ? deep : totality);
}

// NUMOS uses 3% of daylight for its ordinary celestial-source gate. Its CPU gate
// only knows elevation; an eclipsed Sun can cross the same threshold overhead.
inline float numosEclipseStarFade(float daylight) {
  return 1.f - numosNightFade(.001f, .03f, daylight);
}

inline vec3 numosImageAndMeteor(vec3 image, vec3 meteor, float fade, float starGain) {
  return (image + meteor) * (kNumosNightImageScale * kNumosNightLookGain * fade * starGain);
}

// NUMOS includes half of 80 S10 in the hemispherical light scattered by the air.
// Its celestial assets, night gate, reference illuminance and star gain apply as in the pin.
inline float numosMissingStarInScatter(uint nightFlags, float starGain) {
  return (nightFlags & 11u) == 9u ? (40.f * 6.61e-12f) * starGain : 0.f;
}
