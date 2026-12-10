#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// vUv.y = 0 is the top of this attachment. The scene top sits at uv.y = 1 in a
// texture written by the same triangle, so every sample flips Y. The kernel is
// symmetric, so the flip does not change its weights.

layout(std140, set = 0, binding = 0) uniform BloomBlock
{
    vec4 params0; // texel.xy, threshold, knee
    vec4 params1; // clamp, strength, unused, unused
} uBloom;

layout(set = 0, binding = 1) uniform sampler2D uSource;

float luma(vec3 c)
{
    return max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
}

vec3 softThreshold(vec3 color)
{
    float thr = uBloom.params0.z;
    float knee = uBloom.params0.w;
    float clampV = uBloom.params1.x;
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
    vec2 texel = uBloom.params0.xy;
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);

    vec3 a = softThreshold(texture(uSource, uv + texel * vec2(-1.0, -1.0)).rgb);
    vec3 b = softThreshold(texture(uSource, uv + texel * vec2( 1.0, -1.0)).rgb);
    vec3 c = softThreshold(texture(uSource, uv + texel * vec2(-1.0,  1.0)).rgb);
    vec3 d = softThreshold(texture(uSource, uv + texel * vec2( 1.0,  1.0)).rgb);
    vec3 e = softThreshold(texture(uSource, uv + texel * vec2(-2.0,  0.0)).rgb);
    vec3 f = softThreshold(texture(uSource, uv + texel * vec2( 2.0,  0.0)).rgb);
    vec3 g = softThreshold(texture(uSource, uv + texel * vec2( 0.0, -2.0)).rgb);
    vec3 h = softThreshold(texture(uSource, uv + texel * vec2( 0.0,  2.0)).rgb);
    vec3 i = softThreshold(texture(uSource, uv).rgb);
    vec3 j = softThreshold(texture(uSource, uv + texel * vec2(-2.0, -2.0)).rgb);
    vec3 k = softThreshold(texture(uSource, uv + texel * vec2( 2.0, -2.0)).rgb);
    vec3 l = softThreshold(texture(uSource, uv + texel * vec2(-2.0,  2.0)).rgb);
    vec3 m = softThreshold(texture(uSource, uv + texel * vec2( 2.0,  2.0)).rgb);

    // Match downsample energy (sum 1.0); Karis only on the inner ±1 box.
    vec3 groupA = karis(a, b, c, d);
    vec3 result = groupA * 0.5;
    result += (e + f + g + h) * 0.0625;
    result += (j + k + l + m) * 0.03125;
    result += i * 0.125;
    fragColor = vec4(max(result, vec3(0.0)), 1.0);
}
