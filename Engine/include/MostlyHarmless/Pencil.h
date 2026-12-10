#pragma once

#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/Watercolor.h"

namespace mh
{

// What the Pencil comic style (VisualStyleId::PencilComic) reads from the scene, besides
// its lights. The style is a pencil drawing filled with opaque paint, like the painted
// background of an animated film: a thin dark line, flat tones with a brushed border
// between them, colour up to the edge of the picture. It draws the Watercolor comic
// style's materials with that style's shaders (watercolor.glsl): the G-buffer is the same,
// and the lighting shader takes the number of tones as the sign that it paints this style.
struct PencilSettings
{
    // How many flat tones a surface has from the shade to the full light, 2 to 5.
    int tones = 3;
    // What a surface out of the light keeps of that light: the shade is its albedo washed
    // with this colour, so it never goes to black.
    vector3 shade{0.46f, 0.46f, 0.80f};
    // The width of the pencil line, as a multiple of the Watercolor comic style's usual one
    // (about a pixel of a picture 1080 lines high). 0 draws no line.
    float line = 0.7f;
    // The colour of the pencil. The line keeps a little of the colour under it.
    vector3 ink{0.10f, 0.09f, 0.12f};
    // How far each new drawing lands from the last one: the boil of a picture redrawn by
    // hand. 1 is about half a pixel either way, 0 keeps every border where it is.
    float boil = 1.f;
    // The drawing is done again every this many seconds. 0 keeps the same one.
    float redrawInterval = 0.5f;
    // A far surface goes pale, as the air does it: this is the distance, in metres, at
    // which about half of its colour is gone. 0 fades nothing.
    float fadeDistance = 300.f;
    // How much of the sky the painted clouds cover, 0 to 1. 0 paints none. They are drawn
    // over the scene's sky or the camera's background, and not over one close to black.
    float clouds = 0.5f;
    // What is done to the colour of every surface of the scene (watercolor_surface.glsl).
    WatercolorSurface surface = WatercolorSurface::None;
};

// Limits every setter and the scene loader hold the settings to.
inline PencilSettings sanitizePencil(PencilSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const PencilSettings defaults;
    settings.tones = settings.tones < 2 ? 2 : (settings.tones > 5 ? 5 : settings.tones);
    settings.shade.x = held(settings.shade.x, 0.f, 4.f, defaults.shade.x);
    settings.shade.y = held(settings.shade.y, 0.f, 4.f, defaults.shade.y);
    settings.shade.z = held(settings.shade.z, 0.f, 4.f, defaults.shade.z);
    settings.line = held(settings.line, 0.f, 4.f, defaults.line);
    settings.ink.x = held(settings.ink.x, 0.f, 4.f, defaults.ink.x);
    settings.ink.y = held(settings.ink.y, 0.f, 4.f, defaults.ink.y);
    settings.ink.z = held(settings.ink.z, 0.f, 4.f, defaults.ink.z);
    settings.boil = held(settings.boil, 0.f, 4.f, defaults.boil);
    settings.redrawInterval = held(settings.redrawInterval, 0.f, 10.f, defaults.redrawInterval);
    settings.fadeDistance = held(settings.fadeDistance, 0.f, 100000.f, defaults.fadeDistance);
    settings.clouds = held(settings.clouds, 0.f, 1.f, defaults.clouds);
    if (settings.surface != WatercolorSurface::Wash)
    {
        settings.surface = WatercolorSurface::None;
    }
    return settings;
}

// The settings as the lighting shader takes them, in the Watercolor comic style's layout
// (Watercolor.h): v[0].x is the number of tones, which is 0 under that style, and
// v[0].w, its pencil strokes in the shade, is how much of the sky the clouds cover.
inline StyleBlock buildStyleBlock(const PencilSettings& settings)
{
    const PencilSettings clean = sanitizePencil(settings);
    StyleBlock block;
    block.v[0][0] = static_cast<float>(clean.tones);
    block.v[0][1] = clean.redrawInterval;
    block.v[0][2] = clean.fadeDistance;
    block.v[0][3] = clean.clouds;
    block.v[1][0] = clean.shade.x;
    block.v[1][1] = clean.shade.y;
    block.v[1][2] = clean.shade.z;
    block.v[1][3] = clean.line;
    block.v[2][0] = clean.ink.x;
    block.v[2][1] = clean.ink.y;
    block.v[2][2] = clean.ink.z;
    block.v[2][3] = clean.boil;
    return block;
}

// The block of whichever of the two painted styles is in use (visualStyleIsPainted).
inline StyleBlock paintedStyleBlock(
    VisualStyleId style, const WatercolorSettings& watercolor, const PencilSettings& pencil)
{
    return style == VisualStyleId::PencilComic ? buildStyleBlock(pencil) : buildStyleBlock(watercolor);
}

// What a G-buffer shader takes for each draw under either painted style
// (watercolorSurfaceCode).
inline float paintedSurfaceCode(
    VisualStyleId style, float objectKey, const WatercolorSettings& watercolor, const PencilSettings& pencil)
{
    const WatercolorSurface surface =
        style == VisualStyleId::PencilComic ? sanitizePencil(pencil).surface : sanitizeWatercolor(watercolor).surface;
    return objectKey + 2.f * static_cast<float>(static_cast<int>(surface));
}

} // namespace mh
