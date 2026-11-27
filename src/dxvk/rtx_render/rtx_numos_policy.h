#pragma once

#include <algorithm>
#include <string>
#include <string_view>

#include "numos/weather.h"

namespace dxvk::enhancedSky {

  inline constexpr char category[] = "rtx.atmosphere.numos";
  inline constexpr char weatherCategory[] = "rtx.atmosphere.numos.weather";

  // Preserve the key from reflection even when the C++ member has a different name.
  inline std::string settingName(std::string_view key) {
    constexpr std::string_view prefix = "rtx.atmosphere.";
    return key.substr(0, prefix.size()) == prefix ? std::string(key.substr(prefix.size())) : std::string();
  }

  inline numos::WeatherPreset findPreset(std::string_view ids) {
    while (!ids.empty()) {
      const auto comma = ids.find(',');
      std::string_view name = ids.substr(0, comma);
      const auto first = name.find_first_not_of(" \t");
      if (first != name.npos) {
        name = name.substr(first, name.find_last_not_of(" \t") - first + 1);
        numos::WeatherPreset result;
        if (numos::weatherPresetFromName(std::string(name).c_str(), result)) {
          return result;
        }
      }
      if (comma == ids.npos) { break; }
      ids.remove_prefix(comma + 1);
    }
    return numos::WeatherPreset::Count;
  }

  class Weather {
  public:
    numos::WeatherPreset target() const { return m_target; }

    numos::Settings update(numos::Settings base, std::string_view manual, bool follow,
                           std::string_view incoming, std::string_view outgoing, float gameBlend,
                           float seconds, float deltaSeconds) {
      using Preset = numos::WeatherPreset;
      const Preset game = follow ? findPreset(incoming) : Preset::Count;
      const Preset target = game != Preset::Count ? game : findPreset(manual);
      const auto snapshot = [&](Preset preset) {
        return preset == Preset::Count ? numos::weatherFromSettings(base) : numos::weatherPreset(preset, base);
      };
      const auto goal = snapshot(target);
      if (game != Preset::Count && gameBlend >= 0.f) {
        m_current = numos::blendWeather(snapshot(findPreset(outgoing)), goal, std::clamp(gameBlend, 0.f, 1.f));
        m_duration = 0.f;
      } else {
        if (!m_initialized || target != m_target) {
          m_from = m_current;
          m_elapsed = 0.f;
          m_duration = m_initialized ? std::max(seconds, 0.f) : 0.f;
        }
        m_elapsed = std::min(m_elapsed + std::max(deltaSeconds, 0.f), m_duration);
        if (m_elapsed < m_duration) {
          const float t = m_elapsed / m_duration;
          m_current = numos::blendWeather(m_from, goal, t * t * (3.f - 2.f * t));
        } else {
          m_current = goal;
        }
      }
      m_initialized = true;
      m_target = target;
      numos::applyWeather(m_current, base);
      return base;
    }

  private:
    numos::WeatherSnapshot m_from {}, m_current {};
    numos::WeatherPreset m_target = numos::WeatherPreset::Count;
    float m_elapsed = 0.f, m_duration = 0.f;
    bool m_initialized = false;
  };

}
