// SPDX-License-Identifier: MIT
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <locale>
#include <windows.h>
#include <sstream>
#include <utility>
#include <vector>
#include "../../../include/openvr_vr/openvr.h"
#include "rtx_game_render_target.h"
#include "rtx_vr.h"
#include "rtx_vr_png.h"
#include "rtx_context.h"
#include "rtx_option_manager.h"
#include "rtx_option_layer.h"
#include "rtx_global_volumetrics.h"
#include "rtx_atmosphere.h"
#include "rtx_vr_eye.h"
#include "rtx_camera_manager.h"
#include "rtx_shader_manager.h"
#include "../dxvk_device.h"
#include "../dxvk_scoped_annotation.h"
#include "../dxvk_instance.h"
#include "../dxvk_adapter.h"
#include "rtx/pass/vr/vr_warp.h"
#include "rtx/pass/vr/vr_warp_fixed.h"
#include <rtx_shaders/vr_warp.h>
#include <rtx_shaders/vr_warp_fixed.h>
#include <rtx_shaders/vr_depth_coverage.h>
#include <rtx_shaders/vr_depth_range.h>

namespace dxvk {
  namespace {
    constexpr RtxOptionLayerKey kVrLayer {0xFFFFFFFFu, "! VR session"};

    class VrWarpShader : public ManagedShader {
      SHADER_SOURCE(VrWarpShader, VK_SHADER_STAGE_COMPUTE_BIT, vr_warp)
      PUSH_CONSTANTS(VrWarpArgs)
      BEGIN_PARAMETER()
        TEXTURE2D(0)
        TEXTURE2D(1)
        RW_TEXTURE2D(2)
        TEXTURE2D(3)
        TEXTURE2D(4)
      END_PARAMETER()
    };
    class VrWarpFixedShader : public ManagedShader {
      SHADER_SOURCE(VrWarpFixedShader,VK_SHADER_STAGE_COMPUTE_BIT,vr_warp_fixed)
      PUSH_CONSTANTS(VrWarpFixedArgs)
      BEGIN_PARAMETER()
        TEXTURE2D(0)
        TEXTURE2D(1)
        RW_TEXTURE2D(2)
      END_PARAMETER()
    };
    class VrDepthCoverageShader : public ManagedShader {
      SHADER_SOURCE(VrDepthCoverageShader,VK_SHADER_STAGE_COMPUTE_BIT,vr_depth_coverage)
      BEGIN_PARAMETER()
        TEXTURE2D(0)
        RW_TEXTURE2D(1)
        RW_TEXTURE2D(2)
      END_PARAMETER()
    };
    class VrDepthRangeShader : public ManagedShader {
      SHADER_SOURCE(VrDepthRangeShader,VK_SHADER_STAGE_COMPUTE_BIT,vr_depth_range)
      PUSH_CONSTANTS(VrDepthRangeArgs)
      BEGIN_PARAMETER()
        TEXTURE2D(0)
        RW_TEXTURE2D(1)
        RW_STRUCTURED_BUFFER(2)
      END_PARAMETER()
    };
    bool finitePose(const rtxvr_FramePose& p) {
      for (int i=0; i<3; ++i) {
        if (!std::isfinite(p.cameraOrigin[i]) || !std::isfinite(p.cameraAngles[i])) { return false; }
        for (int j=0; j<4; ++j) { if (!std::isfinite(p.hmdToTracking.m[i][j])) { return false; } }
      }
      return true;
    }
    bool missingExtension(const std::string& required, const DxvkNameSet& enabled, std::string& missing) {
      std::istringstream words(required);
      std::string word;
      while (words>>word) {
        if (!enabled.supports(word.c_str())) { missing=word; return true; }
      }
      return false;
    }
    struct SubmissionLock {
      DxvkDevice* device;
      explicit SubmissionLock(DxvkDevice* d) : device(d) { device->lockSubmission(); }
      ~SubmissionLock() { device->unlockSubmission(); }
    };
  }

  RtxVr::~RtxVr() { stop(); clearResources(); }

  void RtxVr::onDestroy() {
    // Common-object pools/allocators must still exist when VR releases their handles.
    stop(); clearResources(true);
  }

  int RtxVr::start(const rtxvr_StartInfo* info) {
    if (!info || info->structSize!=sizeof(*info)) { return RTXVR_E_ARGUMENT; }
    if (info->apiVersion!=RTXVR_API_VERSION) { return RTXVR_E_VERSION; }
    double nearest=vrmath::kNearestEyeDepthMetres;
    const auto overrideNear=env::getEnvVar("RTX_VR_TEST_NEAR_METRES");
    if(!overrideNear.empty()) {
      std::istringstream parse(overrideNear);char tail=0;
      if(!(parse>>nearest)||(parse>>tail)||!std::isfinite(nearest)||nearest<.2||nearest>.5) { return RTXVR_E_ARGUMENT; }
    }
    vrmath::Projection p;
    if ((info->flags & ~(RTXVR_START_NO_SUBMIT|RTXVR_START_NO_MIRROR|RTXVR_START_RENDER_PACING)) ||
        (!(info->flags&RTXVR_START_NO_SUBMIT) && !info->getGenericInterface) ||
        !std::isfinite(info->worldUnitsPerMetre) || info->worldUnitsPerMetre<=0 || info->worldUnitsPerMetre>10000 ||
        !std::isfinite(info->refreshHz) || info->refreshHz<=0 || info->refreshHz>1000 ||
        !vrmath::centreProjection(info->eyes,info->eyeWidth,info->eyeHeight,info->renderScale,p,nearest)) {
      return RTXVR_E_ARGUMENT;
    }
    std::lock_guard lock(m_requestMutex);
    if (m_active) { return RTXVR_E_ALREADY; }
    m_requested=*info; m_projection=p;m_nearestDepth=nearest; ++m_generation;
    m_quality=vrpolicy::topQuality(info->renderScale);
    m_appliedQuality={}; m_qualityGeneration=0; m_renderQualityGeneration=0;
    m_poseTimings.clear(); m_poses.clear(); m_latestPose=0; m_consumedPose=0; m_overlayRequests.clear(); m_captureRequest.clear();
    m_windowSources.clear();m_windowNoMirror=false;
    m_status={}; m_status.structSize=sizeof(m_status); m_status.state=RTXVR_STATE_STARTING;
    m_active.store(true,std::memory_order_release); m_work.store(true,std::memory_order_release);
    return RTXVR_OK;
  }

  void RtxVr::stop() {
    bool sdkCalls;
    {
      std::lock_guard lock(m_requestMutex);
      sdkCalls=vrpolicy::sdkCallsEnabled(m_requested.flags);
      m_active.store(false,std::memory_order_release); ++m_generation;
      m_status.state=RTXVR_STATE_OFF;
      m_poses.clear(); m_overlayRequests.clear(); m_captureRequest.clear();
      m_windowSources.clear();m_windowNoMirror=false;
    }
    // The module may unload OpenVR as soon as Stop returns.
    std::lock_guard calls(m_openVrMutex);
    std::unique_ptr<SubmissionLock> queue;
    if (sdkCalls&&(m_overlay || m_compositor)) { queue=std::make_unique<SubmissionLock>(m_device); }
    if (sdkCalls&&m_overlay) {
      for (uint64_t handle:m_submittedOverlays) { m_overlay->ClearOverlayTexture(handle); }
    }
    m_submittedOverlays.clear();
    if (sdkCalls&&m_compositor) { m_compositor->ClearLastSubmittedFrame(); }
    m_compositor=nullptr; m_overlay=nullptr; m_system=nullptr;
  }

  int RtxVr::updateEyes(const rtxvr_Eye eyes[2]) {
    if (!eyes) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex);
    if (!m_active) { return RTXVR_E_NOT_RUNNING; }
    vrmath::Projection p;
    if (!vrmath::centreProjection(eyes,m_requested.eyeWidth,m_requested.eyeHeight,m_requested.renderScale,p,m_nearestDepth)) { return RTXVR_E_ARGUMENT; }
    std::copy(eyes,eyes+2,m_requested.eyes); m_projection=p;
    return RTXVR_OK;
  }

  int RtxVr::setQuality(const rtxvr_Quality* quality) {
    if (!quality || !vrpolicy::validQuality(*quality)) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex);
    if (!m_active) { return RTXVR_E_NOT_RUNNING; }
    if (quality->renderScale!=m_requested.renderScale) {
      // The centre view follows the scale at once, as it does for an IPD change; the eye images
      // are the render thread's, and applyQuality reallocates them.
      vrmath::Projection p;
      if (!vrmath::centreProjection(m_requested.eyes,m_requested.eyeWidth,m_requested.eyeHeight,
            quality->renderScale,p,m_nearestDepth)) { return RTXVR_E_ARGUMENT; }
      m_requested.renderScale=quality->renderScale; m_projection=p;
    }
    m_quality=*quality; ++m_qualityGeneration;
    return RTXVR_OK;
  }

  void RtxVr::applyQuality(RtxContext& ctx) {
    rtxvr_Quality wanted; uint64_t generation;
    {
      std::lock_guard lock(m_requestMutex);
      if (!m_layer || m_qualityGeneration==m_renderQualityGeneration) { return; }
      wanted=m_quality; generation=m_qualityGeneration;
    }
    RtxOptions::qualityDLSS.setDeferred(static_cast<DLSSProfile>(wanted.dlssQuality),m_layer);
    RtxOptions::pathMinBounces.setDeferred(static_cast<uint8_t>(wanted.pathMinBounces),m_layer);
    RtxOptions::pathMaxBounces.setDeferred(static_cast<uint8_t>(wanted.pathMaxBounces),m_layer);
    RtxGlobalVolumetrics::enable.setDeferred((wanted.flags&RTXVR_QUALITY_VOLUMETRICS)!=0,m_layer);
    const uint32_t samples=vrpolicy::cloudSamples(wanted.flags);
    RtxAtmosphere::cloudViewSamples.setDeferred(samples,m_layer);
    RtxAtmosphere::cloudViewSamplesMax.setDeferred(samples*2u,m_layer);
    RtxOptionManager::applyPendingValues(m_device,false);
    const VkExtent3D size {std::max(1u,uint32_t(std::ceil(m_frame.eyeWidth*wanted.renderScale))),
      std::max(1u,uint32_t(std::ceil(m_frame.eyeHeight*wanted.renderScale))),1};
    if (m_eyes[0].image==nullptr || m_eyes[0].image->info().extent.width!=size.width ||
        m_eyes[0].image->info().extent.height!=size.height) {
      // The eye images are submitted; nothing may still be reading them when they go.
      ctx.flushCommandList();
      for (auto& eye:m_eyes) { testAllocation(AllocationTestSite::Eye);eye=makeImage(ctx,size); }
    }
    m_appliedQuality=wanted; m_renderQualityGeneration=generation;
    {
      std::lock_guard lock(m_requestMutex);
      m_status.qualityRenderScale=wanted.renderScale; m_status.qualityDlss=wanted.dlssQuality;
      m_status.qualityMinBounces=wanted.pathMinBounces; m_status.qualityMaxBounces=wanted.pathMaxBounces;
      m_status.qualityFlags=wanted.flags; ++m_status.qualityChanges;
    }
    Logger::info(str::format("RTX VR quality: scale ",wanted.renderScale,", DLSS ",wanted.dlssQuality,
      ", bounces ",wanted.pathMinBounces,"-",wanted.pathMaxBounces,", flags ",wanted.flags,
      ", eyes ",size.width,"x",size.height));
  }

  int RtxVr::pushPose(const rtxvr_FramePose* pose) {
    if (!pose || pose->structSize!=sizeof(*pose) || (pose->flags&~RTXVR_POSE_SCRIPTED) || !finitePose(*pose)) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex);
    if (!m_active) { return RTXVR_E_NOT_RUNNING; }
    if (!m_poses.push(*pose)) { return RTXVR_E_ARGUMENT; }
    m_latestPose=pose->sequence;
    return RTXVR_OK;
  }

  int RtxVr::overlaySource(uint64_t handle,uint32_t w,uint32_t h) {
    if (!handle || ((!w)!=(!h)) || w>8192 || h>8192) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex);
    if (!m_active) { return RTXVR_E_NOT_RUNNING; }
    if (m_overlayRequests.size()>=16 && !m_overlayRequests.count(handle)) { return RTXVR_E_RESOURCES; }
    m_overlayRequests[handle]={w,h,0};m_windowSources.erase(handle);
    m_windowNoMirror=std::any_of(m_windowSources.begin(),m_windowSources.end(),[](const auto& v) { return v.second&RTXVR_WINDOW_NO_MIRROR; });
    return RTXVR_OK;
  }

  int RtxVr::overlayWindow(uint64_t handle,uint32_t flags) {
    if(!handle||!vrpolicy::validWindowFlags(flags)) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex);
    if(!m_active) { return RTXVR_E_NOT_RUNNING; }
    if(m_overlayRequests.size()>=16&&!m_overlayRequests.count(handle)) { return RTXVR_E_RESOURCES; }
    m_overlayRequests[handle]={0,0,flags};
    if(flags) { m_windowSources[handle]=flags; } else { m_windowSources.erase(handle); }
    m_windowNoMirror=std::any_of(m_windowSources.begin(),m_windowSources.end(),[](const auto& v) { return v.second&RTXVR_WINDOW_NO_MIRROR; });
    return RTXVR_OK;
  }

  int RtxVr::capture(const wchar_t* folder,uint32_t what) {
    if (!folder || !*folder || !what || (what&~15u)) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex);
    if (!m_active) { return RTXVR_E_NOT_RUNNING; }
    m_captureRequest.folder=folder; m_captureRequest.what=what; return RTXVR_OK;
  }

  int RtxVr::status(rtxvr_Status* out) {
    if (!out || out->structSize!=sizeof(*out)) { return RTXVR_E_ARGUMENT; }
    std::lock_guard lock(m_requestMutex); *out=m_status; return RTXVR_OK;
  }

  bool RtxVr::projection(Matrix4& matrix,float& fov,float& aspect) {
    std::lock_guard lock(m_requestMutex);
    if (!m_active || !m_latestPose) { return false; }
    m_frame=m_requested; m_frameProjection=m_projection;m_frameNearestDepth=m_nearestDepth;
    m_cameraFrame=m_device->getCurrentFrameId(); m_cameraGeneration=m_generation;
    matrix[0][0]=float(1/m_frameProjection.tanX); matrix[1][1]=float(1/m_frameProjection.tanY);
    matrix[2][0]=0; matrix[2][1]=0;
    fov=float(2*std::atan(m_frameProjection.tanY)); aspect=float(m_frameProjection.tanX/m_frameProjection.tanY);
    return true;
  }

  void RtxVr::fail(int error,const std::string& message) {
    {
      std::lock_guard lock(m_requestMutex);
      m_status.state=RTXVR_STATE_FAILED; m_status.lastError=error;
      std::snprintf(m_status.lastErrorText,sizeof(m_status.lastErrorText),"%s",message.c_str());
      m_active.store(false,std::memory_order_release);
    }
    Logger::err(str::format("RTX VR: error ",error,": ",message));
  }

  void RtxVr::testAllocation(AllocationTestSite site) {
    if(m_testAllocationSite!=site) { return; }
    m_testAllocationSite=AllocationTestSite::None;
    throw DxvkError(str::format("Injected VR allocation failure at ",static_cast<uint32_t>(site)));
  }

  RtxVr::Image RtxVr::makeImage(DxvkContext& ctx,VkExtent3D size,VkFormat format) {
    DxvkImageCreateInfo desc {};
    desc.type=VK_IMAGE_TYPE_2D; desc.format=format; desc.sampleCount=VK_SAMPLE_COUNT_1_BIT;
    desc.extent=size; desc.numLayers=1; desc.mipLevels=1;
    desc.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    desc.stages=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT;
    desc.access=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
    desc.tiling=VK_IMAGE_TILING_OPTIMAL; desc.layout=VK_IMAGE_LAYOUT_UNDEFINED;
    Image result; result.image=m_device->createImage(desc,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,DxvkMemoryStats::Category::RTXRenderTarget,"VR image");
    DxvkImageViewCreateInfo view {};
    view.type=VK_IMAGE_VIEW_TYPE_2D; view.format=format; view.usage=desc.usage; view.aspect=VK_IMAGE_ASPECT_COLOR_BIT;
    view.numLevels=1; view.numLayers=1;
    result.view=m_device->createImageView(result.image,view);
    ctx.changeImageLayout(result.image,VK_IMAGE_LAYOUT_GENERAL);
    return result;
  }

  void RtxVr::clearResources(bool synchronize) {
    if (synchronize && (m_eyes[0].image!=nullptr || m_eyes[1].image!=nullptr || !m_overlays.empty())) {
      m_device->waitForIdle();
      collectRecordings();
      for (auto& timer:m_timers) { resolveTimer(timer); }
    }
    m_recordingThread.store(0,std::memory_order_release);
    m_canvasOwner.set(nullptr);
    {
      std::lock_guard lock(m_recordingMutex);
      m_recordings.clear(); m_closedRecordings.clear(); m_freeRecordings.clear(); m_gpuIntervals.clear();
      m_markedSubmissions.clear();
    }
    m_lastCpuWall=0; m_lastCpuRun=0; m_armTiming=true;
    m_cpuProfileRunTotal=0; m_cpuProfileFrames=0;
    m_lastOutputFrame=~uint64_t(0); m_hadTracedScene=false;
    RtxOptionManager::releaseLayer(m_layer); m_layer=nullptr;
    m_eyes={};m_depthCoverage={};m_depthTileMinimum={};m_depthFrameMinimum={}; m_overlays.clear(); m_timers={}; m_timer=nullptr; m_ready=false;
    m_warpDispatchArguments=nullptr;
    m_frameCaptureWhat=0;
    m_waitPolicy={};m_hasFocus=true;
    m_staleCameras=0;
    m_maxWarpSteps=0;
    m_diagnosticsRead=false;m_testFocusIntervals=0;m_testAllocationSite=AllocationTestSite::None;
  }

  void RtxVr::releaseOverlayImage(DxvkContext& ctx,uint64_t handle,Overlay& overlay) {
    const bool hasImage=overlay.texture.image!=nullptr;
    {
      std::lock_guard calls(m_openVrMutex);
      if (m_overlay && m_submittedOverlays.erase(handle)) {
        ctx.flushCommandList();
        SubmissionLock queue(m_device);
        m_overlay->ClearOverlayTexture(handle);
      }
    }
    if (hasImage) { ctx.flushCommandList(); m_device->waitForIdle(); }
    overlay.texture={};overlay.dirty=false;
  }

  void RtxVr::retireOverlay(DxvkContext& ctx,uint64_t handle) {
    const auto found=m_overlays.find(handle);
    if(found==m_overlays.end()) { return; }
    releaseOverlayImage(ctx,handle,found->second);
    m_overlays.erase(found);
  }

  void RtxVr::applyOverlayRequests(DxvkContext& ctx) {
    if(!m_ready||!active()) { return; }
    std::map<uint64_t,OverlayRequest> requests;
    { std::lock_guard lock(m_requestMutex);requests.swap(m_overlayRequests); }
    for(const auto& item:requests) {
      const auto& r=item.second;
      const auto found=m_overlays.find(item.first);
      if(!r.width&&!r.windowFlags) { retireOverlay(ctx,item.first); }
      else if(found==m_overlays.end()||found->second.width!=r.width||found->second.height!=r.height||found->second.windowFlags!=r.windowFlags) {
        retireOverlay(ctx,item.first);
        m_overlays[item.first]={r.width,r.height,{},false,r.windowFlags};
      }
    }
  }

  void RtxVr::clearWindow(DxvkContext& ctx,const Rc<DxvkImage>& game) {
    if(game==nullptr) { return; }
    const VkClearColorValue black {{0.f,0.f,0.f,1.f}};
    const VkImageSubresourceRange range {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    ctx.clearColorImage(game,black,range);
  }

  void RtxVr::prepareWindowFrame(DxvkContext& ctx,const Rc<DxvkImage>& game) {
    if(!windowWithoutMirror()) { return; }
    applyOverlayRequests(ctx);
    clearWindow(ctx,game);
  }

  bool RtxVr::initialise(RtxContext& ctx) {
    if(!m_diagnosticsRead) {
      auto diagnostic=[&](const char* name,uint32_t& value,uint32_t maximum) {
        value=0;const auto setting=env::getEnvVar(name);if(setting.empty()) { return true; }
        std::istringstream parse(setting);char tail=0;
        if(!(parse>>value)||(parse>>tail)||value>maximum) { fail(RTXVR_E_ARGUMENT,std::string(name)+" has an invalid diagnostic value");return false; }
        return true;
      };
      uint32_t site=0;
      if(!diagnostic("RTX_VR_TEST_ALLOCATION_FAILURE",site,3)||
          !diagnostic("RTX_VR_TEST_FOCUS_INTERVALS",m_testFocusIntervals,120)) { return false; }
      m_testAllocationSite=static_cast<AllocationTestSite>(site);m_diagnosticsRead=true;
    }
    m_warpSearchTaps=0;
    const auto searchSetting=env::getEnvVar("RTX_VR_WARP_TAPS");
    if(!searchSetting.empty()) {
      std::istringstream parse(searchSetting);char tail=0;
      if(!(parse>>m_warpSearchTaps)||(parse>>tail)||m_warpSearchTaps>128) {
        fail(RTXVR_E_ARGUMENT,"RTX_VR_WARP_TAPS must be 0 (pixel spacing) or an integer from 1 to 128");return false;
      }
    }
    std::lock_guard calls(m_openVrMutex);
    {
      std::lock_guard lock(m_requestMutex);
      if (!m_active || m_renderGeneration!=m_generation) { return false; }
    }
    // A compositor-free generation cannot inherit a previous generation's borrowed SDK pointers.
    m_compositor=nullptr;m_system=nullptr;m_overlay=nullptr;m_submittedOverlays.clear();
    if (vrpolicy::sdkCallsEnabled(m_frame.flags)) {
      int error=0;
      m_compositor=static_cast<vr::IVRCompositor*>(m_frame.getGenericInterface(vr::IVRCompositor_Version,&error));
      m_system=static_cast<vr::IVRSystem*>(m_frame.getGenericInterface(vr::IVRSystem_Version,&error));
      m_overlay=static_cast<vr::IVROverlay*>(m_frame.getGenericInterface(vr::IVROverlay_Version,&error));
      if (!m_compositor || !m_overlay) { fail(RTXVR_E_INTERFACE,"Pinned OpenVR compositor or overlay interface is unavailable"); return false; }
      const uint32_t instanceBytes=m_compositor->GetVulkanInstanceExtensionsRequired(nullptr,0);
      const uint32_t deviceBytes=m_compositor->GetVulkanDeviceExtensionsRequired(m_device->adapter()->handle(),nullptr,0);
      if (!instanceBytes || !deviceBytes || instanceBytes>65536 || deviceBytes>65536) {
        fail(RTXVR_E_INTERFACE,"SteamVR returned an invalid Vulkan extension list"); return false;
      }
      std::vector<char> instance(instanceBytes+1,0);
      m_compositor->GetVulkanInstanceExtensionsRequired(instance.data(),uint32_t(instance.size()));
      std::vector<char> device(deviceBytes+1,0);
      m_compositor->GetVulkanDeviceExtensionsRequired(m_device->adapter()->handle(),device.data(),uint32_t(device.size()));
      Logger::info(str::format("RTX VR required instance extensions: ",instance.data()));
      Logger::info(str::format("RTX VR required device extensions: ",device.data()));
      std::string missing;
      if (missingExtension(instance.data(),m_device->instance()->enabledExtensionNames(),missing) || missingExtension(device.data(),m_device->enabledExtensionNames(),missing)) {
        fail(RTXVR_E_EXTENSION,"Vulkan extension not enabled: "+missing); return false;
      }
      m_compositor->SetExplicitTimingMode(vr::VRCompositorTimingMode_Explicit_ApplicationPerformsPostPresentHandoff);
      m_timingFrame=~uint64_t(0);
      if (m_frame.flags&RTXVR_START_RENDER_PACING) { m_hasFocus=pace();if(!m_hasFocus||!active()) { return false; } }
    }
    // The session layer precedes quality presets and never has a file path.
    static_assert(int(vrpolicy::Upscaler::Dlss)==int(UpscalerType::DLSS)&&int(vrpolicy::Upscaler::Taau)==int(UpscalerType::TAAU));
    Config preset({{"rtx.dlfg.enable","False"},{"rtx.fsrfg.enable","False"},{"rtx.frameGenerationType","0"},
      {"rtx.upscalerType",std::to_string(int(vrpolicy::upscaler(ctx.getCommonObjects()->metaDLSS().supportsDLSS())))},
      {"rtx.qualityDLSS",std::to_string(m_quality.dlssQuality)},
      {"rtx.enableRayReconstruction",ctx.getCommonObjects()->metaDLSS().supportsDLSS()?"True":"False"},
      {"rtx.pathMinBounces",std::to_string(m_quality.pathMinBounces)},
      {"rtx.pathMaxBounces",std::to_string(m_quality.pathMaxBounces)},
      {"rtx.postfx.enableMotionBlur","False"},{"rtx.postfx.enableChromaticAberration","False"},
      {"rtx.postfx.enableVignette","False"},{"rtx.enablePresentThrottle","False"},
      {"rtx.camera.enableFreeCamera","False"},{"rtx.shakeCamera","False"}});
    m_layer=RtxOptionManager::acquireLayer("",kVrLayer,1,0.1f,true,&preset);
    RtxOptionManager::applyPendingValues(m_device,false);
    const VkExtent3D size {std::max(1u,uint32_t(std::ceil(m_frame.eyeWidth*m_frame.renderScale))),
      std::max(1u,uint32_t(std::ceil(m_frame.eyeHeight*m_frame.renderScale))),1};
    for (auto& eye:m_eyes) { testAllocation(AllocationTestSite::Eye);eye=makeImage(ctx,size); }
    for (auto& timer:m_timers) {
      for (auto& q:timer.queries) { q=m_device->createGpuQuery(VK_QUERY_TYPE_TIMESTAMP,0,0); }
    }
    m_frames=0; m_timerIndex=0; m_ready=true;
    {
      std::lock_guard lock(m_requestMutex);
      m_appliedQuality=m_quality; m_renderQualityGeneration=m_qualityGeneration;
      m_status.qualityRenderScale=m_quality.renderScale; m_status.qualityDlss=m_quality.dlssQuality;
      m_status.qualityMinBounces=m_quality.pathMinBounces; m_status.qualityMaxBounces=m_quality.pathMaxBounces;
      m_status.qualityFlags=m_quality.flags;
    }
    Logger::info(str::format("RTX VR: centre ",m_frameProjection.width,"x",m_frameProjection.height,
      ", eyes ",size.width,"x",size.height,", window unchanged, refresh ",m_frame.refreshHz,
      ", warp search override ",m_warpSearchTaps," (0=pixel spacing)"));
    return true;
  }

  VkExtent3D RtxVr::renderExtent() const {
    if (m_stereoFrame && m_eyes[0].image != nullptr) {
      const auto size=m_eyes[0].image->info().extent;
      return {size.width,size.height,1};
    }
    return {m_frameProjection.width,m_frameProjection.height,1};
  }

  bool RtxVr::eyeView(int eye,const Matrix4& centreWorldToView,const Matrix4& centreProjection,bool isLHS,
                      Matrix4& worldToView,Matrix4& projection,float& fov,float& aspect) const {
    if (eye<0 || eye>1 || !m_ready) { return false; }
    const auto& e=m_frame.eyes[eye];
    if (!vrmath::validEye(e) || !(m_frame.worldUnitsPerMetre>0)) { return false; }
    // The centre view holds the eye's view as [R|t]; the eye's view holds the centre's as [R^T|-R^T t].
    double toCentre[3][4];
    vrmath::eyeToCentreView(e,isLHS,m_frame.worldUnitsPerMetre,toCentre);
    Matrix4 centreToEye;
    for (int row=0; row<3; ++row) {
      double translation=0;
      for (int k=0; k<3; ++k) { translation-=toCentre[k][row]*toCentre[k][3]; }
      for (int column=0; column<3; ++column) { centreToEye[column][row]=float(toCentre[column][row]); }
      centreToEye[3][row]=float(translation);
    }
    centreToEye[0][3]=0; centreToEye[1][3]=0; centreToEye[2][3]=0; centreToEye[3][3]=1;
    worldToView=centreToEye*centreWorldToView;
    // The centre's depth terms stay; the eye's own frustum is off-centre.
    const auto p=vrmath::eyeProjection(e,centreProjection[2][3]<0 ? -1.0 : 1.0);
    projection=centreProjection;
    projection[0][0]=float(p.xScale); projection[1][1]=float(p.yScale);
    projection[2][0]=float(p.xOffset); projection[2][1]=float(p.yOffset);
    projection[1][0]=0; projection[0][1]=0;
    fov=float(p.fovY); aspect=float(p.aspect);
    return true;
  }

  bool RtxVr::eyeEdges(int eye,float& left,float& right,float& top,float& bottom) const {
    if (eye<0 || eye>1 || !m_ready) { return false; }
    const auto& e=m_frame.eyes[eye];
    left=e.tanLeft; right=e.tanRight; top=e.tanTop; bottom=e.tanBottom;
    return true;
  }

  void RtxVr::updateStereo(RtxContext& ctx) {
    auto* common=ctx.getCommonObjects();
    const bool requested=(m_appliedQuality.flags&RTXVR_QUALITY_TRUE_STEREO)!=0;
    const bool allowed=vrpolicy::stereoAllowed(RtxOptions::isRayReconstructionEnabled() && common->metaDLSS().supportsDLSS(),
                                               common->skyMode()==SkyMode::Numos);
    if (requested && !allowed && !m_stereoRefusalLogged) {
      Logger::warn("RTX VR true stereo needs DLSS Ray Reconstruction and the physical sky; one view is warped to both eyes");
    }
    m_stereoRefusalLogged=requested && !allowed;
    const bool mode=requested && allowed;
    if (mode && !common->hasRightEyeState() &&
        !vrpolicy::resources([&] { common->createRightEyeState(); },[&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); })) {
      return;
    }
    if (!mode && common->hasRightEyeState()) { ctx.flushCommandList(); common->releaseRightEyeState(); }
    if (mode!=m_stereoMode) {
      Logger::info(mode ? "RTX VR true stereo: each eye is path traced with its own history" : "RTX VR true stereo off: one view is warped to both eyes");
    }
    m_stereoMode=mode;
    if (!mode) { m_stereoFrame=false; }
    std::lock_guard lock(m_requestMutex); m_status.stereoActive=m_stereoFrame ? 1u : 0u;
  }

  void RtxVr::outputEye(RtxContext& ctx,int eye,const Rc<DxvkImage>& colour) {
    if (!m_ready || !active() || !m_frameEligible || eye<0 || eye>1 || colour==nullptr) { return; }
    ScopedGpuProfileZone(&ctx, "VR eye copy");
    // The eye was traced at its own size, so this is a copy into the image SteamVR receives.
    vrpolicy::resources([&] { RtxContext::blitImageHelper(&ctx,colour,m_eyes[eye].image,VK_FILTER_NEAREST); },
      [&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); });
  }

  void RtxVr::finishStereo(RtxContext& ctx,const Rc<DxvkImage>& game,VkExtent3D traced) {
    if (!m_ready || !active()) { return; }
    if (!m_frameEligible) { mirror(ctx,game); return; }
    ScopedCpuProfileZone();
    // No warp: the profile's warp interval is empty, and its post-processing interval holds the right eye.
    timestamp(ctx,vrtiming::Stage::WarpBegin);
    timestamp(ctx,vrtiming::Stage::WarpDispatchBegin);
    finish(ctx,game,nullptr,nullptr,traced);
  }

  VkExtent3D RtxVr::beginFrame(RtxContext& ctx,VkExtent3D flat) {
    m_frameEligible=false;
    m_stereoFrame=false;
    if(m_recordingThread.load(std::memory_order_acquire)) { collectRecordings(); }
    uint64_t generation;
    bool requested;
    {
      std::lock_guard lock(m_requestMutex);
      generation=m_generation; requested=m_active;
      if (m_cameraFrame!=m_device->getCurrentFrameId() || m_cameraGeneration!=generation) {
        m_frame=m_requested; m_frameProjection=m_projection;m_frameNearestDepth=m_nearestDepth;
      }
    }
    if (generation!=m_renderGeneration || !requested) {
      const bool hadResources=m_ready;
      ctx.flushCommandList();
      clearResources(true); m_renderGeneration=generation;
      if (ctx.getCommonObjects()->hasRightEyeState()) { ctx.getCommonObjects()->releaseRightEyeState(); }
      m_stereoMode=false;
      { std::lock_guard lock(m_requestMutex); m_status.stereoActive=0; }
      if (!requested) {
        RtxOptionManager::applyPendingValues(m_device,false);
        if (hadResources && m_flatExtent.width) { ctx.resetScreenResolution(m_flatExtent); }
        std::lock_guard lock(m_requestMutex);
        if (m_generation==generation && !m_active) { m_work=false; }
        return flat;
      }
    }
    m_flatExtent=flat;
    m_canvasOwner.set(static_cast<DxvkContext*>(&ctx));
    {
      // True stereo traces each eye whenever the cameras followed both this frame, eligible to submit or not,
      // so each eye's history advances once a frame.
      const uint32_t frame=m_device->getCurrentFrameId();
      const auto& cameras=ctx.getSceneManager().getCameraManager();
      m_stereoFrame=m_stereoMode && m_ready && cameras.getEyeCamera(0).isValid(frame) && cameras.getEyeCamera(1).isValid(frame);
    }
    {
      std::lock_guard lock(m_requestMutex);
      // SDK readiness precedes the add-on's view hooks. Wait for their first camera, and never
      // submit the same pose twice while Lua waits for a queued render or a scene is absent.
      if (!m_active) { return flat; }
      if (m_latestPose<=m_consumedPose ||
          !vrpolicy::cameraReady(m_device->getCurrentFrameId(),generation,m_cameraFrame,m_cameraGeneration)) {
        return m_ready ? renderExtent() : flat;
      }
    }
    bool initialised=true;
    if(!vrpolicy::resources([&] { if(!m_ready) { initialised=initialise(ctx); } },
        [&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); }) || !initialised) { return flat; }
    applyQuality(ctx);
    updateStereo(ctx);
    if(!m_hasFocus) {
      std::lock_guard calls(m_openVrMutex);
      if(active()&&m_compositor) { m_hasFocus=pace(); }
      if(!m_hasFocus) { return renderExtent(); }
    }
    const auto& camera=ctx.getSceneManager().getCamera();
    const auto origin=camera.getPosition(false); const auto dir=camera.getDirection(false); const auto up=camera.getUp(false);
    const float pos[3] {origin.x,origin.y,origin.z};
    uint64_t matched=0,unmatched=0;
    {
      std::lock_guard lock(m_requestMutex);
      if (!m_active || generation!=m_generation) { return flat; }
      const auto selection=m_poses.select(pos,{dir.x,dir.y,dir.z},{up.x,up.y,up.z},m_framePose,m_consumedPose);
      if(selection==vrmath::PoseRing::Selection::Stale) {
        ++m_staleCameras;
        Logger::info(str::format("RTX VR stale camera: pose=",m_framePose.sequence,", consumed=",m_consumedPose,", skipped=",m_staleCameras));
        return renderExtent();
      }
      const bool poseMatched=selection==vrmath::PoseRing::Selection::Fresh;
      if(!vrpolicy::firstPoseReady(poseMatched,m_consumedPose)) {
        Logger::info("RTX VR skipped initial camera: waiting for the first VR pose match");
        return renderExtent();
      }
      if(!poseMatched) {
        Logger::warn(str::format("RTX VR unmatched camera: position=",origin.x,",",origin.y,",",origin.z,
          ", direction=",dir.x,",",dir.y,",",dir.z,", up=",up.x,",",up.y,",",up.z,
          ", newest pose=",m_framePose.sequence,", consumed=",m_consumedPose,
          ", pose position=",m_framePose.cameraOrigin[0],",",m_framePose.cameraOrigin[1],",",m_framePose.cameraOrigin[2],
          ", pose angles=",m_framePose.cameraAngles[0],",",m_framePose.cameraAngles[1],",",m_framePose.cameraAngles[2]));
      }
      if (m_framePose.sequence<=m_consumedPose) { return renderExtent(); }
      m_frameEligible=true;
      if (poseMatched) { ++m_status.posesMatched; } else { ++m_status.posesUnmatched; }
      m_status.centreWidth=m_frameProjection.width; m_status.centreHeight=m_frameProjection.height;
      m_status.eyeWidth=m_eyes[0].image->info().extent.width; m_status.eyeHeight=m_eyes[0].image->info().extent.height;
      matched=m_status.posesMatched; unmatched=m_status.posesUnmatched;
    }
    applyOverlayRequests(ctx);
    if ((m_frames%120)==0 || camera.isCameraCut()) {
      Logger::info(str::format("RTX VR camera: main, cut=",camera.isCameraCut(),", FOV=",camera.getFov(),
        ", pose=",m_framePose.sequence,", matched=",matched,", unmatched=",unmatched));
    }
    return renderExtent();
  }

  double RtxVr::cpuWallMs() {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  double RtxVr::threadRunMs() {
    FILETIME creation {},exit {},kernel {},user {};
    if (!GetThreadTimes(GetCurrentThread(),&creation,&exit,&kernel,&user)) { return 0; }
    const uint64_t ticks=(uint64_t(kernel.dwHighDateTime)<<32)+kernel.dwLowDateTime+
      (uint64_t(user.dwHighDateTime)<<32)+user.dwLowDateTime;
    return ticks*0.0001;
  }

  void RtxVr::recordingBegin(DxvkContext& ctx) {
    if (!m_recordingThread.load(std::memory_order_acquire) || !active()) { return; }
    std::lock_guard lock(m_recordingMutex);
    if (!m_recordingThread.load() || !active()) { return; }
    vrpolicy::resources([&] {
    Recording recording;
    if (!m_freeRecordings.empty()) {
      recording=std::move(m_freeRecordings.back()); m_freeRecordings.pop_back();
    } else {
      recording.begin=m_device->createGpuQuery(VK_QUERY_TYPE_TIMESTAMP,0,0);
      recording.end=m_device->createGpuQuery(VK_QUERY_TYPE_TIMESTAMP,0,0);
    }
    recording.completed=new sync::Fence(0);
    ctx.writeTimestamp(recording.begin);
    m_recordings[&ctx]=std::move(recording);
    },[&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); });
  }

  void RtxVr::recordingEnd(DxvkContext& ctx) {
    if (!m_recordingThread.load(std::memory_order_acquire) || !active()) { return; }
    std::lock_guard lock(m_recordingMutex);
    if (!m_recordingThread.load() || !active()) { return; }
    const auto found=m_recordings.find(&ctx);
    if (found==m_recordings.end()) { return; }
    ctx.writeTimestamp(found->second.end);
    ctx.signal(found->second.completed,1);
    m_markedSubmissions.insert(ctx.getCommandList().ptr());
    m_closedRecordings.push_back(std::move(found->second)); m_recordings.erase(found);
    m_untrackedSubmissions.fetch_add(vrpolicy::boundRecordings(m_closedRecordings));
  }

  void RtxVr::noteSubmission(const DxvkCommandList* list) {
    if (!m_recordingThread.load() || !active()) { return; }
    std::lock_guard lock(m_recordingMutex);
    if (!m_markedSubmissions.erase(list)) { ++m_untrackedSubmissions; }
  }

  void RtxVr::collectRecordings() {
    std::lock_guard lock(m_recordingMutex);
    for (auto at=m_closedRecordings.begin(); at!=m_closedRecordings.end();) {
      // This fork resets queries on the GPU; old availability can survive until that reset.
      if (!at->completed->value()) { ++at; continue; }
      DxvkQueryData first {},last {};
      if (at->begin->getData(first)!=DxvkGpuQueryStatus::Available ||
          at->end->getData(last)!=DxvkGpuQueryStatus::Available) { ++at; continue; }
      const vrtiming::Interval interval {first.timestamp.time,last.timestamp.time};
      if (interval.end>=interval.begin) {
        const auto position=std::lower_bound(m_gpuIntervals.begin(),m_gpuIntervals.end(),interval.begin,
          [](const auto& value,uint64_t begin) { return value.begin<begin; });
        m_gpuIntervals.insert(position,interval);
      }
      m_freeRecordings.push_back(std::move(*at)); at=m_closedRecordings.erase(at);
    }
    if (m_gpuIntervals.size()>4096) { m_gpuIntervals.erase(m_gpuIntervals.begin(),m_gpuIntervals.end()-4096); }
    if (m_closedRecordings.size()>1024) { ++m_untrackedSubmissions; m_closedRecordings.pop_front(); }
  }

  std::string RtxVr::profileJson(const Timer& timer,const std::array<DxvkQueryData,vrtiming::kStages>& data) {
    const double factor=m_device->properties().core.properties.limits.timestampPeriod/1e6;
    const bool coverage=timer.untrackedBegin==timer.untrackedEnd && !m_gpuIntervals.empty() &&
      m_gpuIntervals.front().begin<=data.front().timestamp.time && m_gpuIntervals.back().end>=data.back().timestamp.time;
    std::array<double,vrtiming::kPasses> elapsed {},work {};
    double gaps=0;
    for (size_t i=0; i<vrtiming::kPasses; ++i) {
      const uint64_t begin=data[i].timestamp.time,end=data[i+1].timestamp.time;
      elapsed[i]=(end-begin)*factor;
      const double covered=vrtiming::covered(begin,end,m_gpuIntervals)*factor;
      work[i]=vrtiming::external(i) ? elapsed[i] : std::min(elapsed[i],covered);
      gaps+=elapsed[i]-work[i];
    }
    m_cpuProfileRunTotal+=std::max(0.0,timer.cpuRunEnd-timer.cpuRunBegin); ++m_cpuProfileFrames;
    const float path=float(work[1]+work[2]+work[3]+work[4]);
    const float upscale=float(work[5]),warp=float(work[7]+work[8]);
    const double rawTotal=(data.back().timestamp.time-data.front().timestamp.time)*factor;
    const float other=float(std::max(0.0,rawTotal-path-upscale-warp));
    const float total=path+upscale+warp+other;
    {
      std::lock_guard lock(m_requestMutex);
      m_status.gpuMsPathTrace=path; m_status.gpuMsUpscale=upscale; m_status.gpuMsWarp=warp;
      m_status.gpuMsOther=other; m_status.gpuMsTotal=total;
      // On a headset the frame also waits on the CPU (pacing), which is not work: Auto reads this instead.
      m_status.gpuMsWork=float(coverage ? std::max(0.0,rawTotal-gaps) : rawTotal);
    }
    std::ostringstream json; json.imbue(std::locale::classic()); json<<std::fixed<<std::setprecision(6);
    json<<"{\"frame\":"<<timer.frame<<",\"pose\":"<<timer.pose
      <<",\"stale_camera_frames\":"<<m_staleCameras
      <<",\"warp_search_override\":"<<m_warpSearchTaps<<",\"warp_maximum_steps\":"<<m_maxWarpSteps
      <<",\"coverage_known\":"<<(coverage ? "true" : "false")
      <<",\"untracked_submissions\":"<<(timer.untrackedEnd-timer.untrackedBegin)
      <<",\"gpu_total_ms\":"<<rawTotal<<",\"gpu_queue_wait_cpu_ms\":"<<(coverage ? gaps : 0)
      <<",\"unattributed_queue_ms\":"<<(coverage ? 0 : gaps)
      <<",\"render_thread_cpu_ms\":"<<std::max(0.0,timer.cpuRunEnd-timer.cpuRunBegin)
      <<",\"render_thread_cpu_average_ms\":"<<(m_cpuProfileRunTotal/m_cpuProfileFrames)
      <<",\"render_thread_cycle_ms\":"<<std::max(0.0,timer.cpuWallEnd-timer.cpuWallBegin)
      <<",\"render_injection_wall_ms\":"<<std::max(0.0,timer.cpuWallEnd-timer.cpuScopeBegin)
      <<",\"cpu_submit_ms\":"<<timer.cpuSubmit<<",\"denoising_fused_in_upscaler\":true,\"passes\":{";
    for (size_t i=0; i<vrtiming::kPasses; ++i) {
      if (i) { json<<','; }
      json<<'\"'<<vrtiming::kNames[i]<<"\":{\"gpu_ms\":"<<work[i]<<",\"span_ms\":"<<elapsed[i]<<'}';
    }
    json<<"},\"status_sums\":{\"path\":"<<path<<",\"upscale\":"<<upscale<<",\"warp\":"<<warp
      <<",\"other\":"<<other<<",\"total\":"<<total<<"}}";
    return json.str();
  }

  bool RtxVr::resolveTimer(Timer& timer) {
    if (!timer.pending) { return true; }
    std::array<DxvkQueryData,vrtiming::kStages> data {};
    for (size_t i=0; i<data.size(); ++i) {
      if (timer.queries[i]->getData(data[i])!=DxvkGpuQueryStatus::Available) { return false; }
    }
    m_lastProfile=profileJson(timer,data);
    if ((timer.frame%60)==0 || !timer.captureFolder.empty()) { Logger::info(str::format("RTX VR profile ",m_lastProfile)); }
    if (!timer.captureFolder.empty()) {
      std::error_code error; std::filesystem::create_directories(timer.captureFolder,error);
      std::ofstream file(timer.captureFolder/L"timings.json",std::ios::binary);
      file<<m_lastProfile<<'\n';
    }
    timer.pending=false; return true;
  }

  void RtxVr::timestamp(RtxContext& ctx,vrtiming::Stage stage) {
    if (!m_ready || !frameActive()) { return; }
    // True stereo writes each stage once, from the left eye's passes.
    if (vreye::active()==1) { return; }
    const auto index=static_cast<size_t>(stage);
    if (stage==vrtiming::Stage::FrameBegin) {
      if (m_armTiming) {
        m_recordingThread.store(GetCurrentThreadId(),std::memory_order_release);
        m_armTiming=false; ctx.flushCommandList();
      }
      collectRecordings();
      auto& old=m_timers[m_timerIndex]; m_timer=nullptr;
      if (!resolveTimer(old)) { return; }
      old.frame=m_device->getCurrentFrameId(); old.pose=m_framePose.sequence;
      old.untrackedBegin=m_untrackedSubmissions.load();
      old.cpuScopeBegin=cpuWallMs();
      old.cpuWallBegin=m_lastCpuWall ? m_lastCpuWall : old.cpuScopeBegin;
      old.cpuRunBegin=m_lastCpuRun ? m_lastCpuRun : threadRunMs();
      old.captureFolder=m_frameCaptureWhat ? m_frameCaptureFolder : std::filesystem::path();
      m_timer=&old;
    }
    if (m_timer && (stage!=vrtiming::Stage::FrameEnd || m_timer->pending)) { ctx.writeTimestamp(m_timer->queries[index]); }
    if (stage==vrtiming::Stage::FrameEnd) {
      m_lastCpuWall=cpuWallMs(); m_lastCpuRun=threadRunMs();
      if (m_timer) {
        m_timer->cpuWallEnd=m_lastCpuWall; m_timer->cpuRunEnd=m_lastCpuRun;
        m_timer->untrackedEnd=m_untrackedSubmissions.load();
        std::lock_guard lock(m_requestMutex); m_timer->cpuSubmit=m_status.cpuMsSubmit;
      }
      m_timer=nullptr; m_timerIndex=(m_timerIndex+1)%m_timers.size();
      collectRecordings();
    }
  }

  void RtxVr::output(RtxContext& ctx,const Rc<DxvkImage>& colour,const Rc<DxvkImageView>& depth,const Rc<DxvkImage>& game) {
    if (!m_ready || !active()) { return; }
    if (!m_frameEligible) { mirror(ctx,game); return; }
    ScopedCpuProfileZone();
    timestamp(ctx,vrtiming::Stage::WarpBegin);
    const auto depthSize=depth->imageInfo().extent;
    if(!vrpolicy::resources([&] {
      if(m_depthCoverage.image==nullptr||m_depthCoverage.image->info().extent.width!=depthSize.width||m_depthCoverage.image->info().extent.height!=depthSize.height) {
        m_depthCoverage=makeImage(ctx,depthSize,VK_FORMAT_R32_SFLOAT);
        m_depthTileMinimum=makeImage(ctx,{(depthSize.width+7)/8,(depthSize.height+7)/8,1},VK_FORMAT_R32_SFLOAT);
      }
      if(m_depthFrameMinimum.image==nullptr) { m_depthFrameMinimum=makeImage(ctx,{1,1,1},VK_FORMAT_R32_SFLOAT); }
      if(m_warpDispatchArguments==nullptr) {
        DxvkBufferCreateInfo info {};
        info.size=2*sizeof(VkDispatchIndirectCommand);
        info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        info.stages=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
        info.access=VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        m_warpDispatchArguments=m_device->createBuffer(info,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,DxvkMemoryStats::Category::RTXBuffer,"VR warp dispatch arguments");
      }
      ctx.changeImageLayout(m_depthCoverage.image,VK_IMAGE_LAYOUT_GENERAL);
      ctx.changeImageLayout(m_depthTileMinimum.image,VK_IMAGE_LAYOUT_GENERAL);
      ctx.bindResourceView(0,depth,nullptr);ctx.bindResourceView(1,m_depthCoverage.view,nullptr);
      ctx.bindResourceView(2,m_depthTileMinimum.view,nullptr);
      ctx.bindShader(VK_SHADER_STAGE_COMPUTE_BIT,VrDepthCoverageShader::getShader());
      ctx.dispatch((depthSize.width+7)/8,(depthSize.height+7)/8,1);
      ctx.changeImageLayout(m_depthFrameMinimum.image,VK_IMAGE_LAYOUT_GENERAL);
      ctx.bindResourceView(0,m_depthTileMinimum.view,nullptr);ctx.bindResourceView(1,m_depthFrameMinimum.view,nullptr);
      ctx.bindResourceBuffer(2,DxvkBufferSlice(m_warpDispatchArguments,0,2*sizeof(VkDispatchIndirectCommand)));
      ctx.bindShader(VK_SHADER_STAGE_COMPUTE_BIT,VrDepthRangeShader::getShader());
      ctx.setPushConstantBank(DxvkPushConstantBank::RTX);
      VrDepthRangeArgs rangeArgs {};
      const auto eyeSize=m_eyes[0].image->info().extent;
      rangeArgs.dispatch={float((eyeSize.width+15)/16),float((eyeSize.height+15)/16),float(m_frameNearestDepth*m_frame.worldUnitsPerMetre),0};
      ctx.pushConstants(0,sizeof(rangeArgs),&rangeArgs);
      ctx.dispatch(1,1,1);
    },[&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); })) { return; }
    timestamp(ctx,vrtiming::Stage::WarpDispatchBegin);
    uint32_t maxSteps=0;
    for(const auto& eye:m_frame.eyes) for(double u:{0.,1.}) for(double v:{0.,1.}) {
      const auto start=vrmath::warpAtDepth(m_frameProjection,eye,u,v,
        vrmath::kMinimumSearchDepthMetres*m_frame.worldUnitsPerMetre,m_frame.worldUnitsPerMetre);
      const auto infinity=vrmath::project(m_frameProjection,vrmath::eyeRay(eye,u,v));
      maxSteps=std::max(maxSteps,vrmath::searchSteps(start,infinity,depth->imageInfo().extent.width,
        depth->imageInfo().extent.height,m_warpSearchTaps));
    }
    if(maxSteps!=m_maxWarpSteps) {
      m_maxWarpSteps=maxSteps;
      Logger::info(str::format("RTX VR dynamic warp search: up to ",maxSteps," intervals, ",maxSteps+1,
        " positions; GPU minimum chooses 0.15 m to ",m_frameNearestDepth," m, depth ",depth->imageInfo().extent.width,"x",depth->imageInfo().extent.height));
    }
    {
    ScopedGpuProfileZone(&ctx, "VR eye warp");
    DxvkImageViewCreateInfo desc {};
    desc.type=VK_IMAGE_VIEW_TYPE_2D; desc.format=colour->info().format; desc.aspect=VK_IMAGE_ASPECT_COLOR_BIT;
    desc.usage=VK_IMAGE_USAGE_SAMPLED_BIT; desc.numLevels=1; desc.numLayers=1;
    Rc<DxvkImageView> view;
    if(!vrpolicy::resources([&] { view=m_device->createImageView(colour,desc); },
        [&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); })) { return; }
    ctx.setPushConstantBank(DxvkPushConstantBank::RTX);
    ctx.bindDrawBuffers(DxvkBufferSlice(m_warpDispatchArguments,0,2*sizeof(VkDispatchIndirectCommand)),DxvkBufferSlice());
    for (int i=0;i<2;++i) {
      const auto& e=m_frame.eyes[i]; const auto& m=e.eyeToHead.m;
      VrWarpArgs args {};
      args.tangents={e.tanLeft,e.tanRight,e.tanTop,e.tanBottom};
      args.eyeRow0={m[0][0],m[0][1],m[0][2],m[0][3]*m_frame.worldUnitsPerMetre};
      args.eyeRow1={m[1][0],m[1][1],m[1][2],m[1][3]*m_frame.worldUnitsPerMetre};
      args.eyeRow2={m[2][0],m[2][1],m[2][2],m[2][3]*m_frame.worldUnitsPerMetre};
      args.centre={float(m_frameProjection.tanX),float(m_frameProjection.tanY),
        float(m_frameNearestDepth*m_frame.worldUnitsPerMetre),float(m_warpSearchTaps)};
      args.range={float(vrmath::kMinimumSearchDepthMetres*m_frame.worldUnitsPerMetre),0,0,0};
      ctx.changeImageLayout(m_eyes[i].image,VK_IMAGE_LAYOUT_GENERAL);
      ctx.bindResourceView(0,view,nullptr); ctx.bindResourceView(1,m_depthCoverage.view,nullptr); ctx.bindResourceView(2,m_eyes[i].view,nullptr);
      ctx.bindResourceView(3,m_depthFrameMinimum.view,nullptr);
      ctx.bindResourceView(4,m_depthTileMinimum.view,nullptr);
      ctx.bindShader(VK_SHADER_STAGE_COMPUTE_BIT,VrWarpFixedShader::getShader());
      const VrWarpFixedArgs fixedArgs {args.tangents,args.eyeRow0,args.eyeRow1,args.eyeRow2,args.centre};
      ctx.pushConstants(0,sizeof(fixedArgs),&fixedArgs);
      ctx.dispatchIndirect(0);
      ctx.bindShader(VK_SHADER_STAGE_COMPUTE_BIT,VrWarpShader::getShader());
      ctx.pushConstants(0,sizeof(args),&args);
      ctx.dispatchIndirect(sizeof(VkDispatchIndirectCommand));
    }
    }
    finish(ctx,game,colour,depth->image(),depth->imageInfo().extent);
  }

  void RtxVr::finish(RtxContext& ctx,const Rc<DxvkImage>& game,const Rc<DxvkImage>& colour,const Rc<DxvkImage>& depth,VkExtent3D traced) {
    timestamp(ctx,vrtiming::Stage::MirrorBegin);
    mirror(ctx,game);
    timestamp(ctx,vrtiming::Stage::CaptureBegin);
    {
      std::lock_guard lock(m_requestMutex);
      auto request=m_captureRequest.consume();m_frameCaptureFolder=std::move(request.first);m_frameCaptureWhat=request.second;
      if(m_timer&&m_frameCaptureWhat) { m_timer->captureFolder=m_frameCaptureFolder; }
    }
    if (m_frameCaptureWhat) {
      std::error_code error; std::filesystem::create_directories(m_frameCaptureFolder,error);
      // True stereo has no centre view to capture.
      if ((m_frameCaptureWhat&RTXVR_CAPTURE_CENTRE) && colour!=nullptr && depth!=nullptr) {
        captureImage(ctx,colour,m_frameCaptureFolder/L"centre.png");
        captureImage(ctx,m_depthCoverage.image,m_frameCaptureFolder/L"centre_depth_coverage.png",true);
        captureImage(ctx,m_depthFrameMinimum.image,m_frameCaptureFolder/L"frame_minimum_depth.png",true);
        captureImage(ctx,depth,m_frameCaptureFolder/L"centre_depth.png",true);
      }
      if (m_frameCaptureWhat&RTXVR_CAPTURE_EYES) {
        captureImage(ctx,m_eyes[0].image,m_frameCaptureFolder/L"left.png"); captureImage(ctx,m_eyes[1].image,m_frameCaptureFolder/L"right.png");
      }
    }
    timestamp(ctx,vrtiming::Stage::SubmitBegin);
    submit(ctx);
    timestamp(ctx,vrtiming::Stage::RasterBegin);
    // Close the SDK interval before later game-thread work can delay this recording.
    ctx.flushCommandList();
    {
      std::lock_guard lock(m_requestMutex);
      if (m_generation==m_renderGeneration) {
        m_consumedPose=m_framePose.sequence;
        ++m_status.framesRendered;
        if (m_active) { m_status.state=RTXVR_STATE_RUNNING; }
        m_status.renderWidth=traced.width; m_status.renderHeight=traced.height;
        m_status.stereoActive=m_stereoFrame ? 1u : 0u;
      }
    }
    if (m_frame.flags&RTXVR_START_RENDER_PACING) {
      std::lock_guard calls(m_openVrMutex);
      if (active() && m_compositor) { m_hasFocus=pace(); }
    }
    ++m_frames; m_lastOutputFrame=m_device->getCurrentFrameId();
    // Menu and camera-only frames must not arm a query set with missing dispatch timestamps.
    if (m_timer) { m_timer->pending=true; }
  }

  void RtxVr::mirror(RtxContext& ctx,const Rc<DxvkImage>& game) {
    if(windowWithoutMirror()) { clearWindow(ctx,game);return; }
    if (!(m_frame.flags&RTXVR_START_NO_MIRROR)) {
      // Crop the eye to the desktop aspect, keeping the centre and leaving subsequent game UI on top.
      const auto src=m_eyes[0].image->info().extent; const auto dst=game->info().extent;
      uint32_t w=src.width,h=src.height;
      if (uint64_t(w)*dst.height>uint64_t(h)*dst.width) { w=uint32_t(uint64_t(h)*dst.width/dst.height); }
      else { h=uint32_t(uint64_t(w)*dst.height/dst.width); }
      VkImageBlit blit {};
      blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; blit.dstSubresource=blit.srcSubresource;
      blit.srcOffsets[0]={int32_t((src.width-w)/2),int32_t((src.height-h)/2),0};
      blit.srcOffsets[1]={blit.srcOffsets[0].x+int32_t(w),blit.srcOffsets[0].y+int32_t(h),1};
      blit.dstOffsets[1]={int32_t(dst.width),int32_t(dst.height),1};
      const VkComponentMapping identity {VK_COMPONENT_SWIZZLE_IDENTITY,VK_COMPONENT_SWIZZLE_IDENTITY,VK_COMPONENT_SWIZZLE_IDENTITY,VK_COMPONENT_SWIZZLE_IDENTITY};
      ctx.blitImage(game,identity,m_eyes[0].image,identity,blit,VK_FILTER_LINEAR);
    }
  }

  vr::VRVulkanTextureData_t RtxVr::textureData(const Image& image) const {
    const auto& queue=m_device->queues().graphics;
    const auto& info=image.image->info();
    return {uint64_t(image.image->handle()),m_device->handle(),m_device->adapter()->handle(),m_device->instance()->handle(),
      queue.queueHandle,queue.queueFamily,info.extent.width,info.extent.height,uint32_t(info.format),1};
  }

  namespace {
    double poseClock() { LARGE_INTEGER t{},f{}; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); return double(t.QuadPart)/double(f.QuadPart); }
  }
  void RtxVr::resolvePoses() {
    if(!vrpolicy::sdkCallsEnabled(m_frame.flags)||!m_compositor) { return; }
    vr::Compositor_FrameTiming frames[32] {};
    for (auto& frame:frames) { frame.m_nSize=sizeof(frame); }
    const auto count=m_compositor->GetFrameTimings(frames,32);
    for (auto at=m_poseTimings.begin();at!=m_poseTimings.end();) {
      bool resolved=false;
      for (uint32_t i=0;i<count;++i) {
        const auto& t=frames[i];
        if (t.m_nFrameIndex!=at->index || !t.m_nNumFramePresents || !t.m_nNumVSyncsToFirstView) { continue; }
        const double photons=m_system ? m_system->GetFloatTrackedDeviceProperty(0,vr::Prop_SecondsFromVsyncToPhotons_Float) : 0;
        const double afterSubmit=t.m_nNumVSyncsToFirstView/double(m_frame.refreshHz)-t.m_flNewFrameReadyMs/1000.0+photons;
        const double display=at->submit+afterSubmit;
        const double age=display-at->pose.sampleTimeSeconds;
        if (at->pose.sampleTimeSeconds>0 && afterSubmit>=0 && afterSubmit<0.25 && age>=0 && age<0.5) {
          const double intervals=std::max(0.0,(age-at->pose.baseSecondsToPhotons)*m_frame.refreshHz);
          std::lock_guard lock(m_requestMutex);
          m_status.pipelineIntervals=m_status.timingSamples ? m_status.pipelineIntervals*0.9+intervals*0.1 : intervals;
          ++m_status.timingSamples; m_status.poseAgeMs=age*1000;
          m_status.predictionErrorMs=(display-at->pose.predictedDisplayTimeSeconds)*1000;
          m_status.lastPoseSequence=at->pose.sequence;
        }
        resolved=true; break;
      }
      if (resolved || m_poseTimings.size()>24) { at=m_poseTimings.erase(at); } else { ++at; }
    }
  }
  bool RtxVr::pace() {
    if(!vrpolicy::sdkCallsEnabled(m_frame.flags)||!m_compositor) { return true; }
    std::array<vr::TrackedDevicePose_t,vr::k_unMaxTrackedDeviceCount> unused {};
    const auto began=std::chrono::steady_clock::now();
    auto error=m_compositor->WaitGetPoses(unused.data(),uint32_t(unused.size()),nullptr,0);
    if(error==vr::VRCompositorError_None&&m_testFocusIntervals) {
      --m_testFocusIntervals;error=vr::VRCompositorError_DoNotHaveFocus;
      Logger::info("RTX VR test: injected a focus-loss interval");
    }
    const auto ms=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-began).count();
    { std::lock_guard lock(m_requestMutex); ++m_status.renderWaitCalls; m_status.renderWaitMs=ms;
      m_status.renderWaitMaxMs=std::max(m_status.renderWaitMaxMs,ms); }
    const auto result=m_waitPolicy.result(int(error),cpuWallMs()/1000);
    if(error!=vr::VRCompositorError_None) {
      std::lock_guard lock(m_requestMutex);
      if(error==vr::VRCompositorError_DoNotHaveFocus) { ++m_status.focusLossIntervals; }
      else { ++m_status.waitFailures; }
    }
    if(result==vrpolicy::WaitResult::Fail) { fail(RTXVR_E_INTERFACE,str::format("Render-side WaitGetPoses: ",int(error))); }
    resolvePoses();
    return result==vrpolicy::WaitResult::Ready;
  }
  void RtxVr::submit(RtxContext& ctx) {
    if (!vrpolicy::sdkCallsEnabled(m_frame.flags)) { return; }
    ScopedCpuProfileZoneN("SteamVR Submit");
    std::lock_guard calls(m_openVrMutex);
    if (!active() || !m_compositor) { return; }
    for (auto& eye:m_eyes) { ctx.changeImageLayout(eye.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); }
    ctx.flushCommandList();
    {
    SubmissionLock queue(m_device);
    const auto begin=std::chrono::steady_clock::now();
    bool success=true;
    for (int i=0;i<2;++i) {
      auto data=textureData(m_eyes[i]);
      vr::VRTextureWithPose_t texture {};
      texture.handle=&data; texture.eType=vr::TextureType_Vulkan; texture.eColorSpace=vr::ColorSpace_Gamma;
      std::memcpy(&texture.mDeviceToAbsoluteTracking,&m_framePose.hmdToTracking,sizeof(m_framePose.hmdToTracking));
      const auto flags=(m_framePose.structSize && !(m_framePose.flags&RTXVR_POSE_SCRIPTED)) ? vr::Submit_TextureWithPose : vr::Submit_Default;
      const auto error=m_compositor->Submit(vr::EVREye(i),&texture,nullptr,flags);
      if (error!=vr::VRCompositorError_None) {
        success=false;
        std::lock_guard lock(m_requestMutex); ++m_status.submitErrors; m_status.lastSubmitError=error;
      }
    }
    const float ms=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-begin).count();
    m_compositor->PostPresentHandoff();
    vr::Compositor_FrameTiming timing {}; timing.m_nSize=sizeof(timing);
    if (success && m_compositor->GetFrameTiming(&timing,0)) { m_poseTimings.push_back({timing.m_nFrameIndex,m_framePose,poseClock()}); }
    { std::lock_guard lock(m_requestMutex); if (success) { ++m_status.framesSubmitted; } m_status.cpuMsSubmit=ms; }
    }
    resolvePoses();
  }

  void RtxVr::observeTarget(DxvkContext& ctx,const Rc<DxvkImage>& image) {
    if(!m_canvasOwner.owns(&ctx)) { return; }
    if (!m_ready || !active() || image == nullptr) { return; }
    const auto size=image->info().extent;
    for (auto& item:m_overlays) {
      auto& overlay=item.second;
      if(overlay.windowFlags) { continue; }
      if (size.width!=overlay.width || size.height!=overlay.height) { continue; }
      if(!vrpolicy::resources([&] {
        if (overlay.texture.image == nullptr) { testAllocation(AllocationTestSite::Overlay);overlay.texture=makeImage(ctx,size); }
        RtxContext::blitImageHelper(&ctx,image,overlay.texture.image,VK_FILTER_NEAREST);
        overlay.dirty=true;
      },[&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); })) { return; }
    }
  }

  void RtxVr::present(RtxContext& ctx,const Rc<DxvkImage>& game) {
    if(m_recordingThread.load(std::memory_order_acquire)) { collectRecordings(); }
    if (!m_ready || !active()) { return; }
    applyOverlayRequests(ctx);
    const bool traced=m_lastOutputFrame==m_device->getCurrentFrameId();
    if (traced!=m_hadTracedScene) {
      Logger::info(traced ? "RTX VR scene resumed: producing new eyes" :
        "RTX VR no traced scene: no new eyes; SteamVR retains the previous submission; raster overlays may update");
      m_hadTracedScene=traced;
    }
    timestamp(ctx,vrtiming::Stage::OverlayBegin);
    if(game!=nullptr) {
      for(auto& item:m_overlays) {
        auto& overlay=item.second;
        if(!(overlay.windowFlags&RTXVR_WINDOW_SHOW)) { continue; }
        if(!vrpolicy::resources([&] {
          const auto extent=game->info().extent;
          const auto size=vrpolicy::windowSize(extent.width,extent.height);
          if(overlay.texture.image!=nullptr&&(overlay.texture.image->info().extent.width!=size.first||overlay.texture.image->info().extent.height!=size.second)) {
            releaseOverlayImage(ctx,item.first,overlay);
          }
          if(overlay.texture.image==nullptr) { testAllocation(AllocationTestSite::Overlay);overlay.texture=makeImage(ctx,{size.first,size.second,1}); }
          RtxContext::blitImageHelper(&ctx,game,overlay.texture.image,VK_FILTER_LINEAR);overlay.dirty=true;
        },[&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); })) { return; }
      }
    }
    if(m_frameCaptureWhat) { std::error_code error;std::filesystem::create_directories(m_frameCaptureFolder,error); }
    bool updates=false;
    uint32_t bound=0;
    for (auto& item:m_overlays) {
      auto& overlay=item.second;
      if (overlay.texture.image == nullptr) { continue; }
      ++bound;
      if (overlay.dirty) { ctx.changeImageLayout(overlay.texture.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); updates=true; }
      if ((m_frameCaptureWhat&RTXVR_CAPTURE_OVERLAYS)) {
        captureImage(ctx,overlay.texture.image,m_frameCaptureFolder/(L"overlay_"+std::to_wstring(item.first)+L".png"));
      }
    }
    if(updates&&!vrpolicy::sdkCallsEnabled(m_frame.flags)) {
      uint64_t copied=0;
      for(auto& item:m_overlays) {
        if(item.second.dirty) { ++copied;item.second.dirty=false; }
      }
      std::lock_guard lock(m_requestMutex);
      if(m_generation==m_renderGeneration) { m_status.overlayUpdates+=copied; }
    } else if (updates) {
      std::lock_guard calls(m_openVrMutex);
      if (active() && m_overlay) {
        ctx.flushCommandList(); SubmissionLock queue(m_device);
        for (auto& item:m_overlays) {
          if (!item.second.dirty) { continue; }
          auto data=textureData(item.second.texture);
          vr::Texture_t texture {&data,vr::TextureType_Vulkan,vr::ColorSpace_Gamma};
          const auto error=m_overlay->SetOverlayTexture(item.first,&texture);
          if (error==vr::VROverlayError_None) {
            std::lock_guard lock(m_requestMutex); ++m_status.overlayUpdates; m_submittedOverlays.insert(item.first);
          } else { Logger::warn(str::format("RTX VR overlay ",item.first,": error ",int(error))); }
          item.second.dirty=false;
        }
      }
    }
    if ((m_frameCaptureWhat&RTXVR_CAPTURE_MIRROR) && game != nullptr) { captureImage(ctx,game,m_frameCaptureFolder/L"mirror.png"); }
    m_frameCaptureWhat=0;
    timestamp(ctx,vrtiming::Stage::FrameEnd);
    std::lock_guard lock(m_requestMutex); m_status.overlaysBound=bound;
  }

  void RtxVr::beforeSubmission() {
    std::unique_lock calls(m_openVrMutex,std::try_to_lock);
    if (!calls.owns_lock() || !active() || !m_compositor) { return; }
    uint64_t epoch=m_device->getCurrentFrameId();
    {
      std::lock_guard lock(m_requestMutex);
      if(!vrpolicy::sdkCallsEnabled(m_requested.flags)) { return; }
      if(m_requested.flags&RTXVR_START_RENDER_PACING) { epoch=m_status.renderWaitCalls; }
    }
    if (m_timingFrame==epoch) { return; }
    SubmissionLock queue(m_device);
    const auto error=m_compositor->SubmitExplicitTimingData();
    if (error!=vr::VRCompositorError_None) { Logger::warn(str::format("RTX VR explicit timing error: ",int(error))); }
    m_timingFrame=epoch;
  }

  void RtxVr::captureImage(RtxContext& ctx,const Rc<DxvkImage>& image,const std::filesystem::path& path,bool depth) {
    vrpolicy::resources([&] {
    testAllocation(AllocationTestSite::Capture);
    image->recordGameTargetUse(depth ? GameTargetUse::CaptureDepth : GameTargetUse::CaptureColor);
    Rc<DxvkImage> source=image;
    Image temp;
    if (!depth && image->info().format!=VK_FORMAT_R8G8B8A8_UNORM) {
      temp=makeImage(ctx,image->info().extent);
      RtxContext::blitImageHelper(&ctx,image,temp.image,VK_FILTER_NEAREST); source=temp.image;
    }
    const auto size=source->info().extent;
    const VkDeviceSize bytes=VkDeviceSize(size.width)*size.height*4;
    DxvkBufferCreateInfo desc {};
    desc.size=bytes; desc.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    desc.stages=VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_HOST_BIT;
    desc.access=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_HOST_READ_BIT;
    auto buffer=m_device->createBuffer(desc,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,DxvkMemoryStats::Category::RTXBuffer,"VR capture");
    ctx.copyImageToBuffer(buffer,0,1,1,source,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},{0,0,0},size);
    ctx.getCommonObjects()->metaExporter().copyBufferFromGPU(&ctx,DxvkBufferSlice(buffer,0,bytes),[path,size,depth](Rc<DxvkBuffer> readback) {
      const auto* data=static_cast<const uint8_t*>(readback->mapPtr(0));
      if (!data) { return; }
      std::vector<uint8_t> rgba;
      if (depth) {
        const auto rawPath=path.parent_path()/(path.stem().wstring()+L".f32");
        std::ofstream raw(rawPath,std::ios::binary);raw.write(reinterpret_cast<const char*>(data),size_t(size.width)*size.height*sizeof(float));
        rgba.resize(size_t(size.width)*size.height*4);
        const auto* z=reinterpret_cast<const float*>(data);
        for (size_t i=0;i<size_t(size.width)*size.height;++i) {
          const uint8_t value=uint8_t(std::clamp(std::log2(1.f+std::abs(z[i]))/16.f,0.f,1.f)*255);
          rgba[i*4]=value; rgba[i*4+1]=value; rgba[i*4+2]=value; rgba[i*4+3]=255;
        }
        data=rgba.data();
      }
      if (!vrpng::save(path,size.width,size.height,data)) { Logger::err("RTX VR: PNG capture write failed"); }
    });
    },[&](const std::string& message) { fail(RTXVR_E_RESOURCES,message); });
  }
}
