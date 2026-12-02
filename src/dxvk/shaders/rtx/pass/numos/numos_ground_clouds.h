// SPDX-License-Identifier: MIT
#pragma once

// Plain floats and bools, the same in Slang and C++: test_numos_ground_clouds.cpp compiles it alone.
//
// How much of the reflection cloud dome (Fast Cloud Reflections) a reflected or transmitted ray that
// leaves below the planet's limb lays over the Enhanced ground. The dome is baked from the camera and
// has no depth: in a downward direction it holds whatever the library's march met there. Clouds can lie
// between the ray's origin and the ground only where a layer's base is below the origin and its top
// above the ground. Elsewhere what the dome holds lies past the ground. An eye under the cloud frame's
// planet surface (a measured ground level on the roof over the player) sees the far side's deck through
// the planet there, which window glass showed as dark blotches. The camera's composite clips its own
// screen clouds at the ground in the same way.
//
// Heights are kilometres in the cloud frame (AtmosphereArgs::cameraWorldPosYUpKm, cloudAltitude).
static const float kNumosGroundCloudFadeKm = .05f;

// 0 to 1 across 50 m around zero, so flying through a base or a top does not switch clouds at once.
inline float numosGroundCloudFade(float km) {
  const float share = .5f + km / kNumosGroundCloudFadeKm;
  return share < 0.f ? 0.f : (share > 1.f ? 1.f : share);
}

// One layer from `baseKm` to `topKm`, between an origin and the ground below it.
inline float numosLayerOverGround(float originKm, float groundKm, float baseKm, float topKm) {
  return numosGroundCloudFade(originKm - baseKm) * numosGroundCloudFade(topKm - groundKm);
}

// The dome's share over the ground. `originHeightKm` is the origin's height above the sky's ground
// (NumosGroundHit::originHeightKm): at 0 the ground lies at the origin and nothing is in front of it.
inline float numosGroundCloudShare(float originKm, float originHeightKm, float layer1BaseKm, float layer1TopKm,
                                   bool layer2, float layer2BaseKm, float layer2TopKm) {
  if (!(originHeightKm > 0.f)) return 0.f;
  const float groundKm = originKm - originHeightKm;
  const float first = numosLayerOverGround(originKm, groundKm, layer1BaseKm, layer1TopKm);
  const float second = layer2 ? numosLayerOverGround(originKm, groundKm, layer2BaseKm, layer2TopKm) : 0.f;
  return first > second ? first : second;
}

// The ground's transmittance under that share of a premultiplied dome texel whose own transmittance is
// `domeTransmittance`. The dome's radiance is added scaled by the share.
inline float numosGroundCloudTransmittance(float share, float domeTransmittance) {
  return 1.f - share * (1.f - domeTransmittance);
}
