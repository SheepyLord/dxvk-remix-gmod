#include <array>
#include <cstdio>
#include <random>

#include "../../../src/d3d9/d3d9_recorded_clear.h"

namespace {
  using dxvk::D3D9RecordedClear;
  using dxvk::D3D9RecordedClears;

  constexpr unsigned kSize = 8;
  constexpr auto kDepthStencil = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
  using Target = std::array<std::array<uint32_t, 3>, kSize * kSize>;
  using Images = std::array<Target, 4>;

  D3D9RecordedClear makeClear(uint32_t subresource, VkImageAspectFlags aspects, uint32_t value,
                              bool whole, int x = 0, int y = 0, uint32_t w = kSize, uint32_t h = kSize) {
    D3D9RecordedClear clear { { x, y, 0 }, { w, h, 1 }, {}, aspects, subresource, false, whole };
    if (aspects & VK_IMAGE_ASPECT_COLOR_BIT) {
      clear.value.color.uint32[0] = value;
    } else {
      clear.value.depthStencil = { float(value), value + 17 };
    }
    return clear;
  }

  void paint(Images& images, const D3D9RecordedClear& c) {
    for (int y = 0; y < int(kSize); ++y) {
      for (int x = 0; x < int(kSize); ++x) {
        if (!c.whole && (x < c.offset.x || uint32_t(x - c.offset.x) >= c.extent.width ||
                         y < c.offset.y || uint32_t(y - c.offset.y) >= c.extent.height)) {
          continue;
        }
        auto& pixel = images[c.subresource][y * kSize + x];
        if (c.aspects & VK_IMAGE_ASPECT_COLOR_BIT) {
          pixel[0] = c.value.color.uint32[0] + (c.srgb ? 10000 : 0);
        }
        if (c.aspects & VK_IMAGE_ASPECT_DEPTH_BIT) {
          pixel[1] = uint32_t(c.value.depthStencil.depth);
        }
        if (c.aspects & VK_IMAGE_ASPECT_STENCIL_BIT) {
          pixel[2] = c.value.depthStencil.stencil;
        }
      }
    }
  }
}

int main() {
  D3D9RecordedClears history;
  history.record(makeClear(0, kDepthStencil, 1, true));
  history.record(makeClear(1, kDepthStencil, 2, true));
  history.record(makeClear(0, VK_IMAGE_ASPECT_DEPTH_BIT, 3, true));
  const auto& entries = history.entries();
  if (entries.size() != 3 || entries[0].aspects != VK_IMAGE_ASPECT_STENCIL_BIT || entries[1].subresource != 1) {
    std::fputs("A depth overwrite lost stencil or changed another subresource\n", stderr);
    return 1;
  }
  history.record(makeClear(0, kDepthStencil, 4, true));
  history.record(makeClear(0, kDepthStencil, 5, true));
  if (entries.size() != 2 || entries[0].subresource != 1 || entries[1].value.depthStencil.depth != 5) {
    std::fputs("Repeated whole clears should retain only the last value per subresource\n", stderr);
    return 1;
  }
  history = {};
  history.record(makeClear(0, VK_IMAGE_ASPECT_COLOR_BIT, 3, false, 1, 1, 2, 2));
  history.record(makeClear(0, VK_IMAGE_ASPECT_COLOR_BIT, 4, false, 2, 2, 3, 3));
  if (entries.size() != 2) {
    std::fputs("An intersecting rectangle erased pixels outside the intersection\n", stderr);
    return 1;
  }
  history.record(makeClear(0, VK_IMAGE_ASPECT_COLOR_BIT, 5, false, 0, 0, 6, 6));
  if (entries.size() != 1) {
    std::fputs("A covering rectangle should supersede both older rectangles\n", stderr);
    return 1;
  }

  history = {};
  Images eager = {};
  std::mt19937 random(3861);
  for (uint32_t step = 1; step <= 1000; ++step) {
    const uint32_t subresource = random() % 4;
    constexpr VkImageAspectFlags kDepthAspects[] = { VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_ASPECT_STENCIL_BIT, kDepthStencil };
    const VkImageAspectFlags aspects = subresource < 2
      ? VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT)
      : kDepthAspects[random() % 3];
    const int x = random() % kSize;
    const int y = random() % kSize;
    auto clear = makeClear(subresource, aspects, step, random() % 11 == 0, x, y,
      1 + random() % (kSize - x), 1 + random() % (kSize - y));
    clear.srgb = subresource < 2 && (random() & 1);
    paint(eager, clear);
    history.record(clear);
    Images replay = {};
    for (const auto& saved : entries) {
      paint(replay, saved);
    }
    if (replay != eager) {
      std::fprintf(stderr, "Recorded and eager clears differ after operation %u\n", step);
      return 1;
    }
  }
  return 0;
}
