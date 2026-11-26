#pragma once

#include "rtx_option.h"
#include "rtx/pass/numos/numos_rainbow.h"

namespace dxvk {
  struct NumosRainbow {
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rainbow", float, strength, 0.f,
      "Amount of sunlit rain. Zero disables both bows.", args.minValue = 0.f, args.maxValue = 4.f);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rainbow", float, distanceMeters, 120.f,
      "Distance to the near edge of the rain in haze metres.", args.minValue = 1.f, args.maxValue = 20000.f);
    RTX_OPTION_ARGS("rtx.atmosphere.numos.rainbow", float, depthMeters, 600.f,
      "Thickness of the rain along the view ray in haze metres.", args.minValue = 1.f, args.maxValue = 20000.f);
  };
}
