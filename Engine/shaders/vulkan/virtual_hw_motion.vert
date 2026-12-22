#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// Virtualized geometry, into the motion pass: the clusters the rasterizer drew
// (virtual_hw.vert), drawn again over their own depth with where each vertex was
// (virtual_motion_body.glsl). Every material in one draw.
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
#define VIRTUAL_MOTION_VULKAN 1
#define VIRTUAL_MOTION_VERTICES

#include "motion_uv.glsl"
#include "virtual_fetch.glsl"
#include "virtual_motion_body.glsl"
// Screen-linear x, y and w, divided in the fragment, as motion.vert hands them down.
layout(location = 0) noperspective out vec3 vHistory;
layout(location = 1) noperspective out vec3 vShutter;
layout(location = 2) flat out float vMoved;

// Tested for equality against the depth virtual_hw.vert wrote.
invariant gl_Position;
void main()
{
    gl_Position = virtualMotionVertex(uint(gl_InstanceIndex), uint(gl_VertexIndex), vHistory, vShutter, vMoved);
}