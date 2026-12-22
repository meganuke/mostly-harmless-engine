#version 450
#extension GL_GOOGLE_include_directive : require

// Virtualized geometry, into the motion pass: where a pixel of a cluster the rasterizer drew
// was (virtual_hw_motion.vert, virtual_motion_body.glsl). WebGPU draws with this one too.

layout(location = 0) noperspective in vec3 vHistory;
layout(location = 1) noperspective in vec3 vShutter;
layout(location = 2) flat in float vMoved;

layout(location = 0) out vec4 fragColor;

#define VIRTUAL_MOTION_VULKAN 1

#include "motion_uv.glsl"
#include "virtual_motion_body.glsl"

void main()
{
    fragColor = virtualPreviousUv(uint(vMoved + 0.5), vHistory, vShutter);
}