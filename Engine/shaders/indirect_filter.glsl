// The indirect light of a pixel from the half-size pass (indirect_gi.glsl): the mean of the
// 4x4 block of the pass around it, which holds every ray direction once.
// - A texel counts only when its depth, kept in the alpha of the pass, is near the pixel's,
//   so light does not leak across an edge.
// - A texel is held to three times the brightness of the block's mean, so one ray that
//   lands on a highlight does not leave a bright square.
// uIrradiance is declared before the include.
vec3 indirectFiltered(vec2 uv, float depth)
{
    vec2 size = vec2(textureSize(uIrradiance, 0));
    vec2 base = floor(uv * size - 0.5) - 1.0;
    vec3 texels[16];
    float weights[16];
    vec3 sum = vec3(0.0);
    float total = 0.0;
    for (int y = 0; y < 4; ++y)
    {
        for (int x = 0; x < 4; ++x)
        {
            vec2 at = (base + vec2(float(x), float(y)) + 0.5) / size;
            vec4 texel = textureLod(uIrradiance, at, 0.0);
            // Depth is the reversed clip depth, near over distance: a ratio is a ratio of distances.
            float ratio = min(texel.a, depth) / max(max(texel.a, depth), 0.000001);
            float weight = smoothstep(0.9, 0.97, ratio);
            texels[x + y * 4] = texel.rgb;
            weights[x + y * 4] = weight;
            sum += texel.rgb * weight;
            total += weight;
        }
    }
    if (total < 0.001)
    {
        return textureLod(uIrradiance, uv, 0.0).rgb;
    }
    const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);
    float limit = 3.0 * dot(sum / total, kLuma) + 0.0001;
    sum = vec3(0.0);
    for (int i = 0; i < 16; ++i)
    {
        float luma = dot(texels[i], kLuma);
        sum += texels[i] * (weights[i] * min(1.0, limit / max(luma, 0.0001)));
    }
    return sum / total;
}
