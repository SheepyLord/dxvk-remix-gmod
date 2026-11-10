// SPDX-License-Identifier: MIT
#include "rtx/pass/vr/vr_warp.h"
[[vk::binding(0)]] Texture2D<float4> Centre;
[[vk::binding(1)]] Texture2D<float> Depth;
[[vk::binding(2)]] RWTexture2D<float4> Eye;
layout(push_constant) ConstantBuffer<VrWarpArgs> cb;
float2 project(float3 p) {
  return float2(0.5 + p.x/(-p.z)/(2*cb.centre.x), 0.5 - p.y/(-p.z)/(2*cb.centre.y));
}
float readDepth(float2 uv) {
  uint w,h; Depth.GetDimensions(w,h);
  int2 p=clamp(int2(uv*float2(w,h)),int2(0),int2(w-1,h-1));
  const float z=abs(Depth.Load(int3(p,0)));
  return isfinite(z) && z>0 ? z : 1e20;
}
float4 colour(float2 uv) {
  uint w,h; Centre.GetDimensions(w,h);
  float2 pos=uv*float2(w,h)-0.5;
  int2 base=int2(floor(pos)); float2 f=frac(pos);
  int2 hi=int2(w-1,h-1);
  return lerp(lerp(Centre.Load(int3(clamp(base,int2(0),hi),0)), Centre.Load(int3(clamp(base+int2(1,0),int2(0),hi),0)), f.x),
              lerp(Centre.Load(int3(clamp(base+int2(0,1),int2(0),hi),0)), Centre.Load(int3(clamp(base+int2(1,1),int2(0),hi),0)), f.x), f.y);
}
[shader("compute")]
[numthreads(16,16,1)]
void main(uint2 id:SV_DispatchThreadID) {
  uint w,h; Eye.GetDimensions(w,h);
  if (any(id>=uint2(w,h))) { return; }
  const float2 uvEye=(float2(id)+0.5)/float2(w,h);
  const float3 eyeRay=float3(lerp(cb.tangents.x,cb.tangents.y,uvEye.x),-lerp(cb.tangents.z,cb.tangents.w,uvEye.y),-1);
  const float3 ray=float3(dot(cb.eyeRow0.xyz,eyeRay),dot(cb.eyeRow1.xyz,eyeRay),dot(cb.eyeRow2.xyz,eyeRay));
  const float3 origin=float3(cb.eyeRow0.w,cb.eyeRow1.w,cb.eyeRow2.w);
  float2 uv=project(ray);
  float2 farUv=uv;
  float farDepth=0;
  for (int step=0; step<8; ++step) {
    const float depth=readDepth(uv);
    const float t=(depth+origin.z)/(-ray.z);
    const float2 next=project(float3(origin.xy+ray.xy*t,-depth));
    if (depth>farDepth) { farDepth=depth; farUv=next; }
    if (length(next-uv)<1e-6) { farUv=next; break; }
    uv=next;
  }
  Eye[id]=colour(saturate(farUv));
}
