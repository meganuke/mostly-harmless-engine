#version 450
#extension GL_GOOGLE_include_directive : require

// The surface of a LiquidVolume over the lit picture (liquid_surface.glsl). A full-screen
// triangle inside the transparent pass; the pixels the liquid does not cover are left as
// they are.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

#include "liquid_surface.glsl"

layout(set = 0, binding = 0) uniform LiquidSurface
{
    LIQUID_SURFACE_FIELDS
} uSurface;

layout(set = 0, binding = 1) uniform sampler2D uScene;
layout(set = 0, binding = 2) uniform sampler2D uDepth;

// xyz: the velocity of the cell. w: its mass.
layout(std430, set = 0, binding = 3) readonly buffer LiquidGrid
{
    vec4 cells[];
} uGrid;

layout(set = 0, binding = 4) uniform sampler2DShadow uShadowAtlas;
#define MH_SHADOW_MATRIX(i) uSurface.shadowMap[i]
#define MH_SHADOW_TILE(i) uSurface.shadowTile[i]
#define MH_SHADOW_PHASE uSurface.shadowInfo.y
#define MH_LIQUID_VULKAN_DEPTH true

#define MH_FOG(i) uSurface.fog[i]
// The fog's own picture (fog.glsl, mhFogLit).
layout(set = 0, binding = 5) uniform sampler2D uFogShade;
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
    return textureLod(uScene, uv, 0.0).rgb;
}

float liqSceneDepth(vec2 uv)
{
    return textureLod(uDepth, uv, 0.0).r;
}

vec3 liqWorld(vec2 uv, float depth)
{
    return mhWorldFromDepthVk(uv, depth, uSurface.invViewProj);
}

vec2 liqUv(vec4 clip)
{
    vec2 ndc = clip.xy / clip.w;
    return vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
}

vec2 liqPictureSize()
{
    return vec2(textureSize(uDepth, 0));
}

#include "liquid_density.glsl"
#include "liquid_surface_body.glsl"

void main()
{
    // The picture's own pixels, whatever way up the viewport is.
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uDepth, 0));
    vec3 color;
    if (!liquidSurface(uv, color))
    {
        discard;
    }
    fragColor = vec4(color, 1.0);
}
