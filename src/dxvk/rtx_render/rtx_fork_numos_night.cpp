// SPDX-License-Identifier: MIT
#include "rtx_fork_numos_night.h"
#include "numos/lib/atmosphere_args.h"
#include "rtx_atmosphere.h"
#include "rtx_context.h"
#include "rtx_night_sky_layers.h"

namespace dxvk {
  // Enhanced uses the same cached DDS views and editor weights as Standard, independently
  // of Standard's image/procedural choice. None of Standard's atmosphere passes run here.
  NumosNightArgs prepareNumosNight(RtxContext& ctx, bool image, const numos::AtmosphereArgs& sky) {
    NumosNightArgs n {};
    n.flags = ctx.getCommonObjects()->metaAtmosphere().loadNightImage(&ctx, image);
    if (image) n.flags |= kNumosNightImage;
    n.weight = vec4(
      nightsky::layerWeight(RtxAtmosphere::starMapStarBrightness()),
      nightsky::layerWeight(RtxAtmosphere::starMapConstellationBrightness()),
      nightsky::layerWeight(RtxAtmosphere::starMapGalaxyBrightness()),
      nightsky::layerWeight(RtxAtmosphere::starMapNebulaBrightness()));
    n.saturation = vec4(
      nightsky::layerSaturation(RtxAtmosphere::starMapStarSaturation()),
      nightsky::layerSaturation(RtxAtmosphere::starMapConstellationSaturation()),
      nightsky::layerSaturation(RtxAtmosphere::starMapGalaxySaturation()),
      nightsky::layerSaturation(RtxAtmosphere::starMapNebulaSaturation()));
    n.ceiling = nightsky::layerCeiling(n.weight.x, n.weight.y, n.weight.z, n.weight.w);
    n.brightness = std::max(0.f, RtxAtmosphere::starMapBrightness());
    n.shootingChance = nightsky::shootingStarChance(RtxAtmosphere::shootingStarsPerMinute());
    n.shootingBrightness = std::max(0.f, RtxAtmosphere::shootingStarBrightness());
    n.moonGlow = std::max(0.f, RtxAtmosphere::haloMoonBrightness() * RtxAtmosphere::moonHaloMagnitude()
      * RtxAtmosphere::moonHaloGlowStrength());
    n.coronaBrightness = std::max(0.f, RtxAtmosphere::eclipseCoronaBrightness());

    const Vector3 sun(sky.sunDirection.x, sky.sunDirection.y, sky.sunDirection.z);
    if (RtxAtmosphere::eclipseEnable() && sun.y > 0.f && sky.sunAngularRadius > 0.f) {
      for (const auto& m : sky.moons) {
        if (m.enabled < .5f || m.angularRadius <= 0.f) continue;
        const Vector3 moon(m.direction.x, m.direction.y, m.direction.z);
        n.eclipseCoverage = std::max(n.eclipseCoverage, RtxAtmosphere::solarDiscCoverage(
          sun, sky.sunAngularRadius, moon, m.angularRadius));
      }
    }
    const float daylight = 1.f - n.eclipseCoverage * (1.f - std::clamp(RtxAtmosphere::eclipseTotalityLight(), 0.f, 1.f));
    const vec2 twilight = numosNightTwilight(sun.y, daylight);
    n.starFade = twilight.x;
    n.deepFade = twilight.y;
    n.moonFade = numosNightFade(0.f, .09f, -sun.y);
    return n;
  }
}
