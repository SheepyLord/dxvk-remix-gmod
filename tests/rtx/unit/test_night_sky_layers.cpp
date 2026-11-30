// SPDX-License-Identifier: MIT
// The night sky editor (fork — the GMod native loader's ADR 0227): each layer's gamma-space weight, the
// clamp of the sum, the shooting stars' chance per slot and the constellations' texture beside the
// nebula's.
#include "../../../src/dxvk/rtx_render/rtx_night_sky_layers.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
  int checks = 0;

  void require(bool good, const char* name) {
    ++checks;
    if (!good) {
      std::fprintf(stderr, "FAILED: %s\n", name);
      std::exit(1);
    }
  }

  bool near(double value, double expected, double tolerance) {
    return std::abs(value - expected) <= tolerance;
  }

  // What the shader makes of one layer alone with gamma-space value v at weight w, held at the ceiling.
  double decoded(double v, double w, double ceiling) {
    return std::pow(std::min(v * w, ceiling), 2.2);
  }
}

int main() {
  using namespace dxvk::nightsky;
  const float nan = std::numeric_limits<float>::quiet_NaN();

  using namespace std::chrono_literals;
  const ImageResidency::Clock::time_point start{};
  ImageResidency sky;
  require(sky.update(true, 1.f, 1.f, start) == ImageLoad::Release, "a daytime start does not read the DDS files");
  require(sky.update(true, 0.035f, 1.f, start) == ImageLoad::Preload, "preload starts above the horizon");
  require(sky.update(true, 0.06f, 1.f, start + 1s) == ImageLoad::Preload, "twilight reversal keeps the layers");
  require(sky.update(true, -kNightSkyStarFadeStart, 1.f, start + 2s) == ImageLoad::Full, "all layers at first starlight");
  require(sky.update(true, 1.f, 1.f, start + 3s) == ImageLoad::Preload, "the first bright frame starts the grace period");
  require(sky.update(true, 1.f, 1.f, start + 12s) == ImageLoad::Preload, "nine seconds of daylight keep the images");
  require(sky.update(true, 1.f, 1.f, start + 13s) == ImageLoad::Release, "ten seconds of daylight drop the images");
  require(sky.update(true, -1.f, 1.f, start + 14s) == ImageLoad::Full, "a noon to midnight jump loads in the first frame");
  for (int i = 0; i < 60; ++i) {
    const auto now = start + 15s + i * 2s;
    require(sky.update(true, 1.f, 1.f, now) == ImageLoad::Preload, "rapid clock keeps the images by day");
    require(sky.update(true, -1.f, 1.f, now + 1s) == ImageLoad::Full, "rapid clock keeps the images ready by night");
  }
  sky = {};
  require(sky.update(true, 1.f, 0.04f, start) == ImageLoad::Preload, "a partial eclipse preloads before the stars show");
  require(sky.update(true, 1.f, kNightSkyEclipseFadeStart, start) == ImageLoad::Full, "an overhead eclipse loads every layer");
  require(sky.update(true, 1.f, 0.07f, start + 12s) == ImageLoad::Preload, "the eclipse exit margin keeps the layers");
  require(sky.update(true, 1.f, 0.08f, start + 13s) == ImageLoad::Preload, "clear daylight starts the eclipse exit timer");
  require(sky.update(true, 1.f, 1.f, start + 23s) == ImageLoad::Release, "clear daylight after an eclipse releases");
  require(sky.update(false, 1.f, 1.f, start + 24s) == ImageLoad::Full, "live option off loads even at noon");
  require(sky.update(true, 1.f, 1.f, start + 25s) == ImageLoad::Preload, "turning the option on at noon starts the grace period");
  require(sky.update(true, 1.f, 1.f, start + 35s) == ImageLoad::Release, "the live option releases at noon");
  require(sky.update(true, nan, 1.f, start + 36s) == ImageLoad::Full, "unknown elevation keeps every layer ready");
  require(sky.update(true, 1.f, nan, start + 37s) == ImageLoad::Full, "unknown eclipse light keeps every layer ready");

  // At 1 every layer is the image as it was: weight 1, the sum held at 1.
  require(layerWeight(1.0f) == 1.0f, "brightness 1 is weight 1");
  require(layerCeiling(1.0f, 1.0f, 1.0f, 1.0f) == 1.0f, "the image's own clamp at 1");
  require(layerSaturation(1.0f) == 1.0f, "colour 1 is the image's");
  // 0, negative and not-a-number turn a layer off.
  require(layerWeight(0.0f) == 0.0f && layerWeight(-3.0f) == 0.0f && layerWeight(nan) == 0.0f, "off");
  require(layerSaturation(-1.0f) == 0.0f && layerSaturation(nan) == 0.0f, "grey at worst");
  require(layerSaturation(5.0f) == kMaxSaturation, "colour held at 2");

  // A layer alone scales by its brightness in linear light, wherever it is below the image's white.
  for (double b : { 0.05, 0.25, 0.5, 1.0, 2.0, 3.0, 4.0, 8.0 }) {
    const float w = layerWeight(float(b));
    const float ceiling = layerCeiling(w, 1.0f, 1.0f, 1.0f);
    for (double v : { 0.01, 0.1, 0.3, 0.7, 1.0 }) {
      const double scaled = decoded(v, w, ceiling);
      const double plain = decoded(v, 1.0, 1.0);
      require(near(scaled / plain, b, 1e-4 * b), "linear scale by the brightness");
    }
  }
  // Brightness past 8 holds at 8.
  require(layerWeight(50.0f) == layerWeight(kMaxBrightness), "brightness held at 8");
  // Monotonic.
  float previous = 0.0f;
  for (int i = 1; i <= 800; ++i) {
    const float w = layerWeight(float(i) / 100.0f);
    require(w > previous, "brighter is a larger weight");
    previous = w;
  }
  // The clamp follows the brightest layer above 1, never below 1.
  require(layerCeiling(0.0f, 0.0f, 0.0f, 0.0f) == 1.0f, "all off keeps the clamp at 1");
  require(near(layerCeiling(layerWeight(4.0f), 1.0f, 0.5f, 1.0f), std::pow(4.0, 1.0 / 2.2), 1e-6), "a brighter layer lifts it");
  require(layerCeiling(1.0f, 1.0f, layerWeight(3.0f), layerWeight(2.0f)) == layerWeight(3.0f), "the brightest wins");

  // Shooting stars: the sky's long-standing 8 % of four-second slots is 1.2 a minute.
  require(near(shootingStarChance(1.2f), 0.08, 1e-6), "1.2 a minute is 8 % of slots");
  require(shootingStarChance(0.0f) == 0.0f && shootingStarChance(-1.0f) == 0.0f && shootingStarChance(nan) == 0.0f,
          "none");
  require(near(shootingStarChance(15.0f), 1.0, 1e-6) && near(shootingStarChance(90.0f), 1.0, 1e-6), "every slot at most");
  require(near(shootingStarChance(6.0f) * 60.0f / kShootingStarSlotSeconds, 6.0, 1e-5), "rate back from the chance");

  // The constellations beside the nebula.
  require(constellationTexturePath("atmosphere/nebula.dds") == "atmosphere/nebula_constellations.dds", "beside");
  require(constellationTexturePath("atmosphere/nebula_4096.dds") == "atmosphere/nebula_4096_constellations.dds",
          "the low tier's");
  require(constellationTexturePath("C:\\Sky\\Nebula.DDS") == "C:\\Sky\\Nebula_constellations.dds", "any case");
  require(constellationTexturePath("sky/nebula") == "sky/nebula_constellations.dds", "no extension");
  require(constellationTexturePath(".dds") == ".dds_constellations.dds", "only an extension");
  require(constellationTexturePath("").empty(), "none for none");

  std::printf("PASS night sky layers: %d checks\n", checks);
  return 0;
}
