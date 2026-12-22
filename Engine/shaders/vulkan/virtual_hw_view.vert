#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// WebGPU's virtual_hw.vert: the clusters whose triangles are large on the screen, drawn by
// the rasterizer from the buffers the compute programs use (virtual_hw_body.glsl). Its
// parameters are a block. The matrix the instances carry is the G-buffer's (screenClip), so
// a cluster lands on the pixels the compute rasterizer gives its neighbours.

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

#include "virtual_fetch.glsl"
#include "virtual_hw_body.glsl"

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec3 vN;
// xyz the tangent, w the sign of the bitangent.
layout(location = 2) out vec4 vT;
layout(location = 3) out vec3 vObjectPos;
layout(location = 4) flat out vec4 vDissolve;
layout(location = 5) out vec3 vTint;

void main()
{
    gl_Position = virtualHardwareVertex(uint(gl_InstanceIndex), uint(gl_VertexIndex), vTexCoord, vN, vT, vObjectPos, vDissolve, vTint);
}
