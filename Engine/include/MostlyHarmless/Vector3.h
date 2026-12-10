#pragma once

#include <cmath>

namespace mh
{

struct vector3
{
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;

    vector3() = default;
    vector3(float x, float y, float z) : x(x), y(y), z(z) {}

    vector3 operator+(const vector3& rhs) const { return {x + rhs.x, y + rhs.y, z + rhs.z}; }
    vector3 operator-(const vector3& rhs) const { return {x - rhs.x, y - rhs.y, z - rhs.z}; }
    vector3 operator-() const { return {-x, -y, -z}; }
    vector3 operator*(float s) const { return {x * s, y * s, z * s}; }
    vector3 operator/(float s) const { return {x / s, y / s, z / s}; }

    vector3& operator+=(const vector3& rhs)
    {
        x += rhs.x;
        y += rhs.y;
        z += rhs.z;
        return *this;
    }

    vector3& operator-=(const vector3& rhs)
    {
        x -= rhs.x;
        y -= rhs.y;
        z -= rhs.z;
        return *this;
    }

    vector3& operator*=(float s)
    {
        x *= s;
        y *= s;
        z *= s;
        return *this;
    }

    vector3& operator/=(float s)
    {
        x /= s;
        y /= s;
        z /= s;
        return *this;
    }

    float lengthSquared() const { return x * x + y * y + z * z; }
    float length() const { return std::sqrt(lengthSquared()); }

    vector3 normalized() const
    {
        const float len = length();
        if (len <= 0.f)
        {
            return {};
        }
        return *this / len;
    }
};

inline vector3 operator*(float s, const vector3& v)
{
    return v * s;
}

inline float dot(const vector3& a, const vector3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline vector3 cross(const vector3& a, const vector3& b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x};
}

} // namespace mh
