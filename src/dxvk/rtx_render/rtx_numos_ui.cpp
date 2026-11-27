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
#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

#include "numos/renderer.h"
#include "rtx_numos_ui.h"
#include "rtx_numos_ui_state.h"
#include "rtx_numos.h"
#include "rtx_atmosphere.h"
#include "rtx_numos_settings.h"
#include "rtx_numos_weather.h"
#include "rtx_fork_numos_rays.h"
#include "rtx_fork_numos_rainbow.h"
#include "rtx_global_volumetrics.h"
#include "rtx_fork_hooks.h"
#include "rtx_imgui.h"
#include "rtx_options.h"
#include "../dxvk_context.h"

namespace ImGui {
  void TextSeparator(const char* text, float preWidth);
}

namespace dxvk {
  namespace {
    constexpr ImGuiSliderFlags kClamp = ImGuiSliderFlags_AlwaysClamp;
    const float kAuto = std::numeric_limits<float>::quiet_NaN();
    bool presetWindowOpen = false; // Present thread only.

    struct FieldText {
      const char* label;
      const char* help;
    };
    const FieldText& fieldText(const numos::SettingInfo& info) {
      static const std::unordered_map<std::string, FieldText> fields{
#define NUMOS_UI_FIELD(key, label, help) {key, {label, help}},
#include "rtx_numos_ui_fields.inl"
#undef NUMOS_UI_FIELD
      };
      auto name = enhancedSky::settingName(info.key);
      if (name.size() > 6 && name.compare(0, 4, "moon") == 0 && name[5] == '.')
        name.erase(4, 1);
      return fields.at(name);
    }

    bool sameField(const numos::Settings& a, const numos::Settings& b, const numos::SettingInfo& info) {
      size_t size = 0;
      switch (info.type) {
      case numos::SettingType::Bool:
        size = sizeof(bool);
        break;
      case numos::SettingType::Float:
        size = sizeof(float);
        break;
      case numos::SettingType::Int:
        size = sizeof(int32_t);
        break;
      case numos::SettingType::Uint:
        size = sizeof(uint32_t);
        break;
      case numos::SettingType::Vec3:
        size = sizeof(numos::Vector3);
        break;
      }
      return std::memcmp(reinterpret_cast<const char*>(&a) + info.offset,
                         reinterpret_cast<const char*>(&b) + info.offset, size) == 0;
    }

    // A preset can fix a field to its default. Probe it over two different base weathers to distinguish that case.
    bool presetOwns(numos::WeatherPreset preset, size_t index) {
      using P = numos::WeatherPreset;
      if (preset == P::Count)
        return false;
      static const auto masks = [] {
        std::array<std::vector<bool>, size_t(P::Count)> result;
        const numos::Settings defaults{};
        numos::Settings moved = defaults;
        auto perturb = numos::weatherFromSettings(moved);
        size_t count = 0;
        const auto* fields = numos::weatherFields(count);
        for (size_t i = 0; i < count; ++i) {
          float& v = perturb.*(fields[i].member);
          v = fields[i].kind == numos::WeatherFieldKind::Flag ? float(v == 0.f) : v * 1.37f + 0.731f;
        }
        numos::applyWeather(perturb, moved);
        for (size_t i = 0; i < result.size(); ++i) {
          auto a = defaults, b = moved;
          numos::applyWeather(numos::weatherPreset(P(i), defaults), a);
          numos::applyWeather(numos::weatherPreset(P(i), moved), b);
          for (const auto& field : numos::settingInfos()) {
            result[i].push_back(!sameField(a, defaults, field) ||
                                (!sameField(defaults, moved, field) && sameField(a, b, field)));
          }
        }
        return result;
      }();
      return masks[size_t(preset)][index];
    }

    const char* presetLabel(numos::WeatherPreset preset) {
      static const char* names[] = {"Clear sky", "Fair weather", "Partly cloudy", "Cloudy",
                                    "Overcast",  "Haze",         "Fog",           "Storm",
                                    "Drizzle",   "Altostratus",  "Cirrus",        "Custom settings"};
      static_assert(std::size(names) == size_t(numos::WeatherPreset::Count) + 1);
      return names[size_t(preset)];
    }

    const char* gameWeatherLabel(const std::string& ids) {
      const auto preset = enhancedSky::findPreset(ids);
      return preset == numos::WeatherPreset::Count ? ids.c_str() : fork_hooks::translateUiText(presetLabel(preset));
    }

    void companionNote() {
      ImGui::TextWrapped("The RTX Remix tab's Sky and weather and Enhanced sky editor pages also set these values. "
                         "Changing weather or look, or starting a map, applies the companion settings again.");
    }

    class Pages {
    public:
      explicit Pages(DxvkContext* ctx) {
        ctx->getCommonObjects()->metaNumos().readUiStatus(status);
      }
      NumosUiStatus status;
      void drawBoolean(const NumosSettings::Entry& e, bool weather, const char* label, const char* help, bool shown);
      enum class Kind { Auto, Color, SpeedMetersPerSecond };

      void weatherNote() const {
        if (status.ready && status.preset != numos::WeatherPreset::Count)
          ImGui::TextWrapped("The %s preset controls settings marked as weather.",
                             fork_hooks::translateUiText(presetLabel(status.preset)));
      }

      bool overriddenByWeather(const NumosSettings::Entry& e) const {
        return status.ready && (presetOwns(status.preset, size_t(e.pInfo - numos::settingInfos().data())) ||
                                !sameField(status.base, status.shown, *e.pInfo));
      }

      template <typename T> T shownValue(const NumosSettings::Entry& e) const {
        return *reinterpret_cast<const T*>(reinterpret_cast<const char*>(&status.shown) + e.pInfo->offset);
      }

      template <typename T, typename Draw>
      void widget(bool weather, RtxOption<T>* option, T value, const char* help, Draw draw) {
        ImGui::BeginDisabled(weather);
        {
          RemixGui::RtxOptionUxWrapper wrapper(option, help);
          if (draw(value) && !weather) {
            RemixGui::CheckRtxOptionPopups(option);
            option->setDeferred(value);
          }
        }
        ImGui::EndDisabled();
        if (weather) {
          ImGui::SameLine();
          ImGui::TextDisabled("weather");
          RemixGui::SetTooltipToLastWidgetOnHover(
              "This value follows a preset. To edit it, select Custom settings and turn off Follow game weather.");
        }
      }

      void drawEntry(const NumosSettings::Entry& e, const char* label, float speed, float mn, float mx,
                     const char* format, Kind kind, const char* help = nullptr) {
        const auto& info = *e.pInfo;
        if (!help)
          help = fieldText(info).help;
        const float unitScale = kind == Kind::SpeedMetersPerSecond ? 1000.f : 1.f;
        const bool hasMin = info.minValue != numos::NUMOS_NO_MIN;
        const bool hasMax = info.maxValue != numos::NUMOS_NO_MAX;
        if (std::isnan(mn) && std::isnan(mx) && !hasMin && !hasMax) {
          mn = mx = 0.f; // ImGui's unlimited drag.
        } else {
          const float low = hasMin ? info.minValue * unitScale : -std::numeric_limits<float>::max();
          const float high = hasMax ? info.maxValue * unitScale : std::numeric_limits<float>::max();
          mn = std::isnan(mn) ? low : std::max(low, mn);
          mx = std::isnan(mx) ? high : std::min(high, mx);
        }
        const bool weather = overriddenByWeather(e);
        ImGui::PushID(e.option());
        if (auto* o = e.pBoolOption) {
          drawBoolean(e, weather, label, help,
                      weather ? shownValue<bool>(e) : o->get());
        } else if (auto* o = e.pFloatOption) {
          const bool ms = kind == Kind::SpeedMetersPerSecond;
          const bool bounded = hasMin && hasMax && mn < mx;
          const float defaultStep = bounded ? std::max((mx - mn) / 1000.f, 1e-5f)
                                            : std::max(std::abs(o->getDefaultValue()) * unitScale * .01f, 1e-4f);
          const float step = std::isnan(speed) ? defaultStep : speed;
          widget(weather, o, weather ? shownValue<float>(e) : o->get(), help, [&](float& v) {
            float display = ms ? v * 1000.f : v;
            const bool changed = RemixGui::DragFloat(label, &display, step, mn, mx,
                                                     ms       ? "%.1f m/s"
                                                     : format ? format
                                                              : "%.4g",
                                                     kClamp);
            v = ms ? display * .001f : display;
            return changed;
          });
        } else if (e.pIntOption || e.pUintOption) {
          const float step = std::isnan(speed) ? 1.f : speed;
          const int lo = int(std::clamp(double(mn), double(INT_MIN), double(INT_MAX)));
          const int hi = int(std::clamp(double(mx), double(INT_MIN), double(INT_MAX)));
          if (auto* o = e.pIntOption) {
            widget(weather, o, weather ? shownValue<int32_t>(e) : o->get(), help,
                   [&](int32_t& v) { return RemixGui::DragInt(label, &v, step, lo, hi, "%d", kClamp); });
          } else {
            auto* u = e.pUintOption;
            widget(weather, u, weather ? shownValue<uint32_t>(e) : u->get(), help, [&](uint32_t& v) {
              int display = int(std::min(v, uint32_t(INT_MAX)));
              const bool changed = RemixGui::DragInt(label, &display, step, lo, hi, "%d", kClamp);
              v = uint32_t(std::max(0, display));
              return changed;
            });
          }
        } else if (auto* o = e.pVec3Option) {
          Vector3 value = o->getCopy();
          if (weather) {
            const auto v = shownValue<numos::Vector3>(e);
            value = Vector3(v.x, v.y, v.z);
          }
          const bool tint = kind == Kind::Color || (kind == Kind::Auto && isColorName(info.key));
          widget(weather, o, value, help, [&](Vector3& v) {
            return tint ? RemixGui::ColorEdit3(label, v.data, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)
                        : RemixGui::DragFloat3(label, v.data, std::isnan(speed) ? .01f : speed, mn, mx,
                                               format ? format : "%.4g", kClamp);
          });
        }
        ImGui::PopID();
      }

      bool isColorName(const std::string& name) {
        for (const char* word : {"Color", "color", "Tint", "tint", "Albedo", "albedo", "Illuminance"}) {
          if (name.find(word) != std::string::npos) {
            return true;
          }
        }
        return false;
      }

      void setting(const char* key, const char* label, float speed = kAuto, float mn = kAuto, float mx = kAuto,
                   const char* format = nullptr, Kind kind = Kind::Auto, const char* help = nullptr) {
        if (const auto* e = NumosSettings::findBySuffix(key); e && e->option())
          drawEntry(*e, label, speed, mn, mx, format, kind, help);
      }
      void color(const char* key, const char* label) {
        setting(key, label, kAuto, kAuto, kAuto, nullptr, Kind::Color);
      }
      void speedMs(const char* key, const char* label, float speed, float mn, float mx) {
        setting(key, label, speed, mn, mx, nullptr, Kind::SpeedMetersPerSecond);
      }
      void choice(const char* key, const char* label, const int* values, const char* const* names, int count,
                  const char* help = nullptr) {
        const auto* e = NumosSettings::findBySuffix(key);
        if (!e || !e->pIntOption)
          return;
        const bool weather = overriddenByWeather(*e);
        int v = weather ? shownValue<int32_t>(*e) : e->pIntOption->get();
        ImGui::PushID(e->option());
        widget(weather, e->pIntOption, v, help ? help : fieldText(*e->pInfo).help, [&](int& value) {
          int selected = -1;
          for (int i = 0; i < count; ++i)
            if (values[i] == value)
              selected = i;
          if (!ImGui::Combo(label, &selected, names, count))
            return false;
          value = values[selected];
          return true;
        });
        ImGui::PopID();
      }
      void userSetting(const char* key, const char* label, const char* help, float speed = kAuto, float mn = kAuto,
                       float mx = kAuto, const char* format = nullptr) {
        setting(key, label, speed, mn, mx, format, Kind::Auto, help);
      }
      void userChoice(const char* key, const char* label, const char* help, const int* values, const char* const* names,
                      int count) {
        choice(key, label, values, names, count, help);
      }
      bool boolValue(const char* key) {
        const auto* e = NumosSettings::findBySuffix(key);
        return e && e->pBoolOption && (overriddenByWeather(*e) ? shownValue<bool>(*e) : e->pBoolOption->get());
      }
      float floatValue(const char* key) {
        const auto* e = NumosSettings::findBySuffix(key);
        return e && e->pFloatOption ? (overriddenByWeather(*e) ? shownValue<float>(*e) : e->pFloatOption->get()) : 0.f;
      }
      void showSkyTab() {
        setting("sunIntensity", "Sun Intensity", 0.01f, 0.0f, 100.0f, "%.2f");
        RemixGui::Checkbox("No Horizon", &RtxAtmosphere::noHorizonObject());
        const bool timeCycle = boolValue("timeCycleEnable");
        ImGui::BeginDisabled(timeCycle);
        setting("sunElevation", "Sun Elevation", 0.01f, -90.0f, 90.0f, "%.2f deg");
        setting("sunRotation", "Sun Rotation", 0.01f, 0.0f, 360.0f, "%.1f deg");
        ImGui::EndDisabled();
        if (timeCycle) {
          ImGui::TextDisabled("The day / night cycle below drives the sun.");
        }

        if (ImGui::TreeNode("Sun size & shadows")) {
          ImGui::BeginDisabled(floatValue("sunShadowSoftnessDeg") > 0.0f);
          setting("sunSize", "Sun Size", 0.01f, 0.0f, 10.0f, "%.3f deg");
          ImGui::EndDisabled();
          setting("sunShadowSoftnessDeg", "Shadow Softness", 0.01f, 0.0f, 10.0f, "%.3f deg");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Day / night cycle")) {
          setting("timeCycleEnable", "Enable Time Cycle");
          setting("timeOfDayHours", "Time Of Day", 0.01f, 0.0f, 24.0f, "%.2f h");
          setting("dayLengthMinutes", "Day Length", 0.1f, 0.01f, 600.0f, "%.2f min");
          setting("northOffsetDegrees", "North Offset", 0.1f, -360.0f, 360.0f, "%.1f deg");
          if (ImGui::TreeNode("Season & location")) {
            setting("latitudeDegrees", "Latitude", 0.1f, -90.0f, 90.0f, "%.1f deg");
            setting("dayOfYear", "Day Of Year", 1.0f, 1.0f, 365.0f);
            setting("calendarYear", "Year", 1.0f, 1900.0f, 2100.0f);
            ImGui::TreePop();
          }
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Sky color & brightness")) {
          setting("airDensity", "Air", 0.01f, 0.0f, 100.0f, "%.2f");
          color("airTint", "Air Tint");
          setting("aerosolDensity", "Dust", 0.01f, 0.0f, 100.0f, "%.2f");
          color("aerosolTint", "Dust Tint");
          setting("ozoneDensity", "Ozone", 0.01f, 0.0f, 100.0f, "%.2f");
          setting("skyIndirectRadianceScale", "Sky Indirect Scale", 0.01f, 0.0f, 20.0f, "%.2f");
          setting("groundAlbedo", "Ground Albedo", 0.01f, 0.0f, 1.0f, "%.2f");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Atmosphere model (advanced)")) {
          setting("planetRadius", "Planet Radius", 10.0f, 1000.0f, 10000.0f, "%.0f km");
          setting("atmosphereThickness", "Atmosphere Thickness", 1.0f, 10.0f, 500.0f, "%.0f km");
          setting("mieAnisotropy", "Mie Anisotropy", 0.01f, -1.0f, 1.0f, "%.2f");
          color("sunIlluminance", "Sun Illuminance");
          setting("rayleighScattering", "Air Scattering", 0.0005f, 0.0f, 0.1f, "%.4f /km");
          setting("mieScattering", "Dust Scattering", 0.0005f, 0.0f, 0.05f, "%.4f /km");
          setting("mieAbsorption", "Dust Absorption", 0.0005f, 0.0f, 0.05f, "%.4f /km");
          setting("ozoneAbsorption", "Ozone Absorption", 0.0001f, 0.0f, 0.05f, "%.5f /km");
          setting("ozoneLayerAltitude", "Ozone Layer Altitude", 0.5f, 0.0f, 50.0f, "%.1f km");
          setting("ozoneLayerWidth", "Ozone Layer Width", 0.5f, 1.0f, 30.0f, "%.1f km");
          setting("multiScatterPhysicalStrength", "Multiscatter Physical Strength", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("directionalLightRadianceScale", "Sun / Moon Light Scale", 0.01f, 0.0f, 10.0f, "%.2f");
          setting("radianceAutoScale", "Night Precision (Pre-exposure)");
          ImGui::TreePop();
        }
      }

      // These functions draw the Clouds tab.

      void showCloudQuality() {
        {
          static const int values[] = {0, 1, 2};
          static const char* names[] = {"High", "Medium", "Low"};
          choice("qualityLevel", "Sky Quality Level", values, names, 3);
        }
        {
          static const int values[] = {0, 1};
          static const char* names[] = {"Quality", "Performance"};
          choice("cloudPerformancePreset", "Performance Preset", values, names, 2);
        }
        setting("cloudSecondaryLutEnable", "Fast Cloud Reflections");
        {
          static const int values[] = {0, 1, 2, 3};
          static const char* names[] = {"Auto", "Full", "Quarter", "Sixteenth"};
          choice("cloudMarchRate", "March Rate", values, names, 4);
          const uint32_t stride = status.cloudMarchStride;
          if (status.ready)
            ImGui::TextDisabled("In use: %s", fork_hooks::translateUiText(stride >= 4u   ? "Sixteenth (4x4)"
                                                                          : stride == 2u ? "Quarter (2x2)"
                                                                                         : "Full"));
          RemixGui::SetTooltipToLastWidgetOnHover(
              "Auto marches sparsely only where it cannot show: native or DLSS Quality-like "
              "upscaling with at least 720 render lines get the quarter march, coarser "
              "upscaling the full rate.");
        }
        setting("cloudTemporalHistoryWeight", "Temporal History", 0.005f, 0.0f, 0.98f, "%.3f");
        {
          static const int values[] = {0, 2, 1, 3};
          static const char* names[] = {"One Pass", "Split", "Split, Cross-Tile", "Split, Cross-Tile, Full Precision"};
          choice("cloudQuarterMarchSchedule", "Quarter March Schedule", values, names, 4);
        }
        setting("cloudEmptyPixelSkip", "Skip Empty Pixels");
        setting("cloudMarchRayBudgetMillions", "March Ray Budget (Millions)", 0.05f, 0.0f, 8.0f, "%.2f");
        setting("cloudMarchEarlyExit", "Early Exit in Thick Cloud");
        setting("cloudTemporalStillSamples", "Still History (samples)", 0.5f, 1.0f, 1024.0f);
        setting("cloudSpatialDenoise", "Spatial Denoise", 0.01f, 0.0f, 1.0f, "%.2f");
        setting("cloudHistoryDepthTolerance", "Screen Reuse Depth Tolerance", 0.005f, 0.0f, 1.0f, "%.3f");
        {
          static const int values[] = {0, 1, 2};
          static const char* names[] = {"Every frame", "Half per frame", "Quarter per frame"};
          choice("cloudSecondaryLutInterleaveMode", "Cloud Reflection Interleave", values, names, 3);
        }
        {
          static const int values[] = {0, 2};
          static const char* names[] = {"Off", "Always"};
          choice("cloudDetailLodMode", "Cloud Detail LOD", values, names, 2);
        }
        setting("cloudDetailLodBias", "Detail LOD Bias", 0.05f, -3.0f, 3.0f, "%.2f");
        setting("cloudViewStepKm", "Cloud Sample Spacing", 0.01f, 0.0f, 4.0f, "%.2f km");
        setting("cloudViewSamplesMax", "Max Cloud Samples", 1.0f, 2.0f, 256.0f);
        setting("cloudViewSamples", "Base Cloud Samples", 1.0f, 1.0f, 32.0f);
        setting("nubis3AdaptiveStepKm", "Adaptive Step Floor", 0.001f, 0.0f, 0.2f, "%.3f km");
        setting("nvdfStepScale", "SDF Step Scale", 0.01f, 0.1f, 2.0f, "%.2f");
        setting("cloudLightingLodThreshold", "Lighting LOD", 0.002f, 0.0f, 0.25f, "%.3f");
        setting("cloudLightingLodByDistance", "Lighting LOD by Distance");
        setting("nubis3JitterAnimateKm", "Jitter Animation Distance", 1.0f, 0.0f, 1.0e9f, "%.0f km");
        setting("cloudVoxelGridRebakeGranularityKm", "Lighting Grid Re-bake Step", 0.01f, 0.0f, 10.0f, "%.2f km");
        if (ImGui::TreeNode("Profiling")) {
          {
            static const int values[] = {0, 9};
            static const char* names[] = {"Normal", "Reference path tracer"};
            choice("cloudProfilingMode", "Cloud Profiling", values, names, 2);
          }
          setting("cloudProfilingLog", "Log Cloud Timings");
          ImGui::TreePop();
        }
      }

      void showCloudsTab() {
        ImGui::TextWrapped("Shape the clouds here. Use placement to move the layer without shrinking its clouds.");
        setting("cloudEnabled", "Enable Clouds");
        if (!boolValue("cloudEnabled")) {
          ImGui::TextWrapped("Clouds are off. You can still prepare their settings below.");
        }
        setting("cloudCoverageMean", "Coverage", 0.01f, 0.0f, 1.0f, "%.2f");
        setting("cloudTypeMean", "Cloud Type (wispy - billowy)", 0.01f, 0.0f, 1.0f, "%.2f");
        setting("cloudDensity", "Density", 0.1f, 0.0f, 200.0f, "%.1f");
        color("cloudColor", "Cloud Color");

        if (ImGui::TreeNode("Placement & scale")) {
          setting("cloudBaseHeightMeters", "Layer Base Height", 10.0f, 0.0f, 12000.0f, "%.0f m");
          setting("cloudDepthMeters", "Layer Thickness", 50.0f, 50.0f, 8000.0f, "%.0f m");
          setting("worldScale", "World Scale", 0.005f, 0.01f, 10.0f, "%.3f");
          setting("cloudVerticalOffsetWorldUnits", "Cloud Vertical Offset (world units)", 10.0f, -1.0e8f, 1.0e8f,
                  "%.1f");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Shape & edges")) {
          setting("cloudCellSizeKm", "Cloud Cell Size", 0.05f, 0.5f, 6.0f, "%.2f km");
          setting("nvdfProfileDepthKm", "Profile Depth", 0.01f, 0.01f, 3.0f, "%.2f km");
          setting("nubis3ErosionStrength", "Erosion Strength", 0.02f, 0.0f, 2.0f, "%.2f");
          setting("cloudBodyBillowStrength", "Billow Strength", 0.02f, 0.0f, 3.0f, "%.2f");
          setting("cloudBodyBillowSizeKm", "Billow Size", 0.02f, 0.2f, 4.0f, "%.2f km");
          setting("cloudBodyBillowGain", "Billow Gain", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudCurlStrengthKm", "Curl Strength", 0.005f, 0.0f, 1.0f, "%.3f km");
          setting("cloudColumnTopVariation", "Top Variation", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudColumnTopShape", "Top Shape", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudColumnBaseVariation", "Base Variation", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudColumnFeather", "Column Feather", 0.01f, 0.0f, 1.0f, "%.2f");
          if (ImGui::TreeNode("Coverage & type fields")) {
            setting("cloudCoverageSpread", "Coverage Spread", 0.01f, 0.0f, 1.0f, "%.2f");
            setting("cloudCoverageNoiseScale", "Coverage Noise Scale", 0.0001f, 0.0f, 0.1f, "%.5f");
            setting("cloudTypeSpread", "Type Spread", 0.01f, 0.0f, 1.0f, "%.2f");
            setting("cloudTypeNoiseScale", "Type Noise Scale", 0.0001f, 0.0f, 0.1f, "%.5f");
            setting("nvdfNominalCoverage", "Nominal Coverage", 0.01f, 0.0f, 1.0f, "%.2f");
            setting("nvdfCoverageOffsetKm", "Coverage Offset", 0.01f, 0.0f, 2.0f, "%.2f km");
            setting("cloudNoiseTileKm", "Noise Tile", 0.1f, 1.0f, 100.0f, "%.1f km");
            setting("cloudHexTilingEnable", "Hex Tiling");
            ImGui::TreePop();
          }
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Lighting")) {
          setting("cloudPhaseG1", "Forward Scatter", 0.01f, 0.0f, 0.99f, "%.2f");
          setting("cloudMultiScatterOctaves", "Multi-Scatter Octaves", 0.1f, 1.0f, 8.0f);
          setting("cloudDiffuseSunStrength", "Diffuse Sun", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudSkyAmbientCloudOcclusionStrength", "Sky Ambient Occlusion", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudDiskAureole", "Sun / Moon Aureole");
          setting("cloudDropletDiameter", "Droplet Diameter", 0.1f, 5.0f, 50.0f, "%.1f um");
          RemixGui::SetTooltipToLastWidgetOnHover(
              "The glow around the sun and moons behind thin cloud (droplet diffraction): "
              "smaller droplets give a wider corona.");
          if (ImGui::TreeNode("Sun shadow octaves")) {
            setting("cloudSunOctaveCount", "Octave Count", 0.1f, 1.0f, 8.0f);
            setting("cloudSunOctaveA", "Octave A", 0.01f, 0.0f, 1.0f, "%.2f");
            setting("cloudSunOctaveB", "Octave B", 0.01f, 0.0f, 1.0f, "%.2f");
            setting("cloudSunOctaveC", "Octave C", 0.01f, 0.0f, 1.0f, "%.2f");
            ImGui::TreePop();
          }
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Ground shadows")) {
          setting("cloudShadowStrength", "Ground Shadow", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudVoxelShadowsEnable", "Cloud Shadows on Surfaces");
          setting("cloudShadowMapEnable", "Shadow Map");
          setting("cloudShadowMapWindowKm", "Shadow Map Window", 0.1f, 1.0f, 50.0f, "%.1f km");
          setting("cloudShadowMapRebakeDegrees", "Shadow Map Re-bake Step", 0.01f, 0.0f, 10.0f, "%.2f deg");
          setting("cloudShadowMapBakeRowsPerFrame", "Shadow Map Rows Per Frame", 1.0f, 8.0f, 256.0f);
          setting("cloudShadowMapMaxLagDegrees", "Shadow Map Max Lag", 0.01f, 0.0f, 10.0f, "%.2f deg");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Wind & motion")) {
          speedMs("cloudWindSpeed", "Wind Speed", 0.5f, 0.0f, 1000.0f);
          setting("cloudWindDirection", "Wind Direction", 1.0f, 0.0f, 360.0f, "%.1f deg");
          ImGui::Separator();
          speedMs("cloudEvolutionSpeed", "Rise Speed", 0.1f, 0.0f, 50.0f);
          speedMs("cloudBoilSpeed", "Shear Speed", 0.1f, 0.0f, 50.0f);
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Motion vectors")) {
          RemixGui::Checkbox("Cloud Motion Vectors###rtx.atmosphere.numos.cloudMotionVectors",
                             &RtxNumos::cloudMotionVectorsObject());
          RemixGui::SetTooltipToLastWidgetOnHover(
              "Pixels the clouds hide get the clouds' depth and motion vectors, so upscaling, "
              "ray reconstruction and frame generation move the clouds with the clouds rather "
              "than with the ground under them.");
          ImGui::BeginDisabled(!RtxNumos::cloudMotionVectors());
          RemixGui::DragFloat("Coverage Threshold###rtx.atmosphere.numos.cloudMotionVectorCoverage",
                              &RtxNumos::cloudMotionVectorCoverageObject(), 0.01f, 0.0f, 1.0f, "%.2f",
                              ImGuiSliderFlags_AlwaysClamp);
          RemixGui::SetTooltipToLastWidgetOnHover(
              "The cloud opacity from which a pixel takes the cloud's motion vectors and depth.");
          ImGui::EndDisabled();
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Second cloud layer")) {
          setting("cloudLayer2Enable", "Enable Layer 2");
          ImGui::BeginDisabled(!boolValue("cloudLayer2Enable"));
          setting("cloudLayer2BaseHeightMeters", "Layer 2 Altitude", 50.0f, 0.0f, 20000.0f, "%.0f m");
          setting("cloudLayer2DepthMeters", "Layer 2 Depth", 10.0f, 10.0f, 6000.0f, "%.0f m");
          setting("cloudLayer2CoverageMean", "Layer 2 Coverage", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudLayer2TypeMean", "Layer 2 Cloud Type", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudLayer2TypeSpread", "Layer 2 Type Spread", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("cloudLayer2DensityScale", "Layer 2 Density", 0.01f, 0.0f, 2.0f, "%.2f");
          color("cloudLayer2Albedo", "Layer 2 Albedo");
          setting("cloudLayer2FollowCamera", "Layer 2 Follows Camera");
          setting("cloudLayer2CameraOffsetMeters", "Layer 2 Camera Offset", 1.0f, -10000.0f, 10000.0f, "%.0f m");
          setting("cloudLayer2NoiseSeed", "Layer 2 Noise Seed", 1.0f, 0.0f, 100000.0f, "%.0f");
          ImGui::EndDisabled();
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Cirrus")) {
          setting("cloudCirrusEnable", "Enable Cirrus");
          setting("cloudCirrusCoverageMean", "Cirrus Cover");
          setting("cloudCirrusBaseHeightMeters", "Cirrus Altitude", 50.f, 0.f, 30000.f, "%.0f m");
          setting("cloudCirrusOpticalDepth", "Cirrus Optical Depth");
          setting("cloudCirrusStreakDirection", "Streak Direction");
          setting("cloudCirrusHaloStrength", "Halo Strength");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Quality & performance")) {
          showCloudQuality();
          ImGui::TreePop();
        }
      }

      // These functions draw the Haze tab.

      void showHazeTab() {
        showMistPolicy();
        ImGui::TextWrapped("Aerial perspective adds haze and depth to distant terrain, buildings, and clouds.");
        setting("aerialPerspective", "Enable Distance Haze");
        if (!boolValue("aerialPerspective")) {
          return;
        }
        if (status.ready) {
          ImGui::Text("Units Per Meter  %8.2f", status.unitsPerMeter);
          RemixGui::SetTooltipToLastWidgetOnHover("The game's measured scale, configured in Setup.");
        }
        setting("hazeWorldScale", "Haze World Scale", 0.005f, 0.01f, 10.0f, "%.3f");

        if (ImGui::TreeNode("Ground fog")) {
          setting("fogVisibilityMeters", "Fog Visibility", 10.0f, 0.0f, 100000.0f, "%.0f m");
          setting("fogBaseHeightMeters", "Fog Base Height", 1.0f, -10000.0f, 10000.0f, "%.0f m");
          setting("fogHeightFalloffMeters", "Fog Height Falloff", 1.0f, 1.0f, 10000.0f, "%.0f m");
          setting("fogAlbedo", "Fog Albedo", 0.01f, 0.0f, 1.0f, "%.2f");
          setting("fogAnisotropy", "Fog Anisotropy", 0.01f, -0.95f, 0.95f, "%.2f");
          setting("fogNearFadeMeters", "Fog Near Clear Zone", 1.0f, 0.0f, 1000.0f, "%.0f m");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Sun shadows")) {
          setting("aerialPerspectiveSceneShadow", "Scene Shadows");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Local lights")) {
          setting("aerialPerspectiveLocalLights", "Local Lights");
          ImGui::BeginDisabled(!boolValue("aerialPerspectiveLocalLights"));
          setting("aerialPerspectiveLocalLightIntensity", "Local Light Intensity", 0.05f, 0.0f, 100.0f, "%.2f");
          setting("aerialPerspectiveLocalLightWindow", "Local Light Range Window");
          setting("aerialPerspectiveLocalLightShadows", "Local Light Shadows");
          setting("aerialPerspectiveLocalLightCutoff", "Local Light Cutoff", 0.0005f, 0.0f, 1.0f, "%.4f");
          setting("aerialPerspectiveLocalLightMaxCount", "Local Light Budget", 1.0f, 0.0f, 4096.0f);
          ImGui::EndDisabled();
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Quality & scattering limits")) {
          {
            static const int values[] = {0, 1, 2};
            static const char* names[] = {"High", "Medium", "Low"};
            choice("qualityLevel", "Sky Quality Level", values, names, 3);
          }
          setting("aerialPerspectiveFroxelRangeMeters", "Near Field Range", 10.0f, 10.0f, 50000.0f, "%.0f m");
          setting("aerialPerspectiveFroxelSizePixels", "Froxel Size (pixels)", 0.1f, 2.0f, 64.0f);
          setting("aerialPerspectiveFroxelDepthSlices", "Depth Slices", 1.0f, 16.0f, 256.0f);
          setting("aerialPerspectiveHistoryFrames", "History Frames", 1.0f, 1.0f, 255.0f);
          setting("aerialPerspectiveMieAnisotropyMax", "Forward Scatter Cap", 0.01f, -1.0f, 1.0f, "%.2f");
          ImGui::TreePop();
        }
      }

      // These functions draw the Night tab.

      void showMoon(uint32_t index) {
        char title[32];
        std::snprintf(title, sizeof(title), fork_hooks::translateUiText("Moon %u"), index);
        if (!ImGui::TreeNode(reinterpret_cast<void*>(uintptr_t(index + 1)), "%s", title)) {
          return;
        }
        char key[64];
        auto moonKey = [&](const char* name) {
          std::snprintf(key, sizeof(key), "moon%u.%s", index, name);
          return key;
        };
        setting(moonKey("enabled"), "Enabled");
        setting(moonKey("angularDiameter"), "Angular Diameter", 0.01f, 0.05f, 30.0f, "%.3f deg");
        color(moonKey("color"), "Albedo Tint");
        setting(moonKey("elevation"), "Elevation", 0.1f, -90.0f, 90.0f, "%.1f deg");
        setting(moonKey("rotation"), "Rotation", 0.1f, 0.0f, 360.0f, "%.1f deg");
        setting(moonKey("phase"), "Phase", 0.005f, -1.0f, 1.0f, "%.3f");
        ImGui::TextDisabled("0 is new, 0.25 is first quarter, 0.5 is full and 0.75 is last quarter. A negative value "
                            "uses the sun direction.");
        ImGui::TreePop();
      }

      void showNightTab() {
        ImGui::TextWrapped(
            "The night is drawn at its physical brightness, times the Night Gain and the star and moon gains "
            "below. How bright it looks is otherwise the exposure's job (auto-exposure limits and compensation "
            "in the tonemapping settings).");
        setting("nightGainStops", "Night Gain", 0.05f, 0.0f, 16.0f, "%.2f stops");
        if (status.ready)
          ImGui::TextDisabled("In force: x%.3g (fades in through twilight)", double(status.nightGain));
        setting("starGainStops", "Star Gain", 0.05f, -16.0f, 16.0f, "%+.2f stops");
        setting("moonlightGainStops", "Moonlight Gain", 0.05f, -16.0f, 16.0f, "%+.2f stops");
        setting("moonDiscGainStops", "Moon Disc Gain", 0.05f, -16.0f, 16.0f, "%+.2f stops");
        if (status.ready)
          ImGui::TextDisabled("In force: stars x%.3g, moonlight x%.3g, moon discs x%.3g", double(status.starGain),
                              double(status.moonlightGain), double(status.moonDiscGain));
        if (ImGui::TreeNode("Stars")) {
          setting("nightSkyStars", "Stars and Milky Way");
          setting("starScintillation", "Twinkle", 0.01f, 0.0f, 4.0f, "%.2f");
          ImGui::TreePop();
        }
        if (ImGui::TreeNode("Moon")) {
          setting("realMoonEnabled", "Earth's Moon");
          setting("realMoonAngularDiameter", "Moon Size", 0.01f, 0.05f, 20.0f, "%.3f deg");
          ImGui::TextDisabled("Its place and phase follow the date: Sky > Day / night cycle > Season & location.");
          ImGui::TreePop();
        }
        if (ImGui::TreeNode("Game moons")) {
          for (uint32_t i = 0; i < numos::kMaxMoons; ++i) {
            showMoon(i);
          }
          ImGui::TreePop();
        }
      }

      // This draws the lightning settings of the Weather tab.

      void showLightning() {
        if (!ImGui::TreeNode("Lightning")) {
          return;
        }
        setting("lightningEnable", "Enable Lightning");
        ImGui::SameLine();
        if (ImGui::Button("Test Strike")) {
          numos::Renderer::requestLightningStrike();
        }
        RemixGui::SetTooltipToLastWidgetOnHover(
            "Fires one strike now, even at 0 strikes per minute. It needs Enable Lightning. "
            "A daytime in-cloud flash is barely visible, as real lightning is.");
        setting("lightningStrikesPerMinute", "Strikes Per Minute", 0.1f, 0.0f, 60.0f, "%.1f");
        setting("lightningLuminousIntensity", "Flash Intensity", 1.0e6f, 0.0f, 1.0e11f, "%.3g cd");
        setting("lightningSceneLight", "Light the Scene");
        setting("lightningRangeKm", "Max Strike Distance", 0.1f, 1.1f, 50.0f, "%.1f km");
        color("lightningColor", "Flash Color");
        ImGui::TreePop();
      }

      void showRayControls() {
        if (!ImGui::TreeNode("Sun rays"))
          return;
        RemixGui::Checkbox("Enable Sun Rays", &NumosSkyRays::enableObject());
        constexpr const char* qualityLabel = "Ray Quality";
        static RemixGui::ComboWithKey<int32_t> quality(
            qualityLabel, {{{-1, "Follow sky quality"}, {0, "High"}, {1, "Medium"}, {2, "Low"}}});
        quality.getKey(&NumosSkyRays::qualityObject());
        RemixGui::DragFloat("Ray Strength", &NumosSkyRays::strengthObject(), .02f, 0.f, 4.f, "%.2f", kClamp);
        RemixGui::DragFloat("Ray Range", &NumosSkyRays::rangeKmObject(), 1.f, 1.f, 400.f, "%.0f km", kClamp);
        RemixGui::DragInt("Ray Samples (0 = auto)", &NumosSkyRays::stepsObject(), 1.f, 0, 64, "%d", kClamp);
        RemixGui::DragFloat("Ray History Weight", &NumosSkyRays::historyWeightObject(), .01f, 0.f, .95f, "%.2f",
                            kClamp);
        constexpr const char* debugLabel = "Ray Diagnostic";
        static RemixGui::ComboWithKey<int32_t> debug(debugLabel, {{{0, "Off"},
                                                                   {1, "Removed light"},
                                                                   {2, "Unshadowed light"},
                                                                   {3, "Shadowed fraction"},
                                                                   {4, "March limits"}}});
        debug.getKey(&NumosSkyRays::debugViewObject());
        ImGui::TreePop();
      }

      void showMistPolicy() {
        constexpr const char* policyLabel = "Mist on the Map";
        static RemixGui::ComboWithKey<int32_t> policy(
            policyLabel, {{{0, "Enhanced mist"}, {1, "Remix fog near you"}, {2, "Use Remix when enabled"}}});
        policy.getKey(&RtxGlobalVolumetrics::volumetricsObject());
        if (RtxGlobalVolumetrics::volumetrics() == 2 && RtxGlobalVolumetrics::enable()) {
          ImGui::TextWrapped("Remix fog is active. Select Enhanced mist to use NUMOS haze throughout the scene.");
        }
      }

      void showRainbow() {
        if (!ImGui::TreeNode("Rainbow"))
          return;
        RemixGui::DragFloat("Sunlit Rain", &NumosRainbow::strengthObject(), .01f, 0.f, 4.f, "%.2f", kClamp);
        RemixGui::DragFloat("Rain Distance", &NumosRainbow::distanceMetersObject(), 1.f, 1.f, 20000.f, "%.0f m",
                            kClamp);
        RemixGui::DragFloat("Rain Depth", &NumosRainbow::depthMetersObject(), 1.f, 1.f, 20000.f, "%.0f m", kClamp);
        ImGui::TreePop();
      }

      bool containsNoCase(const std::string& text, const std::string& needle) {
        if (needle.empty()) {
          return true;
        }
        auto it = std::search(text.begin(), text.end(), needle.begin(), needle.end(),
                              [](char a, char b) { return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b)); });
        return it != text.end();
      }

      void showAllSettings() {
        static char filter[128] = {};
        ImGui::InputText("Search###NumosSettingsFilter", filter, sizeof(filter));
        RemixGui::SetTooltipToLastWidgetOnHover("Search by option key, label or description.");
        std::string lastMoon;
        for (size_t i = 0; i < NumosSettings::count(); ++i) {
          const auto& e = NumosSettings::entry(i);
          if (!e.option())
            continue;
          const auto& text = fieldText(*e.pInfo);
          const auto key = e.option()->getFullName();
          if (!containsNoCase(key, filter) && !containsNoCase(fork_hooks::translateUiText(text.label), filter) &&
              !containsNoCase(fork_hooks::translateUiText(text.help), filter))
            continue;
          const auto name = enhancedSky::settingName(e.pInfo->key);
          if (name.size() > 6 && name[5] == '.' && name.compare(0, 4, "moon") == 0 && lastMoon != name.substr(0, 5)) {
            lastMoon = name.substr(0, 5);
            ImGui::Text("Moon %u", unsigned(name[4] - '0'));
          }
          drawEntry(e, text.label, kAuto, kAuto, kAuto, nullptr, Kind::Auto);
        }
      }
      void showSetupTab() {
        setting("flipUpAxis", "Flip Up Axis");

        if (ImGui::TreeNode("Placement & scale")) {
          setting("unitsPerMeter", "Units Per Meter", 0.1f, 0.0f, 10000.0f, "%.2f");
          setting("worldScale", "World Scale", 0.005f, 0.01f, 10.0f, "%.3f");
          setting("hazeWorldScale", "Haze World Scale", 0.005f, 0.01f, 10.0f, "%.3f");
          setting("groundLevelAuto", "Ground Level: Auto");
          setting("groundSmoothingMeters", "Ground Smoothing", 50.0f, 100.0f, 50000.0f, "%.0f m");
          if (status.ready) {
            ImGui::Text("Ground level in use: %.1f (%s)", status.groundLevel,
                        fork_hooks::translateUiText(status.measuredGround ? "measured" : "configured"));
          }
          setting("groundLevelWorldUnits", "Ground Level (world units)", 10.0f, -1.0e6f, 1.0e6f, "%.1f");
          ImGui::BeginDisabled(!status.ready);
          if (ImGui::Button("Set to Here")) {
            // This is the game's own camera without free camera, or the integration's position while it overrides it.
            float height = status.viewerHeight;
            if (boolValue("useCameraWorldOverride")) {
              const auto* position = NumosSettings::findBySuffix("cameraWorldOverride");
              const auto here = position->pVec3Option->getCopy();
              height = RtxOptions::zUp() ? here.z : here.y;
            }
            if (const auto* e = NumosSettings::findBySuffix("groundLevelWorldUnits")) {
              if (e->pFloatOption) {
                RemixGui::CheckRtxOptionPopups(e->pFloatOption);
                e->pFloatOption->setDeferred(height);
              }
            }
          }
          ImGui::EndDisabled();
          RemixGui::SetTooltipToLastWidgetOnHover(
              "Use the current viewer height as atmospheric ground. Exit freecam and stand "
              "at normal ground level first.");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Camera override (advanced)")) {
          setting("useCameraWorldOverride", "Use Camera World Override");
          setting("cameraWorldOverride", "Camera World Override", 1.0f, -1.0e7f, 1.0e7f, "%.1f");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("Diagnostics")) {
          if (ImGui::Button("Signal World Change")) {
            RtxNumos::worldChangeCountObject().setDeferred(RtxNumos::worldChangeCount() + 1u);
          }
          RemixGui::SetTooltipToLastWidgetOnHover(
              "Changes rtx.atmosphere.numos.worldChangeCount, as a game integration does after a load. "
              "The automatic ground level is then measured again.");
          ImGui::SameLine();
          ImGui::Text("World changes: %u", RtxNumos::worldChangeCount());
          setting("cloudAnchorCutKm", "Anchor Cut Threshold", 0.05f, 0.0f, 50.0f, "%.2f km");
          setting("skyViewRebakeGranularityDeg", "Sky View Re-bake Step", 0.01f, 0.0f, 5.0f, "%.2f deg");
          setting("skyViewAltitudeRebakeGranularityKm", "Sky View Altitude Re-bake Step", 0.01f, 0.0f, 5.0f, "%.2f km");
          setting("skyLutCacheKeySplitEnable", "Split LUT Re-bake Keys");
          setting("cloudRenderRTEnable", "Screen Clouds");
          setting("debugDispatchCloudRender", "Dispatch Cloud Render");
          setting("debugDispatchCloudSkyTransmittance", "Dispatch Cloud Sky Transmittance");
          setting("debugDispatchSkyLuts", "Dispatch Sky LUTs");
          setting("debugEnableSkyMissShading", "Sky Miss Shading");
          ImGui::TreePop();
        }

        if (ImGui::TreeNode("All settings")) {
          showAllSettings();
          ImGui::TreePop();
        }
      }
      void showUserHaze() {
        showMistPolicy();
        userSetting("aerialPerspective", "Distance Haze",
                    "Adds haze, fog and sun shafts to the air between you and distant terrain, buildings and clouds. "
                    "It is the main sense of depth outdoors.");
        ImGui::BeginDisabled(!boolValue("aerialPerspective"));
        userSetting(
            "aerosolDensity", "Haze Amount",
            "How much dust and haze is in the air. 1 is typical. Higher values give a hazier, whiter sky, thicker "
            "haze over distant land and a larger glow around the sun.",
            0.01f, 0.0f, 10.0f, "%.2f");
        userSetting("hazeWorldScale", "Haze World Scale",
                    "Scale used to measure distance through haze. 1 is real size. A smaller scale puts more haze "
                    "between the camera and the same surface.",
                    0.005f, 0.01f, 10.0f, "%.3f");
        userSetting(
            "fogVisibilityMeters", "Ground Fog Visibility",
            "How far you can see through low-lying fog, in meters. Lower values give thicker fog: 50 is thick fog, "
            "1000 mist and 10000 light haze. 0 turns the ground fog off.",
            10.0f, 0.0f, 100000.0f, "%.0f m");
        userSetting(
            "aerialPerspectiveSceneShadow", "Sun Shafts",
            "Lets buildings, trees and doorways shadow the haze. This gives sun shafts and keeps interiors from "
            "filling with sunlit haze. It costs some GPU time.");
        userSetting(
            "aerialPerspectiveLocalLights", "Light Glow in Haze",
            "Lets lamps, fires, muzzle flashes and other lights glow in the nearby haze. It costs more GPU time "
            "where many lights are close together on screen.");
        ImGui::EndDisabled();
      }

      void showUserNight() {
        userSetting("nightGainStops", "Night Brightness",
                    "Brightens the night: moonlight, starlight and the night sky, together. 0 is physically correct, "
                    "which looks darker on a screen than to your eyes at night. Each step of 1 doubles the brightness. "
                    "Sunlight, sunsets and your own lights are not changed.",
                    0.05f, 0.0f, 10.0f, "+%.1f");
        userSetting(
            "starGainStops", "Star Brightness",
            "Brightens or dims the stars and the Milky Way on top of Night Brightness, without changing the moon. "
            "Each step of 1 doubles the brightness. Daylight is not changed.",
            0.05f, -8.0f, 8.0f, "%+.1f");
        userSetting(
            "moonlightGainStops", "Moonlight Brightness",
            "Brightens or dims the moon's light on the world and the sky, on top of Night Brightness. Lower it if "
            "the moon is too strong next to the stars. Daylight is not changed.",
            0.05f, -8.0f, 8.0f, "%+.1f");
        userSetting(
            "moonDiscGainStops", "Moon Disc Brightness",
            "Brightens or dims only the moon you see in the sky, not its light, so a blown-out moon can be tamed "
            "without darkening the night.",
            0.05f, -8.0f, 8.0f, "%+.1f");
      }

      void showUserClouds() {
        userSetting("cloudEnabled", "Clouds", "Draws volumetric clouds in the sky.");
        ImGui::BeginDisabled(!boolValue("cloudEnabled"));
        userSetting("cloudCoverageMean", "Cloud Coverage",
                    "How much of the sky is covered by cloud, from 0 (clear) to 1 (overcast).", 0.01f, 0.0f, 1.0f,
                    "%.2f");
        userSetting("cloudDensity", "Cloud Density",
                    "How thick and opaque the clouds are. Higher values give darker, more solid clouds.", 0.1f, 0.0f,
                    200.0f, "%.1f");
        userSetting("cloudTypeMean", "Cloud Type",
                    "The kind of cloud, from 0 to 1: 0 is flat layered cloud, 0.5 broken lumpy cloud and 1 tall, puffy "
                    "cumulus.",
                    0.01f, 0.0f, 1.0f, "%.2f");
        userSetting("cloudShadowStrength", "Cloud Shadows",
                    "How strongly clouds shade the ground and the air below them, from 0 (no cloud shadows) to 1 "
                    "(physical).",
                    0.01f, 0.0f, 1.0f, "%.2f");
        {
          static const int values[] = {0, 1};
          static const char* names[] = {"Quality", "Performance"};
          userChoice(
              "cloudPerformancePreset", "Cloud Quality",
              "Quality draws the clouds' fine detail and sun shadows in full. Performance is faster: it uses a "
              "simpler sun shadow, so fine detail is softer and cloud tops look slightly brighter when the sun is low.",
              values, names, 2);
        }
        {
          static const int values[] = {0, 1, 2, 3};
          static const char* names[] = {"Auto", "Full", "Quarter", "Sixteenth"};
          userChoice(
              "cloudMarchRate", "Cloud Resolution",
              "How many cloud pixels are traced each frame. The rest are rebuilt from their neighbors and earlier "
              "frames. Auto chooses from your resolution and upscaling. Full traces every pixel and costs the most. "
              "Quarter costs about a quarter and looks the same when the view is still. Sixteenth is the cheapest, "
              "but noisy and soft in motion.",
              values, names, 4);
        }
        ImGui::EndDisabled();
      }
    };
  } // namespace

  void showNumosDeveloperPages(DxvkContext* ctx) {
    RtxOptionLayerTarget target(RtxOptionEditTarget::RuntimeApi);
    Pages page(ctx);
    companionNote();
    page.weatherNote();
    if (page.status.shaderFailure)
      ImGui::TextWrapped(
          "NUMOS shaders could not be loaded. Check the Remix log and the numos folder beside d3d9.dll.");
    if (!ImGui::BeginTabBar("NumosPages", ImGuiTabBarFlags_FittingPolicyScroll))
      return;
    if (ImGui::BeginTabItem("Sky")) {
      page.showSkyTab();
      page.showRayControls();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Clouds")) {
      page.showCloudsTab();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Haze")) {
      page.showHazeTab();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Night")) {
      page.showNightTab();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Weather")) {
      if (page.status.ready)
        ImGui::Text("Current weather: %s", fork_hooks::translateUiText(presetLabel(page.status.preset)));
      if (ImGui::Button("Weather presets"))
        presetWindowOpen = true;
      page.showLightning();
      page.showRainbow();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Setup")) {
      page.showSetupTab();
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }

  void showNumosGraphicsSettings(DxvkContext* ctx) {
    RtxOptionLayerTarget target(RtxOptionEditTarget::RuntimeApi);
    Pages page(ctx);
    companionNote();
    page.weatherNote();
    ImGui::TextSeparator("Night Settings", 10.f);
    page.showUserNight();
    ImGui::TextSeparator("Haze Settings", 10.f);
    page.showUserHaze();
    ImGui::TextSeparator("Cloud Settings", 10.f);
    page.showUserClouds();
  }

  void showNumosPresetWindow(DxvkContext* ctx, bool developerMenu) {
    if (!presetWindowOpen)
      return;
    if (!developerMenu || ctx->getCommonObjects()->skyMode() != SkyMode::Enhanced) {
      presetWindowOpen = false;
      return;
    }
    RtxOptionLayerTarget target(RtxOptionEditTarget::RuntimeApi);
    ImGui::SetNextWindowSize(ImVec2(34.f * ImGui::GetFontSize(), 0.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Weather presets###NumosBuiltinWeather", &presetWindowOpen, ImGuiWindowFlags_NoSavedSettings)) {
      companionNote();
      auto& option = NumosWeather::presetObject();
      const auto current = enhancedSky::findPreset(option.getCopy());
      {
        const char* presetTooltip =
            "Choose Custom settings to use the current sky controls without a built-in weather preset.";
        RemixGui::RtxOptionUxWrapper wrapper(&option, presetTooltip);
        if (ImGui::BeginCombo("Built-in weather", presetLabel(current))) {
          using P = numos::WeatherPreset;
          for (int i = -1; i < int(P::Count); ++i) {
            const auto which = i < 0 ? P::Count : P(i);
            if (ImGui::Selectable(presetLabel(which), current == which)) {
              RemixGui::CheckRtxOptionPopups(&option);
              option.setDeferred(which == P::Count ? "" : numos::weatherPresetName(which));
            }
            if (current == which)
              ImGui::SetItemDefaultFocus();
          }
          ImGui::EndCombo();
        }
      }
      RemixGui::Checkbox("Follow game weather", &NumosWeather::followGameObject());
      RemixGui::DragFloat("Weather transition", &NumosWeather::transitionSecondsObject(), .1f, 0.f, 600.f, "%.1f s",
                          kClamp);
      const auto incoming = NumosWeather::gameWeather.getCopy();
      if (!incoming.empty())
        ImGui::Text("Game weather: %s", gameWeatherLabel(incoming));
      const auto outgoing = NumosWeather::gameWeatherOutgoing.getCopy();
      const float blend = NumosWeather::gameWeatherBlend();
      if (NumosWeather::followGame() && !incoming.empty() && !outgoing.empty() && blend >= 0.f) {
        ImGui::Text("Transition from %s: %.0f%%", gameWeatherLabel(outgoing), std::clamp(blend, 0.f, 1.f) * 100.f);
      }
    }
    ImGui::End();
  }
  namespace {
    // This checkbox means "show the catalogue". It and the companion edit one
    // source choice, so an old weather setting cannot leave both skies off.
    void Pages::drawBoolean(const NumosSettings::Entry& e, bool weather, const char* label, const char* help, bool shown) {
      if (e.pInfo->key != "rtx.atmosphere.nightSkyStars") {
        widget(weather, e.pBoolOption, shown, help, [&](bool& v) { return RemixGui::Checkbox(label, &v); });
        return;
      }
      auto& image = RtxNumos::nightSkyImageObject();
      widget(false, &image, image.get(), help, [&](bool& useImage) {
        bool catalogue = !useImage;
        if (!RemixGui::Checkbox(label, &catalogue)) return false;
        useImage = !catalogue;
        return true;
      });
    }
  }
} // namespace dxvk
