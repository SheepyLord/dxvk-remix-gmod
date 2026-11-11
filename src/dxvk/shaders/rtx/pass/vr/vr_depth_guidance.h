// SPDX-License-Identifier: MIT
// CentreColour and rawDepth() are supplied by the coverage pass.
struct VrColourQuad { float3 a,b,c,d; };
VrColourQuad colourQuad(int2 p,uint2 depthSize) {
  uint w,h;CentreColour.GetDimensions(w,h);
  const int2 base=int2(floor((float2(p)+.5)/float2(depthSize)*float2(w,h)-.5));
  const int2 hi=int2(w-1,h-1);
  VrColourQuad q;
  q.a=CentreColour.Load(int3(clamp(base,int2(0),hi),0)).rgb;
  q.b=CentreColour.Load(int3(clamp(base+int2(1,0),int2(0),hi),0)).rgb;
  q.c=CentreColour.Load(int3(clamp(base+int2(0,1),int2(0),hi),0)).rgb;
  q.d=CentreColour.Load(int3(clamp(base+int2(1,1),int2(0),hi),0)).rgb;
  return q;
}
float4 colourDistances(VrColourQuad q,float3 colour) {
  return float4(dot(q.a-colour,q.a-colour),dot(q.b-colour,q.b-colour),
    dot(q.c-colour,q.c-colour),dot(q.d-colour,q.d-colour));
}
bool hasForegroundColour(int2 p,int2 nearestPixel,uint2 size,float centre) {
  const VrColourQuad candidate=colourQuad(p,size),near=colourQuad(nearestPixel,size);
  float4 candidateFar=1e20,nearFar=1e20;
  bool hasFar=false;
  for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
    if(!x&&!y) { continue; }
    const int2 other=clamp(p+int2(x,y),int2(0),int2(size)-1);
    if(rawDepth(other,size)<centre*.9) { continue; }
    hasFar=true;
    const VrColourQuad far=colourQuad(other,size);
    candidateFar=min(candidateFar,min(min(colourDistances(candidate,far.a),colourDistances(candidate,far.b)),
      min(colourDistances(candidate,far.c),colourDistances(candidate,far.d))));
    nearFar=min(nearFar,min(min(colourDistances(near,far.a),colourDistances(near,far.b)),
      min(colourDistances(near,far.c),colourDistances(near,far.d))));
  }
  if(!hasFar) { return true; }
  // Select the near sample most distinct from known background. Keep ambiguous colour:
  // reject expansion only when every reconstructed pixel is clearly background-like.
  float3 reference=near.a;float best=nearFar.x;
  if(nearFar.y>best) { reference=near.b;best=nearFar.y; }
  if(nearFar.z>best) { reference=near.c;best=nearFar.z; }
  if(nearFar.w>best) { reference=near.d; }
  return any(colourDistances(candidate,reference)<=candidateFar*2+1e-5);
}
