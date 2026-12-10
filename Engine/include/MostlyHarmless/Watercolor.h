#pragma once

#include "MostlyHarmless/SoftToon.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

namespace mh
{

// What the Watercolor comic style (VisualStyleId::WatercolorComic) reads from the scene,
// besides its lights (watercolor.glsl).
// What is done to the colour of a surface before the light, so that it looks painted by
// hand and the marks stay on the surface (watercolor_surface.glsl). A texture of flat
// colours, such as a palette, has nothing for the filter to work on: it is painted by hand
// (docs/watercolor-textures.md).
enum class WatercolorSurface
{
    // The texture as the artist painted it.
    None = 0,
    // The texture goes through a filter that turns its fine noise into flat patches with a
    // brushed border. For textures with detail.
    Wash = 1
};

inline const char* watercolorSurfaceId(WatercolorSurface surface)
{
    switch (surface)
    {
    case WatercolorSurface::Wash:
        return "watercolor";
    default:
        return "none";
    }
}

// False for a name that is neither of the two: out is left as it was.
inline bool watercolorSurfaceFromId(const char* id, WatercolorSurface& out)
{
    if (!id)
    {
        return false;
    }
    for (WatercolorSurface surface : {WatercolorSurface::None, WatercolorSurface::Wash})
    {
        if (std::strcmp(id, watercolorSurfaceId(surface)) == 0)
        {
            out = surface;
            return true;
        }
    }
    return false;
}

struct WatercolorSettings
{
    // How much of the sheet is left unpainted around the picture. 1 is a border of about
    // 7 % of the height of the screen, 2 twice that, and 0 paints up to the edge: no
    // border at all.
    float vignette = 1.f;
    // The pencil strokes in the shade are drawn again every this many seconds, so they
    // shimmer like a drawing redone by hand. 0 keeps the same strokes.
    float hatchInterval = 0.5f;
    // A far surface fades into the sheet, as the air does it: this is the distance, in
    // metres, at which about half of it is gone. 0 fades nothing.
    float fadeDistance = 150.f;
    // What a surface out of the light keeps of that light: the shade is its albedo washed
    // with this colour, so it never goes to black.
    vector3 shade{0.32f, 0.38f, 0.60f};
    // The weight of the pencil strokes in the shade. 0 draws none.
    float hatch = 1.f;
    // The width of the ink line, as a multiple of the usual one (about a pixel of a picture
    // 1080 lines high). 0 draws no line.
    float line = 1.f;
    // The colour of the ink. The line keeps some of the colour under it.
    vector3 ink{0.17f, 0.14f, 0.17f};
    // How far each new drawing lands from the last one: the boil of a picture redrawn by
    // hand. 1 is about half a pixel either way, 0 keeps every border where it is.
    float boil = 1.f;
    // The picture is taken to a new sheet of paper every this many seconds: another grain,
    // other fibres, another brush along the border, with a short fade from one to the next.
    // 0 keeps the same sheet.
    float paperInterval = 2.f;
    // What is done to the colour of every surface of the scene.
    WatercolorSurface surface = WatercolorSurface::None;
};

// Limits every setter and the scene loader hold the settings to.
inline WatercolorSettings sanitizeWatercolor(WatercolorSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const WatercolorSettings defaults;
    settings.vignette = held(settings.vignette, 0.f, 2.f, defaults.vignette);
    settings.hatchInterval = held(settings.hatchInterval, 0.f, 10.f, defaults.hatchInterval);
    settings.fadeDistance = held(settings.fadeDistance, 0.f, 100000.f, defaults.fadeDistance);
    settings.shade.x = held(settings.shade.x, 0.f, 4.f, defaults.shade.x);
    settings.shade.y = held(settings.shade.y, 0.f, 4.f, defaults.shade.y);
    settings.shade.z = held(settings.shade.z, 0.f, 4.f, defaults.shade.z);
    settings.hatch = held(settings.hatch, 0.f, 2.f, defaults.hatch);
    settings.line = held(settings.line, 0.f, 4.f, defaults.line);
    settings.ink.x = held(settings.ink.x, 0.f, 4.f, defaults.ink.x);
    settings.ink.y = held(settings.ink.y, 0.f, 4.f, defaults.ink.y);
    settings.ink.z = held(settings.ink.z, 0.f, 4.f, defaults.ink.z);
    settings.boil = held(settings.boil, 0.f, 4.f, defaults.boil);
    settings.paperInterval = held(settings.paperInterval, 0.f, 60.f, defaults.paperInterval);
    if (settings.surface != WatercolorSurface::Wash)
    {
        settings.surface = WatercolorSurface::None;
    }
    return settings;
}

// The settings as the lighting shader takes them (lighting_watercolor.frag), in the block
// the Soft toon style uses for its own: v[0].x is 0 (the Pencil comic style, which shares
// the shader, puts its number of tones there: Pencil.h), v[0].y the hatch
// interval, v[0].z the fade distance, v[0].w the weight of the strokes, v[1] the shade
// colour and the width of the line, v[2] the colour of the ink and the boil.
inline StyleBlock buildStyleBlock(const WatercolorSettings& settings)
{
    const WatercolorSettings clean = sanitizeWatercolor(settings);
    StyleBlock block;
    block.v[0][1] = clean.hatchInterval;
    block.v[0][2] = clean.fadeDistance;
    block.v[0][3] = clean.hatch;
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

// What a G-buffer shader of the style takes for each draw, in the one number it has room
// for (watercolor_surface.glsl): the key of the object, 0 to 1, plus 2 for each step of
// the surface of the scene.
inline float watercolorSurfaceCode(float objectKey, const WatercolorSettings& settings)
{
    return objectKey + 2.f * static_cast<float>(static_cast<int>(sanitizeWatercolor(settings).surface));
}

// What the last pass of the frame takes (watercolor_paper.glsl), in the one number it has
// room for: 0 under another style, which leaves the picture as it is. Otherwise 1 plus the
// vignette, so the paper is there with no border at all too, and on top of that, in steps
// of 4, which sheet the picture is on (64 of them, in turn) and how far it has come onto it
// (32 steps of a fade of 0.4 s). time is the renderer's clock, in seconds.
inline float watercolorSheet(bool watercolorStyle, const WatercolorSettings& settings, float time)
{
    if (!watercolorStyle)
    {
        return 0.f;
    }
    const WatercolorSettings clean = sanitizeWatercolor(settings);
    // One sheet for good: the first, fully arrived.
    float sheetPage = 0.f;
    float arrived = 31.f;
    if (clean.paperInterval > 0.f && time > 0.f)
    {
        const float sheets = time / clean.paperInterval;
        const float whole = std::floor(sheets);
        const float into = (sheets - whole) * clean.paperInterval;
        sheetPage = std::fmod(whole, 64.f);
        arrived = std::floor(std::min(into / 0.4f, 1.f) * 31.f + 0.5f);
    }
    return 4.f * (32.f * sheetPage + arrived) + 1.f + clean.vignette;
}

} // namespace mh
