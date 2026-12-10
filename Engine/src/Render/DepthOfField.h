#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>

namespace mh
{

// The camera's depth of field needs, for every tap, how far along the view the surface
// at that tap is. Through a perspective camera that is a function of the depth sample
// alone, the same all over the picture, and one over it is a straight line:
//
//     distance = 1 / (scale * depth + offset)
//
// So the pass takes these two numbers and not the matrix that turns a depth back into a
// place, which it would have to multiply by for each of its taps.
struct DepthToDistance
{
    float scale = 0.f;
    float offset = 1.f;
};

// invViewProj is the matrix the backend's shaders rebuild a world position with, camera
// where the camera is and forward the unit vector it looks along. zeroToOne says how
// that backend turns a depth sample into clip z: as it is (Vulkan), or times two minus
// one (OpenGL). The line is taken through two depths, so whatever the projection's own
// conventions are, the numbers agree with what the lighting passes see.
inline DepthToDistance depthToDistance(
    const Matrix4& invViewProj, const vector3& camera, const vector3& forward, bool zeroToOne)
{
    const auto along = [&](float depth) {
        const float clipZ = zeroToOne ? depth : depth * 2.f - 1.f;
        const float* m = invViewProj.m;
        // The middle of the picture: clip x and y are 0.
        const float x = m[8] * clipZ + m[12];
        const float y = m[9] * clipZ + m[13];
        const float z = m[10] * clipZ + m[14];
        const float w = m[11] * clipZ + m[15];
        if (std::fabs(w) < 1.0e-12f)
        {
            return 0.f;
        }
        const vector3 world{x / w, y / w, z / w};
        return dot(world - camera, forward);
    };
    const float nearDepth = 0.75f;
    const float farDepth = 0.25f;
    const float nearDistance = along(nearDepth);
    const float farDistance = along(farDepth);
    DepthToDistance line;
    if (!(nearDistance > 0.f) || !(farDistance > 0.f))
    {
        // Not a camera the pass can use: every depth reads as one metre away.
        return line;
    }
    line.scale = (1.f / nearDistance - 1.f / farDistance) / (nearDepth - farDepth);
    line.offset = 1.f / nearDistance - line.scale * nearDepth;
    return line;
}

} // namespace mh
