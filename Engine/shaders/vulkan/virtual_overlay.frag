#version 450
#extension GL_GOOGLE_include_directive : require

// Virtualized geometry, over the lit picture and into the outline's mask
// (virtual_overlay.vert, virtual_overlay_body.glsl). WebGPU draws with this one too.

layout(location = 0) in vec3 vObjectPos;
layout(location = 1) flat in vec4 vDissolve;
layout(location = 2) in vec3 vN;
layout(location = 3) in vec3 vToEye;
layout(location = 4) flat in vec3 vTint;
layout(location = 5) flat in vec4 vEdge;
layout(location = 6) flat in float vWhat;

layout(location = 0) out vec4 fragColor;

#define VIRTUAL_OVERLAY_PIXELS

#include "dissolve.glsl"
#include "virtual_overlay_body.glsl"

void main()
{
    fragColor = virtualOverlayPixel(vObjectPos, vDissolve, vN, vToEye, vTint, vEdge, vWhat);
}
