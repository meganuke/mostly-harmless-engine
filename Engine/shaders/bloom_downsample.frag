#version 330 core

in vec2 vUv;
uniform sampler2D uSource;
uniform vec3 uTexelSize;

out vec4 fragColor;

void main()
{
    vec2 texel = uTexelSize.xy;
    vec2 uv = vUv;

    // COD Jimenez 13-tap downsample.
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
