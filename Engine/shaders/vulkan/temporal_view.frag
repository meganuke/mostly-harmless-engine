#version 450
#extension GL_GOOGLE_include_directive : require

// WebGPU's one-frame resolve after SMAA (temporal.frag on the desktop). Every image it reads
// has its top row first: this SMAA frame and the last one, the G-buffer's depth colour and
// the motion pass's velocity. So does the picture it writes, and vUv.y = 0 is its top row:
// the same uv reads them all.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// temporal.frag's push block. flags.x: the history is valid. flags.y: the velocity is.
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

void main()
{
    fragColor = vec4(
        temporalResolve(uCurrent, uHistory, uDepth, uVelocity, vUv, u.invViewProj, u.prevViewProj, u.flags.x, u.flags.y, 1),
        1.0);
}
