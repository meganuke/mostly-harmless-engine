#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// Same Y flip as the prefilter. The kernel is symmetric.

layout(std140, set = 0, binding = 0) uniform BloomBlock
{
    vec4 params0;
    vec4 params1;
} uBloom;

layout(set = 0, binding = 1) uniform sampler2D uSource;

void main()
{
    vec2 texel = uBloom.params0.xy;
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);

    vec3 a = texture(uSource, uv + texel * vec2(-1.0, -1.0)).rgb;
    vec3 b = texture(uSource, uv + texel * vec2( 1.0, -1.0)).rgb;
    vec3 c = texture(uSource, uv + texel * vec2(-1.0,  1.0)).rgb;
    vec3 d = texture(uSource, uv + texel * vec2( 1.0,  1.0)).rgb;
    vec3 e = texture(uSource, uv + texel * vec2(-2.0,  0.0)).rgb;
    vec3 f = texture(uSource, uv + texel * vec2( 2.0,  0.0)).rgb;
    vec3 g = texture(uSource, uv + texel * vec2( 0.0, -2.0)).rgb;
    vec3 h = texture(uSource, uv + texel * vec2( 0.0,  2.0)).rgb;
    vec3 i = texture(uSource, uv).rgb;
    vec3 j = texture(uSource, uv + texel * vec2(-2.0, -2.0)).rgb;
    vec3 k = texture(uSource, uv + texel * vec2( 2.0, -2.0)).rgb;
    vec3 l = texture(uSource, uv + texel * vec2(-2.0,  2.0)).rgb;
    vec3 m = texture(uSource, uv + texel * vec2( 2.0,  2.0)).rgb;

    // COD/Jimenez 13-tap (energy-preserving): center 0.125, inner ±1 0.125,
    // edge ±2 0.0625, corner ±2±2 0.03125 (sum 1.0).
    vec3 result = e * 0.0625 + f * 0.0625 + g * 0.0625 + h * 0.0625;
    result += (a + b + c + d) * 0.125;
    result += (j + k + l + m) * 0.03125;
    result += i * 0.125;
    fragColor = vec4(max(result, vec3(0.0)), 1.0);
}
