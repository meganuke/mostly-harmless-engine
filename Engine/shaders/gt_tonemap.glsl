// Uchimura 2017 GT curve. Linear middle, a toe in the blacks, a soft shoulder.
// Max brightness 1, contrast 1, linear start 0.22, linear length 0.4,
// black tightness 1.33, pedestal 0.

float gtTonemapChannel(float x)
{
    const float kPeak = 1.0;
    const float kContrast = 1.0;
    const float kLinearStart = 0.22;
    const float kLinearLength = 0.4;
    const float kToe = 1.33;
    const float kPedestal = 0.0;

    x = max(x, 0.0);
    float l0 = ((kPeak - kLinearStart) * kLinearLength) / kContrast;
    float shoulderStart = kLinearStart + l0;
    float linearEnd = kLinearStart + kContrast * l0;
    float shoulderScale = (kContrast * kPeak) / (kPeak - linearEnd);
    float shoulderCurve = -shoulderScale / kPeak;

    float toeWeight = 1.0 - smoothstep(0.0, kLinearStart, x);
    float shoulderWeight = step(kLinearStart + l0, x);
    float linearWeight = 1.0 - toeWeight - shoulderWeight;

    float toe = kPedestal;
    if (x > 0.0)
    {
        toe = kLinearStart * pow(x / kLinearStart, kToe) + kPedestal;
    }
    float linear = kLinearStart + kContrast * (x - kLinearStart);
    float shoulder = kPeak - (kPeak - linearEnd) * exp(shoulderCurve * (x - shoulderStart));
    return toe * toeWeight + linear * linearWeight + shoulder * shoulderWeight;
}

vec3 gtTonemap(vec3 color)
{
    return vec3(gtTonemapChannel(color.r), gtTonemapChannel(color.g), gtTonemapChannel(color.b));
}

float gtTonemapInverseChannel(float y)
{
    y = clamp(y, 0.0, 0.98);
    float lo = 0.0;
    float hi = 16.0;
    for (int i = 0; i < 16; ++i)
    {
        float mid = 0.5 * (lo + hi);
        if (gtTonemapChannel(mid) < y)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }
    return 0.5 * (lo + hi);
}

vec3 gtTonemapInverse(vec3 color)
{
    return vec3(
        gtTonemapInverseChannel(color.r),
        gtTonemapInverseChannel(color.g),
        gtTonemapInverseChannel(color.b));
}
