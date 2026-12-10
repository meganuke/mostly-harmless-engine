#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// Same Y flip as the prefilter. The 3x3 tent is symmetric.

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
    vec3 b = texture(uSource, uv + texel * vec2( 0.0, -1.0)).rgb;
    vec3 c = texture(uSource, uv + texel * vec2( 1.0, -1.0)).rgb;
    vec3 d = texture(uSource, uv + texel * vec2(-1.0,  0.0)).rgb;
    vec3 e = texture(uSource, uv).rgb;
    vec3 f = texture(uSource, uv + texel * vec2( 1.0,  0.0)).rgb;
    vec3 g = texture(uSource, uv + texel * vec2(-1.0,  1.0)).rgb;
    vec3 h = texture(uSource, uv + texel * vec2( 0.0,  1.0)).rgb;
    vec3 i = texture(uSource, uv + texel * vec2( 1.0,  1.0)).rgb;

    vec3 result = e * 4.0;
    result += (b + d + f + h) * 2.0;
    result += (a + c + g + i);
    result *= 1.0 / 16.0;
    fragColor = vec4(max(result, vec3(0.0)), 1.0);
}
