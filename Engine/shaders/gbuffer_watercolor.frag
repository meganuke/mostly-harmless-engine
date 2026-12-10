#version 330 core
#include "normal_pack.glsl"
#include "lod_dither.glsl"
#include "dissolve.glsl"

in vec2 vTexCoord;
in vec3 vN;
in vec3 vObjectPos;
in vec3 vTint;

uniform sampler2D uAlbedo;
uniform vec3 uColor;
// A number that stays with the object drawn: albedo.a keeps it, and the lighting pass makes
// each object waver by itself (watercolor.glsl).
uniform float uObjectKey;
#include "watercolor_surface.glsl"
uniform sampler2D uRoughness;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

uniform float uLodFade;
uniform float uLodInvert;
uniform float uDissolve;
uniform float uDissolveStyle;
uniform float uSweepMinY;
uniform float uSweepHeight;

void main()
{
    lodDither(uLodFade, uLodInvert);
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    vec3 albedo = surfaceAlbedo(uObjectKey, texture(uAlbedo, vTexCoord).rgb, vTexCoord);
    albedo *= uColor * vTint;
    float outline = texture(uRoughness, vTexCoord).r;
    vec3 N = normalize(vN);

    outAlbedo = vec4(albedo, surfaceKey(uObjectKey));
    outNormal = packNormal(N, outline);
}
