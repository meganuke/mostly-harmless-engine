#version 430 core
#include "virtual_types.glsl"

// Virtualized geometry, the clusters whose triangles are large on the screen: the rasterizer
// draws them, straight into the G-buffer, from the buffers the compute programs use
// (virtual_hw_body.glsl). Drawn once for each material.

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

#include "virtual_fetch.glsl"
#include "virtual_hw_body.glsl"

out vec2 vTexCoord;
out vec3 vN;
// xyz the tangent, w the sign of the bitangent.
out vec4 vT;
out vec3 vObjectPos;
flat out vec4 vDissolve;
out vec3 vTint;

invariant gl_Position;

void main()
{
    gl_Position = virtualHardwareVertex(uint(gl_InstanceID), uint(gl_VertexID), vTexCoord, vN, vT, vObjectPos, vDissolve, vTint);
}
