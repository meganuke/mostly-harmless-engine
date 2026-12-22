#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "virtual_types.glsl"

// Virtualized geometry, into the G-buffer: a triangle over the whole picture, drawn once for
// each material. A pixel reads the identifier the rasterizer left it (virtual_raster.comp),
// finds its triangle, and if the triangle is of this draw's material works out where on it
// the pixel is, and from that the texture coordinates and the normal a rasterizer would have
// handed down (virtual_resolve_body.glsl). It writes the depth the rasterizer kept, so what
// is drawn the usual way hides it and is hidden by it.

// What the vertex shader of a triangle over the picture hands down (half_composite.vert).
// The pixel is found by where it is, not by this.
layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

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

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uMetallic;
layout(set = 1, binding = 3) uniform sampler2D uRoughness;

// As virtual_resolve_body.glsl has them. size.w is for virtual_hw.vert, which shares this.
layout(push_constant) uniform PushConstants
{
    vec4 color;
    vec4 params;
    vec4 size;
} u;

#define VIRTUAL_COLOR u.color
// The textures bound hold the material's own metallic and roughness.
#define VIRTUAL_SURFACE vec2(1.0)
#define VIRTUAL_PARAMS u.params
#define VIRTUAL_SIZE u.size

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
