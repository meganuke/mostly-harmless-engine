#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

const int MAX_LIGHTS = 512;
const int MAX_SHADOW_LIGHTS = 16;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragOcc;
layout(location = 1) out vec4 fragBent;

layout(set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
    vec4 lightPosType[MAX_LIGHTS];
    vec4 lightColorIntensity[MAX_LIGHTS];
    vec4 lightDirRange[MAX_LIGHTS];
    vec4 lightSpot[MAX_LIGHTS];
    vec4 lightShadow[MAX_LIGHTS];
    mat4 shadowMatrix[MAX_SHADOW_LIGHTS * 6];
} uFrame;

layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;

layout(push_constant) uniform ScreenOccPush
{
    ivec4 params;
} uScreenOcc;

#include "screen_occlusion.glsl"

void main()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    float occlusion = 1.0;
    vec3 bent = vec3(0.0);
    if (!mhSkyDepth(depth))
    {
        mhScreenOcclusion(gUv, depth, uFrame.invViewProj, uScreenOcc.params.x, uScreenOcc.params.y, 1, occlusion, bent);
    }
    fragOcc = vec4(occlusion, 0.0, 0.0, 1.0);
    fragBent = vec4(bent, 0.0);
}
