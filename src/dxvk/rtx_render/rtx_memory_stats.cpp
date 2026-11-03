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
#include "rtx_memory_stats.h"

#include "../dxvk_device.h"
#include "../../util/util_filesys.h"

namespace dxvk {

  MemorySnapshot RtxMemoryDiagnostics::capture() const {
    MemorySnapshot snapshot;
    snapshot.frame = m_device->getCurrentFrameId();
    const auto heaps = m_device->adapter()->getMemoryHeapInfo();
    snapshot.heapCount = heaps.heapCount;
    static_assert(VK_MAX_MEMORY_HEAPS == 16);
    constexpr std::array<DxvkMemoryStats::Category, MemorySnapshot::CategoryCount> kCategories = {
      DxvkMemoryStats::AppBuffer, DxvkMemoryStats::AppTexture,
      DxvkMemoryStats::RTXReplacementGeometry, DxvkMemoryStats::RTXBuffer,
      DxvkMemoryStats::RTXAccelerationStructure, DxvkMemoryStats::RTXOpacityMicromap,
      DxvkMemoryStats::RTXMaterialTexture, DxvkMemoryStats::RTXRenderTarget
    };
    for (uint32_t i = 0; i < heaps.heapCount && i < snapshot.heaps.size(); ++i) {
      const auto& heap = heaps.heaps[i];
      const bool deviceLocal = (heap.heapFlags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
      snapshot.heaps[i] = {heap.memoryBudget, heap.memoryAllocated, deviceLocal};
      if (!deviceLocal) {
        continue;
      }
      snapshot.driverBudget += heap.memoryBudget;
      snapshot.driverUsage += heap.memoryAllocated;
      const auto stats = m_device->getMemoryStats(i);
      snapshot.allocated += stats.totalAllocated();
      snapshot.used += stats.totalUsed();
      for (uint32_t category = 0; category < kCategories.size(); ++category) {
        snapshot.categories[category] += stats.usedByCategory(kCategories[category]);
      }
    }
    snapshot.ommBudgetDroppedSuppressed = m_ommWarnings[0].suppressed();
    snapshot.ommAllocationDeniedSuppressed = m_ommWarnings[1].suppressed();
    return snapshot;
  }

  void RtxMemoryDiagnostics::onFrame(bool cameraCut) noexcept {
    try {
      GpuMemoryTracker::logSnapshotIfRequested(m_device->getCurrentFrameId(), &m_device->getCommon()->memoryManager());
      if (m_schedule.update(m_device->getCurrentFrameId(), cameraCut, MemoryLogSchedule::Clock::now())) {
        Logger::info(str::format("[RTX Memory] ", capture().toJson(cameraCut ? "camera_cut" : "periodic")));
      }
    } catch (...) {
      // Diagnostics must not turn an allocation failure into a rendering failure.
    }
  }

  void RtxMemoryDiagnostics::onDeviceLoss(const char* reason) const noexcept {
    try {
      const auto snapshot = capture();
      try {
        Logger::err(str::format("[RTX Memory] ", snapshot.toJson("device_lost", reason)));
      } catch (...) {
        // A failed log must not prevent the best-effort marker write.
      }
      const bool written = snapshot.writeCrashReport(util::RtxFileSys::path(util::RtxFileSys::Logs), reason);
      if (!written) {
        Logger::err("[RTX Memory] Could not write last_gpu_crash.json");
      }
    } catch (...) {
      // Device-loss termination must run even if diagnostics run out of memory or disk.
    }
  }

  void RtxMemoryDiagnostics::logOmmBudgetDropped(const OmmBudgetDrop& budget) {
    if (const auto suppressed = m_ommWarnings[0].record(MemoryLogThrottle::Clock::now())) {
      Logger::info(budget.toLog(*suppressed));
    }
  }

  void RtxMemoryDiagnostics::logOmmAllocationDenied(uint64_t requested, uint64_t available, uint64_t budget) {
    if (const auto suppressed = m_ommWarnings[1].record(MemoryLogThrottle::Clock::now())) {
      Logger::info(str::format("[RTX Opacity Micromap] Out of memory budget. Requested: ", requested,
                              " bytes. Free: ", available, " bytes, Budget: ", budget,
                              " bytes (suppressed repeats: ", *suppressed, ")"));
    }
  }

}
