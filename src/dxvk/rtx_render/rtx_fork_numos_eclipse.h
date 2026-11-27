// SPDX-License-Identifier: MIT
#pragma once

#include "numos/settings.h"

namespace numos { class Renderer; }

namespace dxvk {
  struct NumosSolarEclipse {
    float coverage = 0.f;      // Fraction of the visible solar disc's area hidden by moons.
    float daylight = 1.f;      // Remaining limb-darkened flux, including the configured totality floor.
    numos::Vector3 fullSun;    // Authored irradiance before occultation or NUMOS pre-exposure.
    float totalityStarGain = 1.f;
  };

  // Apply to this frame's resolved copy before NUMOS bakes or emits its lights.
  NumosSolarEclipse applyNumosSolarEclipse(numos::Settings& sky, const numos::Renderer& renderer,
                                           float deltaSeconds, bool enabled, float totalityFloor);
}
