#pragma once

#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"

#include <algorithm>
#include <cstring>

namespace mh
{

// A particle or sprite whose larger screen axis is at least this many pixels
// is low-frequency and draws at half resolution. Thinner ones stay full res:
// half of 16 px is 8 px, and below that the quad falls apart.
inline constexpr float kHalfResMinPixels = 16.f;

inline int halfExtent(int full)
{
    return std::max(1, full / 2);
}

// Larger screen axis in pixels. viewProj may be the OpenGL clip matrix or the
// Vulkan z-remap: both keep the same clip xy and w. A box that crosses the
// camera fills the view. An empty box or one fully behind the camera is 0.
inline float projectedMaxPixels(const Matrix4& viewProj, const Aabb& box, float viewportW, float viewportH)
{
    if (box.empty || viewportW <= 0.f || viewportH <= 0.f)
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
        return std::max(viewportW, viewportH);
    }
    const float pixelsX = (maxX - minX) * 0.5f * viewportW;
    const float pixelsY = (maxY - minY) * 0.5f * viewportH;
    return std::max(pixelsX, pixelsY);
}

inline bool isLowFrequencyPixels(float pixels)
{
    return pixels >= kHalfResMinPixels;
}

// Half-res program stem for a transparent draw. Null keeps the draw full res.
// Only the shipped particle, sprite, and distortion shaders have a half variant.
inline const char* halfResShaderName(const char* shader)
{
    if (shader == nullptr || shader[0] == '\0' || std::strcmp(shader, "transparent") == 0)
    {
        return "transparent_half";
    }
    if (std::strcmp(shader, "particle") == 0)
    {
        return "particle_half";
    }
    if (std::strcmp(shader, "particle_distortion") == 0)
    {
        return "particle_distortion_half";
    }
    if (std::strcmp(shader, "particle_distortion_additive") == 0)
    {
        return "particle_distortion_additive_half";
    }
    return nullptr;
}

} // namespace mh
