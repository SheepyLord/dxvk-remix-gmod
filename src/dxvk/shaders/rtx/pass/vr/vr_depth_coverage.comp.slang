// SPDX-License-Identifier: MIT
[[vk::binding(0)]] Texture2D<float> Depth;
[[vk::binding(1)]] RWTexture2D<float> Coverage;
[[vk::binding(2)]] RWTexture2D<float> TileMinimum;
[[vk::binding(3)]] Texture2D<float4> CentreColour;
groupshared uint groupMinimum;
float rawDepth(int2 p,uint2 size) {
  const float z=abs(Depth.Load(int3(clamp(p,int2(0),int2(size)-1),0)));
  return isfinite(z)&&z>0 ? z : 1e20;
}
#include "rtx/pass/vr/vr_depth_guidance.h"
[shader("compute")]
[numthreads(8,8,1)]
void main(uint2 id:SV_DispatchThreadID,uint2 tile:SV_GroupID,uint lane:SV_GroupIndex) {
  uint w,h;Coverage.GetDimensions(w,h);
  const bool inside=all(id<uint2(w,h));
  const float centre=rawDepth(int2(id),uint2(w,h));
  float nearest=centre;
  int2 nearestPixel=int2(id);
  for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
    const int2 p=clamp(int2(id)+int2(x,y),int2(0),int2(w-1,h-1));
    const float z=rawDepth(p,uint2(w,h));
    if(z<nearest) { nearest=z;nearestPixel=p; }
  }
  // Reconstructed colour can cover a texel whose primary ray missed a thin foreground edge.
  // Leave smooth depth gradients alone; extend only discontinuity coverage by one primary texel.
  const bool expand=nearest<centre*.9;
  const float coverage=expand&&inside&&hasForegroundColour(int2(id),nearestPixel,uint2(w,h),centre) ? nearest : centre;
  if(lane==0) { groupMinimum=asuint(1e20); }
  GroupMemoryBarrierWithGroupSync();
  const float waveMinimum=WaveActiveMin(inside ? coverage : 1e20);
  if(WaveIsFirstLane()) { uint ignored;InterlockedMin(groupMinimum,asuint(waveMinimum),ignored); }
  GroupMemoryBarrierWithGroupSync();
  if(lane==0) { TileMinimum[tile]=asfloat(groupMinimum); }
  if(!inside) { return; }
  Coverage[id]=coverage;
}
