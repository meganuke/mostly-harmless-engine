#include "MostlyHarmless/Quaternion.h"

#include "MostlyHarmless/Matrix4.h"

#include <algorithm>
#include <cmath>

namespace mh
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;

float toRadians(float degrees)
{
    return degrees * kPi / 180.f;
}

float toDegrees(float radians)
{
    return radians * 180.f / kPi;
}

float clamp(float value, float lo, float hi)
{
    return std::min(hi, std::max(lo, value));
}

} // namespace

quaternion quaternion::identity()
{
    return {0.f, 0.f, 0.f, 1.f};
}

quaternion quaternion::fromAxisAngle(const vector3& axis, float degrees)
{
    const vector3 n = axis.normalized();
    if (n.lengthSquared() <= 0.f)
    {
        return identity();
    }
    const float half = toRadians(degrees) * 0.5f;
    const float s = std::sin(half);
    return {n.x * s, n.y * s, n.z * s, std::cos(half)};
}

quaternion quaternion::fromEulerYXZ(const vector3& eulerDegrees)
{
    return fromAxisAngle({0.f, 1.f, 0.f}, eulerDegrees.y) *
           fromAxisAngle({1.f, 0.f, 0.f}, eulerDegrees.x) *
           fromAxisAngle({0.f, 0.f, 1.f}, eulerDegrees.z);
}

quaternion quaternion::fromMatrix(const Matrix4& rotation)
{
    const float m00 = rotation.m[0];
    const float m10 = rotation.m[1];
    const float m20 = rotation.m[2];
    const float m01 = rotation.m[4];
    const float m11 = rotation.m[5];
    const float m21 = rotation.m[6];
    const float m02 = rotation.m[8];
    const float m12 = rotation.m[9];
    const float m22 = rotation.m[10];
    const float trace = m00 + m11 + m22;
    constexpr float kEps = 1e-8f;
    quaternion q;
    if (trace > 0.f)
    {
        const float s = 0.5f / std::sqrt(trace + 1.f);
        q.w = 0.25f / s;
        q.x = (m21 - m12) * s;
        q.y = (m02 - m20) * s;
        q.z = (m10 - m01) * s;
    }
    else if (m00 > m11 && m00 > m22)
    {
        const float s = 2.f * std::sqrt(std::max(0.f, 1.f + m00 - m11 - m22));
        if (s <= kEps)
        {
            return identity();
        }
        q.w = (m21 - m12) / s;
        q.x = 0.25f * s;
        q.y = (m01 + m10) / s;
        q.z = (m02 + m20) / s;
    }
    else if (m11 > m22)
    {
        const float s = 2.f * std::sqrt(std::max(0.f, 1.f + m11 - m00 - m22));
        if (s <= kEps)
        {
            return identity();
        }
        q.w = (m02 - m20) / s;
        q.x = (m01 + m10) / s;
        q.y = 0.25f * s;
        q.z = (m12 + m21) / s;
    }
    else
    {
        const float s = 2.f * std::sqrt(std::max(0.f, 1.f + m22 - m00 - m11));
        if (s <= kEps)
        {
            return identity();
        }
        q.w = (m10 - m01) / s;
        q.x = (m02 + m20) / s;
        q.y = (m12 + m21) / s;
        q.z = 0.25f * s;
    }
    return q.normalized();
}

quaternion quaternion::operator*(const quaternion& rhs) const
{
    return {
        w * rhs.x + x * rhs.w + y * rhs.z - z * rhs.y,
        w * rhs.y - x * rhs.z + y * rhs.w + z * rhs.x,
        w * rhs.z + x * rhs.y - y * rhs.x + z * rhs.w,
        w * rhs.w - x * rhs.x - y * rhs.y - z * rhs.z};
}

quaternion quaternion::normalized() const
{
    const float len = std::sqrt(x * x + y * y + z * z + w * w);
    if (len <= 0.f)
    {
        return identity();
    }
    const float inv = 1.f / len;
    return {x * inv, y * inv, z * inv, w * inv};
}

vector3 quaternion::rotate(const vector3& v) const
{
    // conjugated() is the inverse only for a unit quaternion. Match toMatrix().
    const quaternion q = normalized();
    const quaternion p{v.x, v.y, v.z, 0.f};
    const quaternion r = q * p * q.conjugated();
    return {r.x, r.y, r.z};
}

Matrix4 quaternion::toMatrix() const
{
    const quaternion q = normalized();
    const float x2 = q.x + q.x;
    const float y2 = q.y + q.y;
    const float z2 = q.z + q.z;
    const float xx = q.x * x2;
    const float xy = q.x * y2;
    const float xz = q.x * z2;
    const float yy = q.y * y2;
    const float yz = q.y * z2;
    const float zz = q.z * z2;
    const float wx = q.w * x2;
    const float wy = q.w * y2;
    const float wz = q.w * z2;

    Matrix4 result = Matrix4::identity();
    result.m[0] = 1.f - (yy + zz);
    result.m[1] = xy + wz;
    result.m[2] = xz - wy;
    result.m[4] = xy - wz;
    result.m[5] = 1.f - (xx + zz);
    result.m[6] = yz + wx;
    result.m[8] = xz + wy;
    result.m[9] = yz - wx;
    result.m[10] = 1.f - (xx + yy);
    return result;
}

vector3 quaternion::toEulerYXZ() const
{
    const Matrix4 r = toMatrix();
    const float sinPitch = clamp(-r.m[9], -1.f, 1.f);
    const float pitch = std::asin(sinPitch);
    float yaw = 0.f;
    float roll = 0.f;
    if (std::abs(sinPitch) < 0.99999f)
    {
        yaw = std::atan2(r.m[8], r.m[10]);
        roll = std::atan2(r.m[1], r.m[5]);
    }
    else
    {
        yaw = std::atan2(-r.m[2], r.m[0]);
    }
    return {toDegrees(pitch), toDegrees(yaw), toDegrees(roll)};
}

} // namespace mh
