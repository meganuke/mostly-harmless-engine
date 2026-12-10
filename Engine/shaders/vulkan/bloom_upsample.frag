#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uSource;
layout(push_constant) uniform BloomPC
{
    vec4 params0;
    vec4 params1;
} pc;

vec2 sampleUv(vec2 uv)
{
    return (pc.params1.w > 0.5) ? vec2(uv.x, 1.0 - uv.y) : uv;
}

void main()
{
    vec2 texel = pc.params0.xy;
    vec2 uv = vUv;

    vec3 a = texture(uSource, sampleUv(uv + texel * vec2(-1.0, -1.0))).rgb;
    vec3 b = texture(uSource, sampleUv(uv + texel * vec2( 0.0, -1.0))).rgb;
    vec3 c = texture(uSource, sampleUv(uv + texel * vec2( 1.0, -1.0))).rgb;
    vec3 d = texture(uSource, sampleUv(uv + texel * vec2(-1.0,  0.0))).rgb;
    vec3 e = texture(uSource, sampleUv(uv)).rgb;
    vec3 f = texture(uSource, sampleUv(uv + texel * vec2( 1.0,  0.0))).rgb;
    vec3 g = texture(uSource, sampleUv(uv + texel * vec2(-1.0,  1.0))).rgb;
    vec3 h = texture(uSource, sampleUv(uv + texel * vec2( 0.0,  1.0))).rgb;
    vec3 i = texture(uSource, sampleUv(uv + texel * vec2( 1.0,  1.0))).rgb;

    vec3 result = e * 4.0;
    result += (b + d + f + h) * 2.0;
    result += (a + c + g + i);
    result *= 1.0 / 16.0;
    fragColor = vec4(max(result, vec3(0.0)), 1.0);
}
