#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's liquid surface (liquidPass), as liquid_surface.frag: a full-screen triangle
// over the lit picture, after the light and before the reactive fog and the transparent
// draws. Textures and samplers are apart, as WGSL has them.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

#include "liquid_surface.glsl"

layout(set = 0, binding = 0) uniform LiquidSurface
{
    LIQUID_SURFACE_FIELDS
} uSurface;

layout(set = 0, binding = 1) uniform texture2D uSceneTexture;
layout(set = 0, binding = 2) uniform sampler uSceneSampler;
layout(set = 0, binding = 3) uniform texture2D uDepthTexture;
layout(set = 0, binding = 4) uniform sampler uDepthSampler;

// xyz: the velocity of the cell. w: its mass.
layout(std430, set = 0, binding = 5) readonly buffer LiquidGrid
{
    vec4 cells[];
} uGrid;

// The shadow atlas and its compare sampler, as scene_light_frame.glsl has them for WGSL: a
// compare reads level 0 explicitly.
layout(set = 0, binding = 6) uniform texture2D uShadowAtlasTexture;
layout(set = 0, binding = 7) uniform samplerShadow uShadowCompare;
#define uShadowAtlas sampler2DShadow(uShadowAtlasTexture, uShadowCompare)
#define MH_SHADOW_COMPARE(uv, depth) textureLod(uShadowAtlas, vec3((uv), (depth)), 0.0)
#define MH_SHADOW_DEPTH(uv) texelFetch(uShadowAtlasTexture, ivec2((uv) * vec2(textureSize(uShadowAtlasTexture, 0))), 0).r
#define MH_SHADOW_MATRIX(i) uSurface.shadowMap[i]
#define MH_SHADOW_TILE(i) uSurface.shadowTile[i]
#define MH_SHADOW_PHASE uSurface.shadowInfo.y
#define MH_LIQUID_VULKAN_DEPTH true

#define MH_FOG(i) uSurface.fog[i]
// The fog's own picture (fog.glsl, mhFogLit), read by the texel, so with no sampler.
#extension GL_EXT_samplerless_texture_functions : require
layout(set = 0, binding = 8) uniform texture2D uFogShade;
#define MH_FOG_SHADE_TEXTURE uFogShade
// The lit picture this is drawn onto runs its rows the other way from that picture's.
#define MH_FOG_SHADE_FLIP_Y
#include "world_from_depth.glsl"
#include "fog.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"
#include "light_vector.glsl"

float liqCell(int index)
{
    return uGrid.cells[index].w;
}

// uv here is the G-buffer's, as the light pass reads it; the lit picture is the other way up.
vec3 liqScene(vec2 uv)
{
    return textureLod(sampler2D(uSceneTexture, uSceneSampler), vec2(uv.x, 1.0 - uv.y), 0.0).rgb;
}

float liqSceneDepth(vec2 uv)
{
    return textureLod(sampler2D(uDepthTexture, uDepthSampler), uv, 0.0).r;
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
    return vec2(textureSize(sampler2D(uDepthTexture, uDepthSampler), 0));
}

#include "liquid_density.glsl"
#include "liquid_surface_body.glsl"

void main()
{
    vec3 color;
    if (!liquidSurface(vec2(vUv.x, 1.0 - vUv.y), color))
    {
        discard;
    }
    fragColor = vec4(color, 1.0);
}
