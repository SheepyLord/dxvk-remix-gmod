// SPDX-License-Identifier: MIT
#include "../../../src/dxvk/rtx_render/rtx_vr_math.h"
#include "../../../src/dxvk/rtx_render/rtx_vr_timing.h"
#include "../../../src/dxvk/rtx_render/rtx_vr_policy.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <deque>
#include <thread>

namespace {
  int checks = 0;
  void require(bool good, const char* name) {
    ++checks;
    if (!good) { std::fprintf(stderr, "FAILED: %s\n", name); std::exit(1); }
  }
  rtxvr_Eye eye(double cant, double offset) {
    rtxvr_Eye e { -1, 1, -1, 1, {} };
    e.eyeToHead.m[0][0] = float(std::cos(cant)); e.eyeToHead.m[0][2] = float(std::sin(cant));
    e.eyeToHead.m[1][1] = 1;
    e.eyeToHead.m[2][0] = float(-std::sin(cant)); e.eyeToHead.m[2][2] = float(std::cos(cant));
    e.eyeToHead.m[0][3] = float(offset);
    return e;
  }
}
int main() {
  require(dxvk::vrmath::colourCoverageDepth([](double u,double) {return u<.5?1.5:10.;},.5,.5,100,100)==1.5,"thin colour coverage receives its neighbouring near depth");
  require(dxvk::vrmath::colourCoverageDepth([](double u,double) {return 10.+u;},.5,.5,100,100)==10.5,"smooth depth gradients are not dilated");
  require(dxvk::vrmath::colourCoverageDepth([](double,double) {return 0.;},.5,.5,100,100)==1e20,"invalid depth remains far");
  require(dxvk::vrpolicy::validWindowFlags(0)&&dxvk::vrpolicy::validWindowFlags(RTXVR_WINDOW_SHOW),"window source can be disabled or shown");
  require(dxvk::vrpolicy::validWindowFlags(RTXVR_WINDOW_SHOW|RTXVR_WINDOW_NO_MIRROR),"window panel can suppress the mirror");
  require(!dxvk::vrpolicy::validWindowFlags(RTXVR_WINDOW_NO_MIRROR)&&!dxvk::vrpolicy::validWindowFlags(4),"window flags reject orphan suppression and unknown bits");
  require(dxvk::vrpolicy::windowSize(3840,2160)==std::pair<uint32_t,uint32_t>{1920,1080},"4K window overlay is capped at 1920 wide");
  require(dxvk::vrpolicy::windowSize(1280,720)==std::pair<uint32_t,uint32_t>{1280,720},"small window overlay retains its size");
  require(dxvk::vrpolicy::windowSize(0,720)==std::pair<uint32_t,uint32_t>{0,0},"empty window has no copy extent");
  require(!dxvk::vrpolicy::sdkCallsEnabled(RTXVR_START_NO_SUBMIT),"null-interface simulated session never uses OpenVR");
  require(!dxvk::vrpolicy::sdkCallsEnabled(RTXVR_START_NO_SUBMIT|RTXVR_START_RENDER_PACING),"render pacing cannot re-enable SDK calls in simulation");
  require(dxvk::vrpolicy::sdkCallsEnabled(RTXVR_START_RENDER_PACING),"real render pacing uses the compositor");
  require(dxvk::vrpolicy::sdkCallsEnabled(0),"legacy real submission remains enabled");
  {
    using namespace dxvk::vrpolicy;
    require(!cameraReady(2,1,1,1),"new pose cannot make the old flat camera eligible");
    require(!cameraReady(2,2,2,1),"previous session camera is ineligible");
    require(cameraReady(2,2,2,2),"latched VR projection is eligible");
    CanvasOwner owner;int render=1,swapchain=2;
    require(!owner.owns(&swapchain),"canvas owner initially absent");owner.set(&render);
    require(owner.owns(&render)&&!owner.owns(&swapchain),"game-thread swapchain cannot touch render-owned overlay map");
    owner.set(nullptr);require(!owner.owns(&render),"canvas owner released");
    unsigned wrong=0;
    std::thread reader([&] { for(unsigned i=0;i<100000;++i) wrong+=owner.owns(&swapchain); });
    for(unsigned i=0;i<100000;++i) { owner.set(&render);owner.set(nullptr); }reader.join();
    require(!wrong,"foreign context remains excluded during owner changes");
    std::deque<int> records(2048);
    require(boundRecordings(records)==1024&&records.size()==kMaxRecordings,"recordings bounded without an eligible frame or collection");
    WaitPolicy wait;
    require(wait.result(101,0)==WaitResult::Skip,"focus loss is not fatal");
    require(wait.result(101,60)==WaitResult::Skip,"another scene may retain focus");
    require(wait.result(0,61)==WaitResult::Ready,"focus return resumes output");
    require(wait.result(1,62)==WaitResult::Skip&&wait.result(1,66.9)==WaitResult::Skip,"transient wait error tolerated");
    require(wait.result(1,67)==WaitResult::Fail,"persistent wait error fails after five seconds");
    require(wait.result(102,68)==WaitResult::Fail,"invalid texture error is fatal");
    std::string message;
    require(!resources([] { throw dxvk::DxvkError(std::string("allocation")); },[&](const std::string& e) { message=e; })&&message=="allocation",
      "DxvkError becomes an allocation result instead of escaping the render thread");
    require(!resources([] { throw std::bad_alloc(); },[&](const std::string& e) { message=e; }),"standard allocation error caught too");
    require(resources([] {},[&](const std::string&) { require(false,"successful allocation must not fail"); }),"allocation success");
    require(upscaler(false)==Upscaler::Taau&&upscaler(true)==Upscaler::Dlss,"strong VR preset follows GPU capability");
    CaptureRequest request;request.folder=L"capture";request.what=15;
    require(request.what==15,"untraced frame leaves capture pending");
    const auto captured=request.consume();require(captured.second==15&&request.what==0,"output consumes capture exactly once");
  }
  {
    dxvk::vrmath::PoseRing ring;rtxvr_FramePose a{};a.sequence=1;a.structSize=sizeof a;
    require(ring.push(a),"first sequence");auto b=a;b.sequence=2;b.cameraOrigin[0]=0.00001f;require(ring.push(b),"near-identical sequence");
    float origin[3]{},angles[3]{};rtxvr_FramePose found{};
    require(ring.match(origin,angles,found)&&found.sequence==1,"nearest old camera without lower bound");
    require(ring.match(origin,angles,found,1)&&found.sequence==2,"consumed camera cannot hide pending sequence");
    require(!ring.match(origin,angles,found,2)&&found.sequence==0,"no eligible sequence");
    b.sequence=3;b.cameraOrigin[0]=10;require(ring.push(b),"moving pending pose");
    require(ring.select(origin,{1,0,0},{0,0,1},found,2)==dxvk::vrmath::PoseRing::Selection::Stale,
      "a known consumed camera is skipped while a newer different pose is pending");
    origin[0]=10;
    require(ring.select(origin,{1,0,0},{0,0,1},found,2)==dxvk::vrmath::PoseRing::Selection::Fresh&&found.sequence==3,"pending camera resumes");
    origin[0]=5;
    require(ring.select(origin,{1,0,0},{0,0,1},found,2)==dxvk::vrmath::PoseRing::Selection::Unknown&&found.sequence==3,
      "genuinely unknown camera retains the documented newest-pose fallback");
  }

  {
    dxvk::vrmath::PoseRing ring;rtxvr_FramePose pose{};pose.structSize=sizeof pose;
    pose.sequence=1;pose.cameraOrigin[0]=10;ring.push(pose);
    float origin[3]{};rtxvr_FramePose selected{};
    auto match=ring.select(origin,{1,0,0},{0,0,1},selected,0);
    require(match==dxvk::vrmath::PoseRing::Selection::Unknown&&!dxvk::vrpolicy::firstPoseReady(false,0),
      "a latched VR projection with an initial flat camera is not an eye frame");
    origin[0]=10;match=ring.select(origin,{1,0,0},{0,0,1},selected,0);
    require(match==dxvk::vrmath::PoseRing::Selection::Fresh&&dxvk::vrpolicy::firstPoseReady(true,0),
      "the first actual camera match admits output");
    pose.sequence=2;ring.push(pose);origin[0]=5;
    match=ring.select(origin,{1,0,0},{0,0,1},selected,1);
    require(match==dxvk::vrmath::PoseRing::Selection::Unknown&&dxvk::vrpolicy::firstPoseReady(false,1),
      "later unknown cameras retain the counted fallback after a real first match");
  }

  using namespace dxvk::vrmath;
  {
    const std::array<double,7> values {0.,std::numeric_limits<double>::quiet_NaN(),
      std::numeric_limits<double>::infinity(),-8.,100.,0.,-12.};
    require(frameMinimumDepth(values.begin(),values.end())==8.,"frame reduction ignores invalid depths and uses absolute view Z");
    require(searchDepth(100,40)==16.,"far scene keeps the fixed 0.4 metre search and projection");
    require(searchDepth(4,40)==6.,"too-close geometry clamps search to 0.15 metres");
    require(searchDepth(8,40)==8.,"a twenty-centimetre frame expands only the search range");
    require(searchDepth(0,40)==16.,"invalid frame reduction falls back to fixed search");
    require(searchSteps({.7,.5},{.5,.5},1600,1400)==321,"long dynamic ranges retain one-depth-texel spacing beyond 128 intervals");
    const auto farDispatch=warpDispatches(100,2468,2740,40);
    const auto nearDispatch=warpDispatches(6,2468,2740,40);
    require(farDispatch[0][0]==155&&farDispatch[0][1]==172&&farDispatch[1][0]==0,"GPU far selection dispatches only the lightweight fixed kernel");
    require(nearDispatch[0][0]==0&&nearDispatch[1][0]==155,"GPU near selection dispatches only the adaptive kernel");
  }
  rtxvr_Eye eyes[] { eye(-0.0872664626, -0.032), eye(0.0872664626, 0.032) };
  Projection p;
  require(centreProjection(eyes, 2016, 2240, 1, p), "canted projection accepted");
  require(p.width >= 2384 && p.height >= 2440, "canted density and near-edge margin kept");
  std::printf("Index-like canted union: %u x %u, tan %.9f %.9f, HFOV %.6f VFOV %.6f\n",
    p.width,p.height,p.tanX,p.tanY,2*std::atan(p.tanX)*180/3.141592653589793,2*std::atan(p.tanY)*180/3.141592653589793);
  for (const auto& e : eyes) {
    for (double u : {0.,0.5,1.}) {
      for (double v : {0.,0.5,1.}) {
        const auto uv = project(p, eyeRay(e,u,v));
        require(uv[0] >= -1e-7 && uv[0] <= 1.0000001 && uv[1] >= -1e-7 && uv[1] <= 1.0000001, "eye inside union");
        for (double depth : {kNearestEyeDepthMetres,1.,100.}) {
          const auto edge=warpAtDepth(p,e,u,v,depth,1);
          require(edge[0]>=-1e-7 && edge[0]<=1.0000001 && edge[1]>=-1e-7 && edge[1]<=1.0000001,
            "translated eye edge stays inside centre from nearest depth to infinity");
        }
        const auto warped = warp(p,e,u,v,39.3701,[](double,double) { return 100000000.; });
        require(std::abs(warped[0]-uv[0]) < 1e-7 && std::abs(warped[1]-uv[1]) < 1e-7, "rotation exact at infinity");
      }
    }
  }
  rtxvr_Eye parallel[] {eye(0,-.032),eye(0,.032)};
  {
    auto raw=[](double u,double v) {
      const int x=std::clamp(int(u*256),0,255),y=std::clamp(int(v*64),0,63);
      return x>=126&&x<=129&&y>=31&&y<=33?.2:10.;
    };
    const auto tiles=depthTiles(256,64,raw);
    const double frame=frameMinimumDepth(tiles.minima.begin(),tiles.minima.end());
    Projection fixed;require(centreProjection(parallel,2468,2740,1,fixed),"tile-range projection");
    for(const auto& side:parallel) {
      require(raySearchDepth(fixed,side,.5,.1,1,frame,tiles)==.4,"a close object does not expand an unrelated world ray");
      const double u=.5-side.eyeToHead.m[0][3]/.2/2;
      require(raySearchDepth(fixed,side,u,.5,1,frame,tiles)==.2,"the tile rectangle includes a close visible intersection");
      unsigned wrong=0;
      for(unsigned x=0;x<2468;++x) {
        const double eyeU=(x+.5)/2468;
        const auto all=warp(fixed,side,eyeU,.5,1,raw,0,256,64,true,.4,frame);
        const auto tiled=warp(fixed,side,eyeU,.5,1,raw,0,256,64,true,.4,frame,&tiles);
        wrong+=std::hypot(all[0]-tiled[0],all[1]-tiled[1])>1e-6;
      }
      require(!wrong,"conservative ray tiles retain the global search's exact result");
    }
    auto edge=[](double u,double v) {return int(u*16)==8&&int(v*16)==8?.2:10.;};
    const auto halo=depthTiles(16,16,edge);
    require(halo.minima[0]==.2,"tile minima include colour coverage crossing a tile border");
    const auto partial=depthTiles(19,17,[](double,double){return 2.;});
    require(partial.width==3&&partial.height==3&&partial.minima.back()==2.,"partial edge tiles keep valid depths");
  }
  {
    Projection fixed;require(centreProjection(parallel,2468,2740,1,fixed),"fixed projection for GPU-selected near range");
    const auto width=fixed.width,height=fixed.height;
    unsigned fixedMisses=0;
    for(double z:{.15,.2,.3,.4}) for(double halfWidth:{.04,.003}) for(const auto& side:parallel) {
      auto depthAt=[&](double u,double) {return std::abs((u-.5)*2*fixed.tanX*z)<halfWidth?z:10.;};
      unsigned missing=0,extra=0;
      for(unsigned x=0;x<2468;++x) {
        const double u=(x+.5)/2468;
        const auto ideal=warpAtDepth(fixed,side,u,.5,z,1);
        if(ideal[0]<0||ideal[0]>1) { continue; }
        const bool expected=depthAt(ideal[0],ideal[1])==z;
        const auto hit=warp(fixed,side,u,.5,1,depthAt,0,width/2,height/2,false,kNearestEyeDepthMetres,z);
        const bool actual=depthAt(hit[0],hit[1])==z;
        const auto old=warp(fixed,side,u,.5,1,depthAt,0,width/2,height/2,false);
        fixedMisses+=expected&&depthAt(old[0],old[1])!=z;
        missing+=expected&&!actual;extra+=!expected&&actual;
      }
      std::printf("dynamic near %.2f eye %.3f missing %u extra %u\n",z,side.eyeToHead.m[0][3],missing,extra);
      require(missing==0&&extra==0,"dynamic search preserves close silhouettes inside the fixed centre projection");
      require(fixed.width==width&&fixed.height==height,"close depth never widens the centre projection");
    }
    require(fixedMisses>0,"a fixed search range demonstrably loses close thin foreground");
  }
  Projection finite;
  require(centreProjection(parallel,2016,2240,1,finite), "parallel-eye near projection accepted");
  for(const auto& side:parallel) {
    auto depth=[](double u,double) {return int(std::floor(u*100))==50?1.5:10.;};
    auto coloured=[](double u) {return std::abs(int(std::floor(u*100))-50)<=1;};
    unsigned before=0,after=0;
    for(unsigned x=600;x<1500;++x) {
      const double u=(x+.5)/2016;
      const auto foreground=warpAtDepth(finite,side,u,.5,1.5,1);
      for(bool covered:{false,true}) {
        const auto hit=warp(finite,side,u,.5,1,depth,0,100,100,covered);
        const bool ghost=coloured(hit[0])&&std::abs(hit[0]-foreground[0])>1e-5;
        (covered?after:before)+=ghost;
      }
    }
    std::printf("thin-colour eye %.3f displaced pixels: raw %u, coverage %u\n",side.eyeToHead.m[0][3],before,after);
    require(before>0,"reconstructed thin colour with raw coarse depth reproduces a displaced ghost");
    require(after==0,"matching depth coverage removes the displaced thin-colour ghost in either eye");
  }
  for(double distance:{.2,.3,.5}) for(const auto& side:parallel) {
    unsigned missing=0;
    const double halfWidth=.04,halfHeight=.05;
    for(double x:{-halfWidth,halfWidth}) for(double y:{-halfHeight,halfHeight}) {
      const auto uv=project(finite,{x,y,-distance});
      missing+=uv[0]<0||uv[0]>1||uv[1]<0||uv[1]>1;
      const auto ray=eyeRay(side,(x-side.eyeToHead.m[0][3])/distance*.5+.5,.5-y/distance*.5);
      const auto centre=warpAtDepth(finite,side,(x-side.eyeToHead.m[0][3])/distance*.5+.5,.5-y/distance*.5,distance,1);
      missing+=centre[0]<0||centre[0]>1||centre[1]<0||centre[1]>1||!std::isfinite(ray.z);
    }
    require(!missing,"held prop at 0.2, 0.3 or 0.5 metres is covered in either eye");
  }
  require(std::abs(finite.tanX-1-.032/kNearestEyeDepthMetres)<1e-7,
    "parallel-eye margin is half-IPD divided by nearest axial depth");
  require(p.tanX>=1.1917535, "infinite toe-in extremum remains covered when translation moves it inward");
  auto e = eye(0,-0.032);
  const auto near = warpAtDepth(p,e,.5,.5,10,1);
  const auto far = warpAtDepth(p,e,.5,.5,100,1);
  require(std::abs((.5-near[0])/(.5-far[0])-10) < 1e-9, "disparity inverse distance");
  const auto gather = warp(p,e,.5,.5,1,[](double,double) { return 10.; });
  require(std::abs(gather[0]-near[0]) < 1e-9, "plane gather exact");
  const auto signedGather=warp(p,e,.5,.5,1,[](double,double){return -10.;},0,0,0,false);
  require(std::abs(signedGather[0]-near[0])<1e-9,"raw signed view depths use the shader's absolute-depth rule");
  const auto gap = warp(p,e,.5,.5,1,[](double u,double) { return u < .4995 ? 100. : 10.; });
  require(std::abs(gap[0]-near[0]) < 1e-9, "disocclusion keeps observed background coordinate");
  require(gap[0] < .4995, "gap colour comes from the farther surface, not hidden foreground");
  auto bad = eyes[0]; bad.tanRight = bad.tanLeft;
  {
    rtxvr_Eye index[]={eye(0,-.0342683),eye(0,.0342683)};
    index[0].tanLeft=-1.5383247137f;index[0].tanRight=1.0495523214f;index[0].tanTop=-1.4038075209f;index[0].tanBottom=1.411382556f;
    index[1].tanLeft=-1.049559474f;index[1].tanRight=1.541975141f;index[1].tanTop=-1.411364913f;index[1].tanBottom=1.406647086f;
    Projection actual;require(centreProjection(index,2468,2740,1,actual),"actual Index projection");
    const auto start=warpAtDepth(actual,index[0],.5,.5,kNearestEyeDepthMetres,1);
    const auto infinity=project(actual,eyeRay(index[0],.5,.5));
    require(searchSteps(start,infinity,actual.width/2,actual.height/2)==42,"selected Index near-hand spacing follows its depth texels");
    Projection candidate;require(centreProjection(index,2468,2740,1,candidate,.2),"twenty-centimetre candidate remains reproducible");
    require(candidate.width==3272&&actual.width==3112,"measured near-limit candidate and selected centre extents");
    unsigned fixedMisses=0;
    for(int cell:{700,750,800}) for(const auto& side:index) {
      auto depthAt=[&](double u,double) { return std::clamp(int(u*1536),0,1535)==cell?1.5:10.; };
      unsigned wrong=0,known=0;
      for(unsigned column=0;column<2468;++column) {
        const double u=(column+.5)/2468;double expected=0;
        for(double z:{1.5,10.}) { const auto at=warpAtDepth(actual,side,u,.5,z,1);if(depthAt(at[0],at[1])==z) {expected=z;break;} }
        if(!expected) continue;
        ++known;const auto hit=warp(actual,side,u,.5,1,depthAt,0,1536,1376);
        wrong+=depthAt(hit[0],hit[1])!=expected;
        const auto sparse=warp(actual,side,u,.5,1,depthAt,16,1536,1376,false);
        fixedMisses+=depthAt(sparse[0],sparse[1])!=expected;
      }
      require(known&&!wrong,"one-depth-texel foreground survives in either eye");
    }
    require(fixedMisses>0,"sparse fixed steps are rejected by the thin-texel test");
  }
  for(int stripe=0;stripe<4;++stripe) for(const auto& boxEye:parallel) {
    Projection layered;require(centreProjection(parallel,2468,2740,1,layered),"layered projection");
    auto depthAt=[&](double u,double) {
      const int band=int(std::floor((u-.4)*500));
      return band%3==stripe%3?1.5:band%3==(stripe+1)%3?3.:10.;
    };
    unsigned wrong=0;
    for(unsigned column=900;column<1600;++column) {
      const double u=(column+.5)/2468;double expected=0;
      for(double z:{1.5,3.,10.}) {
        const auto at=warpAtDepth(layered,boxEye,u,.5,z,1);
        if(depthAt(at[0],at[1])==z) { expected=z;break; }
      }
      if(expected) {
        const auto at=warp(layered,boxEye,u,.5,1,depthAt);
        wrong+=depthAt(at[0],at[1])!=expected;
      }
    }
    require(!wrong,"refinement cannot jump past a nearer visible layer");
  }
  for(double depth : {0.6,1.5}) for(double halfWidth : {0.3,0.05,0.003}) {
    Projection boxProjection;require(centreProjection(parallel,2468,2740,1,boxProjection),"box projection");
    auto depthAt=[&](double x,double) { return std::abs((x-.5)*2*boxProjection.tanX*depth)<halfWidth ? depth : 10.; };
    for(const auto& boxEye:parallel) {
      unsigned missing=0,extra=0;
      for(unsigned column=0;column<2468;++column) {
        const double u=(column+.5)/2468;
        const auto ray=eyeRay(boxEye,u,.5);
        const bool expected=std::abs(boxEye.eyeToHead.m[0][3]+ray.x*depth/(-ray.z))<halfWidth;
        const auto hit=warp(boxProjection,boxEye,u,.5,1,depthAt);
        const bool nearHit=depthAt(hit[0],hit[1])==depth;
        if(expected&&!nearHit) std::printf("miss %u ideal %.9f picked %.9f\n",column,
          warpAtDepth(boxProjection,boxEye,u,.5,depth,1)[0],hit[0]);
        missing+=expected&&!nearHit;extra+=!expected&&nearHit;
      }
      std::printf("box depth %.2f width %.3f eye %.3f missing %u extra %u\n",depth,2*halfWidth,boxEye.eyeToHead.m[0][3],missing,extra);
      require(missing==0,"mirrored visible near edge and thin object are retained");
      require(extra==0,"disocclusion does not extend the foreground silhouette");
    }
  }
  rtxvr_Eye invalid[] {bad,eyes[1]};
  require(!centreProjection(invalid,2016,2240,1,p), "empty eye rejected");
  invalid[0] = eyes[0]; invalid[0].eyeToHead.m[0][0] = std::numeric_limits<float>::quiet_NaN();
  require(!centreProjection(invalid,2016,2240,1,p), "NaN rejected");
  require(!centreProjection(eyes,2016,2240,0,p), "zero scale rejected");
  require(!centreProjection(eyes,201600,224000,1,p), "oversize allocation rejected");
  PoseRing ring;
  rtxvr_FramePose pose {}, selected {};
  float origin[3] {}, angles[3] {};
  require(!ring.match(origin,angles,selected), "empty ring");
  for (int i = 1; i <= 20; ++i) {
    pose.sequence=i; pose.cameraOrigin[0]=float(i); pose.cameraAngles[1]=359.9f;
    require(ring.push(pose), "monotonic push");
  }
  require(!ring.push(pose), "duplicate sequence rejected");
  origin[0]=6; angles[1]=-.1f;
  require(ring.match(origin,angles,selected) && selected.sequence==6, "queued frame and wrapped yaw matched");
  origin[0]=1;
  require(!ring.match(origin,angles,selected) && selected.sequence==20, "evicted frame uses newest fallback");
  origin[0]=20; angles[1]=90;
  require(!ring.match(origin,angles,selected), "angle tolerance enforced");
  ring.clear(); require(!ring.match(origin,angles,selected), "restart clears ring");
  for (float pitch : {89.f,-89.f,90.f,-90.f}) {
    ring.clear(); pose={}; pose.structSize=sizeof(pose); pose.sequence=1;
    pose.cameraAngles[0]=pitch; pose.cameraAngles[1]=30; pose.cameraAngles[2]=10;
    require(ring.push(pose), "pole pose pushed");
    origin[0]=0; angles[0]=std::abs(pitch)==90 ? pitch : (pitch>0 ? 180-pitch : -180-pitch);
    angles[1]=std::abs(pitch)==90 ? 90.f : 210.f;
    angles[2]=std::abs(pitch)==90 ? (pitch>0 ? 70.f : -50.f) : 190.f;
    require(ring.match(origin,angles,selected), "equivalent Euler split matches near/at either pole");
    const auto basis=sourceOrientation(angles);
    require(ring.match(origin,basis.forward,basis.up,selected), "camera basis matches without Euler reconstruction");
    require(!ring.match(origin,basis.forward,{-basis.up.x,-basis.up.y,-basis.up.z},selected), "up direction rejects wrong roll at pole");
    origin[0]=1;
    require(!ring.match(origin,basis.forward,basis.up,selected), "pole orientation does not bypass position tolerance");
    origin[0]=0;
    angles[0]=pitch; angles[1]=40; angles[2]=pitch>0 ? 20.f : 0.f;
    require(ring.match(origin,angles,selected), "near-pole yaw/roll cancellation stays within rotation tolerance");
    angles[2]+=2;
    require(!ring.match(origin,angles,selected), "genuine roll error still rejected near pole");
  }
  const std::vector<dxvk::vrtiming::Interval> coverage {{0,2},{4,7},{6,9}};
  require(dxvk::vrtiming::covered(0,10,coverage)==7, "GPU batches are unioned without double counting");
  require(dxvk::vrtiming::covered(1,8,coverage)==5, "GPU coverage clips to pass boundaries");
  require(dxvk::vrtiming::covered(2,4,coverage)==0, "CPU-fed queue gap has no batch coverage");
  require(dxvk::vrtiming::covered(4,4,coverage)==0, "empty pass interval");
  require(dxvk::vrtiming::external(size_t(dxvk::vrtiming::Stage::SubmitBegin)) && dxvk::vrtiming::external(size_t(dxvk::vrtiming::Stage::OverlayBegin)) && !dxvk::vrtiming::external(size_t(dxvk::vrtiming::Stage::RasterBegin)),
    "external compositor intervals are not labelled CPU idle");
  {
    using namespace dxvk::vrpolicy;
    // The top step is V1's fixed preset, so an untouched session renders as it always did.
    auto top=topQuality(1.f);
    require(validQuality(top),"the top step is a valid step");
    require(top.dlssQuality==1&&top.pathMinBounces==1&&top.pathMaxBounces==4,"the top step is V1's preset");
    require(top.flags==(RTXVR_QUALITY_VOLUMETRICS|RTXVR_QUALITY_FINE_CLOUDS),"the top step keeps both costly effects");
    require(cloudSamples(top.flags)==32u&&cloudSamples(0u)==16u,"coarse clouds halve the sample count");
    auto bad=top; bad.structSize=sizeof(bad)-4;
    require(!validQuality(bad),"a step of another size is refused");
    bad=top; bad.renderScale=.24f; require(!validQuality(bad),"a scale below the floor is refused");
    bad.renderScale=1.51f; require(!validQuality(bad),"a scale above the ceiling is refused");
    bad.renderScale=std::numeric_limits<float>::quiet_NaN();
    require(!validQuality(bad),"a scale that is not a number is refused");
    bad=top; bad.renderScale=.25f; require(validQuality(bad),"the floor itself is a step");
    bad.renderScale=1.5f; require(validQuality(bad),"the ceiling itself is a step");
    bad=top; bad.dlssQuality=-1; require(!validQuality(bad),"a DLSS mode below ultra performance is refused");
    bad.dlssQuality=4; require(!validQuality(bad),"DLSS Auto is not a ladder step");
    bad=top; bad.pathMinBounces=5; bad.pathMaxBounces=4;
    require(!validQuality(bad),"a minimum above the maximum is refused");
    bad=top; bad.pathMaxBounces=17; require(!validQuality(bad),"more bounces than the limit are refused");
    bad=top; bad.pathMinBounces=-1; require(!validQuality(bad),"negative bounces are refused");
    bad=top; bad.flags|=0x8u; require(!validQuality(bad),"an unknown effect flag is refused");
    bad=top; bad.flags|=RTXVR_QUALITY_TRUE_STEREO; require(validQuality(bad),"true stereo is a step's flag");
    require(stereoAllowed(true,true),"true stereo with Ray Reconstruction and the physical sky");
    require(!stereoAllowed(false,true)&&!stereoAllowed(true,false),"no true stereo without Ray Reconstruction or with the rasterized sky");
    bad=top; bad.flags=0; require(validQuality(bad),"the lowest effects are a step");
  }
  {
    // True stereo: an eye's camera from the centre's. A ray through eye pixel (u, v), taken from the eye's own
    // tangents, must land on (u, v) through the eye's projection, in both handednesses, with cant and offset.
    using namespace dxvk::vrmath;
    for (const bool leftHanded : { true, false }) {
      const double wSign = leftHanded ? 1 : -1;
      rtxvr_Eye e = eye(0.08, -0.032);
      e.tanLeft = -1.39f; e.tanRight = 0.96f; e.tanTop = -1.25f; e.tanBottom = 1.20f;
      const auto p = eyeProjection(e, wSign);
      double toCentre[3][4]; eyeToCentreView(e, leftHanded, 40, toCentre);
      for (double u : { 0.0, 0.25, 0.5, 0.9, 1.0 }) for (double v : { 0.0, 0.4, 1.0 }) {
        // The eye-space direction (OpenVR: -z forward), then the engine's eye view.
        const double l = e.tanLeft, r = e.tanRight, t = e.tanTop, b = e.tanBottom;
        const double ex = l + (r - l) * u, ey = -(t + (b - t) * v);
        const double vx = ex, vy = ey, vz = leftHanded ? 1.0 : -1.0;
        const double w = wSign * vz;
        const double ndcX = (p.xScale * vx + p.xOffset * vz) / w, ndcY = (p.yScale * vy + p.yOffset * vz) / w;
        require(std::abs(ndcX - (2*u - 1)) < 1e-9 && std::abs(ndcY - (1 - 2*v)) < 1e-9, "an eye pixel's ray lands on its pixel");
        // The same ray from the head: eyeToHead in metres, scaled to world units, then the engine's centre view.
        const auto head = eyeRay(e, u, v);
        const double cv[3] = { head.x, head.y, leftHanded ? -head.z : head.z };
        double fromEye[3];
        for (int i = 0; i < 3; ++i) { fromEye[i] = toCentre[i][0]*vx + toCentre[i][1]*vy + toCentre[i][2]*vz; }
        require(std::abs(fromEye[0]-cv[0]) < 1e-6 && std::abs(fromEye[1]-cv[1]) < 1e-6 && std::abs(fromEye[2]-cv[2]) < 1e-6,
          "the eye's view rotates into the centre view as the warp's rays do");
      }
      require(std::abs(toCentre[0][3] - (-0.032 * 40)) < 1e-4, "the eye's offset is in world units");
      // The optical axis of an off-centre eye is not the middle of its picture.
      require(std::abs(p.xOffset) > 0.1 && std::abs(p.aspect - (0.96 + 1.39) / (1.20 + 1.25)) < 1e-6, "an off-centre eye keeps its asymmetry");
      Vec3 f, r, up;
      eyeFrustumBasis(e, { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 }, f, r, up);
      // ndc (-1, +1) is the top left corner: the left and top tangents.
      const Vec3 corner { f.x - r.x + up.x, f.y - r.y + up.y, f.z - r.z + up.z };
      require(std::abs(corner.x / corner.z - e.tanLeft) < 1e-6 && std::abs(corner.y / corner.z - (-e.tanTop)) < 1e-6,
        "the aerial perspective basis spans the eye's own frustum");
    }
    const rtxvr_Eye centred = eye(0, 0);
    const auto symmetric = eyeProjection(centred, 1);
    require(symmetric.xOffset == 0 && symmetric.yOffset == 0 && symmetric.xScale == 1 && symmetric.yScale == 1,
      "a centred eye is the symmetric projection");
  }
  std::printf("PASS: %d projection/warp/pose checks\n",checks);
  return 0;
}
