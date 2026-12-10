#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uCurrent;
layout(set = 1, binding = 0) uniform sampler2D uHistory;
layout(set = 2, binding = 0) uniform sampler2D uDepth;
layout(set = 3, binding = 0) uniform sampler2D uVelocity;

layout(push_constant) uniform TemporalPush
{
    mat4 invViewProj;
    mat4 prevViewProj;
    vec4 flags;
} u;

#include "temporal_resolve.glsl"

void main()
{
    // Same negative viewport as the SMAA target. One flip for color and depth.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(
        temporalResolve(
            uCurrent, uHistory, uDepth, uVelocity, uv, u.invViewProj, u.prevViewProj, u.flags.x, u.flags.y, 1),
        1.0);
}
