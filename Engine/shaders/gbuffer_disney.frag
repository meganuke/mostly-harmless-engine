#version 330 core
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "lod_dither.glsl"
#include "dissolve.glsl"

in vec2 vTexCoord;
in vec3 vT;
in vec3 vB;
in vec3 vN;
in vec3 vObjectPos;
in vec3 vTint;

uniform sampler2D uAlbedo;
uniform vec3 uColor;
uniform sampler2D uNormal;
uniform sampler2D uMetallic;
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
    vec3 baseColor = texture(uAlbedo, vTexCoord).rgb;
    baseColor *= uColor * vTint;
    float metallic = texture(uMetallic, vTexCoord).r;
    float roughness = texture(uRoughness, vTexCoord).r;
    vec3 N = mhTangentFrameNormal(texture(uNormal, vTexCoord).xyz, vT, vB, vN);

    outAlbedo = vec4(baseColor, metallic);
    outNormal = packNormal(N, roughness);
}
