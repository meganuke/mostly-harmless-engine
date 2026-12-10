#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

namespace mh
{

struct quaternion;

struct MH_API Matrix4
{
    // Column-major, matching OpenGL.
    float m[16]{};

    static Matrix4 identity();
    static Matrix4 translation(const vector3& t);
    static Matrix4 scale(const vector3& s);
    static Matrix4 rotation(const quaternion& q);
    static Matrix4 rotationX(float degrees);
    static Matrix4 rotationY(float degrees);
    static Matrix4 rotationZ(float degrees);
    static Matrix4 perspective(float fovYDegrees, float aspect, float zNear, float zFar);
    // Camera G-buffer only. Near is OpenGL ndc z +1 and far is -1, so the window
    // depth is 1 at the near plane and 0 at the far plane. Shadow maps and the
    // editor gizmos stay on perspective().
    static Matrix4 perspectiveReversed(float fovYDegrees, float aspect, float zNear, float zFar);
    // Same reverse-Z window as perspectiveReversed: near is ndc z +1, far is -1.
    static Matrix4 orthoReversed(float left, float right, float bottom, float top, float zNear, float zFar);
    static Matrix4 ortho(float left, float right, float bottom, float top, float zNear, float zFar);
    static Matrix4 lookAt(const vector3& eye, const vector3& target, const vector3& up);

    Matrix4 operator*(const Matrix4& rhs) const;
    Matrix4 inverse() const;
};

} // namespace mh
