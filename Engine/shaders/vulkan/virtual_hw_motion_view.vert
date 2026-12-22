#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// WebGPU's virtual_hw_motion.vert: its parameters are a block. Its fragment shader is
// virtual_hw_motion.frag.
// virtual_resolve_view.frag's block: only params.w and size are read here.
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
#define VIRTUAL_MOTION_VULKAN 1
#define VIRTUAL_MOTION_VERTICES

#include "motion_uv.glsl"
#include "virtual_fetch.glsl"
#include "virtual_motion_body.glsl"

layout(location = 0) noperspective out vec3 vHistory;
layout(location = 1) noperspective out vec3 vShutter;
layout(location = 2) flat out float vMoved;

void main()
{
    gl_Position = virtualMotionVertex(uint(gl_InstanceIndex), uint(gl_VertexIndex), vHistory, vShutter, vMoved);
}