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

// R13: the replacement texture budget under real memory pressure, and when a material's preload
// gives way. Pure, for the unit tests.

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace dxvk {

  struct TextureBudgetPressure {
    bool    known = false;   // the driver reported a budget for the heap textures live on
    int64_t budgetMib = 0;   // the driver's live budget of the largest device-local heap
    int64_t usedMib = 0;     // the process's use of that heap, less DXVK's free chunk space
    int64_t textureMib = 0;  // replacement textures (RTXMaterialTexture) resident now

    int64_t headroomMib() const {
      return budgetMib - usedMib;
    }

    // Kept free below the driver's budget: 2 % of it, at least 256 MiB.
    int64_t marginMib() const {
      return std::max<int64_t>(256, budgetMib / 50);
    }
  };

  // -1 while the margin is free: the configured budget applies unchanged. Otherwise the most
  // the replacement textures may hold: their current size within the margin (no growth), and
  // their size less the overflow and the margin when the driver holds the process over budget.
  inline int64_t textureBudgetPressureLimitMib(const TextureBudgetPressure& pressure, int64_t minimumMib) {
    if (!pressure.known) {
      return -1;
    }
    const int64_t headroom = pressure.headroomMib();
    const int64_t margin = pressure.marginMib();
    if (headroom >= margin) {
      return -1;
    }
    const int64_t limit = headroom >= 0 ? pressure.textureMib : pressure.textureMib + headroom - margin;
    return std::max(limit, minimumMib);
  }

  // The limit above is for all replacement textures. The budget pass can only shrink those that
  // stream, so under pressure they get the limit less what pinned textures hold (-1: no limit).
  inline int64_t streamedTextureLimitMib(int64_t limitMib, int64_t pinnedMib, int64_t minimumMib) {
    return limitMib < 0 ? -1 : std::max(limitMib - pinnedMib, minimumMib);
  }

  // A USD material's preloaded texture (preload_textures) is pinned at all its mips, which the
  // budget above never touches. It stays so while memory is free. Under real pressure (the limit
  // above applies), one that no instance has drawn for kPreloadIdleMs gives way: it streams like
  // any texture and drops to its smallest mip. Remix drops an instance one frame after its last
  // draw, so the wait keeps a character the camera turned away from for a moment whole. As soon as
  // an instance draws it, it is preloaded again.
  enum class PreloadPinChange { Keep, Release, Restore };
  constexpr int64_t kPreloadIdleMs = 10000;

  // A texture is in use ("drawn") while an instance's material retains it, or while something
  // tracks it in the texture cache without retaining it: the terrain baker samples its source
  // textures through the cache every frame it bakes, but the baked instance binds the baker's
  // own material. Tracking in this frame or the two before counts.
  constexpr uint32_t kNeverTracked = UINT32_MAX;
  inline bool textureInUse(int32_t refCount, uint32_t lastTrackedFrame, uint32_t currentFrame) {
    return refCount > 0 || (lastTrackedFrame != kNeverTracked && currentFrame - lastTrackedFrame <= 2);
  }

  // undrawnMs: how long no instance has drawn the texture (INT64_MAX if it never was drawn).
  inline PreloadPinChange preloadPinChange(bool underPressure, bool pinned, bool drawn, int64_t undrawnMs) {
    if (pinned) {
      return underPressure && !drawn && undrawnMs >= kPreloadIdleMs ? PreloadPinChange::Release : PreloadPinChange::Keep;
    }
    return drawn ? PreloadPinChange::Restore : PreloadPinChange::Keep;
  }

  // R13-F: a material's preload waits for the material's first draw instead of loading every mip
  // when its mod loads (rtx.texturemanager.preloadOnFirstDraw). Until then it holds its smallest
  // mips, as a streamed texture does; the frame that first draws it pins it and loads every mip
  // synchronously, before that frame renders. Other preloads (dome lights, the Remix API's),
  // textures too large for the streaming staging buffer, and every texture while
  // rtx.texturemanager.neverDowngradeTextures is on load whole with the mod, as before.
  inline bool preloadWaitsForFirstDraw(bool enabled, bool materialPreload, bool mustLoadWhole, bool neverDowngrade) {
    return enabled && materialPreload && !mustLoadWhole && !neverDowngrade;
  }

  // R19 (F-03): how strongly a preloadTextureAsset request holds its texture's mips, weakest first.
  // The asset cache gives every request for a file the texture made for the first one, so a material
  // that preloads can get a texture another material made to stream. The texture takes the strongest
  // request its users made: a stronger one raises ManagedTexture::m_preloadRequest (from any thread),
  // and the texture's next addTexture (render thread) loads it as that preload.
  enum class PreloadStrength : uint8_t {
    Streamed = 0,     // no preload: sampler feedback streams it
    AtFirstDraw = 1,  // a material's preload, whole from the material's first draw (R13-F)
    Yielding = 2,     // a material's preload, whole from its mod's load, giving way under pressure (R13)
    Pinned = 3,       // dome lights, the Remix API, textures too large to stream: whole for good
  };

  inline PreloadStrength preloadStrength(bool forceLoad, bool preloadYields, bool waitsForFirstDraw, bool mustLoadWhole) {
    if (mustLoadWhole || (forceLoad && !preloadYields)) {
      return PreloadStrength::Pinned;
    }
    if (!forceLoad) {
      return PreloadStrength::Streamed;
    }
    return waitsForFirstDraw ? PreloadStrength::AtFirstDraw : PreloadStrength::Yielding;
  }

  // Raises request to strength unless it is already as strong; never lowers it.
  inline void raisePreloadRequest(std::atomic<uint8_t>& request, PreloadStrength strength) {
    uint8_t current = request.load(std::memory_order_relaxed);
    while (current < uint8_t(strength) &&
           !request.compare_exchange_weak(current, uint8_t(strength), std::memory_order_release, std::memory_order_relaxed)) {
    }
  }

}
