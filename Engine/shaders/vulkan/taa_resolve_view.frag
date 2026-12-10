#version 450
#extension GL_GOOGLE_include_directive : require

// WebGPU's temporal anti-aliasing resolve (taa_resolve.frag on the desktop). Every image it
// reads has its top row first: the tonemapped frame, the last history, the G-buffer's depth
// colour and the motion pass's velocity. So does the history it writes, and vUv.y = 0 is its
// top row: the same uv reads them all.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// taa_resolve.frag's push block. flags.x: 1 the history is valid, 2 it is and the camera
// has not moved since. flags.y: the velocity is. flags.zw: this frame's jitter as a shift
// of uv, read only under render scale.
layout(set = 0, binding = 0) uniform TemporalBlock
{
    mat4 invViewProj;
    mat4 prevViewProj;
    vec4 flags;
} u;

layout(set = 0, binding = 1) uniform sampler2D uCurrent;
layout(set = 0, binding = 2) uniform sampler2D uHistory;
layout(set = 0, binding = 3) uniform sampler2D uDepth;
layout(set = 0, binding = 4) uniform sampler2D uVelocity;

#include "temporal_resolve.glsl"
#include "taa_resolve.glsl"

void main()
{
    fragColor = taaResolve(
        uCurrent, uHistory, uDepth, uVelocity, vUv, u.invViewProj, u.prevViewProj, u.flags.x, u.flags.y, u.flags.zw, 1);
}
