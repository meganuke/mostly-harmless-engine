#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uAlbedo;
layout(set = 0, binding = 1) uniform sampler2D uNormal;
layout(set = 0, binding = 2) uniform sampler2D uDepth;

float linearizeDepth(float depth)
{
    const float n = 0.1;
    const float f = 100.0;
    return (n * f) / (n + depth * (f - n));
}

void main()
{
    if (vUv.x < 1.0 / 3.0)
    {
        vec2 uv = vec2(vUv.x * 3.0, 1.0 - vUv.y);
        fragColor = vec4(texture(uAlbedo, uv).rgb, 1.0);
    }
    else if (vUv.x < 2.0 / 3.0)
    {
        vec2 uv = vec2((vUv.x - 1.0 / 3.0) * 3.0, 1.0 - vUv.y);
        vec3 n = unpackNormal(texture(uNormal, uv));
        fragColor = vec4(n * 0.5 + 0.5, 1.0);
    }
    else
    {
        vec2 uv = vec2((vUv.x - 2.0 / 3.0) * 3.0, 1.0 - vUv.y);
        float depth = texture(uDepth, uv).r;
        float linear = linearizeDepth(depth) / 20.0;
        fragColor = vec4(vec3(clamp(linear, 0.0, 1.0)), 1.0);
    }
}
