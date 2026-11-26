#pragma once

#include "rtx/utility/shader_types.h"

#define NUMOS_RAYS_FRAME      0
#define NUMOS_RAYS_SKY        1
#define NUMOS_RAYS_CONTROLS   2
#define NUMOS_RAYS_DEPTH      3
#define NUMOS_RAYS_SUN_LUT    4
#define NUMOS_RAYS_SHADOW     5
#define NUMOS_RAYS_SAMPLER    6
#define NUMOS_RAYS_PREVIOUS   7
#define NUMOS_RAYS_OUTPUT     8
#define NUMOS_RAYS_BLUE_NOISE 9

struct NumosRayArgs {
  uint divisor;
  uint steps;
  uint frame;
  uint debugView;
  float rangeKm;
  float historyWeight;
  float strength;
  uint nearHaze;
  uint historyValid;
  uint active;
  uint width;
  uint height;
};

// Keep at least a quarter of each sky channel (two stops) while preserving the spectrum of the removed light.
inline float numosRayRemovalFactor(vec3 sky, vec3 requested) {
  const vec3 budget = sky * 0.75f;
  float factor = 1.f;
  if (requested.x > budget.x) factor = budget.x / requested.x;
  if (requested.y * factor > budget.y) factor = budget.y / requested.y;
  if (requested.z * factor > budget.z) factor = budget.z / requested.z;
  return factor;
}

// Sine of the planet limb as seen from the eye. Keep metre-scale heights precise at planet scale.
inline float numosRayHorizonMu(float radiusKm, float altitudeKm) {
  const float h = altitudeKm > 0.f ? altitudeKm : 0.f;
  return -sqrt(h * (2.f * radiusKm + h)) / (radiusKm + h);
}
