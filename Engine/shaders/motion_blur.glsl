// Object streaks in the composited HDR image. Blue above -0.5 is the previous
// uv of the last presented frame. A quarter of that screen delta is the shutter.
// A clear texel, or a shutter of half a pixel or less, copies the pixel.

// Where the picture is read for a place uv of the velocity image. WebGPU stores the two with
// their rows the other way round from each other (motion_blur_view.frag).
#ifndef MH_BLUR_HDR_UV
#define MH_BLUR_HDR_UV(uv) (uv)
#endif

const int kBlurSamples = 8;
const float kBlurMaxPx = 32.0;
const float kShutter = 0.25;

vec3 motionBlur(sampler2D hdrTex, sampler2D velocityTex, vec2 uv)
{
    vec3 current = textureLod(hdrTex, MH_BLUR_HDR_UV(uv), 0.0).rgb;
    vec4 velocity = textureLod(velocityTex, uv, 0.0);
    if (velocity.b <= -0.5)
    {
        return current;
    }
    vec2 delta = (uv - velocity.ba) * kShutter;
    if (delta.x != delta.x || delta.y != delta.y)
    {
        return current;
    }
    vec2 texel = 1.0 / vec2(textureSize(hdrTex, 0));
    vec2 deltaPx = delta / texel;
    float len2 = dot(deltaPx, deltaPx);
    if (len2 <= 0.25)
    {
        return current;
    }
    float len = sqrt(len2);
    if (len > kBlurMaxPx)
    {
        delta *= kBlurMaxPx / len;
    }
    vec3 acc = current;
    for (int i = 1; i < kBlurSamples; ++i)
    {
        float t = float(i) / float(kBlurSamples - 1);
        acc += textureLod(hdrTex, MH_BLUR_HDR_UV(uv - delta * t), 0.0).rgb;
    }
    return acc / float(kBlurSamples);
}
