// SPDX-License-Identifier: MIT
#ifndef RTX_VR_WARP_H
#define RTX_VR_WARP_H
#include "rtx/utility/shader_types.h"
struct VrWarpArgs {
  vec4 tangents;
  vec4 eyeRow0;
  vec4 eyeRow1;
  vec4 eyeRow2;
  vec4 centre;
  vec4 range; // minimum search depth in world units; projection extent remains fixed
};
struct VrDepthRangeArgs { vec4 dispatch; }; // groups X/Y, fixed limit in world units
#endif
