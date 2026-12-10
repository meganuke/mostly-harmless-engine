#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "tangent_normal.glsl"
#include "lod_dither.glsl"
#include "dissolve.glsl"
#include "face_shade.glsl"

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vColor;
layout(location = 2) in vec2 vTexCoord;
layout(location = 3) in vec3 vTangent;
layout(location = 4) in vec3 vBitangent;
layout(location = 5) in vec3 vObjectPos;
// The face shade's shape, a world normal. Zero when the material has none.
layout(location = 6) in vec3 vFaceNormal;

// Same block as the vertex shader.
// surface0: metallic scale, roughness scale, alpha cutoff (0 keeps every pixel), style mode.
// surface1: x is 1 when the normal map is read. y and z are the LOD fade and invert. w is 0,
// or under Watercolor comic 1 plus the key of the object drawn: that key then goes into the
// albedo alpha in place of the metallic map, and the lighting pass makes each object waver by
// itself (watercolor.glsl).
// surface2: dissolve amount, dissolve style, sweep min Y, sweep height.
// The metallic and roughness maps carry what each style packs into the G-buffer.
// Mode 0 (default) writes alpha 0 and extra 1. Mode 1 writes the two maps as they are:
// Disney metallic and roughness, Comic specular and ink, Watercolor outline (its alpha is the object's key).
// Mode 2 is Toon: specular, and 1 - rim. Mode 3 is Disney's skin (gbuffer_skin): mode 1, and
// the skin mark in the depth colour's green, which the skin scatter keeps to (skin_scatter_view.frag)
// where the desktop has a stencil bit.
layout(set = 0, binding = 0) uniform Transform
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 surface0;
    vec4 surface1;
    vec4 surface2;
    // The face shade (FaceShade.h): surface3.w is how much, the rest is the vertex stage's.
    vec4 surface3;
    vec4 surface4;
} u;

// Two bindings apart: the WGSL compile puts each sampler right after its texture.
layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 2) uniform sampler2D uNormal;
layout(set = 1, binding = 4) uniform sampler2D uMetallic;
layout(set = 1, binding = 6) uniform sampler2D uRoughness;
// The face mask: its red channel says which part of the surface is the face. White when
// there is none.
layout(set = 1, binding = 8) uniform sampler2D uFaceMask;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec3 outNormal;
// Red the depth, green 1 on skin. Every mesh writes both, so a nearer one clears the mark.
layout(location = 2) out vec2 outDepth;

#include "watercolor_surface.glsl"

void main()
{
    // Every sample comes before the discard: WGSL wants them in uniform control flow.
    vec4 albedoSample = texture(uAlbedo, vTexCoord);
    // Under Watercolor comic the scene's surface goes over the texture (watercolor_surface.glsl).
    // Before the discard, like every sample: it reads the texture and its derivatives.
    float surfaceCode = max(u.surface1.w - 1.0, 0.0);
    albedoSample.rgb = surfaceAlbedo(surfaceCode, albedoSample.rgb, vTexCoord);
    vec3 mapSample = texture(uNormal, vTexCoord).xyz;
    float metallic = texture(uMetallic, vTexCoord).r * u.surface0.x;
    float roughness = texture(uRoughness, vTexCoord).r * u.surface0.y;
    float faceMask = texture(uFaceMask, vTexCoord).r;
    if (albedoSample.a < u.surface0.z)
    {
        discard;
    }
    lodDither(u.surface1.y, u.surface1.z);
    mhDissolveClip(vObjectPos, u.surface2.x, u.surface2.y, u.surface2.z, u.surface2.w);

    vec3 n = vNormal;
    float lengthSq = dot(n, n);
    if (lengthSq > 0.0)
    {
        n *= inversesqrt(lengthSq);
    }
    if (u.surface1.x > 0.5 && dot(vTangent, vTangent) > 0.0)
    {
        n = mhTangentFrameNormal(mapSample, vTangent, vBitangent, n);
    }
    // A face takes the light by its shape, not by its own normals (FaceShade.h).
    n = mhFaceShadeNormal(n, vFaceNormal, u.surface3.w * faceMask);

    float alpha = 0.0;
    float extra = 1.0;
    float skin = 0.0;
    if (u.surface0.w > 2.5)
    {
        alpha = metallic;
        extra = roughness;
        skin = 1.0;
    }
    else if (u.surface0.w > 1.5)
    {
        alpha = metallic;
        extra = 1.0 - roughness;
    }
    else if (u.surface0.w > 0.5)
    {
        alpha = metallic;
        extra = roughness;
    }
    if (u.surface1.w > 0.5)
    {
        alpha = surfaceKey(surfaceCode);
    }
    outAlbedo = vec4(albedoSample.rgb * vColor, alpha);
    outNormal = packNormal(n, extra).xyz;
    outDepth = vec2(gl_FragCoord.z, skin);
}
