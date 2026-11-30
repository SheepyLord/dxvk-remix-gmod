// SPDX-License-Identifier: MIT
#include "rtx_context.h"
#include "rtx_atmosphere.h"
#include "rtx_debug_view.h"
#include "rtx_numos.h"
#include "../dxvk_device.h"

namespace dxvk {

  void RtxContext::updateSkyResidency() {
    auto& enhanced = m_common->metaNumos();
    const auto expired = m_skyResidency.onPresent(RtxAtmosphere::releaseInactiveSky(), m_common->skyMode(),
      enhanced.replacesGameSky(), m_common->metaDebugView().usesStandardSky(), SkyResidency::Clock::now());
    if (expired.standard) {
      m_common->metaAtmosphere().releaseResources(*this);
    }
    if (expired.enhanced) {
      enhanced.releaseResources(*this);
      getResourceManager().releaseSkyForeground(*this);
      if (m_common->hasRightEyeState()) {
        vreye::Scope right(1);
        getResourceManager().releaseSkyForeground(*this);
      }
    }
    if (expired.raster) {
      getResourceManager().releaseRasterSky(*this);
      for (auto& plane : m_skyProbeCubePlanes) {
        plane = nullptr;
      }
      m_skyProbeImage = nullptr;
    }
  }

  void RtxContext::unbindSkyResource(const DxvkResource* pResource) {
    if (pResource == nullptr) {
      return;
    }
    for (uint32_t i = 0; i < m_rc.size(); ++i) {
      const auto& slot = m_rc[i];
      if (slot.imageView != nullptr && slot.imageView->image().ptr() == pResource) {
        // Another pass can have bound a live buffer at this same index since the sky draw.
        const DxvkBufferSlice buffer = slot.bufferSlice;
        DxvkContext::bindResourceView(i, nullptr, slot.bufferView);
        if (buffer.defined()) {
          bindResourceBuffer(i, buffer);
        }
      } else if (slot.bufferSlice.buffer().ptr() == pResource) {
        bindResourceBuffer(i, {});
      }
    }
  }

}
