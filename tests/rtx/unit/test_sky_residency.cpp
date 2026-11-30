// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>

#include "../../../src/dxvk/rtx_render/rtx_fork_sky_residency.h"

namespace {
  using namespace std::chrono_literals;
  using dxvk::SkyMode;

  struct Stream {
    dxvk::SkyResidency residency;
    dxvk::SkyResidency::Clock::time_point now {};
    bool release = true;
    bool diagnostic = false;
    bool fallback = false;

    dxvk::SkyResidency::Expired present(SkyMode mode, std::chrono::milliseconds elapsed = 1s) {
      now += elapsed;
      return residency.onPresent(release, mode, mode == SkyMode::Enhanced && !fallback, diagnostic, now);
    }
  };

  void check(dxvk::SkyResidency::Expired actual, bool standard, bool enhanced, bool raster, const char* step) {
    if (actual.standard != standard || actual.enhanced != enhanced || actual.raster != raster) {
      std::fprintf(stderr, "%s: expired standard=%d enhanced=%d raster=%d\n",
        step, actual.standard, actual.enhanced, actual.raster);
      std::exit(1);
    }
  }
}

int main() {
  using namespace std::chrono_literals;
  using dxvk::SkyMode;
  constexpr auto standard = SkyMode::Numos;
  constexpr auto enhanced = SkyMode::Enhanced;
  constexpr auto raster = SkyMode::SkyboxRasterization;

  Stream stream;
  check(stream.present(enhanced), false, false, false, "Enhanced start");
  for (int i = 0; i < 9; ++i) {
    check(stream.present(enhanced), false, false, false, "within grace");
  }
  check(stream.present(enhanced, 999ms), false, false, false, "one millisecond left");
  check(stream.present(enhanced, 1ms), true, false, true, "ten seconds");
  check(stream.present(enhanced), false, false, false, "release once");
  check(stream.present(standard), false, false, false, "return to Standard");
  for (int i = 0; i < 9; ++i) {
    check(stream.present(standard), false, false, false, "keep Enhanced warm");
  }
  check(stream.present(enhanced), false, false, false, "flick back");
  check(stream.present(dxvk::effectiveSkyMode(enhanced, true)), false, false, false, "VR selects Standard");
  check(stream.present(standard, 60s), false, false, false, "paused presents count once");
  for (int i = 0; i < 8; ++i) {
    check(stream.present(standard), false, false, false, "new grace after flick");
  }
  check(stream.present(standard), false, true, false, "release Enhanced");

  Stream toggles;
  toggles.release = false;
  for (int i = 0; i < 20; ++i) {
    check(toggles.present(enhanced), false, false, false, "legacy residency");
  }
  toggles.release = true;
  for (int i = 0; i < 10; ++i) {
    check(toggles.present(enhanced), false, false, false, "live enable");
  }
  toggles.release = false;
  check(toggles.present(enhanced), false, false, false, "live disable cancels release");
  toggles.release = true;
  toggles.diagnostic = true;
  toggles.fallback = true;
  for (int i = 0; i < 20; ++i) {
    check(toggles.present(enhanced), false, false, false, "diagnostic and raster fallback");
  }
  for (int i = 0; i < 10; ++i) {
    check(toggles.present(raster), false, false, false, "game sky keeps its probe");
  }
  check(toggles.present(raster), false, true, false, "diagnostic keeps Standard");
  toggles.diagnostic = false;
  for (int i = 0; i < 10; ++i) {
    check(toggles.present(raster), false, false, false, "diagnostic closed");
  }
  check(toggles.present(raster), true, false, false, "both procedural skies idle");
  return 0;
}
