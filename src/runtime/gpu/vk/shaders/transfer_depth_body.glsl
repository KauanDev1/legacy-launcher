// SPDX-License-Identifier: MIT
// STENCIL_EXPORT 1: depth and stencil in one pass. 0: one pass for the depth, then one per stencil bit.
#include "transfer_common.glsl"
#if SOURCE_MS
layout(set = 0, binding = 0) uniform sampler2DMS u_depth;
layout(set = 0, binding = 1) uniform usampler2DMS u_stencil;
#else
layout(set = 0, binding = 0) uniform sampler2D u_depth;
layout(set = 0, binding = 1) uniform usampler2D u_stencil;
#endif

void main() {
  ivec2 p;
  int s;
  source_sample(p, s);
#if !SOURCE_MS
  s = 0;
#endif
  gl_FragDepth = texelFetch(u_depth, p, s).x;
#if STENCIL_EXPORT
  gl_FragStencilRefARB = int(texelFetch(u_stencil, p, s).x);
#else
  if (u.stencil_bit < 8u && ((texelFetch(u_stencil, p, s).x >> u.stencil_bit) & 1u) == 0u) discard;
#endif
}
