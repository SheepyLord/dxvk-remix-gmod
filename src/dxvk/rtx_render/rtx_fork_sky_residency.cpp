// SPDX-License-Identifier: MIT
#include "rtx_context.h"
#include "rtx_atmosphere.h"
#include "rtx_debug_view.h"
#include "rtx_numos.h"
#include "../dxvk_device.h"

namespace dxvk {

  void RtxContext::updateSkyResidency() {
    auto& enhanced = m_common->metaNumos();
    // API sky layers drawn this frame or the last keep the raster sky targets they draw into.
    const bool apiSkyLayers = m_apiSkyFrame != kInvalidFrameIndex && m_device->getCurrentFrameId() - m_apiSkyFrame <= 1u;
    const auto expired = m_skyResidency.onPresent(RtxAtmosphere::releaseInactiveSky(), m_common->skyMode(),
      enhanced.replacesGameSky(), m_common->metaDebugView().usesStandardSky(), SkyResidency::Clock::now(), apiSkyLayers);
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
      // The API sky layers' copy of the probe and its planes go with it; prepareApiSkyTargets makes them again.
      for (auto& plane : m_apiSkyProbeCubePlanes) {
        plane = nullptr;
      }
      m_apiSkyProbeImage = nullptr;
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
