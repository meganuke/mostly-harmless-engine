#version 430 core
#include "virtual_types.glsl"

// Virtualized geometry, into the motion target: the clusters the rasterizer drew
// (virtual_hw.vert), drawn again over their own depth with where each vertex was
// (virtual_motion_body.glsl). Every material in one draw.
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
#define VIRTUAL_MOTION_VULKAN 0
#define VIRTUAL_MOTION_VERTICES

#include "motion_uv.glsl"
#include "virtual_fetch.glsl"
#include "virtual_motion_body.glsl"

noperspective out vec3 vHistory;
noperspective out vec3 vShutter;
flat out float vMoved;

// Tested for equality against the depth virtual_hw.vert wrote.
invariant gl_Position;

void main()
{
    gl_Position = virtualMotionVertex(uint(gl_InstanceID), uint(gl_VertexID), vHistory, vShutter, vMoved);
}