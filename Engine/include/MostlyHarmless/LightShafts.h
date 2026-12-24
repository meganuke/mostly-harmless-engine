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
// The sun that casts them is the first directional light with shadow maps, the one the
// screen mask is drawn for. A sun with no shadow has none.
//
// A point or a spot light lights the air too when its own `shafts` is over 0
// (LightData::shafts): the part of each ray inside the light's reach is walked in
// kLightShaftLocalSteps steps, each taking the light as a surface there would (its fall with
// the distance and its cone) and, when the light casts a shadow, asking its map. A light with
// no shadow lights the air all round it. The kLightShaftLights nearest of a frame do.
//
// The same march takes the light of the scene's fog away where that light does not reach
// (FogSettings::shadow): the fog's pass has already added the fog in full, so the march
// subtracts, and the pass that adds the shafts never takes more than the fog gave. And it
// gives the fog the light of the point and spot lights round them (FogSettings::lightGlow),
// each with its shadow, walked as the lights that light the air are: the lights that light
// the air, and the nearest of the others in the places of the kLightShaftLights those
// leave. A light that lights the air is walked whether the fog asks for its glow or not.
//
// The march writes a second picture, the fog's own: what it took from the fog and gave it
// along each ray, and how much of the ray's end the fog covered there. The transparent
// draws and the liquids, which fog themselves, read it to take the share of the fog in
// front of them (fog.glsl, mhFogLit).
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
// The point and spot lights that light the air in one frame, and the steps of each.
constexpr int kLightShaftLights = 6;
constexpr int kLightShaftLocalSteps = 12;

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

constexpr int kLightShaftBlockVectors = 8;
// Added to the steps of a point or spot light in the block's last number: the sun's maps
// shade the fog's glow. More than the steps can be.
constexpr int kLightShaftGlowShade = 64;

// What the shaders read (light_shafts.glsl), eight vec4:
//   0  xyz = unit vector toward the sun, w = the first map of its cascades (slot * 6), or
//      -1 with no sun that casts
//   1  rgb = the sun's colour times its intensity and the shafts' intensity (zeros when the
//      shafts are off), w = density (0 when the shafts are off)
//   2  x = distance, y = anisotropy, z = steps, w = 1 when the air follows the fog's height
//   3  xyz = the camera's position, w = the number of the frame that turns the step noise
//      (shadowFilterPhase: 0 while nothing averages frames)
//   4  the indices, in the frame's lights, of the first four point and spot lights that
//      light the air or the fog (those that light the air first), -1 where there is none
//   5  xy = the indices of the fifth and sixth, z = 1 + the index of the sky occluder's map
//      (0 with none, or when the fog takes no shade), w = FogSettings::shadow when the fog
//      is on and something can shade it, else 0
//   6  how much of each of the first four the air scatters: LightData::shafts times the
//      shafts' intensity, 0 for a light that lights the fog alone
//   7  xy = the same for the fifth and sixth, z = FogSettings::lightGlow when the fog is on
//      and a light is listed, else 0, w = the steps of a point or spot light, plus
//      kLightShaftGlowShade when the sun's maps shade the fog's glow (the glow's light is
//      that sun)
// With nothing to march the block is all zeros: the renderer skips the passes
// (lightShaftsOn).
struct LightShaftBlock
{
    float v[kLightShaftBlockVectors][4]{};
};

// sun is the index of the sun in lights (firstDirectionalShadowIndex) and slot its shadow
// slot, both -1 with no sun that casts. skyMap is the index of the sky occluder's shadow
// map, or -1 (the sky block's 3 a, less one). fog is the scene's fog: a height fog shapes the
// air, and its `shadow` asks for the fog's shade.
inline LightShaftBlock buildLightShaftBlock(
    const LightShaftSettings& settings,
    const FogSettings& fog,
    const LightData* lights,
    int count,
    int sun,
    int slot,
    int skyMap,
    const vector3& camera,
    float phase)
{
    LightShaftBlock block;
    if (!lights || count <= 0)
    {
        return block;
    }
    const LightShaftSettings shafts = sanitizeLightShafts(settings);
    const bool air = settings.enabled && shafts.intensity > 0.f && shafts.density > 0.f;
    const bool sunCasts = sun >= 0 && sun < count && slot >= 0 && lights[sun].direction.lengthSquared() >= 0.0001f;

    // The fog's shade: its glow by the sun's maps, when the glow is that sun's (the fog
    // takes the first directional light that is not the sky occluder, buildFogBlock), and
    // the rest of its colour by the sky occluder's map.
    const FogSettings mist = sanitizeFog(fog);
    bool glowShade = false;
    if (fog.enabled && mist.shadow > 0.f && mist.sunGlow > 0.f && sunCasts)
    {
        for (int i = 0; i < count; ++i)
        {
            const LightData& light = lights[i];
            if (light.type != LightType::Directional || light.skyOccluder || light.direction.lengthSquared() < 0.0001f)
            {
                continue;
            }
            glowShade = i == sun;
            break;
        }
    }
    const bool skyShade = fog.enabled && mist.shadow > 0.f && skyMap >= 0;
    const bool shade = glowShade || skyShade;

    // The point and spot lights the march walks, the nearest first as the frame has them:
    // those that light the air, and then, with the fog's lightGlow, the others in the places
    // the first leave. So the lights that light the air are the same ones whatever the fog
    // asks for.
    const float fogGlow = fog.enabled ? mist.lightGlow : 0.f;
    int local[kLightShaftLights];
    int locals = 0;
    for (int pass = 0; pass < 2; ++pass)
    {
        if (pass == 0 ? !air : !(fogGlow > 0.f))
        {
            continue;
        }
        for (int i = 0; i < count && locals < kLightShaftLights; ++i)
        {
            const LightData& light = lights[i];
            if (light.type == LightType::Directional || light.skyOccluder || !(light.intensity > 0.f) || !(light.range > 0.f))
            {
                continue;
            }
            const bool lightsAir = air && clampLightShafts(light.shafts) > 0.f;
            if (lightsAir == (pass == 0))
            {
                local[locals++] = i;
            }
        }
    }

    const bool sunShafts = air && sunCasts;
    if (!sunShafts && !shade && locals == 0)
    {
        return block;
    }
    block.v[0][3] = -1.f;
    if (sunCasts)
    {
        const LightData& light = lights[sun];
        const vector3 toward = (light.direction * -1.f).normalized();
        block.v[0][0] = toward.x;
        block.v[0][1] = toward.y;
        block.v[0][2] = toward.z;
        // The shaders find a light's maps at slot * 6 + face (Render/ShadowMaps.h, kShadowFaces).
        block.v[0][3] = static_cast<float>(slot * 6);
        if (sunShafts)
        {
            const float strength = light.intensity * shafts.intensity;
            block.v[1][0] = light.color.x * strength;
            block.v[1][1] = light.color.y * strength;
            block.v[1][2] = light.color.z * strength;
        }
    }
    block.v[1][3] = air ? shafts.density : 0.f;
    block.v[2][0] = shafts.distance;
    block.v[2][1] = shafts.anisotropy;
    block.v[2][2] = static_cast<float>(kLightShaftSteps);
    block.v[2][3] = fog.enabled && fog.mode == FogMode::Height ? 1.f : 0.f;
    block.v[3][0] = camera.x;
    block.v[3][1] = camera.y;
    block.v[3][2] = camera.z;
    block.v[3][3] = phase;
    for (int n = 0; n < kLightShaftLights; ++n)
    {
        const int row = n < 4 ? 0 : 1;
        const int column = n < 4 ? n : n - 4;
        block.v[4 + row][column] = n < locals ? static_cast<float>(local[n]) : -1.f;
        block.v[6 + row][column] = n < locals && air ? clampLightShafts(lights[local[n]].shafts) * shafts.intensity : 0.f;
    }
    block.v[5][2] = skyShade ? static_cast<float>(skyMap + 1) : 0.f;
    block.v[5][3] = shade ? mist.shadow : 0.f;
    block.v[7][2] = locals > 0 ? fogGlow : 0.f;
    block.v[7][3] = static_cast<float>(kLightShaftLocalSteps + (glowShade ? kLightShaftGlowShade : 0));
    return block;
}

// True when the block asks for the passes.
inline bool lightShaftsOn(const LightShaftBlock& block)
{
    return block.v[2][2] > 0.f;
}

// True when the march of this block changes the fog: the frame has the fog's own picture.
inline bool lightShaftsFogPicture(const LightShaftBlock& block)
{
    return lightShaftsOn(block) && (block.v[5][3] > 0.f || block.v[7][2] > 0.f);
}

// False when neither the shafts nor the fog ask the march for anything: a renderer need
// not build the block.
inline bool lightShaftsWanted(const LightShaftSettings& settings, const FogSettings& fog)
{
    return settings.enabled || (fog.enabled && (fog.shadow > 0.f || fog.lightGlow > 0.f));
}

} // namespace mh
