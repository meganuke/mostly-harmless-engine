#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// WebGPU's virtual_overlay.vert: its parameters are a block. Its fragment shader is
// virtual_overlay.frag.
layout(std140, set = 0, binding = 0) uniform VirtualDraw
{
    vec4 color;
    vec4 params;
    vec4 size;
} u;
layout(std430, set = 0, binding = 1) readonly buffer Vertices
{
    float data[];
} uVertices;

layout(std430, set = 0, binding = 2) readonly buffer Clusters
{
    VirtualCluster items[];
} uClusters;

layout(std430, set = 0, binding = 3) readonly buffer Links
{
    uint data[];
} uLinks;

layout(std430, set = 0, binding = 4) readonly buffer Instances
{
    uint data[];
} uInstances;

layout(std430, set = 0, binding = 5) readonly buffer Visible
{
    uint data[];
} uVisible;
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

void main()
{
    gl_Position = virtualOverlayVertex(uint(gl_InstanceIndex), uint(gl_VertexIndex), vObjectPos, vDissolve, vN, vToEye, vTint, vEdge, vWhat);
    // The instances carry the G-buffer's matrix. The lit picture and the outline's mask have
    // their rows the other way up, and test a copy of the depth turned to match.
    gl_Position.y = -gl_Position.y;
}
