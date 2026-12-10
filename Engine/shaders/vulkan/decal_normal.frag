#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "tangent_normal.glsl"

layout(set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
} uFrame;

layout(set = 1, binding = 5) uniform sampler2D uDepth;
layout(set = 1, binding = 6) uniform sampler2D uSceneNormal;
layout(set = 2, binding = 0) uniform sampler2D uAlbedo;
layout(set = 2, binding = 1) uniform sampler2D uNormal;

layout(push_constant) uniform DecalPush
{
    mat4 clipFromUnit;
    vec4 invX;
    vec4 invY;
    vec4 invZ;
    vec4 colorOpacity;
} u;

layout(location = 0) out vec4 outNormal;

void main()
{
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uDepth, 0));
    float depth = texture(uDepth, uv).r;
    if (depth <= 0.0001)
    {
        discard;
    }

    vec3 world = mhWorldFromDepthVk(uv, depth, uFrame.invViewProj);
    vec3 local = vec3(
        dot(u.invX.xyz, world) + u.invX.w,
        dot(u.invY.xyz, world) + u.invY.w,
        dot(u.invZ.xyz, world) + u.invZ.w);
    if (any(greaterThan(abs(local), vec3(0.5))))
    {
        discard;
    }

    vec3 axisX = u.invX.xyz;
    vec3 axisY = u.invY.xyz;
    vec3 axisZ = u.invZ.xyz;
    float lenX = length(axisX);
    float lenY = length(axisY);
    float lenZ = length(axisZ);
    if (lenX > 0.0)
    {
        axisX /= lenX;
    }
    if (lenY > 0.0)
    {
        axisY /= lenY;
    }
    if (lenZ > 0.0)
    {
        axisZ /= lenZ;
    }

    vec4 sceneNormal = texture(uSceneNormal, uv);
    vec3 surfaceN = unpackNormal(sceneNormal);
    float fade = smoothstep(0.15, 0.45, dot(surfaceN, axisZ));
    if (fade <= 0.0)
    {
        discard;
    }

    vec2 decalUv = local.xy + vec2(0.5);
    vec4 decal = texture(uAlbedo, decalUv);
    float alpha = decal.a * u.colorOpacity.a * fade;
    if (alpha <= 0.0)
    {
        discard;
    }

    vec3 tangentNormal = mhDecodeTangentNormal(texture(uNormal, decalUv).xyz);
    vec3 decalN = normalize(axisX * tangentNormal.x + axisY * tangentNormal.y + axisZ * tangentNormal.z);
    vec3 blended = normalize(mix(surfaceN, decalN, alpha));
    outNormal = packNormal(blended, unpackNormalExtra(sceneNormal));
}
