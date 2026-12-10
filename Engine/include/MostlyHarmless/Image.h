#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>
#include <vector>

namespace mh
{

enum class ColorSpace
{
    Linear,
    sRGB
};

enum class PixelFormat
{
    RGBA8Unorm,
    RGBA8Srgb
};

struct Image
{
    int width = 0;
    int height = 0;
    PixelFormat format = PixelFormat::RGBA8Unorm;
    std::vector<std::uint8_t> pixels;

    bool empty() const { return pixels.empty() || width <= 0 || height <= 0; }
    static constexpr int bytesPerPixel() { return 4; }

    // DirectX/Unity +Y-down to OpenGL +Y-up (invert green).
    void convertDirectXNormalToOpenGL()
    {
        for (std::size_t i = 1; i < pixels.size(); i += static_cast<std::size_t>(bytesPerPixel()))
        {
            pixels[i] = static_cast<std::uint8_t>(255 - pixels[i]);
        }
    }
};

// Defined in the engine DLL. A backend built with another CRT must not call
// pixels.size or pixels.data itself.
MH_API const std::uint8_t* mhImageBytes(const Image* image, std::uint32_t* byteCount);

} // namespace mh
