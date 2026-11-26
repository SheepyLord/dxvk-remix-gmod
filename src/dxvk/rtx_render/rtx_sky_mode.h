#pragma once

namespace dxvk {

  enum class SkyMode : int {
    SkyboxRasterization = 0,
    Numos = 1,
    Enhanced = 2
  };

  constexpr SkyMode effectiveSkyMode(SkyMode requested, bool vrActive) {
    return vrActive && requested == SkyMode::Enhanced ? SkyMode::Numos : requested;
  }

}
