#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// Virtualized geometry, over the lit picture and into the outline's mask: the clusters of the
// instances with a highlight, a dissolve's edge or an outline, drawn again over their own
// depth (virtual_overlay_body.glsl). Every material in one draw.
layout(std430, set = 0, binding = 0) readonly buffer Vertices
{
    float data[];
} uVertices;

layout(std430, set = 0, binding = 1) readonly buffer Clusters
{
    VirtualCluster items[];
} uClusters;

layout(std430, set = 0, binding = 2) readonly buffer Links
{
    uint data[];
} uLinks;

layout(std430, set = 0, binding = 3) readonly buffer Instances
{
    uint data[];
} uInstances;

layout(std430, set = 0, binding = 4) readonly buffer Visible
{
    uint data[];
} uVisible;
// virtual_resolve.frag's block: only params.w and size are read here.
layout(push_constant) uniform PushConstants
{
    vec4 color;
    vec4 params;
    vec4 size;
} u;
#define VIRTUAL_PARAMS u.params
#define VIRTUAL_SIZE u.size
#define VIRTUAL_OVERLAY_VERTICES

#include "virtual_fetch.glsl"
#include "virtual_overlay_body.glsl"

layout(location = 0) out vec3 vObjectPos;
layout(location = 1) flat out vec4 vDissolve;
layout(location = 2) out vec3 vN;
layout(location = 3) out vec3 vToEye;
layout(location = 4) flat out vec3 vTint;
layout(location = 5) flat out vec4 vEdge;
layout(location = 6) flat out float vWhat;

// Tested against the depth virtual_hw.vert wrote.
invariant gl_Position;

void main()
{
    gl_Position = virtualOverlayVertex(uint(gl_InstanceIndex), uint(gl_VertexIndex), vObjectPos, vDissolve, vN, vToEye, vTint, vEdge, vWhat);
}
