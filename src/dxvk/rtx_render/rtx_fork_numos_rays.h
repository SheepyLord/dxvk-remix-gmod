#pragma once

#include "rtx_option.h"
#include "rtx_resources.h"
#include "rtx/pass/numos/numos_ray_args.h"

namespace numos { struct FrameOutputs; }

namespace dxvk {
  class NumosGpu;
  class RtxContext;

  struct NumosRayQuality { uint32_t divisor, steps; };

  constexpr NumosRayQuality numosRayQuality(int requested, int skyQuality) {
    const int level = requested < 0 ? skyQuality : requested;
    return level <= 0 ? NumosRayQuality{6, 16} : level == 1 ? NumosRayQuality{8, 10} : NumosRayQuality{12, 6};
  }

  constexpr bool runNumosRays(bool enhanced, bool enabled, float strength, bool canShade, float sunY) {
    return enhanced && enabled && strength > 0.f && canShade && sunY > -0.14f;
  }

  class NumosSkyRays {
  public:
    RTX_OPTION("rtx.atmosphere.numos.rays", bool, enable, true, "Draw sunlight scattered through cloud gaps on camera sky rays.");
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rays", float, strength, 1.f, "Scale the direct sunlight removed by cloud shadow in the distant air. A common gain retains at least a quarter of each sky channel. Zero disables the pass.",
      args.minValue = 0.f, args.maxValue = 4.f);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rays", int32_t, quality, -1, "Ray detail. -1 follows Enhanced quality, 0 High, 1 Medium, 2 Low.",
      args.minValue = -1, args.maxValue = 2);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rays", int32_t, debugView, 0, "Sky ray diagnostic. 0 scene, 1 removed light, 2 unshadowed light, 3 shadowed fraction, 4 march limits.",
      args.minValue = 0, args.maxValue = 4);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rays", float, rangeKm, 120.f, "Farthest sky ray sample in haze kilometres.",
      args.minValue = 1.f, args.maxValue = 400.f);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rays", int32_t, steps, 0, "Stratified ray samples. Zero uses the selected quality.",
      args.minValue = 0, args.maxValue = 64);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rays", float, historyWeight, 0.8f, "Maximum share of reprojected ray history.",
      args.minValue = 0.f, args.maxValue = 0.95f);

    void dispatch(RtxContext& ctx, const Resources::RaytracingOutput& scene, const numos::FrameOutputs& sky,
                  const NumosGpu& gpu, const Rc<DxvkBuffer>& skyBuffer, int skyQuality, bool eligible, bool haze, bool reset);
    void bindComposite(RtxContext& ctx) const;
    void releaseResources(RtxContext& ctx);

  private:
    Rc<DxvkBuffer> m_controls;
    Resources::Resource m_history[2];
    NumosRayArgs m_last {};
    Vector3 m_sun {};
    uint32_t m_index = 0;
  };
}
