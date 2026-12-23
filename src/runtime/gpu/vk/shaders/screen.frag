// SPDX-License-Identifier: MIT
// The finished frame on the window: fitted into `picture` (black around it), with the player's picture settings, and the
// performance display over it. With neutral settings and a window of the frame's size, every texel is copied as it is.
#version 450

layout(set = 0, binding = 0) uniform sampler2D u_frame;    // linear, clamped to the edge
layout(set = 0, binding = 1) uniform sampler2D u_overlay;  // straight alpha
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;

layout(push_constant) uniform Settings {
  vec4 picture;  // offset and size, in pixels of the window
  vec4 overlay;  // the same; size 0: none
  vec4 pointer;  // where the mouse points, and the pixels of a unit of its cross; 0: none
  vec2 frame;    // texels
  float brightness, contrast, saturation, sharpen;
  uint sharp_pixels, antialias;
} s;

const vec3 kLuma = vec3(0.299, 0.587, 0.114);

float luma(vec3 c) { return dot(c, kLuma); }

vec3 texel(vec2 uv) { return textureLod(u_frame, uv, 0.0).rgb; }

// The frame at `uv` as the window shows it: `step_uv` is a pixel of the window.
vec3 fitted(vec2 uv, vec2 step_uv) {
  vec2 texels = step_uv * s.frame;  // that a pixel of the window covers
  if (max(texels.x, texels.y) > 1.01) {
    // Smaller than the frame: the average of what the pixel covers, or details shimmer.
    vec2 o = step_uv * 0.25;
    return (texel(uv + vec2(-o.x, -o.y)) + texel(uv + vec2(o.x, -o.y)) + texel(uv + vec2(-o.x, o.y)) + texel(uv + o)) * 0.25;
  }
  if (s.sharp_pixels != 0) {
    // Larger, with hard edges: smoothed only across the one window pixel an edge falls on.
    vec2 p = uv * s.frame - 0.5, base = floor(p), f = p - base;
    uv = (base + 0.5 + clamp((f - 0.5) / texels + 0.5, 0.0, 1.0)) / s.frame;
  }
  return texel(uv);
}

// Smooths jagged edges: where the brightness around a texel changes a lot, averages along the edge.
vec3 smoothed(vec2 uv, vec2 step_uv) {
  vec3 centre = fitted(uv, step_uv);
  vec2 t = 1.0 / s.frame;
  float nw = luma(texel(uv + vec2(-t.x, -t.y))), ne = luma(texel(uv + vec2(t.x, -t.y)));
  float sw = luma(texel(uv + vec2(-t.x, t.y))), se = luma(texel(uv + t));
  float m = luma(centre);
  float low = min(m, min(min(nw, ne), min(sw, se))), high = max(m, max(max(nw, ne), max(sw, se)));
  if (high - low < max(0.05, high * 0.125)) return centre;
  vec2 along = vec2((sw + se) - (nw + ne), (nw + sw) - (ne + se));  // across the gradient
  float shortest = min(abs(along.x), abs(along.y)) + max((nw + ne + sw + se) * 0.03125, 0.0078125);
  along = clamp(along / shortest, -6.0, 6.0) * t;
  vec3 near = 0.5 * (texel(uv - along / 6.0) + texel(uv + along / 6.0));
  vec3 far = 0.5 * near + 0.25 * (texel(uv - along * 0.5) + texel(uv + along * 0.5));
  float l = luma(far);
  return l < low || l > high ? near : far;
}

// The pointer: a cross around a ring, in units from its centre.
bool cross_at(ivec2 p) {
  ivec2 a = abs(p);
  int far = max(a.x, a.y);
  return far == 3 || (min(a.x, a.y) == 0 && far > 3 && far <= 10);
}

void main() {
  vec2 pixel = gl_FragCoord.xy - s.picture.xy;
  vec3 c = vec3(0.0);
  if (all(greaterThanEqual(pixel, vec2(0.0))) && all(lessThan(pixel, s.picture.zw))) {
    vec2 step_uv = 1.0 / s.picture.zw, uv = pixel * step_uv;
    c = s.antialias != 0 ? smoothed(uv, step_uv) : fitted(uv, step_uv);
    if (s.sharpen > 0.0) {
      vec2 t = max(step_uv, 1.0 / s.frame);
      vec3 a = texel(uv - vec2(t.x, 0.0)), b = texel(uv + vec2(t.x, 0.0));
      vec3 d = texel(uv - vec2(0.0, t.y)), e = texel(uv + vec2(0.0, t.y));
      // Never beyond the colours around, so no bright or dark halo.
      vec3 low = min(c, min(min(a, b), min(d, e))), high = max(c, max(max(a, b), max(d, e)));
      c = clamp(c + (c - (a + b + d + e) * 0.25) * s.sharpen, low, high);
    }
    if (s.saturation != 1.0) c = mix(vec3(luma(c)), c, s.saturation);
    if (s.contrast != 1.0) c = (c - 0.5) * s.contrast + 0.5;
    c = clamp(c * s.brightness, 0.0, 1.0);
  }
  vec2 o = gl_FragCoord.xy - s.overlay.xy;
  if (all(greaterThanEqual(o, vec2(0.0))) && all(lessThan(o, s.overlay.zw))) {
    vec4 over = texelFetch(u_overlay, ivec2(o), 0);
    c = mix(c, over.rgb, over.a);
  }
  if (s.pointer.z > 0.0) {
    ivec2 p = ivec2(floor((floor(gl_FragCoord.xy) - s.pointer.xy) / s.pointer.z));
    if (max(abs(p.x), abs(p.y)) <= 11) {
      bool edge = false;
      for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) edge = edge || cross_at(p + ivec2(x, y));
      if (cross_at(p)) c = vec3(1.0);
      else if (edge) c = vec3(0.0);
    }
  }
  o_color = vec4(c, 1.0);
}
