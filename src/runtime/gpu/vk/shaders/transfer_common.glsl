// SPDX-License-Identifier: MIT
// EDRAM ownership transfer: fills a render target from another one that covers the same EDRAM tiles, sample by sample.
// Every surface is a grid of 80x16-sample tiles (40x16 for 64bpp samples) in EDRAM address order; a pixel is 1 sample,
// 1x2 (2x MSAA) or 2x2 (4x). Included after SOURCE_MS (0 or 1) is defined.
layout(push_constant) uniform Transfer {
  uint dst_base, dst_pitch, dst_mode;  // tiles, tiles per row, kMode*
  uint src_base, src_pitch, src_mode;
  uint tile_width;                     // samples per tile row: 80, or 40 for 64bpp
  uint stencil_bit;                    // transfer_depth_bits: the bit this pass writes; 8: none (depth and zero stencil)
  uint src_format, dst_format;         // colour: the guest formats
  uint scale;                          // the internal resolution scale, in halves (scale.h)
} u;

// Where the host keeps each guest sample (RenderTarget::host_sample).
const uint kMode1x = 0u, kMode2x = 1u, kMode2xOn4x = 2u, kMode4x = 3u;

// The source pixel and host sample at the EDRAM address of this invocation's sample.
void source_sample(out ivec2 pixel, out int host_sample) {
  // The mapping is between guest pixels; a host pixel keeps its place inside them.
  const uvec2 host = uvec2(gl_FragCoord.xy);
  const uvec2 p = (host * 2u + 1u) / u.scale, sub = host - p * u.scale / 2u;
  const uint h = uint(gl_SampleID);
  uvec2 s = p;
  if (u.dst_mode == kMode2x) s.y = p.y * 2u + 1u - h;
  else if (u.dst_mode == kMode2xOn4x) s.y = p.y * 2u + (h >> 1);
  else if (u.dst_mode == kMode4x) s = p * 2u + uvec2(h & 1u, h >> 1);

  const uvec2 tile_size = uvec2(u.tile_width, 16u);
  const uvec2 tile = s / tile_size, inside = s % tile_size;
  const uint address = (u.dst_base + tile.y * u.dst_pitch + tile.x + 2048u - u.src_base) & 2047u;
  s = uvec2(address % u.src_pitch, address / u.src_pitch) * tile_size + inside;

  host_sample = 0;
  if (u.src_mode == kMode2x) {
    host_sample = int(1u - (s.y & 1u));
    s.y >>= 1;
  } else if (u.src_mode == kMode2xOn4x) {
    host_sample = int((s.y & 1u) * 2u);
    s.y >>= 1;
  } else if (u.src_mode == kMode4x) {
    host_sample = int((s.x & 1u) + (s.y & 1u) * 2u);
    s >>= 1;
  }
  // At 1.5 the source's pixel can be a host pixel narrower than this one (only across MSAA modes).
  const uvec2 first = s * u.scale / 2u, size = (s + 1u) * u.scale / 2u - first;
  pixel = ivec2(first + min(sub, size - 1u));
}
