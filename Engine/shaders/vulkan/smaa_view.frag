#version 450
#extension GL_GOOGLE_include_directive : require
// The spatial anti-aliasing of smaa.frag for WebGPU: the tonemapped picture in, the
// picture the outline ring and the UI draw over out. vUv.y = 0 is the top of the target,
// and the picture's row 0 is its top too, so the texel under the pixel is at vUv itself
// and the picture's up is -v.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uColor;

#include "smaa_blend.glsl"

void main()
{
    fragColor = vec4(smaaBlendDir(uColor, vUv, -1.0), 1.0);
}
