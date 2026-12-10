#pragma once

#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>

namespace mh
{

struct Vertex
{
    vector3 position;
    vector2 texCoord;
    vector3 normal;
    vector3 tangent;
    float bitangentSign = 1.f;
    vector3 color{1.f, 1.f, 1.f};
    float alpha = 1.f;
};

enum class RendererType
{
    OpenGL,
    Vulkan,
    WebGPU,
};

// How the camera picture is anti-aliased. project.json graphics.antiAliasing.
// Smaa: an edge filter on each frame and a half blend with the frame before. Sharp, and
// what a 2D or pixel-art project wants. It does nothing for shimmer inside a surface.
// Taa: the projection moves by a part of a pixel every frame and the frames accumulate,
// so edges, thin geometry, and specular shimmer all settle. Softer, and a thing that
// moves with no motion vector (a particle, a skinned pose) can trail for a few frames.
// Off: neither. The tonemapped frame is the picture, with its stair-stepped edges; no frame
// is blended with the one before. The cheapest, and the render scale stays at 1.
enum class AntiAliasing
{
    Smaa,
    Taa,
    Off,
};

// Render scale (graphics.renderScale): the scene is drawn at this share of the picture's
// width and height, and temporal anti-aliasing brings it up to the picture. 1 draws at
// the size of the picture. It only takes effect under Taa: SMAA has nothing to bring a
// smaller frame up with.
constexpr float kRenderScaleMin = 0.5f;
constexpr float kRenderScaleMax = 1.f;

inline float clampRenderScale(float scale)
{
    if (!(scale == scale))
    {
        return kRenderScaleMax;
    }
    return scale < kRenderScaleMin ? kRenderScaleMin : (scale > kRenderScaleMax ? kRenderScaleMax : scale);
}

} // namespace mh
