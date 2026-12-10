#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

layout(std140, set = 0, binding = 0) uniform DecalBlock
{
    mat4 clipFromUnit;
    vec4 invX;
    vec4 invY;
    vec4 invZ;
    vec4 colorOpacity;
} u;

layout(std140, set = 0, binding = 1) uniform DecalFrame
{
    mat4 invViewProj;
} uFrame;

layout(set = 0, binding = 2) uniform sampler2D uSceneNormal;
layout(set = 0, binding = 3) uniform sampler2D uDepth;
layout(set = 0, binding = 4) uniform sampler2D uAlbedo;

layout(location = 0) out vec4 outAlbedo;

void main()
{
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uDepth, 0));
    float depth = texture(uDepth, uv).r;
    vec4 sceneNormal = texture(uSceneNormal, uv);
    vec3 world = mhWorldFromDepthVk(uv, depth, uFrame.invViewProj);
    vec3 local = vec3(
        dot(u.invX.xyz, world) + u.invX.w,
        dot(u.invY.xyz, world) + u.invY.w,
        dot(u.invZ.xyz, world) + u.invZ.w);
    vec2 decalUv = local.xy + vec2(0.5);
    vec4 decal = texture(uAlbedo, decalUv);

    if (depth <= 0.0001)
    {
        discard;
    }
    if (any(greaterThan(abs(local), vec3(0.5))))
    {
        discard;
    }

    vec3 axisZ = u.invZ.xyz;
    float axisLen = length(axisZ);
    if (axisLen > 0.0)
    {
        axisZ /= axisLen;
    }
    vec3 surfaceN = unpackNormal(sceneNormal);
    float fade = smoothstep(0.15, 0.45, dot(surfaceN, axisZ));
    if (fade <= 0.0)
    {
        discard;
    }

    float alpha = decal.a * u.colorOpacity.a * fade;
    if (alpha <= 0.0)
    {
        discard;
    }
    outAlbedo = vec4(decal.rgb * u.colorOpacity.rgb, alpha);
}
