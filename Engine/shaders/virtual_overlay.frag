#version 430 core

// Virtualized geometry, over the lit picture and into the outline's mask
// (virtual_overlay.vert, virtual_overlay_body.glsl).

in vec3 vObjectPos;
flat in vec4 vDissolve;
in vec3 vN;
in vec3 vToEye;
flat in vec3 vTint;
flat in vec4 vEdge;
flat in float vWhat;

layout(location = 0) out vec4 fragColor;

#define VIRTUAL_OVERLAY_PIXELS

#include "dissolve.glsl"
#include "virtual_overlay_body.glsl"

void main()
{
    fragColor = virtualOverlayPixel(vObjectPos, vDissolve, vN, vToEye, vTint, vEdge, vWhat);
}
