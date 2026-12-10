#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"

// Same split as gbuffer_debug.frag. The three samples stay outside the
// branch: WebGPU rejects textureSample on a path chosen by the fragment.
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
    vec2 uvAlbedo = vec2(vUv.x * 3.0, 1.0 - vUv.y);
    vec2 uvNormal = vec2((vUv.x - 1.0 / 3.0) * 3.0, 1.0 - vUv.y);
    vec2 uvDepth = vec2((vUv.x - 2.0 / 3.0) * 3.0, 1.0 - vUv.y);
    vec3 albedo = texture(uAlbedo, uvAlbedo).rgb;
    vec3 normal = unpackNormal(texture(uNormal, uvNormal)) * 0.5 + 0.5;
    float linear = clamp(linearizeDepth(texture(uDepth, uvDepth).r) / 20.0, 0.0, 1.0);

    if (vUv.x < 1.0 / 3.0)
    {
        fragColor = vec4(albedo, 1.0);
    }
    else if (vUv.x < 2.0 / 3.0)
    {
        fragColor = vec4(normal, 1.0);
    }
    else
    {
        fragColor = vec4(vec3(linear), 1.0);
    }
}
