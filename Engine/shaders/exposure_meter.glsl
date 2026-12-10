// Disney diffuse luminance is in HDR alpha. Sky and metals are not samples.
// The scale stays at 1. Adapting it changes the whole frame as the camera turns.

vec2 diffuseExposure(sampler2D hdrTex, sampler2D depthTex, vec4 previous)
{
    float sum = 0.0;
    float weight = 0.0;
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            vec2 uv = (vec2(float(x), float(y)) + 0.5) / 8.0;
            if (textureLod(depthTex, uv, 0.0).r <= 0.0001)
            {
                continue;
            }
            float lum = textureLod(hdrTex, uv, 0.0).a;
            if (lum <= 0.0001)
            {
                continue;
            }
            sum += lum;
            weight += 1.0;
        }
    }

    float baseline = previous.g;
    if (weight > 0.0)
    {
        float avg = sum / weight;
        baseline = baseline <= 0.0 ? avg : mix(baseline, avg, 0.02);
    }
    return vec2(1.0, baseline);
}

// The history image is 3x1. Alpha tags the texel so X order cannot swap them:
// 0.25 exposure, 0.5 white-balance gains, 0.75 color baseline.
// Alpha 1 is the clear and the non-Disney reset, and it matches nothing.
vec4 taggedHistory(sampler2D history, float tag)
{
    vec4 found = vec4(0.0);
    for (int i = 0; i < 3; ++i)
    {
        vec4 texel = textureLod(history, vec2((float(i) + 0.5) / 3.0, 0.5), 0.0);
        float band = 0.0;
        if (texel.a < 0.375)
        {
            band = 0.25;
        }
        else if (texel.a < 0.625)
        {
            band = 0.5;
        }
        else if (texel.a < 0.875)
        {
            band = 0.75;
        }
        if (band == tag)
        {
            found = texel;
        }
    }
    return found;
}

// Same taps as exposure. Specular spikes stay out of the color average.
// Gains stay at 1. Chasing the diffuse color tints the whole frame while the camera moves.
struct DiffuseBalance
{
    vec3 gains;
    vec3 colorBaseline;
};

DiffuseBalance diffuseBalance(sampler2D hdrTex, sampler2D depthTex, vec3 previousGains, vec3 previousBaseline)
{
    const float kBaselineAdapt = 0.02;

    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            vec2 uv = (vec2(float(x), float(y)) + 0.5) / 8.0;
            if (textureLod(depthTex, uv, 0.0).r <= 0.0001)
            {
                continue;
            }
            vec4 hdrSample = textureLod(hdrTex, uv, 0.0);
            if (hdrSample.a <= 0.0001)
            {
                continue;
            }
            float rgbLum = dot(hdrSample.rgb, vec3(0.2126, 0.7152, 0.0722));
            if (rgbLum > hdrSample.a * 2.0 + 0.02)
            {
                continue;
            }
            sum += hdrSample.rgb;
            weight += 1.0;
        }
    }

    // previousGains is intentionally unused. The frame must not pick up the view's color.
    vec3 gains = vec3(1.0) + vec3(0.0) * previousGains;
    vec3 baseline = previousBaseline;
    if (weight > 0.0)
    {
        vec3 avg = sum / weight;
        vec3 safeAvg = max(avg, vec3(0.0001));
        if (!(baseline.r > 0.0 && baseline.g > 0.0 && baseline.b > 0.0))
        {
            baseline = safeAvg;
        }
        else
        {
            baseline = mix(baseline, safeAvg, kBaselineAdapt);
        }
    }

    return DiffuseBalance(gains, baseline);
}

vec3 exposedHdr(vec3 hdr, sampler2D history)
{
    float exposure = taggedHistory(history, 0.25).r;
    if (!(exposure > 0.0))
    {
        exposure = 1.0;
    }
    vec3 gains = taggedHistory(history, 0.5).rgb;
    if (!(gains.r > 0.0 && gains.g > 0.0 && gains.b > 0.0))
    {
        gains = vec3(1.0);
    }
    return hdr * exposure * gains;
}
