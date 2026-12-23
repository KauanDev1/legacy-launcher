// SPDX-License-Identifier: MIT
#include "transfer_common.glsl"
#if SOURCE_MS
layout(set = 0, binding = 0) uniform sampler2DMS u_source;
#else
layout(set = 0, binding = 0) uniform sampler2D u_source;
#endif
layout(location = 0) out vec4 o_color;

// The 32-bit EDRAM word of a colour, and back (RB_COLOR_INFO.color_format).
uint pack_word(vec4 c, uint format) {
  switch (format) {
    case 2u: case 10u:
      const uvec4 v = uvec4(round(clamp(c, 0.0, 1.0) * vec4(1023.0, 1023.0, 1023.0, 3.0)));
      return v.x | (v.y << 10) | (v.z << 20) | (v.w << 30);
    case 6u: return packHalf2x16(c.xy);
    case 14u: return floatBitsToUint(c.x);
    default: return packUnorm4x8(c);
  }
}
vec4 unpack_word(uint w, uint format) {
  switch (format) {
    case 2u: case 10u:
      return vec4(w & 1023u, (w >> 10) & 1023u, (w >> 20) & 1023u, w >> 30) / vec4(1023.0, 1023.0, 1023.0, 3.0);
    case 6u: return vec4(unpackHalf2x16(w), 0.0, 1.0);
    case 14u: return vec4(uintBitsToFloat(w), 0.0, 0.0, 1.0);
    default: return unpackUnorm4x8(w);
  }
}

void main() {
  ivec2 p;
  int s;
  source_sample(p, s);
#if SOURCE_MS
  const vec4 c = texelFetch(u_source, p, s);
#else
  const vec4 c = texelFetch(u_source, p, 0);
#endif
  o_color = u.src_format == u.dst_format ? c : unpack_word(pack_word(c, u.src_format), u.dst_format);
}
