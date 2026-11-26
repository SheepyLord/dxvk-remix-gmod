#pragma once

#include "rtx/pass/numos/numos_ray_args.h"
#ifdef __cplusplus
#include <cmath>
#endif

struct NumosRainbowArgs {
  float strength;
  float distanceMeters;
  float depthMeters;
  float padding;
};

struct NumosSkyEffectsArgs {
  NumosRayArgs rays;
  NumosRainbowArgs rainbow;
};

// Stationary deviation in a spherical water drop, with a visible-light Cauchy approximation for water.
#ifdef __cplusplus
inline
#endif
float numosBowRadiusDegrees(float wavelengthMicrons, int order) {
  const float pi = 3.141592653589793f;
  const float n = 1.3242f + .00324f / (wavelengthMicrons * wavelengthMicrons);
  const float m = float(order + 1);
  const float incidence = acos(sqrt((n*n - 1.f) / (m*m - 1.f)));
  const float refraction = asin(sin(incidence) / n);
  const float deviation = float(order) * pi + 2.f * (incidence - m * refraction);
  return (order == 1 ? pi - deviation : deviation - pi) * (180.f / pi);
}
