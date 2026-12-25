#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vN;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) in float vLocalY;
layout(location = 4) in vec4 vPaint;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

// Layer albedos (grass/dirt/rock/snow). Style channels come from the material scalars.
layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uMetallic;
layout(set = 1, binding = 3) uniform sampler2D uRoughness;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 terrain0; // maxHeight, worldTiling, heightDirtStart, heightRockStart
    vec4 terrain1; // heightSnowStart, slopeStart, slopeFull, triplanarStrength
    float styleMetallic;
    float styleRoughness;
} u;

#include "terrain_blend.glsl"

void main()
{
    vec3 N = normalize(vN);
    vec3 blended = mhTerrainBlend(
        uAlbedo, uNormal, uMetallic, uRoughness,
        vWorldPos, N, vLocalY,
        u.terrain0.x, u.terrain0.y, u.terrain0.z, u.terrain0.w,
        u.terrain1.x, u.terrain1.y, u.terrain1.z, u.terrain1.w,
        u.color.rgb, vPaint);

    // albedo.a = specular. normal.z stores (1 - rim); rim is the roughness scalar.
    outAlbedo = vec4(blended, u.styleMetallic);
    outNormal = packNormal(N, 1.0 - u.styleRoughness);
}
