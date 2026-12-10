#pragma once

#include <cmath>

namespace mh
{

struct vector2
{
    float x = 0.f;
    float y = 0.f;

    vector2() = default;
    vector2(float x, float y) : x(x), y(y) {}

    vector2 operator+(const vector2& rhs) const { return {x + rhs.x, y + rhs.y}; }
    vector2 operator-(const vector2& rhs) const { return {x - rhs.x, y - rhs.y}; }
    vector2 operator*(float s) const { return {x * s, y * s}; }
    vector2 operator/(float s) const { return {x / s, y / s}; }

    vector2& operator+=(const vector2& rhs)
    {
        x += rhs.x;
        y += rhs.y;
        return *this;
    }

    vector2& operator-=(const vector2& rhs)
    {
        x -= rhs.x;
        y -= rhs.y;
        return *this;
    }

    vector2& operator*=(float s)
    {
        x *= s;
        y *= s;
        return *this;
    }

    vector2& operator/=(float s)
    {
        x /= s;
        y /= s;
        return *this;
    }

    float lengthSquared() const { return x * x + y * y; }
    float length() const { return std::sqrt(lengthSquared()); }

    vector2 normalized() const
    {
        const float len = length();
        if (len <= 0.f)
        {
            return {};
        }
        return *this / len;
    }
};

inline vector2 operator*(float s, const vector2& v)
{
    return v * s;
}

inline float dot(const vector2& a, const vector2& b)
{
    return a.x * b.x + a.y * b.y;
}

} // namespace mh
