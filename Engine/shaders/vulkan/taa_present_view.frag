#version 450
#extension GL_GOOGLE_include_directive : require

// WebGPU's present pass under temporal anti-aliasing (taa_present.frag on the desktop): the
// new history, sharpened, into the picture. Both have their top row first, and vUv.y = 0 is
// the top row of the picture.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uColor;

#include "temporal_resolve.glsl"
#include "taa_resolve.glsl"

void main()
{
    fragColor = vec4(taaSharpen(uColor, vUv), 1.0);
}
