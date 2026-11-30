#pragma once

#include <d3d9.h>

namespace dxvk {
  enum class D3D9TargetBacking { Immediate, AllowDeferral };

  inline bool canDeferGameTarget(D3D9TargetBacking backing, D3DRESOURCETYPE type,
                                 D3DPOOL pool, DWORD usage, bool backBuffer, bool shared) {
    return backing == D3D9TargetBacking::AllowDeferral && !backBuffer && !shared &&
      pool == D3DPOOL_DEFAULT && (usage == D3DUSAGE_RENDERTARGET || usage == D3DUSAGE_DEPTHSTENCIL) &&
      (type == D3DRTYPE_SURFACE || type == D3DRTYPE_TEXTURE || type == D3DRTYPE_CUBETEXTURE);
  }
}
