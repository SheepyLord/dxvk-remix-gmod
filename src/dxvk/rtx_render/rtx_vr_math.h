// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>
#include "rtx_vr_api.h"

namespace dxvk::vrmath {
  struct Vec3 { double x, y, z; };
  struct Projection { double tanX = 0, tanY = 0; uint32_t width = 0, height = 0; };

  inline Vec3 rotate(const rtxvr_Matrix34& m, Vec3 p) {
    return { m.m[0][0]*p.x + m.m[0][1]*p.y + m.m[0][2]*p.z,
             m.m[1][0]*p.x + m.m[1][1]*p.y + m.m[1][2]*p.z,
             m.m[2][0]*p.x + m.m[2][1]*p.y + m.m[2][2]*p.z };
  }

  inline bool validEye(const rtxvr_Eye& eye) {
    if (!(std::isfinite(eye.tanLeft) && std::isfinite(eye.tanRight) &&
          std::isfinite(eye.tanTop) && std::isfinite(eye.tanBottom)) ||
        eye.tanLeft >= eye.tanRight || eye.tanTop >= eye.tanBottom) {
      return false;
    }
    for (int i = 0; i < 3; ++i) {
      for (int j = 0; j < 4; ++j) {
        if (!std::isfinite(eye.eyeToHead.m[i][j])) { return false; }
      }
      for (int j = 0; j < 3; ++j) {
        double dot = 0;
        for (int k = 0; k < 3; ++k) { dot += eye.eyeToHead.m[k][i] * eye.eyeToHead.m[k][j]; }
        if (std::abs(dot - (i == j ? 1.0 : 0.0)) > 0.002) { return false; }
      }
    }
    const auto& m = eye.eyeToHead.m;
    const double determinant = m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1]) -
      m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0]) + m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
    return determinant > 0.998;
  }

  // Use 5 cm experiment steps: the moving Index thin-feature scene exceeds 1 ms at 0.35 m.
  constexpr double kNearestEyeDepthMetres=0.4;
  constexpr double kMinimumSearchDepthMetres=0.15;

  inline double validDepth(double z) { return std::isfinite(z)&&std::abs(z)>0 ? std::abs(z) : 1e20; }
  template<typename Iterator>
  inline double frameMinimumDepth(Iterator first,Iterator last) {
    double nearest=1e20;
    for(;first!=last;++first) { nearest=std::min(nearest,validDepth(*first)); }
    return nearest;
  }
  inline double searchDepth(double frameMinimumWorld,double unitsPerMetre,double fixedLimit=kNearestEyeDepthMetres) {
    return std::clamp(validDepth(frameMinimumWorld),kMinimumSearchDepthMetres*unitsPerMetre,fixedLimit*unitsPerMetre);
  }
  inline std::array<std::array<uint32_t,3>,2> warpDispatches(double minimum,uint32_t width,uint32_t height,
                                                          double units,double limit=kNearestEyeDepthMetres) {
    const uint32_t x=(width+15)/16,y=(height+15)/16;
    return validDepth(minimum)<limit*units ? std::array<std::array<uint32_t,3>,2>{{{0,y,1},{x,y,1}}}:
      std::array<std::array<uint32_t,3>,2>{{{x,y,1},{0,y,1}}};
  }

  inline bool centreProjection(const rtxvr_Eye eyes[2], uint32_t width, uint32_t height, float scale, Projection& out,
                               double nearestDepth=kNearestEyeDepthMetres) {
    out = {};
    if (!width || !height || !std::isfinite(scale) || scale <= 0 || scale > 2 ||
        !std::isfinite(nearestDepth)||nearestDepth<=0) { return false; }
    double densityX = 0, densityY = 0;
    for (int i = 0; i < 2; ++i) {
      const auto& e = eyes[i];
      if (!validEye(e)) { return false; }
      for (double x : { double(e.tanLeft), double(e.tanRight) }) {
        for (double y : { double(e.tanTop), double(e.tanBottom) }) {
          const auto ray = rotate(e.eyeToHead, { x, -y, -1 });
          if (ray.z >= -0.01) { return false; }
          out.tanX = std::max(out.tanX, std::abs(ray.x/ray.z));
          out.tanY = std::max(out.tanY, std::abs(ray.y/ray.z));
          // Include translated eye rays down to the phase-1 nearest axial depth.
          const double t=(nearestDepth+e.eyeToHead.m[2][3])/(-ray.z);
          if (t<=0) { return false; }
          out.tanX=std::max(out.tanX,std::abs((e.eyeToHead.m[0][3]+t*ray.x)/nearestDepth));
          out.tanY=std::max(out.tanY,std::abs((e.eyeToHead.m[1][3]+t*ray.y)/nearestDepth));
        }
      }
      // Inverse Jacobian at the eye's optical centre: preserve density even with cant and roll.
      const auto d = rotate(e.eyeToHead, { 0, 0, -1 });
      const auto dx = rotate(e.eyeToHead, { 1, 0, 0 });
      const auto dy = rotate(e.eyeToHead, { 0, 1, 0 });
      const double a = (-dx.x*d.z+d.x*dx.z)/(d.z*d.z);
      const double b = (-dy.x*d.z+d.x*dy.z)/(d.z*d.z);
      const double c = (-dx.y*d.z+d.y*dx.z)/(d.z*d.z);
      const double f = (-dy.y*d.z+d.y*dy.z)/(d.z*d.z);
      const double det = a*f-b*c;
      const double px = double(width)*scale/(e.tanRight-e.tanLeft);
      const double py = double(height)*scale/(e.tanBottom-e.tanTop);
      densityX = std::max(densityX, std::hypot(px*f/det, py*c/det));
      densityY = std::max(densityY, std::hypot(px*b/det, py*a/det));
    }
    const double w = std::ceil(2*out.tanX*densityX/8)*8;
    const double h = std::ceil(2*out.tanY*densityY/8)*8;
    if (!(w >= 8 && h >= 8 && w < 16384 && h < 16384)) { return false; }
    out.width = uint32_t(w); out.height = uint32_t(h);
    return true;
  }

  inline Vec3 eyeRay(const rtxvr_Eye& eye, double u, double v) {
    return rotate(eye.eyeToHead, { eye.tanLeft+(eye.tanRight-eye.tanLeft)*u,
      -(eye.tanTop+(eye.tanBottom-eye.tanTop)*v), -1 });
  }

  inline std::array<double, 2> project(const Projection& p, Vec3 q) {
    return { 0.5 + q.x/(-q.z)/(2*p.tanX), 0.5 - q.y/(-q.z)/(2*p.tanY) };
  }

  inline std::array<double, 2> warpAtDepth(const Projection& p, const rtxvr_Eye& eye,
                                         double u, double v, double depth, double unitsPerMetre) {
    const auto d = eyeRay(eye, u, v);
    const Vec3 o { eye.eyeToHead.m[0][3]*unitsPerMetre, eye.eyeToHead.m[1][3]*unitsPerMetre,
                   eye.eyeToHead.m[2][3]*unitsPerMetre };
    const double t = (depth+o.z)/(-d.z);
    return project(p, { o.x+d.x*t, o.y+d.y*t, -depth });
  }

  inline unsigned searchSteps(const std::array<double,2>& start,const std::array<double,2>& infinity,
                              uint32_t width,uint32_t height,unsigned requested=0) {
    if(requested) { return std::clamp(requested,1u,128u); }
    if(!width||!height) { return 64; }
    const double span=std::max(std::abs(start[0]-infinity[0])*width,std::abs(start[1]-infinity[1])*height);
    return std::max(unsigned(std::ceil(span))+1,1u);
  }

  template<typename Depth>
  inline double colourCoverageDepth(Depth depthAt,double u,double v,uint32_t width,uint32_t height) {
    auto valid=[](double z) { return std::isfinite(z)&&std::abs(z)>0 ? std::abs(z) : 1e20; };
    const double centre=valid(depthAt(u,v));
    if(!width||!height) { return centre; }
    double nearest=centre;
    for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
      nearest=std::min(nearest,valid(depthAt(u+double(x)/width,v+double(y)/height)));
    }
    return nearest<centre*.9 ? nearest : centre;
  }

  using Colour3=std::array<double,3>;
  inline double colourDistance(const Colour3& a,const Colour3& b) {
    double sum=0;for(unsigned i=0;i<3;++i) { const double d=a[i]-b[i];sum+=d*d; }return sum;
  }
  // CPU counterpart of vr_depth_guidance.h. The returned grid can be supplied to warp()
  // with colourCoverage=false, because this is already the complete coverage prefilter.
  template<typename Depth,typename Colour>
  inline double colourGuidedCoverageDepth(Depth depthAt,Colour colourAt,int px,int py,
                                          uint32_t width,uint32_t height,uint32_t colourWidth,uint32_t colourHeight) {
    auto raw=[&](int x,int y) {return validDepth(depthAt((std::clamp(x,0,int(width)-1)+.5)/width,
      (std::clamp(y,0,int(height)-1)+.5)/height));};
    const double centre=raw(px,py);double nearest=centre;int nx=px,ny=py;
    for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
      const int ox=std::clamp(px+x,0,int(width)-1),oy=std::clamp(py+y,0,int(height)-1);
      const double z=raw(ox,oy);if(z<nearest) {nearest=z;nx=ox;ny=oy;}
    }
    if(!(nearest<centre*.9)) { return centre; }
    auto quad=[&](int x,int y) {
      const int bx=int(std::floor((x+.5)/width*colourWidth-.5)),by=int(std::floor((y+.5)/height*colourHeight-.5));
      std::array<Colour3,4> q{};unsigned i=0;
      for(int dy=0;dy<2;++dy) for(int dx=0;dx<2;++dx) {
        q[i++]=colourAt(std::clamp(bx+dx,0,int(colourWidth)-1),std::clamp(by+dy,0,int(colourHeight)-1));
      }
      return q;
    };
    const auto candidate=quad(px,py),near=quad(nx,ny);
    std::array<double,4> candidateFar{1e20,1e20,1e20,1e20},nearFar=candidateFar;
    bool hasFar=false;
    for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
      if(!x&&!y) {continue;}
      const int ox=std::clamp(px+x,0,int(width)-1),oy=std::clamp(py+y,0,int(height)-1);
      if(raw(ox,oy)<centre*.9) {continue;}
      hasFar=true;const auto far=quad(ox,oy);
      for(const auto& f:far) for(unsigned i=0;i<4;++i) {
        candidateFar[i]=std::min(candidateFar[i],colourDistance(candidate[i],f));
        nearFar[i]=std::min(nearFar[i],colourDistance(near[i],f));
      }
    }
    if(!hasFar) {return nearest;}
    unsigned reference=0;for(unsigned i=1;i<4;++i) {if(nearFar[i]>nearFar[reference]) {reference=i;}}
    for(unsigned i=0;i<4;++i) {
      if(colourDistance(candidate[i],near[reference])<=candidateFar[i]*2+1e-5) {return nearest;}
    }
    return centre;
  }

  struct DepthTiles {
    uint32_t depthWidth,depthHeight,width,height;
    std::vector<double> minima;
  };
  template<typename Depth>
  inline DepthTiles depthTiles(uint32_t width,uint32_t height,Depth depthAt,bool coverage=true) {
    DepthTiles result {width,height,(width+7)/8,(height+7)/8,{}};
    result.minima.resize(size_t(result.width)*result.height,1e20);
    for(uint32_t y=0;y<height;++y) for(uint32_t x=0;x<width;++x) {
      const double u=(x+.5)/width,v=(y+.5)/height;
      const double z=coverage?colourCoverageDepth(depthAt,u,v,width,height):validDepth(depthAt(u,v));
      auto& tile=result.minima[size_t(y/8)*result.width+x/8];tile=std::min(tile,z);
    }
    return result;
  }
  inline double raySearchDepth(const Projection& p,const rtxvr_Eye& eye,double u,double v,
                               double units,double frameMinimumWorld,const DepthTiles& tiles,
                               double fixedLimit=kNearestEyeDepthMetres) {
    const double global=searchDepth(frameMinimumWorld,units,fixedLimit),fixed=fixedLimit*units;
    if(global>=fixed||!tiles.width||!tiles.height) { return global; }
    const auto start=warpAtDepth(p,eye,u,v,global,units),infinity=project(p,eyeRay(eye,u,v));
    auto index=[](double uv,uint32_t depth,uint32_t tileSize,uint32_t count) {
      return std::min(uint32_t(std::floor(std::clamp(uv,0.,1.)*depth/tileSize)),count-1);
    };
    const uint32_t x0=index(std::min(start[0],infinity[0]),tiles.depthWidth,8,tiles.width);
    const uint32_t x1=index(std::max(start[0],infinity[0]),tiles.depthWidth,8,tiles.width);
    const uint32_t y0=index(std::min(start[1],infinity[1]),tiles.depthHeight,8,tiles.height);
    const uint32_t y1=index(std::max(start[1],infinity[1]),tiles.depthHeight,8,tiles.height);
    double nearest=fixed;
    for(uint32_t y=y0;y<=y1;++y) for(uint32_t x=x0;x<=x1;++x) {
      nearest=std::min(nearest,tiles.minima[size_t(y)*tiles.width+x]);
    }
    return std::clamp(nearest,global,fixed);
  }

  template<typename Depth>
  inline std::array<double, 2> warp(const Projection& p, const rtxvr_Eye& eye,
                                  double u, double v, double unitsPerMetre, Depth depthAt, unsigned taps=0,
                                  uint32_t depthWidth=0,uint32_t depthHeight=0,bool colourCoverage=true,
                                  double nearestDepth=kNearestEyeDepthMetres,double frameMinimumWorld=1e20,
                                  const DepthTiles* tiles=nullptr) {
    auto read=[&](double x,double y) {
      if(x<0||x>1||y<0||y>1) { return 1e20; }
      return colourCoverage ? colourCoverageDepth(depthAt,x,y,depthWidth,depthHeight) : validDepth(depthAt(x,y));
    };
    const auto infinity=project(p,eyeRay(eye,u,v));
    const double nearest=tiles?raySearchDepth(p,eye,u,v,unitsPerMetre,frameMinimumWorld,*tiles,nearestDepth):
      searchDepth(frameMinimumWorld,unitsPerMetre,nearestDepth);
    const auto start=warpAtDepth(p,eye,u,v,nearest,unitsPerMetre);
    auto refine=[&](std::array<double,2> uv, bool& settled) {
      for(unsigned i=0;i<8;++i) {
        const auto next=warpAtDepth(p,eye,u,v,read(uv[0],uv[1]),unitsPerMetre);
        if(std::hypot(next[0]-uv[0],next[1]-uv[1])<1e-6) { settled=true;return next; }
        uv=next;
      }
      settled=false;return uv;
    };
    taps=searchSteps(start,infinity,depthWidth,depthHeight,taps);
    double previousDepth=read(start[0],start[1]);
    for(unsigned i=0;i<=taps;++i) {
      double s=1-double(i)/taps;
      auto sample=[&](double inverse) { return std::array<double,2>{
        infinity[0]+(start[0]-infinity[0])*inverse,infinity[1]+(start[1]-infinity[1])*inverse}; };
      auto uv=sample(s);
      const double rayDepth=s>0 ? nearest/s : 1e20;
      const double depth=read(uv[0],uv[1]);
      double best=std::numeric_limits<double>::infinity();
      std::array<double,2> closest{};
      for(double candidate:{std::min(depth,previousDepth),std::max(depth,previousDepth)}) {
        if(candidate>rayDepth) { continue; }
        bool settled=false;
        const auto hit=refine(warpAtDepth(p,eye,u,v,candidate,unitsPerMetre),settled);
        const double resolved=read(hit[0],hit[1]);
        if(settled&&resolved<=rayDepth*(1+1e-6)&&resolved<best) { best=resolved;closest=hit; }
      }
      if(std::isfinite(best)) { return closest; }
      previousDepth=depth;
    }
    auto uv = project(p, eyeRay(eye, u, v));
    auto farUv = uv;
    double farDepth = 0;
    // No visible intersection was resolved: retain an observed background sample at a disocclusion.
    for (int i = 0; i < 8; ++i) {
      const double z = read(uv[0], uv[1]);
      const auto next = warpAtDepth(p, eye, u, v, z, unitsPerMetre);
      if (z > farDepth) { farDepth = z; farUv = uv; }
      if (std::hypot(next[0]-uv[0], next[1]-uv[1]) < 1e-6) { return next; }
      uv = next;
    }
    return farUv;
  }

  struct Orientation { Vec3 forward, up; };

  inline double dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
  inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
  inline bool normalise(Vec3& v) {
    const double length=std::sqrt(dot(v,v));
    if (!std::isfinite(length) || length<1e-12) { return false; }
    v={v.x/length,v.y/length,v.z/length};
    return true;
  }
  inline bool normalise(Orientation& o) {
    if (!normalise(o.forward)) { return false; }
    const double along=dot(o.forward,o.up);
    o.up={o.up.x-along*o.forward.x,o.up.y-along*o.forward.y,o.up.z-along*o.forward.z};
    return normalise(o.up);
  }
  inline Orientation sourceOrientation(const float angles[3]) {
    constexpr double radians=3.14159265358979323846/180;
    const double p=std::remainder(double(angles[0]),360.0)*radians;
    const double y=std::remainder(double(angles[1]),360.0)*radians;
    const double r=std::remainder(double(angles[2]),360.0)*radians;
    const double sp=std::sin(p),cp=std::cos(p),sy=std::sin(y),cy=std::cos(y),sr=std::sin(r),cr=std::cos(r);
    return {{cp*cy,cp*sy,-sp},{cr*sp*cy+sr*sy,cr*sp*sy-sr*cy,cr*cp}};
  }
  inline double orientationDegrees(Orientation a, Orientation b) {
    constexpr double degrees=180/3.14159265358979323846;
    const double trace=dot(a.forward,b.forward)+dot(a.up,b.up)+dot(cross(a.forward,a.up),cross(b.forward,b.up));
    return std::acos(std::clamp((trace-1)*0.5,-1.0,1.0))*degrees;
  }

  class PoseRing {
  public:
    enum class Selection { Fresh,Stale,Unknown };
    Selection select(const float origin[3],Vec3 forward,Vec3 up,rtxvr_FramePose& result,uint64_t consumed) const {
      if(match(origin,forward,up,result,consumed)) { return Selection::Fresh; }
      rtxvr_FramePose previous{};
      if(match(origin,forward,up,previous)&&previous.sequence<=consumed) {
        result=previous;return Selection::Stale;
      }
      return Selection::Unknown;
    }
    bool push(const rtxvr_FramePose& pose) {
      if (m_count && pose.sequence<=m_poses[(m_next+15)%16].pose.sequence) { return false; }
      auto orientation=sourceOrientation(pose.cameraAngles);
      if (!normalise(orientation)) { return false; }
      m_poses[m_next]={pose,orientation}; m_next=(m_next+1)%16; m_count=std::min(m_count+1,size_t(16));
      return true;
    }
    void clear() { m_count=0; m_next=0; }
    bool match(const float origin[3], const float angles[3], rtxvr_FramePose& result,uint64_t afterSequence=0) const {
      const auto o=sourceOrientation(angles);
      return match(origin,o.forward,o.up,result,afterSequence);
    }
    bool match(const float origin[3], Vec3 forward, Vec3 up, rtxvr_FramePose& result,uint64_t afterSequence=0) const {
      if (!m_count) { result={}; return false; }
      result=m_poses[(m_next+15)%16].pose;
      if(result.sequence<=afterSequence) { result={};return false; }
      Orientation orientation {forward,up};
      if (!normalise(orientation)) { return false; }
      double best=std::numeric_limits<double>::infinity();
      bool matched=false;
      for (size_t n=0; n<m_count; ++n) {
        const auto& entry=m_poses[(m_next+15-n)%16];
        if(entry.pose.sequence<=afterSequence) { continue; }
        double position=0;
        for (int j=0; j<3; ++j) { position+=std::pow(double(origin[j])-entry.pose.cameraOrigin[j],2); }
        if (position>0.25) { continue; }
        const double angle=orientationDegrees(orientation,entry.orientation);
        const double score=position+angle*angle*4;
        if (angle<=0.500001 && score<best) { best=score; result=entry.pose; matched=true; }
      }
      return matched;
    }
  private:
    struct Entry { rtxvr_FramePose pose; Orientation orientation; };
    std::array<Entry,16> m_poses {};
    size_t m_next=0,m_count=0;
  };
}
