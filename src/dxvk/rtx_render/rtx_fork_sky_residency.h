// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <chrono>
#include <optional>

#include "rtx_sky_mode.h"

namespace dxvk {

  class SkyResidency {
  public:
    using Clock = std::chrono::steady_clock;

    struct Expired {
      bool standard;
      bool enhanced;
      bool raster;
    };

    // apiSkyLayers: Remix API sky layers (upstream's sky compositor) drew into the sky matte and probe, which are then in
    // use whatever the sky mode.
    Expired onPresent(bool release, SkyMode mode, bool replacesGameSky, bool standardDiagnostic, Clock::time_point now,
                      bool apiSkyLayers = false) {
      return {
        m_standard.update(release && mode != SkyMode::Numos && !standardDiagnostic, now),
        m_enhanced.update(release && mode != SkyMode::Enhanced, now),
        m_raster.update(release && !apiSkyLayers && (mode == SkyMode::Numos || (mode == SkyMode::Enhanced && replacesGameSky)), now),
      };
    }

  private:
    struct Timer {
      bool update(bool inactive, Clock::time_point now) {
        constexpr auto kDelay = std::chrono::seconds(10);
        if (!inactive) {
          lastPresent.reset();
          idle = {};
          return false;
        }
        if (idle >= kDelay) {
          return false;
        }
        if (lastPresent) {
          // A single present after a long load or minimize counts for at most one second.
          idle += std::min(now - *lastPresent, Clock::duration(std::chrono::seconds(1)));
        }
        lastPresent = now;
        return idle >= kDelay;
      }

      std::optional<Clock::time_point> lastPresent;
      Clock::duration idle {};
    };

    Timer m_standard;
    Timer m_enhanced;
    Timer m_raster;
  };

}
