#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "lod_dither.glsl"
#include "dissolve.glsl"
#include "face_shade.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vT;
layout(location = 2) in vec3 vB;
layout(location = 3) in vec3 vN;
layout(location = 4) in vec3 vObjectPos;
// The vertex colour, for painted occlusion or a tint. White on a mesh that has none.
layout(location = 5) in vec3 vTint;
// The face shade's shape, a world normal. Zero when the material has none.
layout(location = 6) in vec3 vFaceNormal;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uMetallic;
layout(set = 1, binding = 3) uniform sampler2D uRoughness;
// Its red channel says which part of the surface is the face. White when there is none.
layout(set = 1, binding = 4) uniform sampler2D uFaceMask;

layout(push_constant) uniform PushConstants
{
    layout(offset = 0) mat4 mvp;
    layout(offset = 64) mat4 model;
    layout(offset = 128) vec4 color;
    // terrain0's bytes: the face shade's centre, and in w how much (FaceShade.h).
    layout(offset = 144) vec4 faceShade0;
    layout(offset = 184) float lodFade;
    layout(offset = 188) float lodInvert;
    layout(offset = 192) float dissolve;
    layout(offset = 196) float dissolveStyle;
    layout(offset = 200) float sweepMinY;
    layout(offset = 204) float sweepHeight;
} u;

void main()
{
    lodDither(u.lodFade, u.lodInvert);
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    vec4 albedoSample = texture(uAlbedo, vTexCoord);
    // color.a is the material alphaCutoff. rgb is the albedo tint.
    if (albedoSample.a < u.color.a)
    {
        discard;
    }
    vec3 albedo = albedoSample.rgb * u.color.rgb * vTint;
    float specular = texture(uMetallic, vTexCoord).r;
    float rim = texture(uRoughness, vTexCoord).r;
    vec3 N = mhTangentFrameNormal(texture(uNormal, vTexCoord).xyz, vT, vB, vN);
    // A face takes the light by its shape, not by its own normals (FaceShade.h).
    N = mhFaceShadeNormal(N, vFaceNormal, u.faceShade0.w * texture(uFaceMask, vTexCoord).r);
    if (!gl_FrontFacing)
    {
        N = -N;
    }

    // Lighting reads rim as (1 - normal.z). Default gbuffer writes 1, so rim stays off.
    outAlbedo = vec4(albedo, specular);
    outNormal = packNormal(N, 1.0 - rim);
}
