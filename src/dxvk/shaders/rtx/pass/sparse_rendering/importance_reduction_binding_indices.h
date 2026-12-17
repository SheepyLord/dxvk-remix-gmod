/*
* Copyright (c) 2026, NVIDIA CORPORATION. All rights reserved.
*
* Permission is hereby granted, free of charge, to any person obtaining a
* copy of this software and associated documentation files (the "Software"),
* to deal in the Software without restriction, including without limitation
* the rights to use, copy, modify, merge, publish, distribute, sublicense,
* and/or sell copies of the Software, and to permit persons to whom the
* Software is furnished to do so, subject to the following conditions:
*
* The above copyright notice and this permission notice shall be included in
* all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
* IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
* FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
* THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
* LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
* FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
* DEALINGS IN THE SOFTWARE.
*/
#pragma once

#include "rtx/pass/common_binding_indices.h"

#define IMPORTANCE_REDUCTION_THREADGROUP_SIZE_WIDTH   16
#define IMPORTANCE_REDUCTION_THREADGROUP_SIZE_HEIGHT  16
#define IMPORTANCE_REDUCTION_THREADGROUP_SIZE \
  (IMPORTANCE_REDUCTION_THREADGROUP_SIZE_WIDTH * IMPORTANCE_REDUCTION_THREADGROUP_SIZE_HEIGHT)
#define IMPORTANCE_REDUCTION_MAX_WAVES_PER_THREADGROUP \
  ((IMPORTANCE_REDUCTION_THREADGROUP_SIZE + 31) / 32)

// Inputs

// Upstream numbers these 220-232. The pass binds COMMON_RAYTRACING_BINDINGS, whose fork atmosphere bindings
// hold 200-222, so the range keeps its order 60 slots up.
#define IMPORTANCE_REDUCTION_BINDING_SIGNAL_IMPORTANCE_INPUT                             280
#define IMPORTANCE_REDUCTION_BINDING_SHADOW_EDGE_INPUT                                   281
#define IMPORTANCE_REDUCTION_BINDING_LEAN_SCREEN_SPACE_MOTION_INPUT                      282
#define IMPORTANCE_REDUCTION_BINDING_LEAN_DISOCCLUSION_INPUT                             283
#define IMPORTANCE_REDUCTION_BINDING_LEAN_LINEAR_VIEW_Z_INPUT                            284
#define IMPORTANCE_REDUCTION_BINDING_PREVIOUS_GUIDE_LINEAR_VIEW_Z_INPUT                  285
#define IMPORTANCE_REDUCTION_BINDING_NEAREST_SAMPLER                                     286
#define IMPORTANCE_REDUCTION_BINDING_UNSTABLE_THIN_FEATURES_INPUT                        287

// Outputs

#define IMPORTANCE_REDUCTION_BINDING_BUFFER_OUTPUT                                       288
#define IMPORTANCE_REDUCTION_BINDING_IMPORTANCE_OUTPUT                                   289
#define IMPORTANCE_REDUCTION_BINDING_SHADOW_EDGE_IMPORTANCE_OUTPUT                       290
#define IMPORTANCE_REDUCTION_BINDING_IMPORTANCE_DEPTH_OUTPUT                             291
#define IMPORTANCE_REDUCTION_BINDING_REVEAL_MASK_OUTPUT                                  292

#define IMPORTANCE_REDUCTION_MIN_BINDING IMPORTANCE_REDUCTION_BINDING_SIGNAL_IMPORTANCE_INPUT
#define IMPORTANCE_REDUCTION_MAX_BINDING IMPORTANCE_REDUCTION_BINDING_REVEAL_MASK_OUTPUT

#if IMPORTANCE_REDUCTION_MIN_BINDING <= COMMON_MAX_BINDING
#error "Increase the base index of Importance Reduction bindings to avoid overlap with common bindings!"
#endif

#if (IMPORTANCE_REDUCTION_MIN_BINDING <= BINDING_ATMOSPHERE_MAX && IMPORTANCE_REDUCTION_MAX_BINDING >= BINDING_ATMOSPHERE_MIN) || \
    (IMPORTANCE_REDUCTION_MIN_BINDING <= BINDING_SKY_FAR_TRANSMITTANCE && IMPORTANCE_REDUCTION_MAX_BINDING >= BINDING_SKY_ARGS)
#error "Move the Importance Reduction bindings to avoid overlap with the fork's atmosphere and sky common bindings!"
#endif
