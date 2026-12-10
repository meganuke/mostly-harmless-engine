#include "MostlyHarmless/Matrix4.h"

#include "MostlyHarmless/Quaternion.h"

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

} // namespace

Matrix4 Matrix4::identity()
{
    Matrix4 result{};
    result.m[0] = 1.f;
    result.m[5] = 1.f;
    result.m[10] = 1.f;
    result.m[15] = 1.f;
    return result;
}

Matrix4 Matrix4::translation(const vector3& t)
{
    Matrix4 result = identity();
    result.m[12] = t.x;
    result.m[13] = t.y;
    result.m[14] = t.z;
    return result;
}

Matrix4 Matrix4::scale(const vector3& s)
{
    Matrix4 result{};
    result.m[0] = s.x;
    result.m[5] = s.y;
    result.m[10] = s.z;
    result.m[15] = 1.f;
    return result;
}

Matrix4 Matrix4::rotation(const quaternion& q)
{
    return q.toMatrix();
}

Matrix4 Matrix4::rotationX(float degrees)
{
    const float r = toRadians(degrees);
    const float c = std::cos(r);
    const float s = std::sin(r);

    Matrix4 result = identity();
    result.m[5] = c;
    result.m[6] = s;
    result.m[9] = -s;
    result.m[10] = c;
    return result;
}

Matrix4 Matrix4::rotationY(float degrees)
{
    const float r = toRadians(degrees);
    const float c = std::cos(r);
    const float s = std::sin(r);

    Matrix4 result = identity();
    result.m[0] = c;
    result.m[2] = -s;
    result.m[8] = s;
    result.m[10] = c;
    return result;
}

Matrix4 Matrix4::rotationZ(float degrees)
{
    const float r = toRadians(degrees);
    const float c = std::cos(r);
    const float s = std::sin(r);

    Matrix4 result = identity();
    result.m[0] = c;
    result.m[1] = s;
    result.m[4] = -s;
    result.m[5] = c;
    return result;
}

Matrix4 Matrix4::perspective(float fovYDegrees, float aspect, float zNear, float zFar)
{
    const float tanHalf = std::tan(toRadians(fovYDegrees) * 0.5f);

    Matrix4 result{};
    result.m[0] = 1.f / (aspect * tanHalf);
    result.m[5] = 1.f / tanHalf;
    result.m[10] = -(zFar + zNear) / (zFar - zNear);
    result.m[11] = -1.f;
    result.m[14] = -(2.f * zFar * zNear) / (zFar - zNear);
    return result;
}

Matrix4 Matrix4::perspectiveReversed(float fovYDegrees, float aspect, float zNear, float zFar)
{
    const float tanHalf = std::tan(toRadians(fovYDegrees) * 0.5f);

    Matrix4 result{};
    result.m[0] = 1.f / (aspect * tanHalf);
    result.m[5] = 1.f / tanHalf;
    result.m[10] = (zFar + zNear) / (zFar - zNear);
    result.m[11] = -1.f;
    result.m[14] = (2.f * zFar * zNear) / (zFar - zNear);
    return result;
}

Matrix4 Matrix4::orthoReversed(float left, float right, float bottom, float top, float zNear, float zFar)
{
    Matrix4 result{};
    result.m[0] = 2.f / (right - left);
    result.m[5] = 2.f / (top - bottom);
    result.m[10] = 2.f / (zFar - zNear);
    result.m[12] = -(right + left) / (right - left);
    result.m[13] = -(top + bottom) / (top - bottom);
    result.m[14] = (zFar + zNear) / (zFar - zNear);
    result.m[15] = 1.f;
    return result;
}

Matrix4 Matrix4::ortho(float left, float right, float bottom, float top, float zNear, float zFar)
{
    Matrix4 result{};
    result.m[0] = 2.f / (right - left);
    result.m[5] = 2.f / (top - bottom);
    result.m[10] = -2.f / (zFar - zNear);
    result.m[12] = -(right + left) / (right - left);
    result.m[13] = -(top + bottom) / (top - bottom);
    result.m[14] = -(zFar + zNear) / (zFar - zNear);
    result.m[15] = 1.f;
    return result;
}

Matrix4 Matrix4::lookAt(const vector3& eye, const vector3& target, const vector3& up)
{
    const vector3 toEye = eye - target;
    if (toEye.lengthSquared() <= 1.0e-12f)
    {
        return identity();
    }
    const vector3 zAxis = toEye.normalized();

    vector3 upDir = up;
    if (upDir.lengthSquared() <= 1.0e-12f)
    {
        upDir = {0.f, 1.f, 0.f};
    }
    vector3 xAxis = cross(upDir, zAxis);
    // Straight up or down is parallel to world up, so the cross product vanishes
    // and the basis collapses.
    if (xAxis.lengthSquared() <= 1.0e-8f)
    {
        const vector3 alt = std::fabs(zAxis.y) < 0.9f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f};
        xAxis = cross(alt, zAxis);
    }
    xAxis = xAxis.normalized();
    const vector3 yAxis = cross(zAxis, xAxis);

    Matrix4 result = identity();
    result.m[0] = xAxis.x;
    result.m[1] = yAxis.x;
    result.m[2] = zAxis.x;
    result.m[4] = xAxis.y;
    result.m[5] = yAxis.y;
    result.m[6] = zAxis.y;
    result.m[8] = xAxis.z;
    result.m[9] = yAxis.z;
    result.m[10] = zAxis.z;
    result.m[12] = -dot(xAxis, eye);
    result.m[13] = -dot(yAxis, eye);
    result.m[14] = -dot(zAxis, eye);
    return result;
}

Matrix4 Matrix4::operator*(const Matrix4& rhs) const
{
    Matrix4 result{};
    for (int col = 0; col < 4; ++col)
    {
        for (int row = 0; row < 4; ++row)
        {
            result.m[col * 4 + row] =
                m[0 * 4 + row] * rhs.m[col * 4 + 0] +
                m[1 * 4 + row] * rhs.m[col * 4 + 1] +
                m[2 * 4 + row] * rhs.m[col * 4 + 2] +
                m[3 * 4 + row] * rhs.m[col * 4 + 3];
        }
    }
    return result;
}

Matrix4 Matrix4::inverse() const
{
    const float* a = m;
    float inv[16];

    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] +
             a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] -
             a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] +
             a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] -
              a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] -
             a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] +
             a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] -
             a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] +
              a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] +
             a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] -
             a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] +
              a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] -
              a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] -
             a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] +
             a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] -
              a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] +
              a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

    const float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    Matrix4 result = identity();
    if (det == 0.f)
    {
        return result;
    }
    const float invDet = 1.f / det;
    for (int i = 0; i < 16; ++i)
    {
        result.m[i] = inv[i] * invDet;
    }
    return result;
}

} // namespace mh
