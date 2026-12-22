#version 450
#extension GL_GOOGLE_include_directive : require
#include "virtual_types.glsl"

// Virtualized geometry, into the motion pass: a triangle over the whole picture that writes,
// for a pixel the compute programs rasterized of an instance that moved, where it was
// (virtual_motion_body.glsl). It writes the depth they kept and the pass tests it for
// equality, so only a pixel the G-buffer shows is written.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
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
layout(std430, set = 0, binding = 5) readonly buffer Depth
{
    uint data[];
} uDepth;

layout(std430, set = 0, binding = 6) readonly buffer Ids
{
    uint data[];
} uIds;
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