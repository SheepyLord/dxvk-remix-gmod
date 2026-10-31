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

#include "rtx_common_object.h"
#include "rtx_memory_stats_data.h"

namespace dxvk {

  class RtxMemoryDiagnostics : public CommonDeviceObject {
  public:
    explicit RtxMemoryDiagnostics(DxvkDevice* device) : CommonDeviceObject(device) { }

    MemorySnapshot capture() const;
    void onFrame(bool cameraCut) noexcept;
    void onDeviceLoss(const char* reason = nullptr) const noexcept;
    void logOmmBudgetDropped(const OmmBudgetDrop& budget);
    void logOmmAllocationDenied(uint64_t requested, uint64_t available, uint64_t budget);

  private:
    MemoryLogSchedule m_schedule;
    // The OMM manager is recreated on camera cuts; the device owns its warning limits.
    std::array<MemoryLogThrottle, 2> m_ommWarnings;
  };

}
