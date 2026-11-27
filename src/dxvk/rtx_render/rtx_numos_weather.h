/*
* Copyright (c) 2026, Kim2091
*
* Permission is hereby granted, free of charge, to any person obtaining a
* copy of this software and associated documentation files (the "Software"),
* to deal in the Software without restriction, including without limitation
* the rights to use, copy, modify, merge, publish, distribute, sublicense,
* and/or sell copies of the Software, and to permit persons to whom the
* Software is furnished to do so, subject to the following conditions:
*
* The above copyright notice and this permission notice shall be included in
* all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
* IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
* FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
* THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
* LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
* FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
* DEALINGS IN THE SOFTWARE.
*/
#pragma once

#include "rtx_numos_policy.h"
#include "rtx_option.h"

namespace dxvk {

  class NumosWeather {
  public:
    RTX_OPTION(enhancedSky::weatherCategory, std::string, preset, std::string(""),
      "The weather preset the sky shows while the game reports no weather that is bound to a preset, or while rtx.atmosphere.numos.weather.followGame is off. "
      "The sky uses the NUMOS settings alone when this is empty.");
    RTX_OPTION(enhancedSky::weatherCategory, bool, followGame, true,
      "Enables showing the preset that is bound to the weather the game reports in rtx.atmosphere.numos.weather.gameWeather. "
      "The sky shows only rtx.atmosphere.numos.weather.preset when this is off.");
    RTX_OPTION(enhancedSky::weatherCategory, float, transitionSeconds, 10.0f,
      "The blend time into a new weather, in seconds, when the game does not supply a blend factor. 0 is instant.");
    RTX_OPTION_FLAG(enhancedSky::weatherCategory, std::string, gameWeather, std::string(""), RtxOptionFlags::NoSave,
      "The game's current weather, set by a game integration. It holds one id, or several separated by commas with the most specific first. "
      "The first recognized built-in name selects the preset.");
    RTX_OPTION_FLAG(enhancedSky::weatherCategory, std::string, gameWeatherOutgoing, std::string(""), RtxOptionFlags::NoSave,
      "The weather the game is blending away from, set by a game integration along with rtx.atmosphere.numos.weather.gameWeatherBlend.");
    RTX_OPTION_FLAG(enhancedSky::weatherCategory, float, gameWeatherBlend, -1.0f, RtxOptionFlags::NoSave,
      "The game's own blend from rtx.atmosphere.numos.weather.gameWeatherOutgoing to rtx.atmosphere.numos.weather.gameWeather, from 0 to 1, set by a game integration. "
      "When negative, the runtime blends over the preset's transition time.");

    numos::WeatherPreset target() const { return m_weather.target(); }
    numos::Settings update(const numos::Settings& base, float deltaSeconds);

  private:
    enhancedSky::Weather m_weather;
  };

}
