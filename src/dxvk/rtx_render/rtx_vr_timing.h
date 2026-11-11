// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace dxvk::vrtiming {
  enum class Stage : uint32_t {
    FrameBegin, PathBegin, DemodulateBegin, DenoiseBegin, ComposeBegin,
    UpscaleBegin, PostBegin, WarpBegin, WarpDispatchBegin, MirrorBegin, CaptureBegin,
    SubmitBegin, RasterBegin, OverlayBegin, FrameEnd, Count
  };
  constexpr size_t kStages=static_cast<size_t>(Stage::Count);
  constexpr size_t kPasses=kStages-1;
  constexpr std::array<const char*,kPasses> kNames {
    "scene_prepare_as", "path_volumetrics", "demodulation", "denoising", "composition",
    "upscaling", "post_tonemap", "depth_coverage", "eye_warp", "mirror", "capture_transfers",
    "steamvr_submit_span", "late_raster", "overlay_transfer_span"
  };
  struct Interval { uint64_t begin=0,end=0; };
  inline uint64_t covered(uint64_t begin,uint64_t end,const std::vector<Interval>& ordered) {
    if (end<=begin) { return 0; }
    uint64_t total=0,cursor=begin;
    for (const auto& range:ordered) {
      if (range.end<=cursor) { continue; }
      if (range.begin>=end) { break; }
      const auto first=std::max(cursor,range.begin),last=std::min(end,range.end);
      if (last>first) { total+=last-first; cursor=last; }
    }
    return total;
  }
  constexpr bool external(size_t pass) { return pass==size_t(Stage::SubmitBegin) || pass==size_t(Stage::OverlayBegin); }
}
