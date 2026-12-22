#version 430 core
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "dissolve.glsl"

// Virtualized geometry, the clusters the rasterizer draws (virtual_hw.vert): the same
// G-buffer virtual_resolve.frag makes of the others (virtual_surface_body.glsl).

in vec2 vTexCoord;
in vec3 vN;
in vec4 vT;
in vec3 vObjectPos;
flat in vec4 vDissolve;
in vec3 vTint;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform sampler2D uMetallic;
uniform sampler2D uRoughness;

uniform vec4 uVirtualColor;
uniform vec4 uVirtualParams;

#define VIRTUAL_COLOR uVirtualColor
// The textures bound hold the material's own metallic and roughness.
#define VIRTUAL_SURFACE vec2(1.0)
#define VIRTUAL_PARAMS uVirtualParams

#include "virtual_pack.glsl"
#include "virtual_surface_body.glsl"

void main()
{
    virtualHardwareSurface(vTexCoord, vN, vT, vObjectPos, vDissolve, vTint, outAlbedo, outNormal);
}
