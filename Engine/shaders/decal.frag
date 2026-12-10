#version 330 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

uniform sampler2D uDepth;
uniform sampler2D uSceneNormal;
uniform sampler2D uAlbedo;
uniform mat4 uInvViewProj;
uniform vec4 uInvX;
uniform vec4 uInvY;
uniform vec4 uInvZ;
uniform vec4 uColorOpacity;

layout(location = 0) out vec4 outAlbedo;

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

    vec3 axisZ = uInvZ.xyz;
    float axisLen = length(axisZ);
    if (axisLen > 0.0)
    {
        axisZ /= axisLen;
    }
    vec3 surfaceN = unpackNormal(texture(uSceneNormal, uv));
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
    outAlbedo = vec4(decal.rgb * uColorOpacity.rgb, alpha);
}
