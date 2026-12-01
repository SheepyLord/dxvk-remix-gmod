/* SPDX-License-Identifier: MIT */
#pragma once

#include <utility>

#include "../dxvk/rtx_render/rtx_types.h"

namespace dxvk {

  struct D3D9DrawPacket : DrawCallState {
    // Travel with the packet so a live switch between push and pop applies to the next draw.
    bool transferResources = false;

    D3D9DrawPacket& operator=(D3D9DrawPacket&& source) {
      transferResources = source.transferResources;
      if (transferResources) {
        DrawCallState::operator=(std::move(source));
      } else {
        DrawCallState::operator=(source);
      }
      return *this;
    }
  };

}
