#version 430 core
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "virtual_types.glsl"

// Virtualized geometry, into the G-buffer: a triangle over the whole picture, drawn once for
// each material, that makes pixels of what the compute programs rasterized
// (virtual_resolve_body.glsl). It writes the depth they kept, so what is drawn the usual way
// hides it and is hidden by it.

in vec2 vUv;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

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

uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform sampler2D uMetallic;
uniform sampler2D uRoughness;

// As virtual_resolve_body.glsl has them.
uniform vec4 uVirtualColor;
uniform vec4 uVirtualParams;
uniform vec4 uVirtualSize;

#define VIRTUAL_COLOR uVirtualColor
// The textures bound hold the material's own metallic and roughness.
#define VIRTUAL_SURFACE vec2(1.0)
#define VIRTUAL_PARAMS uVirtualParams
#define VIRTUAL_SIZE uVirtualSize

#include "virtual_fetch.glsl"
#include "virtual_pack.glsl"
#include "virtual_resolve_body.glsl"

void main()
{
    float depth;
    if (!virtualResolve(outAlbedo, outNormal, depth))
    {
        discard;
    }
    gl_FragDepth = depth;
}
