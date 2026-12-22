#version 430 core
#include "virtual_types.glsl"

// Virtualized geometry, over the lit picture and into the outline's mask: the clusters of the
// instances with a highlight, a dissolve's edge or an outline, drawn again over their own
// depth (virtual_overlay_body.glsl). Every material in one draw.
layout(std430, binding = 0) readonly buffer Vertices
{
    float data[];
} uVertices;

layout(std430, binding = 1) readonly buffer Clusters
{
    VirtualCluster items[];
} uClusters;

layout(std430, binding = 2) readonly buffer Links
{
    uint data[];
} uLinks;

layout(std430, binding = 3) readonly buffer Instances
{
    uint data[];
} uInstances;

layout(std430, binding = 4) readonly buffer Visible
{
    uint data[];
} uVisible;
uniform vec4 uVirtualParams;
uniform vec4 uVirtualSize;

#define VIRTUAL_PARAMS uVirtualParams
#define VIRTUAL_SIZE uVirtualSize
#define VIRTUAL_OVERLAY_VERTICES

#include "virtual_fetch.glsl"
#include "virtual_overlay_body.glsl"

out vec3 vObjectPos;
flat out vec4 vDissolve;
out vec3 vN;
out vec3 vToEye;
flat out vec3 vTint;
flat out vec4 vEdge;
flat out float vWhat;

// Tested against the depth virtual_hw.vert wrote.
invariant gl_Position;

void main()
{
    gl_Position = virtualOverlayVertex(uint(gl_InstanceID), uint(gl_VertexID), vObjectPos, vDissolve, vN, vToEye, vTint, vEdge, vWhat);
}
