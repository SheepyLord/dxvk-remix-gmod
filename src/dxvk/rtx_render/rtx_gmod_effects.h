/*
 * Copyright (c) 2026 native-loader contributors.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "rtx_option.h"

namespace dxvk {
  class RtxGmodEffects {
  public:
    RTX_OPTION_ARGS("rtx.gmod", fast_unordered_set, particleTexturesForSession, {},
      "Particle textures observed by the GMod companion for this session, joined with saved particle categories.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", fast_unordered_set, decalTexturesForSession, {},
      "Decal textures observed by the GMod companion for this session, joined with saved decal categories.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", fast_unordered_set, legacyEffectTexturesForSession, {},
      "GMod blended effect meshes whose vertex color and texture factor encode effect color and opacity, rather than baked world lighting.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
  };
}
