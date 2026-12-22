#version 430 core

// Virtualized geometry, into the motion target: where a pixel of a cluster the rasterizer
// drew was (virtual_hw_motion.vert, virtual_motion_body.glsl).

noperspective in vec3 vHistory;
noperspective in vec3 vShutter;
flat in float vMoved;

out vec4 fragColor;

#define VIRTUAL_MOTION_VULKAN 0

#include "motion_uv.glsl"
#include "virtual_motion_body.glsl"

void main()
{
    fragColor = virtualPreviousUv(uint(vMoved + 0.5), vHistory, vShutter);
}