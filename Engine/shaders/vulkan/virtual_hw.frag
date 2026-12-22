#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "dissolve.glsl"

// Virtualized geometry, the clusters the rasterizer draws (virtual_hw.vert): the same
// G-buffer virtual_resolve.frag makes of the others (virtual_surface_body.glsl).

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vN;
layout(location = 2) in vec4 vT;
layout(location = 3) in vec3 vObjectPos;
layout(location = 4) flat in vec4 vDissolve;
layout(location = 5) in vec3 vTint;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uMetallic;
layout(set = 1, binding = 3) uniform sampler2D uRoughness;

// virtual_resolve.frag's block.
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

#include "virtual_pack.glsl"
#include "virtual_surface_body.glsl"

void main()
{
    virtualHardwareSurface(vTexCoord, vN, vT, vObjectPos, vDissolve, vTint, outAlbedo, outNormal);
}
