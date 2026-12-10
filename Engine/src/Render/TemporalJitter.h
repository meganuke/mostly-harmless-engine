#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"

#include <cstdint>

namespace mh
{

// Temporal anti-aliasing moves the camera projection by a part of a pixel every frame, so
// that over a few frames each pixel is sampled at several places inside itself. The resolve
// (taa_resolve.glsl) blends those frames. This is the sequence of offsets and the matrix
// edit, shared by the renderers.

// How many offsets before the sequence repeats. Eight covers a pixel evenly enough at full
// resolution, and a short cycle keeps a still picture from crawling.
constexpr int kTaaJitterCount = 8;

// Halton number `index` (from 1) in `base`: in (0, 1).
MH_API float haltonSequence(std::uint32_t index, std::uint32_t base);

// The offset of frame `frame`, in pixels, each axis in (-0.5, 0.5): Halton bases 2 and 3,
// centred. The offsets of one cycle average to about zero.
MH_API void taaJitterPixels(std::uint32_t frame, float& x, float& y);

// The same with a cycle of `count` offsets. A frame drawn below the size of the picture
// (render scale) has fewer samples per pixel of the picture, so it takes more frames to
// cover one: taaJitterCount says how many.
MH_API void taaJitterPixels(std::uint32_t frame, int count, float& x, float& y);

// Offsets in a cycle at this render scale: kTaaJitterCount at 1, and that divided by the
// square of the scale below it, so each pixel of the picture still gets about eight
// samples. 32 at a scale of 0.5, which is the most.
MH_API int taaJitterCount(float renderScale);

// The size the scene is drawn at: the picture's size times the scale, rounded, and at
// least one pixel. The same size when the scale is 1.
MH_API void scaledRenderSize(int outputWidth, int outputHeight, float renderScale, int& width, int& height);

// `matrix` with its clip x and y moved by (ndcX, ndcY) times clip w: the same picture,
// shifted by that much of normalised device space. Takes a projection or a whole
// view-projection. Pixels to this unit: 2 * pixels / size.
MH_API Matrix4 jitteredClip(const Matrix4& matrix, float ndcX, float ndcY);

} // namespace mh
