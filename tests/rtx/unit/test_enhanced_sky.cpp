#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include "../../../src/dxvk/rtx_render/rtx_fork_numos_rainbow.h"
#include "../../../src/dxvk/rtx_render/rtx_global_volumetrics.h"
#include "../../../src/dxvk/rtx_render/rtx_fork_numos_rays.h"
#include "../../../src/dxvk/shaders/rtx/pass/numos/numos_disc.h"

#include "../../../src/dxvk/rtx_render/rtx_numos_policy.h"
#include "../../../src/dxvk/rtx_render/rtx_numos_settings.h"
#include "../../../src/dxvk/rtx_render/rtx_numos_weather.h"
#include "../../../src/dxvk/rtx_render/rtx_option_manager.h"
#include "../../../src/dxvk/rtx_render/rtx_sky_mode.h"

namespace dxvk {
  Logger Logger::s_instance("test_enhanced_sky.log");
}

static void check(bool condition, const std::string& message) {
  if (!condition) {
    std::fprintf(stderr, "%s\n", message.c_str());
    std::exit(1);
  }
}

int main() {
  using namespace dxvk;
  using namespace enhancedSky;
  const float sunRadius = .545f * .5f * 3.14159265f / 180.f;
  const float pixelAngle = .0003f;
  check(numosSunDiscCentre(sunRadius) == 48.f && numosSunDiscCentre(.0001f) == 48.f,
        "A normal or subpixel sun peaks at 48 times daylight");
  check(std::abs(numosSunDiscCentre(.3f) * .8f * numosDiscSolidAngle(.3f) - 1.f) < 1.e-6f,
        "A large, dimmer disc retains its physical radiance");
  const float rimWidth = numosDiscRimWidth(pixelAngle, std::sin(sunRadius));
  for (int i = -2; i <= 2; ++i)
    check(std::abs(numosDiscCoverage(.5f * i * pixelAngle, rimWidth)
                   - (.5f + i * .25f)) < 1.e-6f, "Two traced pixels across the rim");
  check(numosDiscRimWidth(.00001f, 1.f) == .02f,
        "Resolved discs retain the library's two-percent rim floor");
  check(std::abs(numosMoonSampleOffset(sunRadius, sunRadius, rimWidth, .5f) - (sunRadius - .5f * pixelAngle)) < 1.e-7f &&
        numosMoonSampleOffset(0.f, .000087f, .00024f, .86f) == 0.f,
        "A partially covered pixel shades the visible lunar surface, even on a subpixel moon");
  check(numosMoonDiscGain(20.f, 1.f) == 1.f && numosMoonDiscGain(1.f, 0.f) == 0.f,
        "Dim lunar detail stays linear and an unlit moon stays dark");
  float previous = 0.f;
  for (float peak : {24.f, 48.f, 120.f, 1200.f, 12000.f}) {
    const float visible = peak * numosMoonDiscGain(peak, 1.f);
    check(visible > previous && visible <= 48.f, "Lunar highlights retain contrast below the cap");
    previous = visible;
  }
  for (bool vr : { false, true }) {
    check(effectiveSkyMode(SkyMode::SkyboxRasterization, vr) == SkyMode::SkyboxRasterization, "Raster sky");
    check(effectiveSkyMode(SkyMode::Numos, vr) == SkyMode::Numos, "Standard sky");
    check(effectiveSkyMode(SkyMode::Enhanced, vr) == (vr ? SkyMode::Numos : SkyMode::Enhanced), "Enhanced sky");
  }

  check(RtxGlobalVolumetrics::volumetrics.getFullName() == "rtx.atmosphere.numos.volumetrics", "Mist policy key");
  for (SkyMode requested : {SkyMode::SkyboxRasterization, SkyMode::Numos, SkyMode::Enhanced}) {
    for (bool vr : {false, true}) for (bool on : {false, true}) for (int rule = 0; rule <= 2; ++rule) {
      const auto mode = effectiveSkyMode(requested, vr);
      const auto policy = numosVolumePolicy(mode, rule, on);
      const bool enhanced = mode == SkyMode::Enhanced;
      check(policy.paused() == (enhanced && (rule == 0 || (rule == 1 && !on))), "Froxel dispatch gate");
      check(policy.split() == (enhanced && rule == 1 && on), "Finite fog range");
      check(policy.exclusiveRemix() == (enhanced && rule == 2 && on), "Legacy haze exclusion");
      check(!policy.resets(policy), "Stable mist keeps history");
      check(numosVolumePolicy(SkyMode::Numos, rule, on).resets(policy) == enhanced, "Leaving Enhanced resets history");
      check(numosVolumePolicy(mode, (rule+1)%3, on).resets(policy) == enhanced, "Mist change resets history");
    }
  }
  for (int q = 0; q < 3; ++q) {
    const auto automatic = numosRayQuality(-1, q);
    const auto manual = numosRayQuality(q, (q+1)%3);
    check(automatic.divisor == manual.divisor && automatic.steps == manual.steps, "Automatic ray quality");
    if (q > 0) {
      const auto higher = numosRayQuality(q-1, 0);
      check(higher.divisor < manual.divisor && higher.steps > manual.steps, "Ray work decreases with quality");
    }
  }
  for (int bits = 0; bits < 32; ++bits) {
    check(runNumosRays(bits & 1, bits & 2, bits & 4 ? 1.f : 0.f, bits & 8, bits & 16 ? .1f : -.2f) == (bits == 31),
          "Ray dispatch gates");
  }
  for (const char* suffix : {"enable","strength","quality","debugView","rangeKm","steps","historyWeight"}) {
    check(RtxOptionImpl::getOptionByFullName(std::string("rtx.atmosphere.numos.rays.") + suffix) != nullptr, suffix);
  }
  const vec3 sky {1.f, .5f, .25f};
  check(numosRayRemovalFactor(sky, vec3(.3f, .2f, .1f)) == 1.f, "Physical loss inside the budget");
  for (const auto& loss : {vec3(3.f,.5f,.25f), vec3(1.f,1.5f,.25f), vec3(1.f,.5f,.75f)}) {
    const float factor = numosRayRemovalFactor(sky, loss);
    const vec3 left = sky - loss * factor;
    check(factor == .25f && left.x >= .25f*sky.x && left.y >= .25f*sky.y && left.z >= .25f*sky.z,
          "One limiting channel caps the entire spectrum");
  }
  check(numosRayRemovalFactor(vec3(0.f,1.f,0.f), vec3(0.f,.2f,0.f)) == 1.f &&
        numosRayRemovalFactor(vec3(0.f,1.f,0.f), vec3(.1f,.2f,0.f)) == 0.f, "Zero channels in the sky and loss");
  check(numosRayHorizonMu(6371.f, 0.f) == 0.f && numosRayHorizonMu(6371.f, -1.f) == 0.f, "Ground-level horizon");
  check(std::abs(numosRayHorizonMu(6371.f, .001f) + .000560288f) < .000001f &&
        numosRayHorizonMu(6371.f, 10.f) < -.05f, "A raised camera sees sky below the horizontal");
  static_assert(sizeof(NumosSkyEffectsArgs) == sizeof(NumosRayArgs) + 16);
  check(NumosRainbow::strength.getFullName() == "rtx.atmosphere.numos.rainbow.strength" &&
        NumosRainbow::strength.getDefaultValue() == 0.f, "Rainbow starts dry");
  const float primaryRed = numosBowRadiusDegrees(.670f, 1);
  const float secondaryRed = numosBowRadiusDegrees(.670f, 2);
  check(primaryRed > 41.f && primaryRed < 43.f && secondaryRed > 50.f && secondaryRed < 52.f, "Bow radii");
  check(numosBowRadiusDegrees(.430f, 1) < primaryRed && numosBowRadiusDegrees(.430f, 2) > secondaryRed,
        "Opposite colour order in the two bows");
  RtxOptionLayer::initializeSystemLayers();
  RtxOptionImpl::setInitialized(true);
  auto& rayStrength = NumosSkyRays::strengthObject();
  const auto* apiLayer = RtxOptionLayer::getUserLayer();
  rayStrength.setDeferred(2.f, apiLayer);
  dxvk::RtxOptionManager::applyPendingValues(nullptr, false);
  check(rayStrength.get() == 2.f, "Companion value before opening the menu");
  {
    RtxOptionLayerTarget menu(RtxOptionEditTarget::RuntimeApi);
    check(NumosWeather::preset.getTargetLayer() == RtxOptionLayer::getUserLayer() &&
          NumosSkyRays::strength.getTargetLayer() == RtxOptionLayer::getUserLayer(),
          "Alt+X sky edits reach the companion's option layer");
    check(NumosWeather::gameWeather.getTargetLayer() == RtxOptionLayer::getDerivedLayer(),
          "Transient game weather stays in the derived layer");
    rayStrength.setDeferred(.75f);
  }
  dxvk::RtxOptionManager::applyPendingValues(nullptr, false);
  check(rayStrength.get() == .75f, "Menu edit replaces the companion value at frame resolution");
  rayStrength.setDeferred(1.f, apiLayer);
  dxvk::RtxOptionManager::applyPendingValues(nullptr, false);
  check(rayStrength.get() == 1.f, "A later companion look replaces the menu edit");
  struct MenuField { const char* key; const char* label; const char* help; };
  constexpr MenuField fields[] = {
#define NUMOS_UI_FIELD(key, label, help) {key, label, help},
#include "../../../src/dxvk/rtx_render/rtx_numos_ui_fields.inl"
#undef NUMOS_UI_FIELD
  };
  std::set<std::string> missingFields;
  for (const auto& f : fields) {
    check(*f.key && *f.label && *f.help && missingFields.insert(f.key).second, "Unique UI field with label and help");
  }
  auto fieldKeys = missingFields;
  std::set<std::string> keys;
  for (size_t i = 0; i < NumosSettings::count(); ++i) {
    const auto& info = *NumosSettings::entry(i).pInfo;
    const auto suffix = settingName(info.key);
    check(!suffix.empty(), info.key);
    const std::string key = std::string("rtx.atmosphere.numos.") + info.key.substr(sizeof("rtx.atmosphere.") - 1);
    check(key == std::string(category) + "." + suffix, info.key);
    const auto* registered = RtxOptionImpl::getOptionByFullName(key);
    if (numos::isDeprecated(info)) {
      check(!registered, key);
    } else {
      check(registered && registered->getFullName() == key && keys.insert(key).second, key);
      auto menuKey = suffix;
      if (menuKey.size() > 6 && menuKey.compare(0, 4, "moon") == 0 && menuKey[5] == '.') menuKey.erase(4, 1);
      check(fieldKeys.count(menuKey) && NumosSettings::findBySuffix(suffix.c_str())->option() == registered, key);
      missingFields.erase(menuKey);
    }
  }
  check(missingFields.empty(), "No menu metadata for a stale or deprecated field");
  check(keys.size() == 221, "Expected all settings of the pinned NUMOS library");
  check(!RtxOptionImpl::getOptionByFullName(std::string(weatherCategory) + ".presetDirectory"), "Preset path");
  check(NumosWeather::preset.getFullName() == "rtx.atmosphere.numos.weather.preset", "Weather namespace");

  using P = numos::WeatherPreset;
  numos::Settings base {};
  base.cloudDensity = 9.5f;
  base.worldScale = 0.125f;
  for (unsigned i = 0; i < unsigned(P::Count); ++i) {
    const P which = P(i);
    const auto name = numos::weatherPresetName(which);
    check(findPreset(name) == which, name);
    Weather weather;
    const auto got = weather.update(base, name, false, "Storm", "", 1, 10, 0);
    const auto want = numos::weatherPreset(which, base);
    check(got.cloudCoverageMean == want.cloudCoverageMean && got.fogVisibilityMeters == want.fogVisibilityMeters &&
          got.worldScale == base.worldScale, name);
  }
  check(findPreset(" ../Fair.conf ,  unknown, fAiR , Storm") == P::Fair, "Game ID preference");
  Weather weather;
  auto got = weather.update(base, "../unknown.conf", true, "", "", -1, 3, 0);
  check(got.cloudDensity == base.cloudDensity, "Unbound weather retains live settings");
  const auto fair = numos::weatherPreset(P::Fair, base);
  const auto fog = numos::weatherPreset(P::Fog, base);
  got = weather.update(base, "Storm", true, "Fog", "Fair", 0.5f, 20, 0);
  const auto middle = numos::blendWeather(fair, fog, 0.5f);
  check(got.fogVisibilityMeters == middle.fogVisibilityMeters, "Game controls the blend");
  got = weather.update(base, "Fair", false, "Fog", "", -1, 4, 0);
  check(got.cloudCoverageMean == middle.cloudCoverageMean, "Interrupted blend starts at displayed weather");
  got = weather.update(base, "Fair", false, "Fog", "", -1, 4, 4);
  check(got.cloudCoverageMean == fair.cloudCoverageMean, "Manual transition reaches Fair");
  std::puts("Enhanced sky modes, 221 registered settings and eleven weather presets passed");
}
