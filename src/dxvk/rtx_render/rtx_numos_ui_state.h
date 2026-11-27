#pragma once

#include "numos/weather.h"

namespace dxvk {
  struct NumosUiStatus {
    numos::Settings base {}, shown {};
    numos::WeatherPreset preset = numos::WeatherPreset::Count;
    float unitsPerMeter = 0.f, groundLevel = 0.f, viewerHeight = 0.f;
    float nightGain = 1.f, starGain = 1.f, moonlightGain = 1.f, moonDiscGain = 1.f;
    uint32_t cloudMarchStride = 0;
    bool ready = false, measuredGround = false, shaderFailure = false;
  };
}
