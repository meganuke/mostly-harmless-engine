#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "lod_dither.glsl"
#include "dissolve.glsl"

// gbuffer_watercolor with the cutout alpha test. Same G-buffer layout:
// albedo.a is the key of the object, the packed normal's z is the outline mask.

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vN;
layout(location = 2) in vec3 vObjectPos;
layout(location = 3) in vec3 vTint;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 3) uniform sampler2D uRoughness;

layout(push_constant) uniform PushConstants
{
    layout(offset = 0) mat4 mvp;
    layout(offset = 64) mat4 model;
    layout(offset = 128) vec4 color;
    // A number that stays with the object drawn: albedo.a keeps it, and the lighting pass
    // makes each object waver by itself (watercolor.glsl).
    layout(offset = 176) float objectKey;
    layout(offset = 184) float lodFade;
    layout(offset = 188) float lodInvert;
    layout(offset = 192) float dissolve;
    layout(offset = 196) float dissolveStyle;
    layout(offset = 200) float sweepMinY;
    layout(offset = 204) float sweepHeight;
} u;

#include "watercolor_surface.glsl"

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
    vec3 albedo = surfaceAlbedo(u.objectKey, albedoSample.rgb, vTexCoord) * u.color.rgb * vTint;
    float outline = texture(uRoughness, vTexCoord).r;
    vec3 N = normalize(vN);
    if (!gl_FrontFacing)
    {
        N = -N;
    }

    outAlbedo = vec4(albedo, surfaceKey(u.objectKey));
    outNormal = packNormal(N, outline);
}
