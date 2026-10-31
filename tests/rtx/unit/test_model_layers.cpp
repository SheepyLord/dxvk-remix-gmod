/*
 * Copyright (c) 2026, NVIDIA CORPORATION. All rights reserved.
 * SPDX-License-Identifier: MIT
 */
#include <iostream>
#include "../../../src/dxvk/rtx_render/rtx_model_layers.h"
#include "../../../src/dxvk/rtx_render/rtx_types.h"
#include "../../../src/dxvk/rtx_render/rtx_materials.h"

namespace dxvk {
  Logger Logger::s_instance("test_model_layers.log");
}

namespace {
  // An opaque model draw with D3DCULL_CW: the shape of an inverted outline shell.
  dxvk::DrawCallState frontCulledDraw() {
    dxvk::DrawCallState drawCall;
    drawCall.modifyGeometryData().cullMode = VK_CULL_MODE_FRONT_BIT;
    drawCall.cameraType = dxvk::CameraType::Main;
    return drawCall;
  }

  bool hidden(const dxvk::DrawCallState& drawCall) {
    return dxvk::RtxModelLayers::isIgnoredOutline(drawCall, dxvk::MaterialDataType::Opaque);
  }
}

int main() {
  using namespace dxvk;
  RtxOptionLayer::initializeSystemLayers();
  const auto* user = RtxOptionLayer::getUserLayer();
  const auto* derived = RtxOptionLayer::getDerivedLayer();
  if (!user || !derived || user == derived ||
      RtxModelLayers::ignoredOutlineTexturesObject().getTargetLayer(user) != derived ||
      RtxModelLayers::ignoreOutlineMeshesObject().getTargetLayer(user) != derived ||
      !(RtxModelLayers::ignoredOutlineTexturesObject().getFlags() & RtxOptionFlags::InvalidatesDrawcallTranslation) ||
      !(RtxModelLayers::ignoreOutlineMeshesObject().getFlags() & RtxOptionFlags::InvalidatesDrawcallTranslation)) {
    std::cerr << "Outline controls must invalidate cached draws and remain outside persistent user settings\n";
    return 1;
  }

  // Draws that cull clockwise for a reason of their own keep their front faces and stay visible.
  const DrawCallState shell = frontCulledDraw();
  DrawCallState backCulled = frontCulledDraw();
  backCulled.modifyGeometryData().cullMode = VK_CULL_MODE_BACK_BIT;
  DrawCallState viewModel = frontCulledDraw();
  viewModel.cameraType = CameraType::ViewModel;
  DrawCallState mirrored = frontCulledDraw();
  mirrored.modifyTransformData().objectToWorld[0].x = -1.f;
  DrawCallState ownCulling = frontCulledDraw();
  ownCulling.modifyGeometryData().forceCullBit = true;
  if (!hidden(shell) || RtxModelLayers::isIgnoredOutline(shell, MaterialDataType::Translucent) ||
      hidden(backCulled) || hidden(viewModel) || hidden(mirrored) || hidden(ownCulling)) {
    std::cerr << "The outline rule must hide only front-culled opaque shells, not view models, mirrored geometry "
                 "or replacements with their own culling\n";
    return 1;
  }
  RtxModelLayers::ignoreOutlineMeshesObject().setImmediately(false);
  if (hidden(shell)) {
    std::cerr << "Turning rtx.gmod.ignoreOutlineMeshes off must stop the outline rule\n";
    return 1;
  }
  std::cout << "Outline option lifetime and outline rule tests passed\n";
  return 0;
}
