/* Copyright (c) 2026 native-loader contributors. SPDX-License-Identifier: MIT */
#pragma once

// Dst * (premultipliedColor + 1 - alpha) transmits 1 - alpha + luminance(color).
#ifdef __cplusplus
constexpr
#endif
float legacyPremultipliedFilterOpacity(float alpha, float luminance) {
  const float opacity = alpha - luminance;
  return opacity < 0.0f ? 0.0f : (opacity > 1.0f ? 1.0f : opacity);
}
