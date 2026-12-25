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
uniform float uStyleMetallic;
uniform float uStyleRoughness;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

#include "terrain_blend.glsl"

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

    // albedo.a = specular. normal.z stores (1 - rim); rim is the roughness scalar.
    outAlbedo = vec4(blended, uStyleMetallic);
    outNormal = packNormal(N, 1.0 - uStyleRoughness);
}
