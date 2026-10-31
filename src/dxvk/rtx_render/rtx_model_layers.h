/*
 * Copyright (c) 2026, NVIDIA CORPORATION. All rights reserved.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "rtx_option.h"

namespace dxvk {
  class RtxModelLayers {
    RTX_OPTION_ARGS("rtx.gmod", bool, ignoreOutlineMeshes, true,
      "Hide inverted outline shells that can cover or darken the model.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", fast_unordered_set, ignoredOutlineTextures, {},
      "Outline textures hidden by the GMod companion for this session. Other texture categories are unchanged.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", fast_unordered_set, importedModelSmoothNormalTextures, {},
      "Imported model textures whose normals are recalculated for this session. Saved smooth-normal tags are preserved.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
  };
}
