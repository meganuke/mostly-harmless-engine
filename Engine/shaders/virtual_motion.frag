#version 430 core
#include "virtual_types.glsl"

// Virtualized geometry, into the motion target: a triangle over the whole picture that
// writes, for a pixel the compute programs rasterized of an instance that moved, where it was
// (virtual_motion_body.glsl). It writes the depth they kept and is tested for equality, so
// only a pixel the G-buffer shows is written.

in vec2 vUv;
out vec4 fragColor;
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
layout(std430, binding = 5) readonly buffer Depth
{
    uint data[];
} uDepth;

layout(std430, binding = 6) readonly buffer Ids
{
    uint data[];
} uIds;
uniform vec4 uVirtualParams;
uniform vec4 uVirtualSize;

#define VIRTUAL_PARAMS uVirtualParams
#define VIRTUAL_SIZE uVirtualSize
#define VIRTUAL_MOTION_VULKAN 0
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