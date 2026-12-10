#version 330 core

in vec2 vUv;
uniform sampler2D uSource;
uniform vec3 uTexelSize;

out vec4 fragColor;

void main()
{
    // 3x3 tent filter upsample.
    vec2 texel = uTexelSize.xy;
    vec2 uv = vUv;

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
