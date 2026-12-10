#pragma once

#include "MostlyHarmless/Fog.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>

namespace mh
{

// The scene's light shafts: the sun lighting the air, in beams where it passes between what
// casts a shadow. A half-resolution pass walks the view ray of each pixel, from the camera to
// the surface or to `distance`, in kLightShaftSteps steps, and asks the sun's shadow cascades
// at each step whether the light reaches that point (light_shafts.glsl); what it does is
// scattered toward the camera. A full-resolution pass brings that up to the picture without
// crossing the edges of what is in front, and adds it, after the scene's fog and before the
// transparent draws. The beams come from the shadow maps, not from the sun on screen: they
// fall between trees and through windows with the sun behind the camera too.
//
// The air the beams light is `density` per metre, and the scene's fog shapes it: under a
// height fog it thickens and thins with the fog's own height, and any fog hides what
// scatters behind it as it hides a surface. Looking toward the sun the air is brighter, as
// much as `anisotropy` makes it (a Henyey-Greenstein lobe, 0 the same every way). The shafts
// add light and do not darken what is behind them.
//
// Only the sun casts them: the first directional light with shadow maps, the one the screen
// mask is drawn for. A sun with no shadow has none.
struct LightShaftSettings
{
    bool enabled = false;
    // How much of the sun's light the air scatters, times the light's colour and intensity.
    float intensity = 1.f;
    // Per metre: how thick the air is. Beams fade with the distance by it too.
    float density = 0.004f;
    // Metres: the farthest from the camera the air is lit.
    float distance = 50.f;
    // 0 to 0.95: how much brighter the air is toward the sun than across it.
    float anisotropy = 0.5f;
};

constexpr int kLightShaftSteps = 24;

inline LightShaftSettings sanitizeLightShafts(LightShaftSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const LightShaftSettings defaults;
    settings.intensity = held(settings.intensity, 0.f, 16.f, defaults.intensity);
    settings.density = held(settings.density, 0.f, 1.f, defaults.density);
    settings.distance = held(settings.distance, 1.f, 500.f, defaults.distance);
    settings.anisotropy = held(settings.anisotropy, 0.f, 0.95f, defaults.anisotropy);
    return settings;
}

constexpr int kLightShaftBlockVectors = 4;

// What the shaders read (light_shafts.glsl), four vec4:
//   0  xyz = unit vector toward the sun, w = the first map of its cascades (slot * 6)
//   1  rgb = the sun's colour times its intensity and the shafts' intensity, w = density
//   2  x = distance, y = anisotropy, z = steps, w = 1 when the air follows the fog's height
//   3  xyz = the camera's position, w = the number of the frame that turns the step noise
//      (shadowFilterPhase: 0 while nothing averages frames)
// Shafts that are off, or a scene with no sun that casts, are all zeros: the renderer skips
// the passes (lightShaftsOn).
struct LightShaftBlock
{
    float v[kLightShaftBlockVectors][4]{};
};

// sun is the index of the sun in lights (firstDirectionalShadowIndex), slot its shadow slot.
// fog is the scene's fog: a height fog shapes the air.
inline LightShaftBlock buildLightShaftBlock(
    const LightShaftSettings& settings,
    const FogSettings& fog,
    const LightData* lights,
    int count,
    int sun,
    int slot,
    const vector3& camera,
    float phase)
{
    LightShaftBlock block;
    if (!settings.enabled || !lights || sun < 0 || sun >= count || slot < 0)
    {
        return block;
    }
    const LightShaftSettings shafts = sanitizeLightShafts(settings);
    const LightData& light = lights[sun];
    if (light.direction.lengthSquared() < 0.0001f || shafts.intensity <= 0.f || shafts.density <= 0.f)
    {
        return block;
    }
    const vector3 toward = (light.direction * -1.f).normalized();
    block.v[0][0] = toward.x;
    block.v[0][1] = toward.y;
    block.v[0][2] = toward.z;
    // The shaders find a light's maps at slot * 6 + face (Render/ShadowMaps.h, kShadowFaces).
    block.v[0][3] = static_cast<float>(slot * 6);
    const float strength = light.intensity * shafts.intensity;
    block.v[1][0] = light.color.x * strength;
    block.v[1][1] = light.color.y * strength;
    block.v[1][2] = light.color.z * strength;
    block.v[1][3] = shafts.density;
    block.v[2][0] = shafts.distance;
    block.v[2][1] = shafts.anisotropy;
    block.v[2][2] = static_cast<float>(kLightShaftSteps);
    block.v[2][3] = fog.enabled && fog.mode == FogMode::Height ? 1.f : 0.f;
    block.v[3][0] = camera.x;
    block.v[3][1] = camera.y;
    block.v[3][2] = camera.z;
    block.v[3][3] = phase;
    return block;
}

// True when the block asks for the passes.
inline bool lightShaftsOn(const LightShaftBlock& block)
{
    return block.v[1][3] > 0.f && block.v[2][2] > 0.f;
}

} // namespace mh
