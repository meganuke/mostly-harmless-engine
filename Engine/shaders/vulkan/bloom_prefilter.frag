#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uSource;
layout(push_constant) uniform BloomPC
{
    vec4 params0; // texel.xy, threshold, knee
    vec4 params1; // clamp, strength, unused, flipY
} pc;

float luma(vec3 c)
{
    return max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
}

vec2 sampleUv(vec2 uv)
{
    return (pc.params1.w > 0.5) ? vec2(uv.x, 1.0 - uv.y) : uv;
}

vec3 softThreshold(vec3 color)
{
    float thr = pc.params0.z;
    float knee = pc.params0.w;
    float clampV = pc.params1.x;
    color = min(color, vec3(clampV));
    color = max(color, vec3(0.0));
    float brightness = max(color.r, max(color.g, color.b));
    float soft = brightness - thr + knee;
    soft = clamp(soft, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-4);
    float contrib = max(soft, brightness - thr) / max(brightness, 1e-4);
    return color * contrib;
}

vec3 karis(vec3 a, vec3 b, vec3 c, vec3 d)
{
    float wa = 1.0 / luma(a);
    float wb = 1.0 / luma(b);
    float wc = 1.0 / luma(c);
    float wd = 1.0 / luma(d);
    return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
}

void main()
{
    vec2 texel = pc.params0.xy;
    vec2 uv = vUv;

    vec3 a = softThreshold(texture(uSource, sampleUv(uv + texel * vec2(-1.0, -1.0))).rgb);
    vec3 b = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 1.0, -1.0))).rgb);
    vec3 c = softThreshold(texture(uSource, sampleUv(uv + texel * vec2(-1.0,  1.0))).rgb);
    vec3 d = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 1.0,  1.0))).rgb);
    vec3 e = softThreshold(texture(uSource, sampleUv(uv + texel * vec2(-2.0,  0.0))).rgb);
    vec3 f = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 2.0,  0.0))).rgb);
    vec3 g = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 0.0, -2.0))).rgb);
    vec3 h = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 0.0,  2.0))).rgb);
    vec3 i = softThreshold(texture(uSource, sampleUv(uv)).rgb);
    vec3 j = softThreshold(texture(uSource, sampleUv(uv + texel * vec2(-2.0, -2.0))).rgb);
    vec3 k = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 2.0, -2.0))).rgb);
    vec3 l = softThreshold(texture(uSource, sampleUv(uv + texel * vec2(-2.0,  2.0))).rgb);
    vec3 m = softThreshold(texture(uSource, sampleUv(uv + texel * vec2( 2.0,  2.0))).rgb);

    // Match downsample energy (sum 1.0); Karis only on the inner ±1 box.
    vec3 groupA = karis(a, b, c, d);
    vec3 result = groupA * 0.5;
    result += (e + f + g + h) * 0.0625;
    result += (j + k + l + m) * 0.03125;
    result += i * 0.125;
    fragColor = vec4(max(result, vec3(0.0)), 1.0);
}
