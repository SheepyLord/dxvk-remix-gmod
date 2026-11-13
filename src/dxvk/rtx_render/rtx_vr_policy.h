// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <algorithm>
#include <filesystem>
#include <exception>
#include <utility>
#include <cstdint>
#include "../../util/util_error.h"
#include "rtx_vr_api.h"

namespace dxvk::vrpolicy {
  inline bool sdkCallsEnabled(uint32_t flags) { return !(flags&RTXVR_START_NO_SUBMIT); }
  inline bool validWindowFlags(uint32_t flags) {
    return !(flags&~(RTXVR_WINDOW_SHOW|RTXVR_WINDOW_NO_MIRROR))&&
      (!(flags&RTXVR_WINDOW_NO_MIRROR)||(flags&RTXVR_WINDOW_SHOW));
  }
  inline std::pair<uint32_t,uint32_t> windowSize(uint32_t width,uint32_t height) {
    if(!width||!height) { return {}; }
    const auto w=std::min(width,1920u);
    return {w,std::max(1u,uint32_t(uint64_t(height)*w/width))};
  }
  template<typename Action,typename Error>
  bool resources(Action action,Error error) {
    try { action();return true; }
    catch(const DxvkError& e) { error(e.message()); }
    catch(const std::exception& e) { error(e.what()); }
    return false;
  }
  inline bool cameraReady(uint64_t frame,uint64_t generation,uint64_t cameraFrame,uint64_t cameraGeneration) {
    return frame==cameraFrame&&generation==cameraGeneration;
  }
  inline bool firstPoseReady(bool matched,uint64_t consumed) {
    return matched||consumed>0;
  }
  class CanvasOwner {
    std::atomic<const void*> m_context {nullptr};
  public:
    void set(const void* context) { m_context.store(context,std::memory_order_release); }
    bool owns(const void* context) const { return context&&m_context.load(std::memory_order_acquire)==context; }
  };
  enum class WaitResult { Ready,Skip,Fail };
  class WaitPolicy {
    double m_failureSince=-1;
  public:
    WaitResult result(int code,double seconds) {
      if(!code) { m_failureSince=-1;return WaitResult::Ready; }
      if(code==101) { m_failureSince=-1;return WaitResult::Skip; }
      if(code!=1) { return WaitResult::Fail; }
      if(m_failureSince<0) { m_failureSince=seconds; }
      return seconds-m_failureSince>=5 ? WaitResult::Fail : WaitResult::Skip;
    }
  };
  constexpr size_t kMaxRecordings=1024;
  template<typename Queue> size_t boundRecordings(Queue& queue) {
    size_t removed=0;
    while(queue.size()>kMaxRecordings) { queue.pop_front();++removed; }
    return removed;
  }
  struct CaptureRequest {
    std::filesystem::path folder;
    uint32_t what=0;
    void clear() { folder.clear();what=0; }
    std::pair<std::filesystem::path,uint32_t> consume() { return {folder,std::exchange(what,0u)}; }
  };
  enum class Upscaler : int { Dlss=1,Taau=3 };
  inline Upscaler upscaler(bool supported) { return supported?Upscaler::Dlss:Upscaler::Taau; }

  // V6's ladder. V1's fixed preset is the top step, so an unchanged session renders as it did.
  constexpr float kQualityMinScale=.25f, kQualityMaxScale=1.5f;
  constexpr int kQualityMaxBounceLimit=16;
  constexpr int kTopDlss=1, kTopMinBounces=1, kTopMaxBounces=4;
  constexpr uint32_t kTopFlags=RTXVR_QUALITY_VOLUMETRICS|RTXVR_QUALITY_FINE_CLOUDS;
  constexpr uint32_t kFineCloudSamples=32u, kCoarseCloudSamples=16u;
  constexpr uint32_t kQualityFlagMask=RTXVR_QUALITY_VOLUMETRICS|RTXVR_QUALITY_FINE_CLOUDS|RTXVR_QUALITY_TRUE_STEREO;

  inline bool validQuality(const rtxvr_Quality& q) {
    return q.structSize==sizeof(q) && q.renderScale==q.renderScale &&
           q.renderScale>=kQualityMinScale && q.renderScale<=kQualityMaxScale &&
           q.dlssQuality>=0 && q.dlssQuality<=3 &&
           q.pathMinBounces>=0 && q.pathMaxBounces<=kQualityMaxBounceLimit &&
           q.pathMinBounces<=q.pathMaxBounces && !(q.flags&~kQualityFlagMask);
  }
  inline rtxvr_Quality topQuality(float renderScale) {
    rtxvr_Quality q {};
    q.structSize=sizeof(q); q.renderScale=renderScale; q.dlssQuality=kTopDlss;
    q.pathMinBounces=kTopMinBounces; q.pathMaxBounces=kTopMaxBounces; q.flags=kTopFlags;
    return q;
  }
  // True stereo traces each eye with its own history. Only Ray Reconstruction denoises inside the upscaler, so
  // only it keeps every per-pixel history in state a second eye can own; the physical sky is direction-based,
  // while the rasterized sky's matte is a picture of the centre view.
  inline bool stereoAllowed(bool rayReconstruction, bool physicalSky) {
    return rayReconstruction && physicalSky;
  }
  inline uint32_t cloudSamples(uint32_t flags) {
    return (flags&RTXVR_QUALITY_FINE_CLOUDS)?kFineCloudSamples:kCoarseCloudSamples;
  }
}
