// SPDX-License-Identifier: MIT
[[vk::binding(0)]] Texture2D<float> Depth;
[[vk::binding(1)]] RWTexture2D<float> Coverage;
[[vk::binding(2)]] RWTexture2D<float> TileMinimum;
groupshared uint groupMinimum;
groupshared float blockDepth[96]; // 8 x 4 outputs with a two-texel halo: 12 x 8
float at(int2 p,uint2 size) {
  const float z=abs(Depth.Load(int3(clamp(p,int2(0),int2(size)-1),0)));
  return isfinite(z)&&z>0 ? z : 1e20;
}
[shader("compute")]
[numthreads(8,4,1)]
void main(uint2 id:SV_DispatchThreadID,uint2 tile:SV_GroupID,uint2 local:SV_GroupThreadID,uint lane:SV_GroupIndex) {
  uint w,h;Coverage.GetDimensions(w,h);
  const bool inside=all(id<uint2(w,h));
  if(lane==0) { groupMinimum=asuint(1e20); }
  for(uint i=lane;i<96;i+=32) {
    blockDepth[i]=at(int2(tile*uint2(8,4))+int2(i%12,i/12)-2,uint2(w,h));
  }
  GroupMemoryBarrierWithGroupSync();
  const float centre=blockDepth[(local.y+2)*12+local.x+2];
  float nearest=centre;
  for(uint y=0;y<5;++y) for(uint x=0;x<5;++x) {
    nearest=min(nearest,blockDepth[(local.y+y)*12+local.x+x]);
  }
  // Reconstructed colour can cover a texel whose primary ray missed a thin foreground edge.
  // Leave smooth depth gradients alone; cover the reconstructed footprint at discontinuities.
  const float coverage=nearest<centre*.9 ? nearest : centre;
  const float waveMinimum=WaveActiveMin(inside ? coverage : 1e20);
  if(WaveGetLaneCount()>=32) {
    if(WaveIsFirstLane()) { TileMinimum[tile]=waveMinimum; }
  } else {
    if(WaveIsFirstLane()) { uint ignored;InterlockedMin(groupMinimum,asuint(waveMinimum),ignored); }
    GroupMemoryBarrierWithGroupSync();
    if(lane==0) { TileMinimum[tile]=asfloat(groupMinimum); }
  }
  if(!inside) { return; }
  Coverage[id]=coverage;
}
