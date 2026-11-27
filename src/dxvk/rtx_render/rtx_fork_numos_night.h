// SPDX-License-Identifier: MIT
#pragma once

#include <cstring>
#include "numos/gpu.h"
#include "numos/shaders.h"
#include "numos/lib/atmosphere_args.h"
#include "rtx/pass/numos/numos_night.h"
#include "rtx_fork_numos_eclipse.h"

namespace numos { struct FrameOutputs; }

namespace dxvk {
  // IGpu receives opaque uniform bytes before the pass is identified. Remember only
  // the four fields the sky-view bake needs, then verify the consuming pass and slice.
  class NumosNightAir {
  public:
    using Region = numos::IGpu::ConstantsRegion;
    void beginFrame(bool restore) {
      m_restore = restore;
      m_region = {};
    }

    void uploaded(Region region, const void* data) {
      if (!m_restore || region.size != sizeof(numos::AtmosphereArgs)) return;
      const auto* bytes = static_cast<const uint8_t*>(data);
      std::memcpy(&m_inScatter, bytes + offsetof(numos::AtmosphereArgs, nightGlowInScatter), sizeof(m_inScatter));
      std::memcpy(&m_referenceSun, bytes + offsetof(numos::AtmosphereArgs, nightSkyIlluminance), sizeof(m_referenceSun));
      std::memcpy(&m_starGain, bytes + offsetof(numos::AtmosphereArgs, nightSkyGain), sizeof(m_starGain));
      std::memcpy(&m_flags, bytes + offsetof(numos::AtmosphereArgs, nightSkyFlags), sizeof(m_flags));
      m_region = region;
    }

    bool forSkyView(uint32_t pass, const numos::Binding& b, numos::vec3& light) const {
      if (pass != uint32_t(numos::PassId::sky_view_lut) || b.kind != numos::BindingKind::ConstantBuffer ||
          !m_region.buffer || b.resource != m_region.buffer || b.offset != m_region.offset || b.size != m_region.size)
        return false;
      const float share = numosMissingStarInScatter(m_flags, m_starGain);
      if (share <= 0.f) return false;
      light = m_inScatter + m_referenceSun * share;
      return true;
    }

  private:
    Region m_region {};
    numos::vec3 m_inScatter {}, m_referenceSun {};
    float m_starGain = 0.f;
    uint32_t m_flags = 0u;
    bool m_restore = false;
  };

  class RtxContext;
  NumosNightArgs prepareNumosNight(RtxContext& ctx, bool image, const numos::FrameOutputs& out, const NumosSolarEclipse& eclipse);
}
