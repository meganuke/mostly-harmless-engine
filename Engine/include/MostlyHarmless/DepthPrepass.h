#pragma once

#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mh
{

// Partial depth pre-pass. Only geometry that is both near the camera and large
// on screen. Far meshes add quad overdraw and hide little. 32 m matches the
// middle shadow cascade half-extent. 0.12 is the larger projected axis, in NDC (about 12%
// of the view).
inline constexpr float kDepthPrepassNearMeters = 32.f;
inline constexpr float kDepthPrepassMinNdcExtent = 0.12f;

// Screen size for the mesh LOD. At or above the pre-pass size the draw stays the
// authored indices, so a pre-passed object is still one draw and the EQUAL base
// pass matches. Below 0.04 the coarse indices draw solid, with no dither.
inline constexpr float kMeshLodFullExtent = kDepthPrepassMinNdcExtent;
inline constexpr float kMeshLodCoarseExtent = 0.04f;
// A box that misses the camera still casts a shadow. Keep that shadow full while
// the box is near, so a mesh just behind the camera does not coarsen.
inline constexpr float kMeshLodBehindFullMeters = 48.f;

// Base-pass order. Lower draws first.
enum class OpaqueBucket : int
{
    AlphaWouldPrepass = 0,
    Small = 1,
    AlphaRest = 2,
    Prepassed = 3,
};

inline float aabbNearestDistance(const vector3& camera, const Aabb& box)
{
    if (box.empty)
    {
        return 1.0e9f;
    }
    const float dx = camera.x < box.min.x ? box.min.x - camera.x : (camera.x > box.max.x ? camera.x - box.max.x : 0.f);
    const float dy = camera.y < box.min.y ? box.min.y - camera.y : (camera.y > box.max.y ? camera.y - box.max.y : 0.f);
    const float dz = camera.z < box.min.z ? box.min.z - camera.z : (camera.z > box.max.z ? camera.z - box.max.z : 0.f);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Larger projected axis of the box. A box that crosses the camera plane fills
// the view. viewProj may be the OpenGL clip matrix or the Vulkan z-remap:
// both keep the same clip xy and w.
inline float aabbNdcExtent(const Matrix4& viewProj, const Aabb& box)
{
    if (box.empty)
    {
        return 0.f;
    }
    bool anyFront = false;
    bool anyBehind = false;
    float minX = 0.f;
    float maxX = 0.f;
    float minY = 0.f;
    float maxY = 0.f;
    for (int corner = 0; corner < 8; ++corner)
    {
        const float px = (corner & 1) != 0 ? box.max.x : box.min.x;
        const float py = (corner & 2) != 0 ? box.max.y : box.min.y;
        const float pz = (corner & 4) != 0 ? box.max.z : box.min.z;
        const float x = viewProj.m[0] * px + viewProj.m[4] * py + viewProj.m[8] * pz + viewProj.m[12];
        const float y = viewProj.m[1] * px + viewProj.m[5] * py + viewProj.m[9] * pz + viewProj.m[13];
        const float w = viewProj.m[3] * px + viewProj.m[7] * py + viewProj.m[11] * pz + viewProj.m[15];
        if (w <= 1.0e-4f)
        {
            anyBehind = true;
            continue;
        }
        const float ndcX = x / w;
        const float ndcY = y / w;
        if (!anyFront)
        {
            minX = maxX = ndcX;
            minY = maxY = ndcY;
            anyFront = true;
            continue;
        }
        minX = std::min(minX, ndcX);
        maxX = std::max(maxX, ndcX);
        minY = std::min(minY, ndcY);
        maxY = std::max(maxY, ndcY);
    }
    if (!anyFront)
    {
        return 0.f;
    }
    if (anyBehind)
    {
        return 2.f;
    }
    return std::max(maxX - minX, maxY - minY);
}

// 0 selects the coarse draw when one exists. A box in front uses its projected
// size. A box that is not in front stays full while it is within 48 m.
inline float lodScreenExtent(const Matrix4& viewProj, const Aabb& box, const vector3& camera)
{
    if (box.empty)
    {
        return 1.f;
    }
    const float extent = aabbNdcExtent(viewProj, box);
    if (extent > 0.f)
    {
        return extent;
    }
    if (aabbNearestDistance(camera, box) <= kMeshLodBehindFullMeters)
    {
        return 1.f;
    }
    return 0.f;
}

inline bool depthPrepassQualifies(const Aabb& world, const vector3& camera, const Matrix4& viewProj)
{
    if (world.empty)
    {
        return false;
    }
    if (aabbNearestDistance(camera, world) > kDepthPrepassNearMeters)
    {
        return false;
    }
    return aabbNdcExtent(viewProj, world) >= kDepthPrepassMinNdcExtent;
}

// Cutout shaders sample opacity, so they stay out of the depth-only pre-pass.
// Shipped gbuffer shaders do not discard.
inline bool shaderAlphaTested(const char* shaderName)
{
    if (shaderName == nullptr || shaderName[0] == '\0')
    {
        return false;
    }
    return std::strstr(shaderName, "alphatest") != nullptr || std::strstr(shaderName, "alpha_test") != nullptr ||
           std::strstr(shaderName, "cutout") != nullptr;
}

inline OpaqueBucket opaqueBucket(bool alphaTested, bool qualifies)
{
    if (alphaTested)
    {
        return qualifies ? OpaqueBucket::AlphaWouldPrepass : OpaqueBucket::AlphaRest;
    }
    return qualifies ? OpaqueBucket::Prepassed : OpaqueBucket::Small;
}

} // namespace mh
