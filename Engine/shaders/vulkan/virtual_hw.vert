#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// Virtualized geometry, the clusters whose triangles are large on the screen: the rasterizer
// draws them, straight into the G-buffer, from the buffers the compute programs use
// (virtual_hw_body.glsl). Drawn once for each material, like the pass that makes pixels of
// the rest (virtual_resolve.frag).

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

// virtual_resolve.frag's block.
layout(push_constant) uniform PushConstants
{
    vec4 color;
    vec4 params;
    vec4 size;
} u;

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

invariant gl_Position;

void main()
{
    gl_Position = virtualHardwareVertex(uint(gl_InstanceIndex), uint(gl_VertexIndex), vTexCoord, vN, vT, vObjectPos, vDissolve, vTint);
}
