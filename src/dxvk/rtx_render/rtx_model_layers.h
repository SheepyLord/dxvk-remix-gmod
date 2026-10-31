/*
 * Copyright (c) 2026, NVIDIA CORPORATION. All rights reserved.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "rtx_option.h"

namespace dxvk {
  struct DrawCallState;
  enum class MaterialDataType;

  class RtxModelLayers {
  public:
    // Whether ignoreOutlineMeshes hides this draw as an inverted outline shell: an opaque model draw
    // that culls its front faces (D3DCULL_CW) without a reason of its own. View models (flipped
    // SWEP.ViewModelFlip weapons and their hands), mirrored geometry (a negative determinant in its
    // object or bone transform) and replacement meshes that set their own culling draw their real
    // front faces that way and stay visible. Defined in rtx_instance_manager.cpp.
    static bool isIgnoredOutline(const DrawCallState& drawCall, MaterialDataType materialType);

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
