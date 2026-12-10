#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 1, binding = 0) uniform sampler2D uVelocity;

#include "motion_blur.glsl"

void main()
{
    // Same negative viewport as tonemap. One flip for HDR and velocity.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(motionBlur(uHdr, uVelocity, uv), 1.0);
}
