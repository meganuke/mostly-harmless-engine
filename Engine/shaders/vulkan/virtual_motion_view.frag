#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// WebGPU's virtual_motion.frag: its parameters are a block.

layout(location = 0) out vec4 fragColor;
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
layout(std430, set = 0, binding = 6) readonly buffer Depth
{
    uint data[];
} uDepth;

layout(std430, set = 0, binding = 7) readonly buffer Ids
{
    uint data[];
} uIds;
#define VIRTUAL_PARAMS u.params
#define VIRTUAL_SIZE u.size
#define VIRTUAL_MOTION_VULKAN 1
#define VIRTUAL_MOTION_PIXELS

#include "motion_uv.glsl"
#include "virtual_fetch.glsl"
#include "virtual_motion_body.glsl"
void main()
{
    float depth;
    if (!virtualMotionPixel(fragColor, depth))
    {
        discard;
    }
    gl_FragDepth = depth;
}