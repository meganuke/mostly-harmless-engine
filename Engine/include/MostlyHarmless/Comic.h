#pragma once

#include "MostlyHarmless/SoftToon.h"
#include "MostlyHarmless/Vector3.h"
#include "MostlyHarmless/VisualStyle.h"

namespace mh
{

// What the Comic and Comic (no normal) styles (VisualStyleId::Comic, ComicNoNormal) read
// from the scene, besides their lights (lighting_comic.frag). The styles draw a surface in
// two flat tones, in the light and out of it, with a hard border between them, a black ink
// line on silhouettes and creases, and a hard-edged highlight.
struct ComicSettings
{
    // Where the two tones meet: 0 is a surface that faces away from the light, 1 one that
    // faces it, 0.5 one the light grazes. A shadow pushes a surface toward 0.
    float threshold = 0.52f;
    // What a surface out of the light keeps of that light: its albedo times this colour.
    vector3 shade{0.22f, 0.22f, 0.22f};
    // The colour of the ink line.
    vector3 ink{0.02f, 0.02f, 0.02f};
    // The width of the ink line, as a multiple of the usual one (one to two pixels, by the
    // material's roughness). 0 draws no line.
    float line = 1.f;
    // How readily a crease or a step in depth gets a line. 1 is the usual; 2 draws a line
    // where the change is half as large, 0.5 only where it is twice as large.
    float detail = 1.f;
    // How bright the hard highlight is, as a multiple of the material's specular. 0 draws none.
    float highlight = 1.f;
    // Off: the line's width is in pixels, so it is a thinner part of the picture at 4K than
    // at 1080p. On: it is that many pixels of a picture 1080 high, and as wide a part of
    // the screen at every resolution.
    bool lineRelative = false;
    // How large the hard highlight is, as a multiple of the usual one (across).
    float highlightSize = 1.f;
    // From how many metres the ink line starts to fade, and from how many it is gone. 0: it
    // never fades. A line of fixed width on a far crowd turns it into a black mass; this
    // lets the far ones go without their lines. The end is held at or past the start.
    float inkFadeStart = 0.f;
    float inkFadeEnd = 0.f;
    // Dots in the shade, as a print's halftone: 0 is the flat shade colour, 1 dots of the
    // lit tone on it, as large as their cell where the shade meets the light and gone where
    // no light arrives.
    float halftone = 0.f;
    // The side of a dot's cell, in pixels (of a picture 1080 high with lineRelative).
    float halftoneSize = 6.f;
};

// The highlight's exponent at a size of 1.
constexpr float kComicHighlightPower = 64.f;

// Limits every setter and the scene loader hold the settings to.
inline ComicSettings sanitizeComic(ComicSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const ComicSettings defaults;
    settings.threshold = held(settings.threshold, 0.f, 1.f, defaults.threshold);
    settings.shade.x = held(settings.shade.x, 0.f, 4.f, defaults.shade.x);
    settings.shade.y = held(settings.shade.y, 0.f, 4.f, defaults.shade.y);
    settings.shade.z = held(settings.shade.z, 0.f, 4.f, defaults.shade.z);
    settings.ink.x = held(settings.ink.x, 0.f, 4.f, defaults.ink.x);
    settings.ink.y = held(settings.ink.y, 0.f, 4.f, defaults.ink.y);
    settings.ink.z = held(settings.ink.z, 0.f, 4.f, defaults.ink.z);
    settings.line = held(settings.line, 0.f, 4.f, defaults.line);
    settings.detail = held(settings.detail, 0.1f, 10.f, defaults.detail);
    settings.highlight = held(settings.highlight, 0.f, 4.f, defaults.highlight);
    settings.highlightSize = held(settings.highlightSize, 0.1f, 8.f, defaults.highlightSize);
    settings.inkFadeStart = held(settings.inkFadeStart, 0.f, 100000.f, defaults.inkFadeStart);
    settings.inkFadeEnd = held(settings.inkFadeEnd, 0.f, 100000.f, defaults.inkFadeEnd);
    if (settings.inkFadeEnd < settings.inkFadeStart)
    {
        settings.inkFadeEnd = settings.inkFadeStart;
    }
    settings.halftone = held(settings.halftone, 0.f, 1.f, defaults.halftone);
    settings.halftoneSize = held(settings.halftoneSize, 2.f, 64.f, defaults.halftoneSize);
    return settings;
}

// The settings as the lighting shader takes them (lighting_comic.frag): v[0] is the shade
// colour and the threshold, v[1] the ink colour and the line, v[2].x the detail, v[2].y the
// highlight, v[2].z the highlight's exponent and v[2].w whether the line follows the screen's
// height; v[3] is where the ink's fade starts and ends, the halftone and its cell
// (comic_style.glsl).
inline StyleBlock buildStyleBlock(const ComicSettings& settings)
{
    const ComicSettings clean = sanitizeComic(settings);
    StyleBlock block;
    block.v[0][0] = clean.shade.x;
    block.v[0][1] = clean.shade.y;
    block.v[0][2] = clean.shade.z;
    block.v[0][3] = clean.threshold;
    block.v[1][0] = clean.ink.x;
    block.v[1][1] = clean.ink.y;
    block.v[1][2] = clean.ink.z;
    block.v[1][3] = clean.line;
    block.v[2][0] = clean.detail;
    block.v[2][1] = clean.highlight;
    block.v[2][2] = kComicHighlightPower / (clean.highlightSize * clean.highlightSize);
    block.v[2][3] = clean.lineRelative ? 1.f : 0.f;
    block.v[3][0] = clean.inkFadeStart;
    block.v[3][1] = clean.inkFadeEnd;
    block.v[3][2] = clean.halftone;
    block.v[3][3] = clean.halftoneSize;
    return block;
}

inline bool visualStyleIsComic(VisualStyleId id)
{
    return id == VisualStyleId::Comic || id == VisualStyleId::ComicNoNormal;
}

} // namespace mh
