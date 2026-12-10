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
uniform float uAlphaCutoff;

void main()
{
    lodDither(uLodFade, uLodInvert);
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    vec4 albedoSample = texture(uAlbedo, vTexCoord);
    if (albedoSample.a < uAlphaCutoff)
    {
        discard;
    }
    vec3 albedo = albedoSample.rgb * uColor * vTint;
    float specular = texture(uMetallic, vTexCoord).r;
    float ink = texture(uRoughness, vTexCoord).r;
    vec3 N = mhTangentFrameNormal(texture(uNormal, vTexCoord).xyz, vT, vB, vN);
    if (!gl_FrontFacing)
    {
        N = -N;
    }

    // Lighting reads ink from normal.z. Default gbuffer writes 1, so outlines are on.
    outAlbedo = vec4(albedo, specular);
    outNormal = packNormal(N, ink);
}
