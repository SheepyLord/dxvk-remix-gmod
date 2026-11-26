#include "rtx/pass/numos/numos_ray_args.h"
#include "rtx/pass/raytrace_args.h"
#include "rtx/concept/camera/camera.slangh"
#include "numos/lib/aerial_perspective.slangh"

layout(binding = NUMOS_RAYS_FRAME) ConstantBuffer<RaytraceArgs> frame;
layout(binding = NUMOS_RAYS_SKY) ConstantBuffer<enhanced_AtmosphereArgs> sky;
layout(binding = NUMOS_RAYS_CONTROLS) ConstantBuffer<NumosRayArgs> controls;
layout(binding = NUMOS_RAYS_DEPTH) Texture2D<float> linearZ;
layout(binding = NUMOS_RAYS_SUN_LUT) Texture2D<float4> sunLut;
layout(binding = NUMOS_RAYS_SHADOW) Texture3D<float2> shadowMap;
layout(binding = NUMOS_RAYS_SAMPLER) SamplerState clampSampler;
layout(binding = NUMOS_RAYS_PREVIOUS) Texture2D<float4> previous;
layout(rgba16f, binding = NUMOS_RAYS_OUTPUT) RWTexture2D<float4> result;
layout(binding = NUMOS_RAYS_BLUE_NOISE) Texture2DArray<float> blueNoise;

bool hasSky(uint2 first, uint2 last) {
  if (linearZ.Load(int3((first + last - 1u) / 2u, 0)) == frame.primaryDirectMissLinearViewZ) return true;
  for (uint y = first.y; y < last.y; ++y)
    for (uint x = first.x; x < last.x; ++x)
      if (linearZ.Load(int3(x, y, 0)) == frame.primaryDirectMissLinearViewZ) return true;
  return false;
}

float endOfSpan(float3 dir) {
  // Clip in air kilometres, then in cloud kilometres. The two world scales are independently editable.
  float lo, hi;
  float3 airCenter = enhanced_getAirPlanetCenter(sky);
  if (!enhanced_intersectSphere(0.xxx, dir, airCenter, sky.planetRadius + sky.atmosphereThickness, lo, hi)) return 0.f;
  float end = numosAirKmToWorld(min(hi, controls.rangeKm), sky);
  if (dir.y < 0.f && enhanced_intersectSphere(0.xxx, dir, airCenter, sky.planetRadius, lo, hi) && lo >= 0.f)
    end = min(end, numosAirKmToWorld(lo, sky));
  float top = sky.cloudShadowLive && sky.cloudEnabled > .5f && sky.cloudCoverageMean >= .01f
    ? sky.cloudAltitude + sky.cloudThickness : 0.f;
  if (sky.cloudCirrusShadowLive) top = max(top, sky.cloudCirrusAltitude);
  if (!enhanced_intersectSphere(0.xxx, dir, enhanced_getCloudPlanetCenter(sky), sky.planetRadius + top, lo, hi)) return 0.f;
  return min(end, numosKmToWorld(max(hi, 0.f), sky));
}

// A tent with a small quadratic shoulder. At rest this still filters some of the neighbouring
// histories; at fractional reprojections it reconstructs around the true previous pixel centre.
float3 rayHistoryWeights(float f) {
  float2 sides = float2(.5f - f, .5f + f);
  sides = lerp(max(float2(-f, f), 0.xx), .5f * sides * sides, .5f);
  return float3(sides.x, 1.f - sides.x - sides.y, sides.y);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= uint2(controls.width, controls.height))) return;
  uint2 first = id.xy * controls.divisor;
  uint2 last = min(first + controls.divisor, frame.camera.resolution);
  if (!hasSky(first, last)) {
    result[id.xy] = float4(0, 0, 0, -1);
    return;
  }
  float2 uv = (float2(first + last) * 0.5f) / float2(frame.camera.resolution);
  CameraDirections ray = cameraScreenUVToDirection(frame.camera, uv, true);
  bool zUp = sky.isZUp != 0u, flip = sky.flipUpAxis != 0u;
  float3 dir = normalize(enhanced_worldToAtmosphereYUp(ray.worldDirection, zUp, flip));
  if (dir.y <= numosRayHorizonMu(sky.planetRadius, sky.cameraAltitudeKm)) {
    result[id.xy] = float4(0, 0, 0, -1);
    return;
  }
  float start = controls.nearHaze ? max(sky.apStartDistance, sky.apFroxelRange / max(abs(ray.viewDirection.z), 1e-5f)) : 0.f;
  float end = endOfSpan(dir);
  if (end <= start) {
    result[id.xy] = 0.xxxx;
    return;
  }
  float3 viewT = controls.nearHaze ? enhanced_apNearTransmittance(dir, start, sky) : 1.xxx;
  float3 sunDir = normalize(sky.sunDirection);
  enhanced_ApPhase phase = enhanced_apPhase(dot(dir, sunDir), sky);
  float fogReference = enhanced_apCloudShadowMean(sky);
  float3 clear = 0.xxx, loss = 0.xxx;
  float shadedLength = 0.f, moment = 0.f, mass = 0.f;
  float a = start;
  for (uint i = 0u; i < controls.steps; ++i) {
    float q = float(i + 1u) / float(controls.steps);
    float b = lerp(start, end, q*q);
    // Use the renderer's 128x128x64 spatiotemporal blue noise at ray-grid resolution. Each
    // stratum gets its own sample, and advances through consecutive slices across frames.
    uint2 noisePixel = (id.xy + i * uint2(37, 73)) & 127u;
    float noise = blueNoise.Load(int4(noisePixel, (controls.frame + 17u * i) & 63u, 0));
    float jitter = (noise * 255.f + .5f) / 256.f;
    float distance = lerp(a, b, jitter);
    float3 world = sky.cameraPosition + ray.worldDirection * distance;
    enhanced_ApMediumSample m = enhanced_apSampleMedium(world, sky);
    float3 sun = enhanced_evalSunShadowingClampedToSurface(numosAirToSkyFrame(m.hazePosition, sky),
                                                           sunDir, sunLut, clampSampler, sky);
    // The library lookup includes its wind-aligned cascades and the cirrus optical depth.
    float visibility = enhanced_sampleCloudGroundShadowFromMap(world, sunDir, sky, zUp, shadowMap, clampSampler);
    float3 scattering = m.atmosphere.rayleighScattering * phase.rayleigh + m.atmosphere.mieScattering * phase.mie;
    float fog = controls.nearHaze ? m.fogScattering * phase.fog : 0.f;
    float3 extinction = m.atmosphere.extinction + (controls.nearHaze ? m.fogExtinction : 0.f);
    float ds = numosWorldToAirKm(b - a, sky);
    float3 tau = extinction * ds, t = exp(-tau);
    float3 weight = viewT * ds * select(tau > .001f, (1.f - t) / max(tau, 1e-7f), 1.f - .5f*tau);
    float3 lit = weight * sun;
    clear += lit * (scattering + fog);
    // Far fog already uses the mean deck shadow. Only remove the direct light it still carries.
    float3 missing = lit * (scattering * (1.f - visibility) + fog * max(fogReference - visibility, 0.f));
    loss += missing;
    float w = dot(missing, float3(.2126f, .7152f, .0722f));
    mass += w;
    moment += w * numosWorldToKm(distance, sky);
    shadedLength += (1.f - visibility) * (b - a);
    viewT *= t;
    a = b;
  }
  float anchorKm = mass > 1e-9f ? moment / mass : numosWorldToKm(.5f * (start + end), sky);
  float3 value = loss;
  if (controls.debugView == 2u) value = clear;
  if (controls.debugView == 3u) value = (shadedLength / (end - start)).xxx;
  if (controls.debugView == 4u) value = float3(log2(1.f + numosWorldToAirKm(start, sky)),
    log2(1.f + numosWorldToAirKm(end, sky)), 0.f) / log2(1.f + controls.rangeKm);
  if (controls.historyValid && controls.debugView != 4u) {
    float3 wind = enhanced_atmosphereYUpToWorld(float3(sky.cloudWindStepXKm, 0.f, sky.cloudWindStepZKm), zUp, flip);
    float3 lastPoint = sky.cameraPosition + ray.worldDirection * numosKmToWorld(anchorKm, sky) - wind * sky.worldUnitsPerKm;
    float4 clip = mul(frame.camera.prevWorldToProjectionJittered, float4(lastPoint, 1.f));
    float2 prevUv = cameraNDCToScreenUV(frame.camera, clip.xy / max(clip.w, 1e-7f));
    if (clip.w > 0.f && all(prevUv >= 0.f) && all(prevUv < 1.f)) {
      float2 grid = prevUv * float2(frame.camera.resolution) / controls.divisor - .5f;
      int2 center = int2(floor(grid + .5f));
      float3 wx = rayHistoryWeights(grid.x - center.x);
      float3 wy = rayHistoryWeights(grid.y - center.y);
      float3 delta = 0.xxx;
      [unroll] for (int y = 0; y < 3; ++y) {
        [unroll] for (int x = 0; x < 3; ++x) {
          int2 tap = center + int2(x - 1, y - 1);
          if (any(tap < 0) || any(tap >= int2(controls.width, controls.height))) continue;
          float4 old = previous.Load(int3(tap, 0));
          if (old.a <= 0.f) continue;
          // The anchor is a sampled light centroid. Small changes are noise, large ratios a different column.
          float agreement = smoothstep(.2f, .65f, min(old.a, anchorKm) / max(max(old.a, anchorKm), 1e-5f));
          // The unshadowed integral bounds the deficit even when a fresh jitter sample happens to see zero shadow.
          float3 history = controls.debugView <= 1u ? min(old.rgb, clear) : old.rgb;
          delta += wx[x] * wy[y] * agreement * (history - value);
        }
      }
      value += controls.historyWeight * delta;
    }
  }
  result[id.xy] = float4(value, min(anchorKm, 65000.f));
}
