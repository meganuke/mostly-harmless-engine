// WebGPU's half-resolution particles (halfResPass). The half-size targets run their rows as
// the lit picture does, which the transparent draws reach through vulkanClip: row r of the
// half target covers rows 2r and 2r + 1 of the lit picture. The parent declares the texture
// group: the albedo and its sampler at 0 and 1, the heat haze's half picture and sampler at 2
// and 3, and the depths' min and max (half_minmax_view.frag) as a texture alone at 4, read
// with texelFetch at the fragment's own pixel (half_coverage.glsl).
#extension GL_EXT_samplerless_texture_functions : require
layout(set = 1, binding = 4) uniform texture2D uHalfMinMax;
#define uMinMax uHalfMinMax
#include "half_coverage.glsl"
