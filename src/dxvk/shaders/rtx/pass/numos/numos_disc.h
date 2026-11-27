// SPDX-License-Identifier: MIT
#pragma once

#include "rtx/utility/shader_types.h"

// R17's Standard disc stays white on screen at 48 times the brightest daylight channel.
// Keep the unit-area limb law for large discs. 4*pi*sin^2(r/2) also works for subpixel moons.
static const float kNumosDiscPeak = 48.f;
inline float numosDiscSolidAngle(float radius) {
  const float s = sin(.5f * radius);
  return 12.566370614359172f * s * s;
}

inline float numosDiscRimWidth(float pixelAngle, float sinRadius) {
  const float twoPixels = 2.f * pixelAngle;
  return twoPixels > .02f * sinRadius ? twoPixels : .02f * sinRadius;
}

inline float numosDiscCoverage(float distanceInsideRim, float width) {
  const float coverage = .5f + distanceInsideRim / width;
  return coverage < 0.f ? 0.f : (coverage > 1.f ? 1.f : coverage);
}

// Centroid of the covered interval, in projected angular coordinates.
inline float numosMoonSampleOffset(float offset, float sinRadius, float width, float coverage) {
  if (coverage >= 1.f) return offset;
  const float sample = sinRadius - .5f * coverage * width;
  return sample > 0.f ? sample : 0.f;
}

inline float numosSunDiscCentre(float radius) {
  const float area = .8f * numosDiscSolidAngle(radius); // mean of the u=0.6 limb law
  return 1.f / (area > 1.f / kNumosDiscPeak ? area : 1.f / kNumosDiscPeak);
}

// A full moon of mean albedo uses at most 48 times its own illuminance before surface shading.
// Keep dim markings linear and roll bright relief, crescents and authored gains toward the limit.
// Multiplying RGB by one factor preserves their colour and the slope is continuous at the knee.
inline float numosMoonDiscGain(float peak, float illuminance) {
  const float knee = .5f * kNumosDiscPeak * illuminance;
  if (peak <= knee || peak <= 0.f) return 1.f;
  const float ratio = knee / peak;
  return ratio * (2.f - ratio);
}
