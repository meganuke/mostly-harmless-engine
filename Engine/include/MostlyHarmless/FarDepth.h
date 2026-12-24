#pragma once

#include "MostlyHarmless/Matrix4.h"

namespace mh
{

// Depth in a camera's pictures is reverse Z: 1 at the near plane, less the farther, and the
// buffer is cleared to 0. Every pass that reads it takes a depth of kSkyDepth or less for a
// pixel nothing is drawn in (isSkyDepth in the shaders, and each copy of that test), and
// that pixel gets the background. A surface that deep gets the background too: one farther
// from the camera than near * far / (near + kSkyDepth * (far - near)), which is 90.9 m with
// planes of 0.1 and 100 m, and 500 m with a far plane of 1000 m.
constexpr float kSkyDepth = 0.0001f;

// The depth of the far plane for a camera that draws to it (Camera::setDrawToFarPlane):
// over kSkyDepth, by more than a projection kept in floats is off by, so that everything
// between the planes is a surface to those passes.
constexpr float kDrawnFarDepth = 0.000101f;

// What such a camera's depths are cleared to, in place of 0: under kSkyDepth, so that a
// pixel nothing is drawn in is still one to every pass, and as near it as a depth kept in
// half floats tells apart. The projection that lifts the far plane moves the place the GPU
// clips at as well, to 111 m with planes of 0.1 and 100 m and to nowhere with a far plane of
// 1000 m; cleared to this, the depth test leaves out whatever is past the far plane, the
// opaque and what only that test hides (transparent meshes, particles, a liquid's
// surface) alike. Of a thing that crosses the far plane, what is past it still shows until
// its depth comes down to this: 0.1 % farther with planes of 0.1 and 100 m, 1 % farther
// with a far plane of 1000 m.
constexpr float kDrawnClearDepth = 0.0000999f;

// What a camera's depths are cleared to: nothing drawn.
inline float sceneClearDepth(bool drawToFarPlane)
{
    return drawToFarPlane ? kDrawnClearDepth : 0.f;
}

// A camera's projection (Matrix4::perspectiveReversed or orthoReversed: clip z from w at the
// near plane to -w at the far one) with the far plane at kDrawnFarDepth in place of 0: a
// depth d becomes kDrawnFarDepth + (1 - kDrawnFarDepth) d. A renderer draws with it, and so
// rebuilds positions from its depths with it. What is culled against the camera's planes
// keeps the projection as the camera gives it, whose far plane is where the camera has it.
inline Matrix4 drawnToFarPlane(const Matrix4& projection)
{
    // d = (z / w + 1) / 2, so the new z is (1 - e) z + e w: the third row, from the fourth.
    Matrix4 out = projection;
    for (int column = 0; column < 4; ++column)
    {
        out.m[column * 4 + 2] =
            (1.f - kDrawnFarDepth) * projection.m[column * 4 + 2] + kDrawnFarDepth * projection.m[column * 4 + 3];
    }
    return out;
}

} // namespace mh
