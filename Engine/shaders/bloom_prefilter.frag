#version 330 core

in vec2 vUv;
uniform sampler2D uSource;
uniform vec3 uTexelSize; // xy = 1/srcSize
uniform float uThreshold;
uniform float uKnee;
uniform float uClamp;

out vec4 fragColor;

float luma(vec3 c)
{
    return max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
}

vec3 softThreshold(vec3 color)
{
    color = min(color, vec3(uClamp));
    color = max(color, vec3(0.0));
    float brightness = max(color.r, max(color.g, color.b));
    float soft = brightness - uThreshold + uKnee;
    soft = clamp(soft, 0.0, 2.0 * uKnee);
    soft = (soft * soft) / (4.0 * uKnee + 1e-4);
    float contrib = max(soft, brightness - uThreshold) / max(brightness, 1e-4);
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
    // Half-res prefilter: COD 13-tap-ish box on full HDR with soft threshold + Karis.
    vec2 texel = uTexelSize.xy;
    vec2 uv = vUv;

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
