#pragma once

#include "MostlyHarmless/Image.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace mh
{

// A scene's own colour grade: a lookup table that every colour of the finished picture
// goes through, after the tonemap and the engine's fixed table and before anti-aliasing
// and the UI. A place gets its look from it: a sepia flashback, a cold cave.
//
// The table is an image of the project, a strip: N slices of N by N texels side by
// side, so N * N wide and N high. Red runs across a slice, green down it, and blue picks
// the slice. 256 x 16 and 1024 x 32 are the usual sizes. makeNeutralGradeLut writes the
// strip that changes nothing: put it beside a capture of the game, grade both alike in a
// paint program, and what the strip became is the table for that look. That holds because
// the table, and the strength and blend mixes, work on the colour as the screen shows it
// (sRGB-encoded, as a capture is), not on the linear light the tonemap makes.
struct ColorGradeSettings
{
    // The strip, relative to the scene's folder like any texture. Empty: no grade.
    std::string lut;
    // How much of the table's colour replaces the picture's, 0 to 1. A game moves it to
    // fade a look in and out.
    float strength = 1.f;
};

// A second table the scene's grade crosses to (Scene::gradeBlend): the colour is the first
// table's mixed toward this one's by amount, and strength of that then replaces the
// picture's. A scene with no first table crosses from the picture itself, so a look can
// also come in from none.
struct ColorGradeBlend
{
    // The second strip, relative to the scene's folder. Empty: no second table.
    std::string lut;
    // How far toward it, 0 (the first table) to 1 (this one). A game moves it to cross
    // from one look to another without passing through the ungraded picture.
    float amount = 0.f;
};

inline float clampGradeStrength(float strength)
{
    // A NaN fails the first comparison and is no grade.
    if (!(strength > 0.f))
    {
        return 0.f;
    }
    return strength > 1.f ? 1.f : strength;
}

// The N of a strip that wide and that high, or 0 when the image is not one.
constexpr int kGradeLatticeMin = 2;
constexpr int kGradeLatticeMax = 64;
inline int gradeLutLattice(int width, int height)
{
    if (height < kGradeLatticeMin || height > kGradeLatticeMax)
    {
        return 0;
    }
    return width == height * height ? height : 0;
}

// The strip that leaves every colour as it is.
inline Image makeNeutralGradeLut(int lattice)
{
    Image image;
    if (lattice < kGradeLatticeMin || lattice > kGradeLatticeMax)
    {
        return image;
    }
    image.width = lattice * lattice;
    image.height = lattice;
    image.format = PixelFormat::RGBA8Unorm;
    image.pixels.assign(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4u, 255);
    const float last = static_cast<float>(lattice - 1);
    const auto store = [last](int step) {
        return static_cast<std::uint8_t>(static_cast<float>(step) / last * 255.f + 0.5f);
    };
    for (int blue = 0; blue < lattice; ++blue)
    {
        for (int green = 0; green < lattice; ++green)
        {
            for (int red = 0; red < lattice; ++red)
            {
                const std::size_t pixel =
                    (static_cast<std::size_t>(green) * static_cast<std::size_t>(image.width) +
                     static_cast<std::size_t>(blue * lattice + red)) *
                    4u;
                image.pixels[pixel] = store(red);
                image.pixels[pixel + 1] = store(green);
                image.pixels[pixel + 2] = store(blue);
            }
        }
    }
    return image;
}

} // namespace mh
