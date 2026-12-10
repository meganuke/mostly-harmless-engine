#version 330 core
#include "normal_pack.glsl"

in vec2 vUv;
uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform sampler2D uDepth;

out vec4 fragColor;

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
        vec2 uv = vec2(vUv.x * 3.0, vUv.y);
        fragColor = vec4(texture(uAlbedo, uv).rgb, 1.0);
    }
    else if (vUv.x < 2.0 / 3.0)
    {
        vec2 uv = vec2((vUv.x - 1.0 / 3.0) * 3.0, vUv.y);
        vec3 n = unpackNormal(texture(uNormal, uv));
        fragColor = vec4(n * 0.5 + 0.5, 1.0);
    }
    else
    {
        vec2 uv = vec2((vUv.x - 2.0 / 3.0) * 3.0, vUv.y);
        float depth = texture(uDepth, uv).r;
        float linear = linearizeDepth(depth) / 20.0;
        fragColor = vec4(vec3(clamp(linear, 0.0, 1.0)), 1.0);
    }
}
