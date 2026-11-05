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
#include "../../../src/dxvk/rtx_render/rtx_texture_budget.h"

#include <cstdlib>
#include <iostream>

int main() {
  using namespace dxvk;
  const auto check = [](bool passed, const char* message) {
    if (!passed) {
      std::cerr << message << '\n';
      std::exit(1);
    }
  };

  TextureBudgetPressure p;
  check(textureBudgetPressureLimitMib(p, 32) == -1, "Without a driver budget the configured budget applies");

  // The lag report's field numbers (MiB): budget 29,770, process use 32,170 less ~1,300 free chunk
  // space, replacement textures 10,320.
  p = { true, 29770, 32170 - 1300, 10320 };
  check(p.marginMib() == 595, "The margin is 2 % of the budget on a large card");
  check(textureBudgetPressureLimitMib(p, 32) == 10320 - 1100 - 595,
        "Over the budget, textures give back the overflow and the margin");

  // Free memory (a 16 GB card using 8 GB): no limit, the configured budget is unchanged.
  p = { true, 16000, 8000, 3000 };
  check(textureBudgetPressureLimitMib(p, 32) == -1, "Free memory never limits the configured budget");
  // Exactly the margin free: still unchanged.
  p = { true, 16000, 16000 - 320, 3000 };
  check(textureBudgetPressureLimitMib(p, 32) == -1, "A free margin keeps the configured budget");
  // Inside the margin: textures may keep what they hold but not grow.
  p = { true, 16000, 15900, 3000 };
  check(textureBudgetPressureLimitMib(p, 32) == 3000, "Within the margin textures stop growing");
  // A small card: the margin is at least 256 MiB.
  p = { true, 7000, 6900, 1000 };
  check(p.marginMib() == 256 && textureBudgetPressureLimitMib(p, 32) == 1000, "Small cards keep 256 MiB free");
  // Far over the budget with few textures: never below the minimum.
  p = { true, 7000, 12000, 500 };
  check(textureBudgetPressureLimitMib(p, 32) == 32, "The limit never goes below the minimum budget");

  // Streamed textures get the limit less what pinned ones hold.
  check(streamedTextureLimitMib(-1, 9000, 32) == -1, "No limit while memory is free");
  check(streamedTextureLimitMib(8625, 6000, 32) == 2625, "Pinned textures take their share of the limit");
  check(streamedTextureLimitMib(4000, 6000, 32) == 32, "Never below the minimum when pinned ones exceed it");

  // A material's preload: kept while memory is free, given up under pressure only while no
  // instance draws it, and preloaded again as soon as one does.
  using C = PreloadPinChange;
  constexpr int64_t never = INT64_MAX;
  check(preloadPinChange(false, true, false, never) == C::Keep, "Free memory keeps an undrawn preload");
  check(preloadPinChange(false, true, true, 0) == C::Keep, "Free memory keeps a drawn preload");
  check(preloadPinChange(true, true, false, never) == C::Release, "Pressure releases a preload never drawn");
  check(preloadPinChange(true, true, false, kPreloadIdleMs) == C::Release, "Pressure releases a preload undrawn for the idle time");
  check(preloadPinChange(true, true, false, kPreloadIdleMs - 1) == C::Keep, "A preload drawn a moment ago stays whole");
  check(preloadPinChange(true, true, true, 0) == C::Keep, "Pressure keeps a drawn preload whole");
  check(preloadPinChange(true, false, false, never) == C::Keep, "A released preload stays released while undrawn");
  check(preloadPinChange(false, false, false, never) == C::Keep, "Free memory does not reload an undrawn released preload");
  check(preloadPinChange(true, false, true, 0) == C::Restore, "A drawn released preload is preloaded again under pressure");
  check(preloadPinChange(false, false, true, 0) == C::Restore, "A drawn released preload is preloaded again");

  // In use: retained by an instance, or tracked without a retain (the terrain baker) in this frame
  // or the two before.
  check(textureInUse(1, kNeverTracked, 100), "A retained texture is in use");
  check(!textureInUse(0, kNeverTracked, 100), "A texture never tracked nor retained is not in use");
  check(textureInUse(0, 100, 100), "A texture the baker tracked this frame is in use");
  check(textureInUse(0, 98, 100), "Tracked two frames ago is still in use");
  check(!textureInUse(0, 97, 100), "Tracked three frames ago is not in use any more");
  check(textureInUse(0, UINT32_MAX - 1, 0), "The frame counter may wrap");

  // R13-F: only a material's preload waits for its first draw, and only while the option is on.
  check(preloadWaitsForFirstDraw(true, true, false, false), "A material's preload waits for its first draw");
  check(!preloadWaitsForFirstDraw(false, true, false, false), "With the option off it loads with the mod");
  check(!preloadWaitsForFirstDraw(true, false, false, false), "Other preloads and streamed textures do not wait");
  check(!preloadWaitsForFirstDraw(true, true, true, false), "A texture too large to stream loads with the mod");
  check(!preloadWaitsForFirstDraw(true, true, false, true), "neverDowngradeTextures loads every preload with the mod");

  // R19: the strength of a request, as preloadTextureAsset makes the texture.
  using S = PreloadStrength;
  check(preloadStrength(false, true, false, false) == S::Streamed, "A material without preload_textures streams");
  check(preloadStrength(false, false, false, false) == S::Streamed, "The API's materials stream");
  check(preloadStrength(true, true, true, false) == S::AtFirstDraw, "A material's preload waits for its first draw");
  check(preloadStrength(true, true, false, false) == S::Yielding, "A material's preload with the option off loads with the mod");
  check(preloadStrength(true, false, false, false) == S::Pinned, "Dome lights' and the API's preloads are pinned");
  check(preloadStrength(false, true, false, true) == S::Pinned, "A texture too large to stream is pinned");
  check(S::Streamed < S::AtFirstDraw && S::AtFirstDraw < S::Yielding && S::Yielding < S::Pinned, "Strengths are ordered");

  // A texture the cache shares takes the strongest request of its users and never a weaker one (F-03:
  // a material that streams first, then one that preloads).
  std::atomic<uint8_t> request { uint8_t(S::Streamed) };
  raisePreloadRequest(request, S::AtFirstDraw);
  check(request.load() == uint8_t(S::AtFirstDraw), "A preload raises a streamed texture's request");
  raisePreloadRequest(request, S::Streamed);
  check(request.load() == uint8_t(S::AtFirstDraw), "A weaker request leaves it");
  raisePreloadRequest(request, S::Pinned);
  raisePreloadRequest(request, S::Yielding);
  check(request.load() == uint8_t(S::Pinned), "The strongest request stays");

  std::cout << "texture budget pressure: all checks passed\n";
  return 0;
}
