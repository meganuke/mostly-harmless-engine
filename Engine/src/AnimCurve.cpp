#include "MostlyHarmless/AnimCurve.h"

namespace mh
{

namespace
{

const char* const kInterpNames[] = {
    "linear",
    "step",
    "smooth",
    "easeInQuad",
    "easeOutQuad",
    "easeInOutQuad",
    "easeInCubic",
    "easeOutCubic",
    "easeInOutCubic",
    "easeInQuart",
    "easeOutQuart",
    "easeInOutQuart",
    "easeInQuint",
    "easeOutQuint",
    "easeInOutQuint",
    "easeInBack",
    "easeOutBack",
    "easeInOutBack",
    "easeInBounce",
    "easeOutBounce",
    "easeInOutBounce",
};

const char* const kModeNames[] = {"constant", "curve", "randomConstants", "randomCurves"};

bool sameName(const std::string& a, const char* b)
{
    std::size_t i = 0;
    for (; i < a.size() && b[i] != '\0'; ++i)
    {
        const char x = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char y = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (x != y)
        {
            return false;
        }
    }
    return i == a.size() && b[i] == '\0';
}

float powIn(float u, int power)
{
    float out = u;
    for (int i = 1; i < power; ++i)
    {
        out *= u;
    }
    return out;
}

float powOut(float u, int power)
{
    return 1.f - powIn(1.f - u, power);
}

float powInOut(float u, int power)
{
    return u < 0.5f ? 0.5f * powIn(u * 2.f, power) : 1.f - 0.5f * powIn((1.f - u) * 2.f, power);
}

float bounceOut(float u)
{
    const float n = 7.5625f;
    const float d = 2.75f;
    if (u < 1.f / d)
    {
        return n * u * u;
    }
    if (u < 2.f / d)
    {
        u -= 1.5f / d;
        return n * u * u + 0.75f;
    }
    if (u < 2.5f / d)
    {
        u -= 2.25f / d;
        return n * u * u + 0.9375f;
    }
    u -= 2.625f / d;
    return n * u * u + 0.984375f;
}

} // namespace

const char* curveInterpName(CurveInterp interp)
{
    const std::size_t index = static_cast<std::size_t>(interp);
    return index < static_cast<std::size_t>(CurveInterp::Count) ? kInterpNames[index] : kInterpNames[0];
}

bool curveInterpFromName(const std::string& name, CurveInterp& interp)
{
    for (std::size_t i = 0; i < static_cast<std::size_t>(CurveInterp::Count); ++i)
    {
        if (sameName(name, kInterpNames[i]))
        {
            interp = static_cast<CurveInterp>(i);
            return true;
        }
    }
    return false;
}

const char* curveModeName(CurveMode mode)
{
    const std::size_t index = static_cast<std::size_t>(mode);
    return index < 4 ? kModeNames[index] : kModeNames[0];
}

bool curveModeFromName(const std::string& name, CurveMode& mode)
{
    for (std::size_t i = 0; i < 4; ++i)
    {
        if (sameName(name, kModeNames[i]))
        {
            mode = static_cast<CurveMode>(i);
            return true;
        }
    }
    return false;
}

float curveEase(CurveInterp interp, float u)
{
    const float back = 1.70158f;
    const float backInOut = back * 1.525f;
    switch (interp)
    {
    case CurveInterp::EaseInQuad:
        return powIn(u, 2);
    case CurveInterp::EaseOutQuad:
        return powOut(u, 2);
    case CurveInterp::EaseInOutQuad:
        return powInOut(u, 2);
    case CurveInterp::EaseInCubic:
        return powIn(u, 3);
    case CurveInterp::EaseOutCubic:
        return powOut(u, 3);
    case CurveInterp::EaseInOutCubic:
        return powInOut(u, 3);
    case CurveInterp::EaseInQuart:
        return powIn(u, 4);
    case CurveInterp::EaseOutQuart:
        return powOut(u, 4);
    case CurveInterp::EaseInOutQuart:
        return powInOut(u, 4);
    case CurveInterp::EaseInQuint:
        return powIn(u, 5);
    case CurveInterp::EaseOutQuint:
        return powOut(u, 5);
    case CurveInterp::EaseInOutQuint:
        return powInOut(u, 5);
    case CurveInterp::EaseInBack:
        return u * u * ((back + 1.f) * u - back);
    case CurveInterp::EaseOutBack:
    {
        const float w = u - 1.f;
        return w * w * ((back + 1.f) * w + back) + 1.f;
    }
    case CurveInterp::EaseInOutBack:
    {
        if (u < 0.5f)
        {
            const float w = u * 2.f;
            return 0.5f * (w * w * ((backInOut + 1.f) * w - backInOut));
        }
        const float w = u * 2.f - 2.f;
        return 0.5f * (w * w * ((backInOut + 1.f) * w + backInOut) + 2.f);
    }
    case CurveInterp::EaseInBounce:
        return 1.f - bounceOut(1.f - u);
    case CurveInterp::EaseOutBounce:
        return bounceOut(u);
    case CurveInterp::EaseInOutBounce:
        return u < 0.5f ? 0.5f * (1.f - bounceOut(1.f - u * 2.f)) : 0.5f * bounceOut(u * 2.f - 1.f) + 0.5f;
    default:
        return u;
    }
}

float AnimCurve::autoSlope(std::size_t index) const
{
    if (keys.size() < 2 || index >= keys.size())
    {
        return 0.f;
    }
    const std::size_t before = index == 0 ? 0 : index - 1;
    const std::size_t after = index + 1 >= keys.size() ? index : index + 1;
    const float span = keys[after].t - keys[before].t;
    return span > 1.0e-6f ? (keys[after].v - keys[before].v) / span : 0.f;
}

float AnimCurve::evaluate(float t) const
{
    t = (std::max)(0.f, (std::min)(1.f, t));
    if (keys.empty())
    {
        return 1.f;
    }
    if (keys.size() == 1 || t <= keys.front().t)
    {
        return keys.front().v;
    }
    if (t >= keys.back().t)
    {
        return keys.back().v;
    }
    for (std::size_t i = 1; i < keys.size(); ++i)
    {
        if (t > keys[i].t)
        {
            continue;
        }
        const Key& from = keys[i - 1];
        const Key& to = keys[i];
        const float span = to.t - from.t;
        if (span <= 0.f)
        {
            return to.v;
        }
        const float u = (t - from.t) / span;
        switch (from.interp)
        {
        case CurveInterp::Linear:
            return from.v * (1.f - u) + to.v * u;
        case CurveInterp::Step:
            return u >= 1.f ? to.v : from.v;
        case CurveInterp::Smooth:
        {
            // Cubic Hermite. The slopes are per unit of t, so they are scaled to the segment.
            const float m0 = (from.autoTangent ? autoSlope(i - 1) : from.outTangent) * span;
            const float m1 = (to.autoTangent ? autoSlope(i) : to.inTangent) * span;
            const float u2 = u * u;
            const float u3 = u2 * u;
            return (2.f * u3 - 3.f * u2 + 1.f) * from.v + (u3 - 2.f * u2 + u) * m0 + (-2.f * u3 + 3.f * u2) * to.v +
                   (u3 - u2) * m1;
        }
        default:
            return from.v + (to.v - from.v) * curveEase(from.interp, u);
        }
    }
    return keys.back().v;
}

} // namespace mh
