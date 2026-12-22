#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "virtual_types.glsl"

// WebGPU's virtual_resolve.frag: a triangle over the whole picture inside the geometry pass,
// once for each material, that makes pixels of what the compute programs rasterized
// (virtual_resolve_body.glsl). Its parameters are a block, there being no push constants,
// and it writes the three colours of that G-buffer: the third is the depth as a colour.

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec2 outDepth;

// As virtual_resolve_body.glsl has them.
layout(std140, set = 0, binding = 0) uniform VirtualDraw
{
    vec4 color;
    vec4 params;
    vec4 size;
    // x, y: the material's metallic and roughness where it has no map for them (the
    // texture bound is then white), 1 where it has.
    vec4 surface;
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

// Two bindings apart, as gbuffer_cube.frag: the WGSL compile puts each sampler right after
// its texture, and the same group of a material's textures serves both.
layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 2) uniform sampler2D uNormal;
layout(set = 1, binding = 4) uniform sampler2D uMetallic;
layout(set = 1, binding = 6) uniform sampler2D uRoughness;
layout(set = 1, binding = 8) uniform sampler2D uFaceMask;

#define VIRTUAL_COLOR u.color
#define VIRTUAL_SURFACE u.surface.xy
#define VIRTUAL_PARAMS u.params
#define VIRTUAL_SIZE u.size

#include "virtual_fetch.glsl"
#include "virtual_pack.glsl"
#include "virtual_resolve_body.glsl"

void main()
{
    // The group of a material's textures has the face mask, so the shader has to read it.
    float unused = textureLod(uFaceMask, vec2(0.5), 0.0).r * 0.0;
    vec4 albedo;
    vec4 normal;
    float depth;
    if (!virtualResolve(albedo, normal, depth))
    {
        discard;
    }
    outAlbedo = vec4(albedo.rgb, albedo.a + unused);
    outNormal = normal.xyz;
    outDepth = vec2(depth, 0.0);
    gl_FragDepth = depth;
}
