/*
 * Copyright (c) 2026 native-loader contributors.
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <cmath>
#include "rtx_materials.h"

namespace dxvk {
  // Called after ordinary alpha translation. Explicit replacement alpha and forced
  // cutout/hair categories remain authoritative; ordinary opaque draws stay opaque.
  inline void applyMmdAlphaState(RtSurface::AlphaState& state, bool tagged,
                                bool useLegacyAlphaState, bool forceAlphaTest, float cutoff) {
    if (!tagged || !useLegacyAlphaState || forceAlphaTest || state.isFullyOpaque) {
      return;
    }
    if (!std::isfinite(cutoff)) {
      cutoff = 0.5f;
    }
    cutoff = std::clamp(cutoff, 0.f, 1.f);
    state.isMmdAlpha = true;
    // Every value 0..2048 is exactly representable in the shader's float16_t.
    state.mmdAlphaCutoff = uint16_t(std::round(cutoff * 2048.f));
    if (state.alphaTestType != AlphaTestType::kAlways) {
      // Capture metadata retains its byte reference; the live surface uses the exact cutoff.
      state.alphaTestReferenceValue = uint8_t(cutoff * 255.f);
    }
  }

  // The MMD alpha rule a draw used: 0 for none, else a flag bit and the fixed-point cutoff.
  inline uint32_t mmdAlphaKey(const RtSurface::AlphaState& state) {
    return state.isMmdAlpha ? (1u << 16) | state.mmdAlphaCutoff : 0u;
  }

  // A changed rule is a changed material for the denoisers (which then discard the pixels' history).
  // Compare only the first draw of consecutive frames of an instance that existed before: a new
  // instance, or a later draw merged into this frame's alpha state, changed nothing. Comparing the
  // merged state flagged Model Hotloader characters every frame (R8, 2026-11-01): full-character
  // noise that DLSS Ray Reconstruction showed most.
  inline bool mmdAlphaChanged(bool seenBefore, uint32_t previousKey, uint32_t key) {
    return seenBefore && previousKey != key;
  }
}
