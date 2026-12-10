#version 330 core
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "lod_dither.glsl"
#include "dissolve.glsl"
#include "face_shade.glsl"

in vec2 vTexCoord;
in vec3 vT;
in vec3 vB;
in vec3 vN;
in vec3 vObjectPos;
// The vertex colour, for painted occlusion or a tint. White on a mesh that has none.
in vec3 vTint;
// The face shade's shape, a world normal. Zero when the material has none.
in vec3 vFaceNormal;

uniform sampler2D uAlbedo;
uniform vec3 uColor;
uniform sampler2D uNormal;
uniform sampler2D uMetallic;
uniform sampler2D uRoughness;
// Its red channel says which part of the surface is the face. White when there is none.
uniform sampler2D uFaceMask;
// The face shade's block (FaceShade.h): [0].w is how much.
uniform vec4 uFaceShade[2];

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
    float rim = texture(uRoughness, vTexCoord).r;
    vec3 N = mhTangentFrameNormal(texture(uNormal, vTexCoord).xyz, vT, vB, vN);
    // A face takes the light by its shape, not by its own normals (FaceShade.h).
    N = mhFaceShadeNormal(N, vFaceNormal, uFaceShade[0].w * texture(uFaceMask, vTexCoord).r);
    if (!gl_FrontFacing)
    {
        N = -N;
    }

    // Lighting reads rim as (1 - normal.z). Default gbuffer writes 1, so rim stays off.
    outAlbedo = vec4(albedo, specular);
    outNormal = packNormal(N, 1.0 - rim);
}
