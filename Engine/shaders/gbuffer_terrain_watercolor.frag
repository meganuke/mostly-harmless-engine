#version 330 core
#include "normal_pack.glsl"

in vec2 vTexCoord;
in vec3 vN;
in vec3 vWorldPos;
in float vLocalY;
in vec4 vPaint;

// Layer albedos (grass/dirt/rock/snow). Style channels come from the material scalars.
uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform sampler2D uMetallic;
uniform sampler2D uRoughness;
uniform vec3 uColor;

uniform float uMaxHeight;
uniform float uWorldTiling;
uniform float uHeightDirtStart;
uniform float uHeightRockStart;
uniform float uHeightSnowStart;
uniform float uSlopeStart;
uniform float uSlopeFull;
uniform float uTriplanarStrength;
// A number that stays with the object drawn (watercolor.glsl).
uniform float uObjectKey;
uniform float uStyleRoughness;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

#include "terrain_blend.glsl"
#include "watercolor_surface.glsl"

void main()
{
    vec3 N = normalize(vN);
    vec3 blended = mhTerrainBlend(
        uAlbedo, uNormal, uMetallic, uRoughness,
        vWorldPos, N, vLocalY,
        uMaxHeight, uWorldTiling,
        uHeightDirtStart, uHeightRockStart, uHeightSnowStart,
        uSlopeStart, uSlopeFull, uTriplanarStrength,
        uColor, vPaint);

    // The layers are blended already, so the wash has no one texture to filter: the terrain
    // keeps its colour.
    // albedo.a = the key of the object, normal.z = outline.
    outAlbedo = vec4(blended, surfaceKey(uObjectKey));
    outNormal = packNormal(N, uStyleRoughness);
}
