#version 430 core

// The surface of a LiquidVolume over the lit picture (liquid_surface.glsl). A full-screen
// triangle; the pixels the liquid does not cover are left as they are.

in vec2 vUv;

#include "liquid_surface.glsl"

layout(std140, binding = 0) uniform LiquidSurface
{
    LIQUID_SURFACE_FIELDS
} uSurface;

// xyz: the velocity of the cell. w: its mass.
layout(std430, binding = 1) readonly buffer LiquidGrid
{
    vec4 cells[];
} uGrid;

uniform sampler2D uScene;
uniform sampler2D uDepth;
uniform sampler2DShadow uShadowAtlas;
#define MH_SHADOW_MATRIX(i) uSurface.shadowMap[i]
#define MH_SHADOW_TILE(i) uSurface.shadowTile[i]
#define MH_SHADOW_PHASE uSurface.shadowInfo.y
#define MH_LIQUID_VULKAN_DEPTH false

out vec4 fragColor;

#define MH_FOG(i) uSurface.fog[i]
// The fog's own picture (fog.glsl, mhFogLit).
uniform sampler2D uFogShade;
#define MH_FOG_SHADE_TEXTURE uFogShade
#include "world_from_depth.glsl"
#include "fog.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"
#include "light_vector.glsl"

float liqCell(int index)
{
    return uGrid.cells[index].w;
}

vec3 liqScene(vec2 uv)
{
    return texture(uScene, uv).rgb;
}

float liqSceneDepth(vec2 uv)
{
    return texture(uDepth, uv).r;
}

vec3 liqWorld(vec2 uv, float depth)
{
    return mhWorldFromDepthGl(uv, depth, uSurface.invViewProj);
}

vec2 liqUv(vec4 clip)
{
    return clip.xy / clip.w * 0.5 + 0.5;
}

vec2 liqPictureSize()
{
    return vec2(textureSize(uDepth, 0));
}

#include "liquid_density.glsl"
#include "liquid_surface_body.glsl"

void main()
{
    vec3 color;
    if (!liquidSurface(vUv, color))
    {
        discard;
    }
    fragColor = vec4(color, 1.0);
}
