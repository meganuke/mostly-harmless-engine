// Third indirect layer. Four fixed taps, twelve pixels out. A tap counts only
// when its depth is close. The sample is the lit color copied before this pass,
// so the write to HDR does not read the image it is drawing. No noise.

const float kScreenBounce = 0.15;
const float kScreenDepthGate = 0.02;

vec3 screenSpaceBounce(vec2 uv)
{
    float depth = textureLod(uDepth, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        return vec3(0.0);
    }

    vec4 albedoTex = textureLod(uAlbedo, uv, 0.0);
    vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
    vec2 offsets[4] = vec2[](
        vec2(12.0, 0.0), vec2(-12.0, 0.0), vec2(0.0, 12.0), vec2(0.0, -12.0));
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        vec2 sampleUv = clamp(uv + offsets[i] * texel, vec2(0.001), vec2(0.999));
        float sampleDepth = textureLod(uDepth, sampleUv, 0.0).r;
        if (sampleDepth <= 0.0001)
        {
            continue;
        }
        float gap = abs(sampleDepth - depth);
        if (gap > kScreenDepthGate)
        {
            continue;
        }
        float w = 1.0 - gap / kScreenDepthGate;
        sum += textureLod(uLit, sampleUv, 0.0).rgb * w;
        weight += w;
    }
    if (weight <= 0.0)
    {
        return vec3(0.0);
    }
    return albedoTex.rgb * (1.0 - clamp(albedoTex.a, 0.0, 1.0)) * (sum / weight) * kScreenBounce;
}
