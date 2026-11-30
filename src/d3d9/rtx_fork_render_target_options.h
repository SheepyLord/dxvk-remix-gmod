#pragma once

#include "../dxvk/rtx_render/rtx_option.h"

namespace dxvk {
  struct D3D9RenderTargetOptions {
    RTX_OPTION("rtx", bool, deferGameRenderTargetMemory, true, "Allocate eligible game render target and depth stencil images on first use. Read when each target is created.");
    RTX_OPTION("rtx", bool, logGameRenderTargetUse, false, "Log the size and first frame and count of each use of game render targets and depth stencils every ten seconds. Enable before creation to include a target.");
  };
}
