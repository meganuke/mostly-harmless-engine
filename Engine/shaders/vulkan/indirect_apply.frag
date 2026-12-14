#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uAlbedo;
layout(set = 0, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 0) uniform sampler2D uIrradiance;

layout(push_constant) uniform IndirectApplyPush
{
    vec4 params;
} uApply;

#include "indirect_filter.glsl"

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        fragColor = vec4(0.0);
        return;
    }
    vec4 albedo = textureLod(uAlbedo, uv, 0.0);
    vec3 irradiance = indirectFiltered(uv, depth);
    float weight = 1.0;
    if (uApply.params.x > 0.5)
    {
        weight = 1.0 - clamp(albedo.a, 0.0, 1.0);
    }
    fragColor = vec4(albedo.rgb * weight * irradiance, 0.0);
}
