#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "dissolve.glsl"

// WebGPU's virtual_hw.frag: the clusters the rasterizer draws (virtual_hw_view.vert), into
// the three colours of that G-buffer (virtual_surface_body.glsl).

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vN;
layout(location = 2) in vec4 vT;
layout(location = 3) in vec3 vObjectPos;
layout(location = 4) flat in vec4 vDissolve;
layout(location = 5) in vec3 vTint;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec2 outDepth;

layout(std140, set = 0, binding = 0) uniform VirtualDraw
{
    vec4 color;
    vec4 params;
    vec4 size;
    // x, y: the material's metallic and roughness where it has no map for them (the
    // texture bound is then white), 1 where it has.
    vec4 surface;
} u;

// As gbuffer_cube.frag: each sampler right after its texture.
layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 2) uniform sampler2D uNormal;
layout(set = 1, binding = 4) uniform sampler2D uMetallic;
layout(set = 1, binding = 6) uniform sampler2D uRoughness;
layout(set = 1, binding = 8) uniform sampler2D uFaceMask;

#define VIRTUAL_COLOR u.color
#define VIRTUAL_SURFACE u.surface.xy
#define VIRTUAL_PARAMS u.params

#include "virtual_pack.glsl"
#include "virtual_surface_body.glsl"

void main()
{
    // The group of a material's textures has the face mask, so the shader has to read it.
    float unused = texture(uFaceMask, vTexCoord).r * 0.0;
    vec4 albedo;
    vec4 normal;
    virtualHardwareSurface(vTexCoord, vN, vT, vObjectPos, vDissolve, vTint, albedo, normal);
    outAlbedo = vec4(albedo.rgb, albedo.a + unused);
    outNormal = normal.xyz;
    outDepth = vec2(gl_FragCoord.z, 0.0);
}
