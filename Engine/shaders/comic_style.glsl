// What the Comic styles' three lighting shaders share of the scene's settings (Comic.h):
// the highlight's size, the ink that fades with distance, and the dots in the shade.
// Needs MH_STYLE(i), the style block, defined before it.
#ifndef MH_COMIC_STYLE_GLSL
#define MH_COMIC_STYLE_GLSL

// The exponent of the hard highlight (ComicSettings::highlightSize, as its exponent).
float mhComicHighlightPower()
{
    return max(MH_STYLE(2).z, 1.0);
}

// Whether the ink fades at all (ComicSettings::inkFadeStart above 0).
bool mhComicInkFades()
{
    return MH_STYLE(3).x > 0.0;
}

// What a line keeps of its ink at so many metres from the camera: all of it up to the
// start of the fade, none from its end.
float mhComicInkKeep(float metres)
{
    float start = MH_STYLE(3).x;
    if (start <= 0.0)
    {
        return 1.0;
    }
    float end = max(MH_STYLE(3).y, start + 0.001);
    return 1.0 - smoothstep(start, end, metres);
}

// The shade colour of a surface that takes `lit` of a light, under the threshold: the
// flat colour, or, with ComicSettings::halftone, dots of the lit tone on it, on a grid
// turned 45 degrees as a printed one is. A dot fills its cell at the border with the light
// and is gone where no light arrives. pixel is the fragment's place on the screen, height
// the picture's.
vec3 mhComicShadeColour(float lit, float threshold, vec2 pixel, float height)
{
    vec3 shade = MH_STYLE(0).rgb;
    float amount = MH_STYLE(3).z;
    if (amount <= 0.0)
    {
        return shade;
    }
    float cell = max(MH_STYLE(3).w, 2.0);
    // ComicSettings::lineRelative: the dots are as large a part of the screen at every size.
    if (MH_STYLE(2).w > 0.5)
    {
        cell *= height / 1080.0;
    }
    vec2 turned = vec2(pixel.x + pixel.y, pixel.x - pixel.y) * (0.70710678 / cell);
    float fromCentre = length(fract(turned) - 0.5);
    float deep = clamp(1.0 - lit / max(threshold, 0.001), 0.0, 1.0);
    // 0.7071 reaches the corners of the cell.
    float radius = 0.7071 * (1.0 - deep);
    float soft = 0.75 / cell;
    float dotLight = 1.0 - smoothstep(radius - soft, radius + soft, fromCentre);
    return mix(shade, mix(shade, vec3(1.0), dotLight), amount);
}

#endif
