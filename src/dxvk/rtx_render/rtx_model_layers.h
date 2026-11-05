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
    RTX_OPTION_ARGS("rtx.gmod", std::string, eyeWhiteAliases, "",
      "Session-only eye-white proxy=original texture hash pairs. Original mod materials take precedence over automatic albedo emission.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", bool, automaticEyeWhites, true,
      "Apply scene-adaptive albedo emission to registered eye-white proxies without a replacement material.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", float, eyeWhiteBrightness, 1.f,
      "Session-only brightness multiplier (0..2) for all scene-adaptive emission: automatic eye whites and every material with emissive_adaptive_intensity (in the GMod package, the eye materials).",
      args.flags = RtxOptionFlags::NoSave);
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
    RTX_OPTION_ARGS("rtx", fast_unordered_set, mmdAlphaTextures, {},
      "Textures using MMD alpha: a fixed cutout reference and opaque blended texels at or above mmdAlphaCutoff. Explicit replacement alpha and forced cutouts take precedence.",
      args.flags = RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx.gmod", fast_unordered_set, mmdAlphaTexturesForSession, {},
      "Model Hotloader alpha textures for this session, joined with the saved rtx.mmdAlphaTextures category.",
      args.flags = RtxOptionFlags::NoSave | RtxOptionFlags::InvalidatesDrawcallTranslation);
    RTX_OPTION_ARGS("rtx", float, mmdAlphaCutoff, 0.5f,
      "MMD alpha cutoff, clamped to 0..1 and rounded to 1/2048 for the surface and opacity micromap cache. Default 0.5 is exact.",
      args.flags = RtxOptionFlags::InvalidatesDrawcallTranslation);
  };
}
