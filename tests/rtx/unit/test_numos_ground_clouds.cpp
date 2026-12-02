// SPDX-License-Identifier: MIT
// The reflection cloud dome over the Enhanced ground that glass and mirrors show below the horizon
// (numos_ground_clouds.h). Heights are km in the cloud frame: the ray's origin, its height above the
// sky's ground, then the layers' bases and tops.
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../../../src/dxvk/shaders/rtx/pass/numos/numos_ground_clouds.h"

namespace {
  int failures = 0;

  void check(bool condition, const char* message) {
    if (!condition) {
      std::fprintf(stderr, "FAILED: %s\n", message);
      ++failures;
    }
  }

  float share(float origin, float height, bool layer2 = false, float base2 = 0.f, float top2 = 0.f) {
    return numosGroundCloudShare(origin, height, 1.5f, 2.5f, layer2, base2, top2);
  }
}

int main() {
  check(share(.0017f, .0017f) == 0.f, "An eye under the deck sees no dome clouds over the ground");
  check(share(-.004f, 0.f) == 0.f,
        "An eye under a ground level measured on the roof sees no clouds through the planet");
  check(share(-.004f, 0.f, true, -.1f, .1f) == 0.f, "Nor through a sheet around it while the ground lies at the eye");
  check(share(3.f, 3.f) == 1.f, "Above the deck the dome lies in front of the ground");
  check(std::abs(share(1.5f, 1.5f) - .5f) < 1e-6f && share(1.474f, 1.474f) == 0.f && share(1.526f, 1.526f) == 1.f,
        "The deck's base fades the dome in across 50 m");
  check(share(.1f, .1f, true, 0.f, .2f) == 1.f, "A ground fog sheet below the eye lies in front of the ground");
  check(share(.1f, .1f, true, -.15f, -.1f) == 0.f, "A sheet below the ground does not");
  check(numosGroundCloudTransmittance(0.f, .2f) == 1.f && std::abs(numosGroundCloudTransmittance(1.f, .2f) - .2f) < 1e-6f &&
        std::abs(numosGroundCloudTransmittance(.5f, .2f) - .6f) < 1e-6f,
        "The ground keeps what the share of the dome lets through");
  if (failures == 0) {
    std::printf("numos ground clouds: all checks passed\n");
  }
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
