#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace dxvk {
  struct D3D9RecordedClear {
    VkOffset3D offset;
    VkExtent3D extent;
    VkClearValue value;
    VkImageAspectFlags aspects;
    uint32_t subresource;
    bool srgb;
    bool whole;

    bool covers(const D3D9RecordedClear& other) const {
      return subresource == other.subresource && (whole || (!other.whole &&
        offset.x <= other.offset.x && offset.y <= other.offset.y &&
        int64_t(offset.x) + extent.width >= int64_t(other.offset.x) + other.extent.width &&
        int64_t(offset.y) + extent.height >= int64_t(other.offset.y) + other.extent.height));
    }

    template<typename Context, typename View>
    void apply(Context* pContext, const View& view) const {
      if (whole) {
        pContext->clearRenderTarget(view, aspects, value);
      } else {
        pContext->clearImageView(view, offset, extent, aspects, value);
      }
    }
  };

  class D3D9RecordedClears {
  public:
    void record(D3D9RecordedClear clear) {
      // Append first so a failed allocation cannot erase previously accepted clears.
      const auto last = m_clears.insert(m_clears.end(), clear);
      for (auto it = m_clears.begin(); it != last; ++it) {
        if (clear.covers(*it)) {
          it->aspects &= ~clear.aspects;
        }
      }
      m_clears.erase(std::remove_if(m_clears.begin(), last,
        [](const D3D9RecordedClear& prior) { return !prior.aspects; }), last);
    }

    const std::vector<D3D9RecordedClear>& entries() const { return m_clears; }

  private:
    std::vector<D3D9RecordedClear> m_clears;
  };
}
