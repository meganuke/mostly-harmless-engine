#version 330 core

in vec2 vUv;

uniform sampler2D uAlbedo;
uniform sampler2D uDepth;
uniform sampler2D uIrradiance;
// 1 multiplies by (1 - albedo.a). 0 keeps the weight at 1.
uniform float uMetallicInAlpha;

out vec4 fragColor;

#include "indirect_filter.glsl"

void main()
{
    float depth = textureLod(uDepth, vUv, 0.0).r;
    if (depth <= 0.0001)
    {
        fragColor = vec4(0.0);
        return;
    }
    vec4 albedo = textureLod(uAlbedo, vUv, 0.0);
    vec3 irradiance = indirectFiltered(vUv, depth);
    float weight = 1.0;
    if (uMetallicInAlpha > 0.5)
    {
        weight = 1.0 - clamp(albedo.a, 0.0, 1.0);
    }
    fragColor = vec4(albedo.rgb * weight * irradiance, 0.0);
}
