// SPDX-License-Identifier: MIT
#ifndef RTX_VR_WARP_FIXED_H
#define RTX_VR_WARP_FIXED_H
#include "rtx/utility/shader_types.h"
// Keep the accepted fixed kernel's original push-constant layout.
struct VrWarpFixedArgs {
  vec4 tangents;
  vec4 eyeRow0;
  vec4 eyeRow1;
  vec4 eyeRow2;
  vec4 centre;
};
#endif
