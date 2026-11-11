// SPDX-License-Identifier: MIT
#include "rtx/pass/vr/vr_warp.h"
[[vk::binding(0)]] Texture2D<float> TileMinimum;
[[vk::binding(1)]] RWTexture2D<float> FrameMinimum;
[[vk::binding(2)]] RWByteAddressBuffer DispatchArguments;
layout(push_constant) ConstantBuffer<VrDepthRangeArgs> cb;
groupshared uint groupMinimum;
[shader("compute")]
[numthreads(256,1,1)]
void main(uint lane:SV_GroupIndex) {
  uint w,h;TileMinimum.GetDimensions(w,h);
  float nearest=1e20;
  for(uint i=lane;i<w*h;i+=256) {
    nearest=min(nearest,TileMinimum.Load(int3(i%w,i/w,0)));
  }
  if(lane==0) { groupMinimum=asuint(1e20); }
  GroupMemoryBarrierWithGroupSync();
  const float waveMinimum=WaveActiveMin(nearest);
  if(WaveIsFirstLane()) { uint ignored;InterlockedMin(groupMinimum,asuint(waveMinimum),ignored); }
  GroupMemoryBarrierWithGroupSync();
  if(lane==0) {
    const float depth=asfloat(groupMinimum);
    FrameMinimum[uint2(0,0)]=depth;
    const bool close=depth<cb.dispatch.z;
    DispatchArguments.Store3(0,uint3(close?0:uint(cb.dispatch.x),uint(cb.dispatch.y),1));
    DispatchArguments.Store3(12,uint3(close?uint(cb.dispatch.x):0,uint(cb.dispatch.y),1));
  }
}
