// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <atomic>
#include <filesystem>
#include <deque>
#include <vector>
#include <map>
#include <mutex>
#include <set>
#include "../../util/util_matrix.h"
#include "rtx_common_object.h"
#include "rtx_vr_exports.h"
#include "rtx_vr_math.h"
#include "rtx_vr_timing.h"
#include "rtx_vr_policy.h"
#include "../dxvk_image.h"
#include "../dxvk_buffer.h"
#include "../dxvk_gpu_query.h"
#include "../../util/sync/sync_signal.h"

namespace vr { class IVRSystem; class IVRCompositor; class IVROverlay; struct VRVulkanTextureData_t; }
namespace dxvk {
  class RtxContext;
  class DxvkContext;
  class DxvkCommandList;
  class RtxOptionLayer;
  class RtCamera;
  class RtxVr : public CommonDeviceObject {
  public:
    explicit RtxVr(DxvkDevice* device) : CommonDeviceObject(device) { m_status.structSize=sizeof(m_status); }
    ~RtxVr();
    void onDestroy() override;
    bool hasWork() const { return m_work.load(std::memory_order_acquire); }
    bool active() const { return m_active.load(std::memory_order_acquire); }
    bool frameActive() const { return m_frameEligible && active(); }
    bool useOutput() const { return m_ready && active(); }
    int start(const rtxvr_StartInfo* info);
    void stop();
    int updateEyes(const rtxvr_Eye eyes[2]);
    int setQuality(const rtxvr_Quality* quality);
    int pushPose(const rtxvr_FramePose* pose);
    int overlaySource(uint64_t handle, uint32_t w, uint32_t h);
    int overlayWindow(uint64_t handle, uint32_t flags);
    bool windowWithoutMirror() const { return active()&&m_windowNoMirror.load(std::memory_order_acquire); }
    void prepareWindowFrame(DxvkContext& ctx,const Rc<DxvkImage>& game);
    int capture(const wchar_t* folder, uint32_t what);
    int status(rtxvr_Status* out);
    bool projection(Matrix4& matrix, float& fov, float& aspect);
    VkExtent3D beginFrame(RtxContext& ctx, VkExtent3D flat);
    void timestamp(RtxContext& ctx, vrtiming::Stage stage);
    void applyQuality(RtxContext& ctx);   // render thread: the ladder's step into the session layer
    void recordingBegin(DxvkContext& ctx);
    void recordingEnd(DxvkContext& ctx);
    void noteSubmission(const DxvkCommandList* list);
    void output(RtxContext& ctx, const Rc<DxvkImage>& colour, const Rc<DxvkImageView>& depth, const Rc<DxvkImage>& game);
    // True stereo (render thread): whether the cameras follow each eye, whether this frame traces each eye, an
    // eye's camera and frustum from the centre camera, and each eye's picture into its image.
    bool stereoCameras() const { return m_stereoMode; }
    bool stereoFrame() const { return m_stereoFrame; }
    bool eyeView(int eye, const Matrix4& centreWorldToView, const Matrix4& centreProjection, bool isLHS,
                 Matrix4& worldToView, Matrix4& projection, float& fov, float& aspect) const;
    bool eyeEdges(int eye, float& left, float& right, float& top, float& bottom) const;
    void outputEye(RtxContext& ctx, int eye, const Rc<DxvkImage>& colour);
    void finishStereo(RtxContext& ctx, const Rc<DxvkImage>& game, VkExtent3D traced);
    void observeTarget(DxvkContext& ctx, const Rc<DxvkImage>& image);
    void beforeSubmission();
    void present(RtxContext& ctx, const Rc<DxvkImage>& game);
  private:
    struct Image { Rc<DxvkImage> image; Rc<DxvkImageView> view; };
    struct Overlay { uint32_t width=0,height=0; Image texture; bool dirty=false; uint32_t windowFlags=0; };
    struct OverlayRequest { uint32_t width=0,height=0,windowFlags=0; };
    struct Timer {
      std::array<Rc<DxvkGpuQuery>,vrtiming::kStages> queries;
      bool pending=false;
      uint64_t frame=0,pose=0,untrackedBegin=0,untrackedEnd=0;
      double cpuWallBegin=0,cpuScopeBegin=0,cpuRunBegin=0,cpuRunEnd=0,cpuWallEnd=0;
      float cpuSubmit=0;
      std::filesystem::path captureFolder;
    };
    struct Recording { Rc<DxvkGpuQuery> begin,end; Rc<sync::Fence> completed; };
    Image makeImage(DxvkContext& ctx, VkExtent3D size, VkFormat format=VK_FORMAT_R8G8B8A8_UNORM);
    void finish(RtxContext& ctx, const Rc<DxvkImage>& game, const Rc<DxvkImage>& centre, const Rc<DxvkImage>& depth, VkExtent3D traced);
    void updateStereo(RtxContext& ctx);
    VkExtent3D renderExtent() const;
    void captureImage(RtxContext& ctx, const Rc<DxvkImage>& image, const std::filesystem::path& path, bool depth=false);
    void submit(RtxContext& ctx);
    bool pace();
    enum class AllocationTestSite : uint32_t { None,Eye,Overlay,Capture };
    void testAllocation(AllocationTestSite site);
    void resolvePoses();
    struct PoseTiming { uint32_t index; rtxvr_FramePose pose; double submit; };
    std::deque<PoseTiming> m_poseTimings;
    vr::IVRSystem* m_system=nullptr;
    void mirror(RtxContext& ctx,const Rc<DxvkImage>& game);
    void clearResources(bool synchronize = false);
    void collectRecordings();
    bool resolveTimer(Timer& timer);
    std::string profileJson(const Timer& timer,const std::array<DxvkQueryData,vrtiming::kStages>& data);
    static double cpuWallMs();
    static double threadRunMs();
    void releaseOverlayImage(DxvkContext& ctx,uint64_t handle,Overlay& overlay);
    void retireOverlay(DxvkContext& ctx, uint64_t handle);
    void applyOverlayRequests(DxvkContext& ctx);
    void clearWindow(DxvkContext& ctx,const Rc<DxvkImage>& game);
    bool initialise(RtxContext& ctx);
    void fail(int error, const std::string& message);
    vr::VRVulkanTextureData_t textureData(const Image& image) const;
    std::mutex m_requestMutex, m_openVrMutex;
    std::atomic<bool> m_active {false}, m_work {false};
    uint64_t m_generation=0, m_renderGeneration=0;
    uint64_t m_latestPose=0, m_consumedPose=0;
    uint64_t m_staleCameras=0;
    bool m_frameEligible=false;
    uint64_t m_cameraFrame=~uint64_t(0), m_cameraGeneration=0;
    rtxvr_StartInfo m_requested {}, m_frame {};
    rtxvr_Quality m_quality {}, m_appliedQuality {};
    uint64_t m_qualityGeneration=0, m_renderQualityGeneration=0;
    bool m_stereoMode=false, m_stereoFrame=false, m_stereoRefusalLogged=false;
    vrmath::Projection m_projection {}, m_frameProjection {};
    double m_nearestDepth=vrmath::kNearestEyeDepthMetres,m_frameNearestDepth=vrmath::kNearestEyeDepthMetres;
    vrmath::PoseRing m_poses;
    rtxvr_FramePose m_framePose {};
    rtxvr_Status m_status {};
    std::map<uint64_t,Overlay> m_overlays;
    std::map<uint64_t,OverlayRequest> m_overlayRequests;
    std::map<uint64_t,uint32_t> m_windowSources;
    std::atomic<bool> m_windowNoMirror {false};
    vrpolicy::CaptureRequest m_captureRequest;
    std::filesystem::path m_frameCaptureFolder;
    uint32_t m_frameCaptureWhat=0;
    std::array<Image,2> m_eyes;
    Image m_depthCoverage,m_depthTileMinimum,m_depthFrameMinimum;
    Rc<DxvkBuffer> m_warpDispatchArguments;
    std::array<Timer,8> m_timers;
    Timer* m_timer=nullptr;
    uint32_t m_timerIndex=0;
    uint64_t m_frames=0;
    vr::IVRCompositor* m_compositor=nullptr;
    vr::IVROverlay* m_overlay=nullptr;
    const RtxOptionLayer* m_layer=nullptr;
    VkExtent3D m_flatExtent {};
    bool m_ready=false;
    bool m_hasFocus=true;
    uint32_t m_warpSearchTaps=0,m_maxWarpSteps=0;
    bool m_diagnosticsRead=false;
    uint32_t m_testFocusIntervals=0;
    AllocationTestSite m_testAllocationSite=AllocationTestSite::None;
    vrpolicy::WaitPolicy m_waitPolicy;
    vrpolicy::CanvasOwner m_canvasOwner;
    std::set<uint64_t> m_submittedOverlays;
    uint64_t m_timingFrame=~uint64_t(0);
    std::atomic<uint32_t> m_recordingThread {0};
    std::atomic<uint64_t> m_untrackedSubmissions {0};
    std::mutex m_recordingMutex;
    std::set<const DxvkCommandList*> m_markedSubmissions;
    std::map<DxvkContext*,Recording> m_recordings;
    std::deque<Recording> m_closedRecordings;
    std::vector<Recording> m_freeRecordings;
    std::vector<vrtiming::Interval> m_gpuIntervals;
    double m_lastCpuWall=0,m_lastCpuRun=0;
    bool m_armTiming=true;
    uint64_t m_lastOutputFrame=~uint64_t(0);
    bool m_hadTracedScene=false;
    std::string m_lastProfile;
    double m_cpuProfileRunTotal=0;
    uint64_t m_cpuProfileFrames=0;
  };
}
