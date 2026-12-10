#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
} uFrame;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 8) uniform sampler2D uBentNormal;
layout(set = 2, binding = 0) uniform sampler2D uLit;
layout(set = 3, binding = 0) uniform sampler2D uHistory;

layout(push_constant) uniform IndirectTracePush
{
    vec4 params;
} uTrace;

#include "normal_pack.glsl"
#include "indirect_gi.glsl"

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        fragColor = vec4(0.0);
        return;
    }
    vec3 gathered = indirectGather(
        uv,
        uFrame.invViewProj,
        uTrace.params.x,
        uTrace.params.y,
        uTrace.params.z,
        1);
    fragColor = vec4(gathered, depth);
}
