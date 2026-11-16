/*
* Copyright (c) 2022, NVIDIA CORPORATION. All rights reserved.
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

#include "../../util/rc/util_rc.h"
#include "../../util/rc/util_rc_ptr.h"
#include "imgui.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace dxvk {
  class DxvkContext;

  class ImGuiSplash : public RcObject {
  public:
    ImGuiSplash() { }

    ImGuiSplash(const ImGuiSplash& other) = delete;
    ImGuiSplash(const ImGuiSplash&& other) = delete;

    void update(ImFont* largeFont);

    // NV-DXVK start: the splash shows once, as the process starts (GMod)
    // The longest rtx.splashMessageDisplayTimeSeconds takes effect.
    static constexpr std::uint32_t kMaxDisplaySeconds = 60;
    // A splash that has not started this long after the first frame (hidden, or the Remix menu open) never starts.
    static constexpr long long kStartWindowSeconds = 120;
    // NV-DXVK end

  private:
    bool m_hasStarted = false;
    std::string m_messageLanguage;
    std::string m_message;
    // NV-DXVK start: a steady clock, the first frame, and done for good once shown (GMod)
    std::chrono::steady_clock::time_point m_startTime;
    bool m_hasUpdated = false;
    bool m_hasFinished = false;
    std::chrono::steady_clock::time_point m_firstUpdateTime;
    // NV-DXVK end
  };
}
