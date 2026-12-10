#pragma once

#include "MostlyHarmless/Vector3.h"

#include <algorithm>

namespace mh
{

// What the Soft toon style (VisualStyleId::SoftToon) reads from the scene, besides its
// lights. The style draws a surface in two tones, in the light and out of it, with a soft
// edge between them, and a surface out of the light keeps a colour instead of going black.
//
// How hard that edge is belongs to the material: its Cel, from 0 to 1, which is the value
// the Toon style calls Rim (the roughness slot). At 0 the surface is lit like any matte
// surface, by the angle it meets the light at, which suits ground, walls and props. At 1
// it has the two flat tones of a drawn character. A scene mixes both.
struct SoftToonSettings
{
    // What a surface out of a directional light keeps of that light. In shade a surface
    // is its albedo times this, so a white robe goes to this colour and nothing goes to
    // black. Only directional lights leave it: a point light or a spot adds nothing where
    // it does not reach.
    vector3 shade{0.60f, 0.60f, 0.78f};
    // Where the two tones meet on a Cel 1 material: 0 is a surface that faces away from
    // the light, 1 one that faces it, 0.5 one the light grazes.
    float threshold = 0.5f;
    // Half the width of the edge between the tones on a Cel 1 material, on that scale.
    float edge = 0.04f;
    // Light added where a Cel 1 surface turns away from the camera, as a share of its
    // albedo. A Cel 0 material has none.
    float rim = 0.2f;
    // The ink line around a drawn surface (outline_hull.glsl). ink is what the albedo
    // under the line is multiplied by, so the line takes the colour of what it outlines.
    vector3 ink{0.22f, 0.18f, 0.28f};
    // The width of the line on a Cel 1 material, in pixels of a picture 1080 lines high.
    // A material's line is this times its Cel, so a Cel 0 material has none, and 0 here
    // turns every line off.
    float line = 2.f;
};

// A line thinner than this is not drawn.
constexpr float kSoftToonLineMin = 0.05f;

// Limits every setter and the scene loader hold the settings to.
inline SoftToonSettings sanitizeSoftToon(SoftToonSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const SoftToonSettings defaults;
    settings.shade.x = held(settings.shade.x, 0.f, 4.f, defaults.shade.x);
    settings.shade.y = held(settings.shade.y, 0.f, 4.f, defaults.shade.y);
    settings.shade.z = held(settings.shade.z, 0.f, 4.f, defaults.shade.z);
    settings.threshold = held(settings.threshold, 0.f, 1.f, defaults.threshold);
    settings.edge = held(settings.edge, 0.001f, 0.5f, defaults.edge);
    settings.rim = held(settings.rim, 0.f, 4.f, defaults.rim);
    settings.ink.x = held(settings.ink.x, 0.f, 4.f, defaults.ink.x);
    settings.ink.y = held(settings.ink.y, 0.f, 4.f, defaults.ink.y);
    settings.ink.z = held(settings.ink.z, 0.f, 4.f, defaults.ink.z);
    settings.line = held(settings.line, 0.f, 16.f, defaults.line);
    return settings;
}

// The settings as the lighting shader takes them (lighting_soft_toon.frag): v[0] is the
// shade colour and the rim, v[1] the threshold and the edge. The Watercolor comic style
// puts its own settings in the same block and uses the third vector (Watercolor.h).
constexpr int kStyleBlockVectors = 4;
struct StyleBlock
{
    float v[kStyleBlockVectors][4]{};
};

inline StyleBlock buildStyleBlock(const SoftToonSettings& settings)
{
    const SoftToonSettings clean = sanitizeSoftToon(settings);
    StyleBlock block;
    block.v[0][0] = clean.shade.x;
    block.v[0][1] = clean.shade.y;
    block.v[0][2] = clean.shade.z;
    block.v[0][3] = clean.rim;
    block.v[1][0] = clean.threshold;
    block.v[1][1] = clean.edge;
    return block;
}

} // namespace mh
