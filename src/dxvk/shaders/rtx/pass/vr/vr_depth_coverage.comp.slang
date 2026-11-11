// SPDX-License-Identifier: MIT
[[vk::binding(0)]] Texture2D<float> Depth;
[[vk::binding(1)]] RWTexture2D<float> Coverage;
float at(int2 p,uint2 size) {
  const float z=abs(Depth.Load(int3(clamp(p,int2(0),int2(size)-1),0)));
  return isfinite(z)&&z>0 ? z : 1e20;
}
[shader("compute")]
[numthreads(8,8,1)]
void main(uint2 id:SV_DispatchThreadID) {
  uint w,h;Coverage.GetDimensions(w,h);
  if(any(id>=uint2(w,h))) { return; }
  const float centre=at(int2(id),uint2(w,h));
  float nearest=centre;
  for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
    nearest=min(nearest,at(int2(id)+int2(x,y),uint2(w,h)));
  }
  // Reconstructed colour can cover a texel whose primary ray missed a thin foreground edge.
  // Leave smooth depth gradients alone; extend only discontinuity coverage by one primary texel.
  Coverage[id]=nearest<centre*.9 ? nearest : centre;
}
