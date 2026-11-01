/*
* Copyright (c) 2026 native-loader contributors. All rights reserved.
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

#include "rtx/utility/shader_types.h"

#ifdef __cplusplus
namespace dxvk {
#endif

// Material indices use 21 bits. The other byte is the DLSS mask's constant alpha.
// XOR preserves the old 0xff alpha byte when the optional intensity is zero.
inline uint32_t packAdaptiveEmissionIndex(uint32_t index, uint32_t halfBits) {
  return (index & 0x00ffffffu) | ((halfBits & 0xffu) << 24);
}

inline uint32_t packAdaptiveEmissionMask(uint32_t mask, uint32_t halfBits) {
  return (mask & 0x00ffffffu) | (((halfBits >> 8) ^ 0xffu) << 24);
}

inline uint32_t unpackAdaptiveEmissionBits(uint32_t index, uint32_t mask) {
  return (index >> 24) | (((mask >> 24) ^ 0xffu) << 8);
}

inline uint32_t unpackAdaptiveEmissionIndex(uint32_t index) {
  return index & 0x00ffffffu;
}

inline uint32_t unpackAdaptiveEmissionMask(uint32_t mask) {
  return mask | 0xff000000u;
}

inline float adaptiveEmissionLuminance(bool useAutoExposure, float adaptedYf, float fallback,
                                     float minimum, float maximum) {
  const float lower = minimum > 0.0f ? minimum : 0.0f;
  const float upper = maximum > lower ? maximum : lower;
  const float luminance = useAutoExposure ? adaptedYf : fallback;
  const float clampedLower = luminance > lower ? luminance : lower;
  return clampedLower < upper ? clampedLower : upper;
}

inline float adaptiveEmissionIntensity(float fixedIntensity, float adaptiveIntensity,
                                     bool enabled, float scaleLuminance) {
  return enabled && adaptiveIntensity > 0.0f ? adaptiveIntensity * scaleLuminance : fixedIntensity;
}

#ifdef __cplusplus
}
#endif

