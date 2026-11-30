#pragma once

#include <optional>

#include "../dxvk/rtx_render/rtx_option.h"

namespace dxvk {
  struct D3D9BufferLockOptions {
    RTX_OPTION("rtx", bool, usePerBufferLockWait, true, "Wait for the last use of a locked buffer, including frame-end work for earlier frames, and for conflicting GPU accesses.");
    RTX_OPTION("rtx", bool, logBufferLockStats, false, "Log buffer locks with no wait, a command-thread wait or a GPU wait, new staging-upload transitions, and mappings preserved for queued readers, at most once every ten seconds.");

    static std::optional<uint64_t> trackingRevision() {
      const auto& option = usePerBufferLockWaitObject();
      const uint64_t revision = option.getResolvedRevision();
      if (option() && revision == option.getResolvedRevision()) {
        return revision;
      }
      return std::nullopt;
    }
  };
}
