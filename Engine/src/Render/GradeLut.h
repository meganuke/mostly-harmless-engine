#pragma once

#include "MostlyHarmless/Image.h"

#include <algorithm>
#include <cstdint>

namespace mh
{

// 16^3 grade stored as 16 slices of 16x16 in one 256x16 RGBA8 image.
// Blue picks the slice. The curve is neutral: no blue in the shadows and no warmth
// in the highlights.
inline constexpr int kGradeLutSize = 16;

// width is n*n and height is n. Row 0 is green 0. Blue selects the slice.
// A backend on another CRT writes its own buffer and does not build an Image.
inline void writeGradeLutPixels(std::uint8_t* pixels, int width, int height)
{
    constexpr int n = kGradeLutSize;
    if (!pixels || width != n * n || height != n)
    {
        return;
    }
    auto store = [](float x) {
        x = std::clamp(x, 0.f, 1.f);
        return static_cast<std::uint8_t>(x * 255.f + 0.5f);
    };
    auto shape = [](float x) {
        const float curve = x * x * (3.f - 2.f * x);
        return x + (curve - x) * 0.2f;
    };
    const float denom = static_cast<float>(n - 1);
    for (int b = 0; b < n; ++b)
    {
        for (int g = 0; g < n; ++g)
        {
            for (int r = 0; r < n; ++r)
            {
                const std::size_t pixel =
                    (static_cast<std::size_t>(g) * static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(b * n + r)) *
                    4u;
                pixels[pixel] = store(shape(static_cast<float>(r) / denom));
                pixels[pixel + 1] = store(shape(static_cast<float>(g) / denom));
                pixels[pixel + 2] = store(shape(static_cast<float>(b) / denom));
                pixels[pixel + 3] = 255;
            }
        }
    }
}

inline Image makeGradeLutImage()
{
    constexpr int n = kGradeLutSize;
    Image image;
    image.width = n * n;
    image.height = n;
    image.format = PixelFormat::RGBA8Unorm;
    image.pixels.assign(static_cast<std::size_t>(image.width * image.height * 4), 0);
    writeGradeLutPixels(image.pixels.data(), image.width, image.height);
    return image;
}

} // namespace mh
