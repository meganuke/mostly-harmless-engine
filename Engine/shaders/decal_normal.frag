#version 330 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "tangent_normal.glsl"

uniform sampler2D uDepth;
uniform sampler2D uSceneNormal;
uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform mat4 uInvViewProj;
uniform vec4 uInvX;
uniform vec4 uInvY;
uniform vec4 uInvZ;
uniform vec4 uColorOpacity;

layout(location = 0) out vec4 outNormal;

void main()
{
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uDepth, 0));
    float depth = texture(uDepth, uv).r;
    if (depth <= 0.0001)
    {
        discard;
    }

    vec3 world = mhWorldFromDepthGl(uv, depth, uInvViewProj);
    vec3 local = vec3(
        dot(uInvX.xyz, world) + uInvX.w,
        dot(uInvY.xyz, world) + uInvY.w,
        dot(uInvZ.xyz, world) + uInvZ.w);
    if (any(greaterThan(abs(local), vec3(0.5))))
    {
        discard;
    }

    vec3 axisX = uInvX.xyz;
    vec3 axisY = uInvY.xyz;
    vec3 axisZ = uInvZ.xyz;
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
    float alpha = decal.a * uColorOpacity.a * fade;
    if (alpha <= 0.0)
    {
        discard;
    }

    vec3 tangentNormal = mhDecodeTangentNormal(texture(uNormal, decalUv).xyz);
    vec3 decalN = normalize(axisX * tangentNormal.x + axisY * tangentNormal.y + axisZ * tangentNormal.z);
    vec3 blended = normalize(mix(surfaceN, decalN, alpha));
    outNormal = packNormal(blended, unpackNormalExtra(sceneNormal));
}
