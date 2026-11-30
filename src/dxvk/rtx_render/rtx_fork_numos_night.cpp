// SPDX-License-Identifier: MIT
#include "rtx_fork_numos_night.h"
#include "numos/renderer.h"
#include "rtx_atmosphere.h"
#include "rtx_context.h"
#include "rtx_night_sky_layers.h"

namespace dxvk {
  // Enhanced uses the same cached DDS views and editor weights as Standard, independently
  // of Standard's image/procedural choice. None of Standard's atmosphere passes run here.
  NumosNightArgs prepareNumosNight(RtxContext& ctx, bool image, const numos::FrameOutputs& out, const NumosSolarEclipse& eclipse) {
    NumosNightArgs n {};
    const float sunY = out.args.sunDirection.y;
    n.flags = ctx.getCommonObjects()->metaAtmosphere().loadNightImage(&ctx, image, sunY, eclipse.daylight);
    if (image) {
      n.flags |= kNumosNightImage;
    }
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

    n.eclipseCoverage = eclipse.coverage;
    n.eclipseStarFade = numosEclipseStarFade(eclipse.daylight);
    n.totalityStarGain = eclipse.totalityStarGain;
    const auto full = eclipse.fullSun * out.radianceScale;
    n.fullSun = vec3(full.x, full.y, full.z);
    const vec2 twilight = numosNightTwilight(sunY, eclipse.daylight);
    n.starFade = twilight.x;
    n.deepFade = twilight.y;
    n.moonFade = numosNightFade(0.f, .09f, -sunY);
    return n;
  }
}
