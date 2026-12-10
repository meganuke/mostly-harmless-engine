#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

// How a curve goes from one key to the next. It is a property of the key the segment
// leaves from. Linear is the default.
//   Step    holds the key's value until the next key.
//   Smooth  a cubic through both keys with a slope at each (the same curve a Bezier with
//           handles a third of the way draws). A key with autoTangent takes its slope from
//           its neighbours, so a list of Smooth keys is a rounded line with no more work.
//   Ease*   the named easing between the two values: In starts slow, Out ends slow, InOut
//           both. Back overshoots, Bounce bounces at the slow end.
enum class CurveInterp : std::uint8_t
{
    Linear = 0,
    Step,
    Smooth,
    EaseInQuad,
    EaseOutQuad,
    EaseInOutQuad,
    EaseInCubic,
    EaseOutCubic,
    EaseInOutCubic,
    EaseInQuart,
    EaseOutQuart,
    EaseInOutQuart,
    EaseInQuint,
    EaseOutQuint,
    EaseInOutQuint,
    EaseInBack,
    EaseOutBack,
    EaseInOutBack,
    EaseInBounce,
    EaseOutBounce,
    EaseInOutBounce,
    Count
};

// "linear", "step", "smooth", "easeInQuad" ... as saved.
MH_API const char* curveInterpName(CurveInterp interp);
MH_API bool curveInterpFromName(const std::string& name, CurveInterp& interp);
// 0..1 in, the eased 0..1 out (Back and Bounce leave that range). Linear, Step and Smooth
// return u: they are not easings.
MH_API float curveEase(CurveInterp interp, float u);

// Keyframe curve over normalized lifetime t in [0,1].
// Empty keys ⇒ evaluate() returns 1 (identity multiplier).
struct MH_API AnimCurve
{
    struct Key
    {
        float t = 0.f;
        float v = 1.f;
        // The segment from this key to the next.
        CurveInterp interp = CurveInterp::Linear;
        // Smooth only: the slope (value per unit of t) arriving at and leaving this key.
        // Not used while autoTangent is on.
        float inTangent = 0.f;
        float outTangent = 0.f;
        bool autoTangent = true;
    };

    std::vector<Key> keys;

    void sortKeys()
    {
        std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
            return a.t < b.t;
        });
    }

    // The slope a key with autoTangent has: that of the line between its neighbours, or to
    // its only neighbour at an end.
    float autoSlope(std::size_t index) const;
    float evaluate(float t) const;
};

// RandomConstants and RandomCurves give each particle its own value between two: the
// `pick` evaluate takes (0..1, drawn once when the particle is born) says where.
enum class CurveMode : std::uint8_t
{
    Constant = 0,
    Curve = 1,
    RandomConstants = 2,
    RandomCurves = 3
};

// "constant", "curve", "randomConstants", "randomCurves" as saved.
MH_API const char* curveModeName(CurveMode mode);
MH_API bool curveModeFromName(const std::string& name, CurveMode& mode);

// A value over a particle's life; used by size/alpha/velocity/rotation over-lifetime.
struct MH_API FloatCurve
{
    CurveMode mode = CurveMode::Constant;
    float constant = 1.f;
    AnimCurve curve;
    // The other end of the two random modes.
    float constantMax = 1.f;
    AnimCurve curveMax;

    bool random() const { return mode == CurveMode::RandomConstants || mode == CurveMode::RandomCurves; }

    float evaluate(float t, float pick = 0.f) const
    {
        switch (mode)
        {
        case CurveMode::Constant:
            return constant;
        case CurveMode::Curve:
            return curve.evaluate(t);
        case CurveMode::RandomConstants:
            return constant + (constantMax - constant) * pick;
        case CurveMode::RandomCurves:
        {
            const float low = curve.evaluate(t);
            return low + (curveMax.evaluate(t) - low) * pick;
        }
        }
        return constant;
    }
};

// RGB and alpha keys over normalized lifetime. Empty ⇒ (1,1,1) and alpha 1.
struct MH_API ColorGradient
{
    struct Key
    {
        float t = 0.f;
        vector3 rgb{1.f, 1.f, 1.f};
        // Multiplies the particle's alpha.
        float a = 1.f;
    };

    std::vector<Key> keys;

    void sortKeys()
    {
        std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
            return a.t < b.t;
        });
    }

    // The two keys around t and how far between them; false when there are no keys.
    bool span(float t, std::size_t& from, std::size_t& to, float& u) const
    {
        if (keys.empty())
        {
            return false;
        }
        from = to = 0;
        u = 0.f;
        if (keys.size() == 1 || t <= keys.front().t)
        {
            return true;
        }
        if (t >= keys.back().t)
        {
            from = to = keys.size() - 1;
            return true;
        }
        for (std::size_t i = 1; i < keys.size(); ++i)
        {
            if (t <= keys[i].t)
            {
                const float t0 = keys[i - 1].t;
                const float t1 = keys[i].t;
                from = i - 1;
                to = i;
                u = (t1 > t0) ? ((t - t0) / (t1 - t0)) : 0.f;
                return true;
            }
        }
        from = to = keys.size() - 1;
        return true;
    }

    vector3 evaluate(float t) const
    {
        std::size_t from = 0;
        std::size_t to = 0;
        float u = 0.f;
        if (!span(t, from, to, u))
        {
            return {1.f, 1.f, 1.f};
        }
        const vector3& a = keys[from].rgb;
        const vector3& b = keys[to].rgb;
        return {a.x * (1.f - u) + b.x * u, a.y * (1.f - u) + b.y * u, a.z * (1.f - u) + b.z * u};
    }

    float evaluateAlpha(float t) const
    {
        std::size_t from = 0;
        std::size_t to = 0;
        float u = 0.f;
        if (!span(t, from, to, u))
        {
            return 1.f;
        }
        return keys[from].a * (1.f - u) + keys[to].a * u;
    }
};

struct MH_API FloatOverLifetimeModule
{
    bool enabled = false;
    FloatCurve curve{};
};

struct MH_API ColorOverLifetimeModule
{
    bool enabled = false;
    ColorGradient gradient{};
    // Random between two gradients: each particle takes a colour and an alpha between
    // `gradient` and `gradientMax`, at a place drawn once when it is born. Off by default.
    bool random = false;
    ColorGradient gradientMax{};
};

} // namespace mh
