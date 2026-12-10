#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

namespace mh
{

struct Matrix4;

struct MH_API quaternion
{
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
    float w = 1.f;

    quaternion() = default;
    quaternion(float x, float y, float z, float w) : x(x), y(y), z(z), w(w) {}

    static quaternion identity();
    static quaternion fromAxisAngle(const vector3& axis, float degrees);
    static quaternion fromEulerYXZ(const vector3& eulerDegrees);
    static quaternion fromMatrix(const Matrix4& rotation);

    quaternion operator*(const quaternion& rhs) const;
    quaternion conjugated() const { return {-x, -y, -z, w}; }
    quaternion normalized() const;
    vector3 rotate(const vector3& v) const;
    Matrix4 toMatrix() const;
    vector3 toEulerYXZ() const;
};

} // namespace mh
