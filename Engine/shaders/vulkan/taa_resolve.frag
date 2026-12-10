#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uCurrent;
layout(set = 1, binding = 0) uniform sampler2D uHistory;
layout(set = 2, binding = 0) uniform sampler2D uDepth;
layout(set = 3, binding = 0) uniform sampler2D uVelocity;

// The block of the one-frame resolve (temporal.frag). flags.x: 1 the history is valid,
// 2 it is and the camera has not moved since.
// flags.y: the velocity image is. flags.zw: the jitter of this frame as a shift of uv,
// read only under render scale.
layout(push_constant) uniform TemporalPush
{
    mat4 invViewProj;
    mat4 prevViewProj;
    vec4 flags;
} u;

#include "temporal_resolve.glsl"
#include "taa_resolve.glsl"

void main()
{
    // Same negative viewport as the tonemap that wrote uCurrent. One flip for every image.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = taaResolve(
        uCurrent, uHistory, uDepth, uVelocity, uv, u.invViewProj, u.prevViewProj, u.flags.x, u.flags.y, u.flags.zw, 1);
}
