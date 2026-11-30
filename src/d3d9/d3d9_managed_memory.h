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

// Residency policy for restorable static managed textures.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace dxvk::managed_memory {

  constexpr uint64_t kMiB = 1ull << 20;
  constexpr uint64_t kGiB = 1ull << 30;

  // The R13 plan's minimum profile: computers below 28 GiB of RAM or 15 GiB of VRAM
  // release the CPU copy of a texture once its data is on the GPU.
  constexpr uint64_t kHostCopyAutoRamLimit  = 28 * kGiB;
  constexpr uint64_t kHostCopyAutoVramLimit = 15 * kGiB;

  // An image is released only after this many presented seconds without a draw: a minute
  // covers turning around, menus and short trips, so normal play never re-uploads.
  constexpr uint32_t kDefaultImageIdleSeconds = 60;
  constexpr uint32_t kDefaultLongIdleSeconds = 300;
  // A CPU copy is released this many presented seconds after the texture's last lock, so a
  // texture the game keeps writing or reading never pays a read-back per lock.
  constexpr uint32_t kDefaultHostCopyIdleSeconds = 10;
  // Work per one-second pass: read-backs cross PCIe and are spread out; plain releases only
  // drop references, but freeing thousands of images at once would still stall a frame.
  constexpr uint64_t kReadbackBytesPerPass = 256 * kMiB;
  constexpr uint64_t kReleaseBytesPerPass  = 2 * kGiB;
  constexpr size_t kIdleCandidatesPerPass = 256;
  constexpr size_t kIdleImagesPerPass = 16;

  enum class Mode : int32_t { Auto = -1, Off = 0, On = 1 };

  // True/False/Auto as DXVK writes them, and 1/0/-1 as environment variables do.
  inline Mode parseMode(std::string value, Mode fallback) {
    std::string text;
    for (char c : value) {
      if (!std::isspace(static_cast<unsigned char>(c)))
        text += char(std::tolower(static_cast<unsigned char>(c)));
    }
    if (text == "true" || text == "1" || text == "on")
      return Mode::On;
    if (text == "false" || text == "0" || text == "off")
      return Mode::Off;
    if (text == "auto" || text == "-1")
      return Mode::Auto;
    return fallback;
  }

  inline const char* toString(Mode mode) {
    return mode == Mode::Auto ? "Auto" : mode == Mode::On ? "True" : "False";
  }

  struct Policy {
    uint64_t budgetBytes = 0;        // 0: images are never released for a budget
    bool     budgetAuto = false;     // the budget is a quarter of the VRAM
    bool     releaseHostCopies = false;
    bool     releaseAuto = false;    // decided from the computer's RAM and VRAM
    uint32_t imageIdleSeconds = kDefaultImageIdleSeconds;
    uint32_t longIdleSeconds = 0;
    uint32_t hostCopyIdleSeconds = kDefaultHostCopyIdleSeconds;

    bool overBudget(uint64_t residentBytes) const {
      return budgetBytes && residentBytes > budgetBytes;
    }

    bool active() const {
      return budgetBytes || longIdleSeconds || releaseHostCopies;
    }
  };

  // budgetMiB: -1 automatic (VRAM / 4), 0 off, otherwise MiB. vramBytes is the largest
  // device-local heap, ramBytes the installed physical memory; 0 means unknown.
  inline Policy resolvePolicy(int32_t budgetMiB, Mode releaseHostCopies, uint64_t vramBytes, uint64_t ramBytes,
                              uint32_t longIdleSeconds = 0) {
    Policy policy;
    policy.longIdleSeconds = longIdleSeconds;
    if (budgetMiB < 0) {
      policy.budgetAuto = true;
      policy.budgetBytes = vramBytes / 4;
    } else {
      policy.budgetBytes = uint64_t(budgetMiB) * kMiB;
    }
    if (releaseHostCopies == Mode::Auto) {
      policy.releaseAuto = true;
      policy.releaseHostCopies = (ramBytes != 0 && ramBytes < kHostCopyAutoRamLimit)
                              || (vramBytes != 0 && vramBytes < kHostCopyAutoVramLimit);
    } else {
      policy.releaseHostCopies = releaseHostCopies == Mode::On;
    }
    return policy;
  }

  // A writable lock with D3DLOCK_NO_DIRTY_UPDATE records no dirty region: what the application
  // writes reaches the image only after an AddDirtyRect, which may come at any time later. Until
  // then the data exists only in the CPU copy, so such a texture keeps its copy for good (as one
  // that uses AddDirtyRect does). A read-only lock writes nothing.
  inline bool lockKeepsHostCopy(bool readOnly, bool noDirtyUpdate) {
    return !readOnly && noDirtyUpdate;
  }

  struct Candidate {
    uint64_t bytes = 0;          // GPU bytes the release frees
    uint32_t lastUseTick = 0;    // presented second of the last draw, upload or creation
    bool     needsReadback = false; // its CPU copy was released: read it back before the image goes
    uint32_t lastLockTick = 0;
    bool     allowIdleRelease = true;
  };

  // Both reasons share the byte limits. One oversized image of each kind can still make progress.
  inline std::vector<size_t> selectForRelease(const std::vector<Candidate>& candidates,
                                              uint64_t residentBytes, const Policy& policy, uint32_t nowTick) {
    std::vector<size_t> result;
    const bool pressure = policy.overBudget(residentBytes);
    if (!pressure && !policy.longIdleSeconds) {
      return result;
    }

    struct Choice {
      size_t index;
      uint32_t lastUse;
      bool pressure;
      bool longIdle;
    };
    std::vector<Choice> order;
    for (size_t i = 0; i < candidates.size(); i++) {
      const Candidate& c = candidates[i];
      const uint32_t lastUse = policy.longIdleSeconds ? std::max(c.lastUseTick, c.lastLockTick) : c.lastUseTick;
      if (!c.bytes || nowTick < lastUse) {
        continue;
      }
      const uint32_t age = nowTick - lastUse;
      const bool forBudget = pressure && age >= policy.imageIdleSeconds;
      const bool longIdle = policy.longIdleSeconds && c.allowIdleRelease && age >= policy.longIdleSeconds;
      if (forBudget || longIdle) {
        order.push_back({i, lastUse, forBudget, longIdle});
      }
    }
    std::stable_sort(order.begin(), order.end(), [&candidates](const Choice& a, const Choice& b) {
      if (a.lastUse != b.lastUse) {
        return a.lastUse < b.lastUse;
      }
      return candidates[a.index].bytes > candidates[b.index].bytes;
    });

    uint64_t excess = pressure ? residentBytes - policy.budgetBytes : 0;
    uint64_t readback = 0, released = 0;
    size_t idleReleases = 0;
    for (const Choice& choice : order) {
      if (!excess && (!policy.longIdleSeconds || idleReleases == kIdleImagesPerPass)) {
        break;
      }
      const bool forBudget = excess && choice.pressure;
      if (!forBudget && (!choice.longIdle || idleReleases == kIdleImagesPerPass)) {
        continue;
      }
      const Candidate& c = candidates[choice.index];
      if (c.needsReadback) {
        if (readback && readback + c.bytes > kReadbackBytesPerPass) {
          continue;
        }
        readback += c.bytes;
      } else {
        if (released && released + c.bytes > kReleaseBytesPerPass) {
          continue;
        }
        released += c.bytes;
      }
      result.push_back(choice.index);
      idleReleases += !forBudget;
      excess -= std::min(excess, c.bytes);
    }
    return result;
  }

}
