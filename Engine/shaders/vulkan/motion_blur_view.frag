#version 450
#extension GL_GOOGLE_include_directive : require

// WebGPU's motion blur (motion_blur.frag on the desktop), over the lit picture before the
// depth of field and the tonemap. The picture has its bottom row first and this pass writes
// it the same way: vUv.y = 0 is its first row, the picture's bottom. The motion pass's
// velocity has its top row first, as the G-buffer, so it is read at the row turned over and
// the streak is worked out in its uv.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 0, binding = 1) uniform sampler2D uVelocity;

#define MH_BLUR_HDR_UV(uv) vec2((uv).x, 1.0 - (uv).y)
#include "motion_blur.glsl"

void main()
{
    fragColor = vec4(motionBlur(uHdr, uVelocity, vec2(vUv.x, 1.0 - vUv.y)), 1.0);
}
