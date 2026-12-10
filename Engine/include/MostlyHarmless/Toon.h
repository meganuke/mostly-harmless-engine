#pragma once

#include "MostlyHarmless/SoftToon.h"
#include "MostlyHarmless/Vector3.h"
#include "MostlyHarmless/VisualStyle.h"

namespace mh
{

// What the Toon style (VisualStyleId::Toon) reads from the scene, besides its lights
// (lighting_toon.frag). The style lights a surface in bands: full where it faces the light,
// a middle tone where the light grazes it, and nothing where it faces away, with a
// hard-edged highlight and a rim along its silhouette.
struct ToonSettings
{
    // How much light a surface must take to be in the full band, and in the middle one:
    // 0 is none, 1 a surface that faces a light with nothing in the way.
    float litThreshold = 0.45f;
    float midThreshold = 0.12f;
    // What the middle band keeps of the full one.
    float midTone = 0.55f;
    // How bright the lit bands are, over all.
    float brightness = 0.45f;
    // What a surface below the middle band keeps of each light: its albedo times this
    // colour. Black: the band is as dark as the ambient light leaves it.
    vector3 shade{0.f, 0.f, 0.f};
    // How bright the hard highlight is, as a multiple of the material's specular. 0 draws none.
    float highlight = 1.f;
    // How bright the rim is, as a multiple of the material's own. 0 draws none.
    float rim = 1.f;
    // How large the hard highlight is, as a multiple of the usual one (across). 2 is twice
    // as wide a spot.
    float highlightSize = 1.f;
    // How far the rim reaches in from the silhouette, as a multiple of the usual one.
    float rimWidth = 1.f;
};

// The exponents of the highlight at a size of 1 and of the rim at a width of 1.
constexpr float kToonHighlightPower = 48.f;
constexpr float kToonRimPower = 3.5f;

// Limits every setter and the scene loader hold the settings to.
inline ToonSettings sanitizeToon(ToonSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const ToonSettings defaults;
    settings.litThreshold = held(settings.litThreshold, 0.f, 1.f, defaults.litThreshold);
    settings.midThreshold = held(settings.midThreshold, 0.f, 1.f, defaults.midThreshold);
    // The middle band lies below the full one.
    if (settings.midThreshold > settings.litThreshold)
    {
        settings.midThreshold = settings.litThreshold;
    }
    settings.midTone = held(settings.midTone, 0.f, 1.f, defaults.midTone);
    settings.brightness = held(settings.brightness, 0.f, 4.f, defaults.brightness);
    settings.shade.x = held(settings.shade.x, 0.f, 4.f, defaults.shade.x);
    settings.shade.y = held(settings.shade.y, 0.f, 4.f, defaults.shade.y);
    settings.shade.z = held(settings.shade.z, 0.f, 4.f, defaults.shade.z);
    settings.highlight = held(settings.highlight, 0.f, 4.f, defaults.highlight);
    settings.rim = held(settings.rim, 0.f, 4.f, defaults.rim);
    settings.highlightSize = held(settings.highlightSize, 0.1f, 8.f, defaults.highlightSize);
    settings.rimWidth = held(settings.rimWidth, 0.1f, 8.f, defaults.rimWidth);
    return settings;
}

// The settings as the lighting shader takes them (lighting_toon.frag): v[0] is the shade
// colour and the full band's threshold, v[1] the middle band's threshold and tone, the
// brightness and the highlight, v[2].x the rim, v[2].y the highlight's exponent and v[2].z
// the rim's. A spot twice as wide across is the exponent over four; a rim twice as wide,
// the exponent over two.
inline StyleBlock buildStyleBlock(const ToonSettings& settings)
{
    const ToonSettings clean = sanitizeToon(settings);
    StyleBlock block;
    block.v[0][0] = clean.shade.x;
    block.v[0][1] = clean.shade.y;
    block.v[0][2] = clean.shade.z;
    block.v[0][3] = clean.litThreshold;
    block.v[1][0] = clean.midThreshold;
    block.v[1][1] = clean.midTone;
    block.v[1][2] = clean.brightness;
    block.v[1][3] = clean.highlight;
    block.v[2][0] = clean.rim;
    block.v[2][1] = kToonHighlightPower / (clean.highlightSize * clean.highlightSize);
    block.v[2][2] = kToonRimPower / clean.rimWidth;
    return block;
}

} // namespace mh
