#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <cmath>

namespace mh
{

struct Aabb
{
    vector3 min{};
    vector3 max{};
    bool empty = true;
};

// Six clip planes. xyz is the unit normal, w is the offset. A point is inside when
// dot(normal, point) + w >= 0 for every plane.
struct Frustum
{
    float planes[6][4]{};
};

inline void expandAabb(Aabb& box, const vector3& point)
{
    if (box.empty)
    {
        box.min = point;
        box.max = point;
        box.empty = false;
        return;
    }
    box.min.x = std::min(box.min.x, point.x);
    box.min.y = std::min(box.min.y, point.y);
    box.min.z = std::min(box.min.z, point.z);
    box.max.x = std::max(box.max.x, point.x);
    box.max.y = std::max(box.max.y, point.y);
    box.max.z = std::max(box.max.z, point.z);
}

// Object-space bottom and height. A sweep goes from this bottom to this top.
// An empty box uses a 1 m stand-in. A flat box keeps a tiny height.
inline void dissolveSweepBounds(const Aabb& bounds, float& minY, float& height)
{
    minY = 0.f;
    height = 1.f;
    if (bounds.empty)
    {
        return;
    }
    minY = bounds.min.y;
    const float span = bounds.max.y - bounds.min.y;
    height = span > 1.0e-4f ? span : 1.0e-4f;
}

inline Aabb transformAabb(const Matrix4& world, const Aabb& local)
{
    if (local.empty)
    {
        return local;
    }
    const auto mul = [&](const vector3& point) {
        const float x = world.m[0] * point.x + world.m[4] * point.y + world.m[8] * point.z + world.m[12];
        const float y = world.m[1] * point.x + world.m[5] * point.y + world.m[9] * point.z + world.m[13];
        const float z = world.m[2] * point.x + world.m[6] * point.y + world.m[10] * point.z + world.m[14];
        const float w = world.m[3] * point.x + world.m[7] * point.y + world.m[11] * point.z + world.m[15];
        if (w != 0.f && w != 1.f)
        {
            return vector3{x / w, y / w, z / w};
        }
        return vector3{x, y, z};
    };
    Aabb worldBox;
    for (int corner = 0; corner < 8; ++corner)
    {
        const vector3 point{
            (corner & 1) != 0 ? local.max.x : local.min.x,
            (corner & 2) != 0 ? local.max.y : local.min.y,
            (corner & 4) != 0 ? local.max.z : local.min.z};
        expandAabb(worldBox, mul(point));
    }
    return worldBox;
}

// Bind-pose vertices miss a raised limb. A sphere around the bind box stays
// inside any rotation about the center. A bone that translates past that
// radius can still be culled.
inline Aabb skinnedDrawBounds(const Aabb& local)
{
    if (local.empty)
    {
        return local;
    }
    const vector3 center = (local.min + local.max) * 0.5f;
    const float radius = ((local.max - local.min) * 0.5f).length();
    Aabb sphere;
    sphere.empty = false;
    sphere.min = center - vector3{radius, radius, radius};
    sphere.max = center + vector3{radius, radius, radius};
    return sphere;
}

inline void setFrustumPlane(float plane[4], float a, float b, float c, float d)
{
    const float length = std::sqrt(a * a + b * b + c * c);
    if (length <= 1.0e-8f)
    {
        plane[0] = 0.f;
        plane[1] = 0.f;
        plane[2] = 0.f;
        plane[3] = 0.f;
        return;
    }
    plane[0] = a / length;
    plane[1] = b / length;
    plane[2] = c / length;
    plane[3] = d / length;
}

// OpenGL clip space (z in -1..1). Column-major. Do not pass a Vulkan z-remap.
inline Frustum extractFrustum(const Matrix4& clip)
{
    const float* m = clip.m;
    const float a0 = m[0];
    const float b0 = m[4];
    const float c0 = m[8];
    const float d0 = m[12];
    const float a1 = m[1];
    const float b1 = m[5];
    const float c1 = m[9];
    const float d1 = m[13];
    const float a2 = m[2];
    const float b2 = m[6];
    const float c2 = m[10];
    const float d2 = m[14];
    const float a3 = m[3];
    const float b3 = m[7];
    const float c3 = m[11];
    const float d3 = m[15];

    Frustum frustum;
    setFrustumPlane(frustum.planes[0], a3 + a0, b3 + b0, c3 + c0, d3 + d0);
    setFrustumPlane(frustum.planes[1], a3 - a0, b3 - b0, c3 - c0, d3 - d0);
    setFrustumPlane(frustum.planes[2], a3 + a1, b3 + b1, c3 + c1, d3 + d1);
    setFrustumPlane(frustum.planes[3], a3 - a1, b3 - b1, c3 - c1, d3 - d1);
    setFrustumPlane(frustum.planes[4], a3 + a2, b3 + b2, c3 + c2, d3 + d2);
    setFrustumPlane(frustum.planes[5], a3 - a2, b3 - b2, c3 - c2, d3 - d2);
    return frustum;
}

inline bool frustumContains(const Frustum& frustum, const Aabb& box)
{
    if (box.empty)
    {
        return true;
    }
    for (int i = 0; i < 6; ++i)
    {
        const float* plane = frustum.planes[i];
        const float x = plane[0] >= 0.f ? box.max.x : box.min.x;
        const float y = plane[1] >= 0.f ? box.max.y : box.min.y;
        const float z = plane[2] >= 0.f ? box.max.z : box.min.z;
        if (plane[0] * x + plane[1] * y + plane[2] * z + plane[3] < 0.f)
        {
            return false;
        }
    }
    return true;
}

} // namespace mh
