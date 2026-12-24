#pragma once

#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Sky.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>
#include <cstring>
#include <initializer_list>

namespace mh
{

// The scene's fog: what lies far from the camera fades into a colour. It covers everything
// the camera sees: the lit surfaces (one pass after the light and its reflections), the
// background, and what is drawn after them, transparent surfaces, particles, water and
// sprites, each in its own shader (fog.glsl). Not the reactive fog, which is a volume of
// its own (ReactiveFog.h).
//
// Four ways to thicken with distance. The first three are Unity's, with Unity's numbers,
// so the fog of a Unity scene comes in with its values; like Unity they measure the depth
// along the camera's view and leave the background clear:
//   Linear              none before start, all of it at end
//   Exponential         1 - e^(-density d)
//   ExponentialSquared  1 - e^(-(density d)^2)
// Height is the fog of the open air: density at the height `height`, thinning upward and
// thickening downward by e^(-heightFalloff h), integrated along the ray from `start`
// metres on. It reaches the background too, so the horizon goes into the fog while the
// sky overhead stays clear.
enum class FogMode
{
    Linear = 1,
    Exponential = 2,
    ExponentialSquared = 3,
    Height = 4
};

inline const char* fogModeId(FogMode mode)
{
    switch (mode)
    {
    case FogMode::Linear:
        return "linear";
    case FogMode::Exponential:
        return "exponential";
    case FogMode::ExponentialSquared:
        return "exponentialSquared";
    default:
        return "height";
    }
}

// False for a name that is none of the four: out is left as it was.
inline bool fogModeFromId(const char* id, FogMode& out)
{
    if (!id)
    {
        return false;
    }
    for (FogMode mode : {FogMode::Linear, FogMode::Exponential, FogMode::ExponentialSquared, FogMode::Height})
    {
        if (std::strcmp(id, fogModeId(mode)) == 0)
        {
            out = mode;
            return true;
        }
    }
    return false;
}

struct FogSettings
{
    bool enabled = false;
    FogMode mode = FogMode::Height;
    // Linear. With skyColor and a scene sky that is on, a tint: the fog takes the sky's
    // colour along each direction (the picture's light, or the three colours) times this;
    // below the horizon, the sky at the horizon of that heading, since the sky lights the
    // fog and the ground does not. Otherwise the fog's colour.
    vector3 color{1.f, 1.f, 1.f};
    bool skyColor = true;
    // Per metre: Exponential, ExponentialSquared, and Height at its `height`.
    float density = 0.02f;
    // Metres. Linear: where the fog begins and where it is whole. Height: no fog nearer
    // than start; end is not used.
    float start = 0.f;
    float end = 300.f;
    // Height only: the world height where the density is `density`, and how fast it thins
    // above it, per metre (0: the same everywhere).
    float height = 0.f;
    float heightFalloff = 0.1f;
    // The most the fog covers, 0 to 1. Below 1 the farthest things still show through.
    float maxOpacity = 1.f;
    // Looking toward the sun (the first directional light) the fog brightens with its
    // colour: this much of the light, in a lobe as narrow as sunGlowFocus makes it. 0: none.
    float sunGlow = 0.5f;
    float sunGlowFocus = 8.f;
    // 0 to 1: how much of its light the fog loses where that light does not reach. The
    // sun's glow where the sun is hidden, by the sun's shadow maps, and the rest of the
    // colour where the sky is blocked, when the scene's sky asks for occlusion. 0, the
    // default: the fog has its colour everywhere. The light shafts' march takes it away
    // (LightShafts.h), as far from the camera as the shafts' `distance`.
    float shadow = 0.f;
    // How much of the light of the point and spot lights the fog takes round them, each
    // with its own shadow: a lamp in the fog has a glow about it, and what stands between
    // the lamp and the fog leaves its shade in it. 0, the default: none. 1: what a fog
    // that sends the light on the same every way would show, a quarter of what a white
    // surface facing the lamp shows where the fog covers all. The same march adds it, as far
    // from the camera as the shafts' `distance`, for kLightShaftLights lights of the frame:
    // the nearest that light the air, and then the nearest of the others. It shows before
    // a background too, which a fog that is not Height leaves clear of its own colour.
    float lightGlow = 0.f;
};

// Limits every setter and the scene loader hold the settings to.
inline FogSettings sanitizeFog(FogSettings settings)
{
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    const FogSettings defaults;
    if (settings.mode != FogMode::Linear && settings.mode != FogMode::Exponential &&
        settings.mode != FogMode::ExponentialSquared)
    {
        settings.mode = FogMode::Height;
    }
    settings.color.x = held(settings.color.x, 0.f, 16.f, defaults.color.x);
    settings.color.y = held(settings.color.y, 0.f, 16.f, defaults.color.y);
    settings.color.z = held(settings.color.z, 0.f, 16.f, defaults.color.z);
    settings.density = held(settings.density, 0.f, 10.f, defaults.density);
    settings.start = held(settings.start, 0.f, 100000.f, defaults.start);
    settings.end = held(settings.end, 0.f, 100000.f, defaults.end);
    settings.height = held(settings.height, -100000.f, 100000.f, defaults.height);
    settings.heightFalloff = held(settings.heightFalloff, 0.f, 10.f, defaults.heightFalloff);
    settings.maxOpacity = held(settings.maxOpacity, 0.f, 1.f, defaults.maxOpacity);
    settings.sunGlow = held(settings.sunGlow, 0.f, 16.f, defaults.sunGlow);
    settings.sunGlowFocus = held(settings.sunGlowFocus, 1.f, 256.f, defaults.sunGlowFocus);
    settings.shadow = held(settings.shadow, 0.f, 1.f, defaults.shadow);
    settings.lightGlow = held(settings.lightGlow, 0.f, 8.f, defaults.lightGlow);
    return settings;
}

constexpr int kFogBlockVectors = 19;

// What the shaders read (fog.glsl), nineteen vec4:
//   0      x = mode (0 off, else FogMode), y = density, z = start, w = end
//   1      rgb = colour, a = where the colour comes from: 0 the colour alone, 1 times the
//          sky's three colours, 2 times the sky picture's light
//   2      x = height, y = heightFalloff, z = maxOpacity, w = 1 when the background fogs
//   3      xyz = the camera's position, w = cosine of the sky picture's turn
//   4      xyz = the camera's forward, unit, w = sine of that turn
//   5      xyz = unit vector toward the sun (zero without a sun or a glow), w = sunGlowFocus
//   6      rgb = the sun glow's colour: the light's colour times its intensity and sunGlow,
//          a = 1 when the frame has the fog's own picture (setFogPicture), else 0
//   7..9   the sky's zenith, horizon and ground (Sky.h, times its intensity)
//   10..18 the sky picture's nine harmonics, times its intensity (SkyImageInfo)
// A fog that is off is all zeros.
struct FogBlock
{
    float v[kFogBlockVectors][4]{};
};

// The fog's own picture: what the light shafts' march took from the fog along each pixel's
// ray, or gave it (its shade, and the light of the point and spot lights), which a draw in
// front of what the march saw reads to take its share (fog.glsl, mhFogLit). A renderer says
// here whether this frame has one, in the block its transparent draws and liquids read.
inline void setFogPicture(FogBlock& block, bool has)
{
    block.v[6][3] = has && block.v[0][0] > 0.5f ? 1.f : 0.f;
}

// sky is this frame's sky block, filled for its picture (fillSkyImage). camera and forward
// are the camera's position and unit view direction. lights is the frame's light list: the
// first directional light that is not the sky occluder is the sun, as for the sky.
inline FogBlock buildFogBlock(
    const FogSettings& settings,
    const SkyBlock& sky,
    const LightData* lights,
    int count,
    const vector3& camera,
    const vector3& forward)
{
    FogBlock block;
    if (!settings.enabled)
    {
        return block;
    }
    const FogSettings fog = sanitizeFog(settings);
    block.v[0][0] = static_cast<float>(static_cast<int>(fog.mode));
    block.v[0][1] = fog.density;
    block.v[0][2] = fog.start;
    // Linear needs some room between the two ends.
    block.v[0][3] = fog.end > fog.start + 0.001f ? fog.end : fog.start + 0.001f;
    block.v[1][0] = fog.color.x;
    block.v[1][1] = fog.color.y;
    block.v[1][2] = fog.color.z;
    const bool skyOn = sky.v[0][3] > 0.5f;
    block.v[1][3] = (!fog.skyColor || !skyOn) ? 0.f : (sky.v[9][0] > 0.5f ? 2.f : 1.f);
    block.v[2][0] = fog.height;
    block.v[2][1] = fog.heightFalloff;
    block.v[2][2] = fog.maxOpacity;
    block.v[2][3] = fog.mode == FogMode::Height ? 1.f : 0.f;
    block.v[3][0] = camera.x;
    block.v[3][1] = camera.y;
    block.v[3][2] = camera.z;
    block.v[3][3] = sky.v[10][0];
    const float length = std::sqrt(forward.x * forward.x + forward.y * forward.y + forward.z * forward.z);
    const vector3 ahead = length > 1e-6f ? forward * (1.f / length) : vector3{0.f, 0.f, -1.f};
    block.v[4][0] = ahead.x;
    block.v[4][1] = ahead.y;
    block.v[4][2] = ahead.z;
    block.v[4][3] = sky.v[10][1];
    block.v[5][3] = fog.sunGlowFocus;
    if (fog.sunGlow > 0.f && lights)
    {
        for (int i = 0; i < count; ++i)
        {
            const LightData& light = lights[i];
            if (light.type != LightType::Directional || light.skyOccluder ||
                light.direction.lengthSquared() < 0.0001f)
            {
                continue;
            }
            const vector3 toward = (light.direction * -1.f).normalized();
            block.v[5][0] = toward.x;
            block.v[5][1] = toward.y;
            block.v[5][2] = toward.z;
            const float glow = light.intensity * fog.sunGlow;
            block.v[6][0] = light.color.x * glow;
            block.v[6][1] = light.color.y * glow;
            block.v[6][2] = light.color.z * glow;
            break;
        }
    }
    for (int i = 0; i < 3; ++i)
    {
        block.v[7 + i][0] = sky.v[i][0];
        block.v[7 + i][1] = sky.v[i][1];
        block.v[7 + i][2] = sky.v[i][2];
    }
    for (int i = 0; i < 9; ++i)
    {
        block.v[10 + i][0] = sky.v[11 + i][0];
        block.v[10 + i][1] = sky.v[11 + i][1];
        block.v[10 + i][2] = sky.v[11 + i][2];
    }
    return block;
}

// The camera's unit view direction from a view matrix (16 floats by columns): its third
// row, negated, since a camera looks along its -Z.
inline vector3 fogForwardFromView(const float* view)
{
    if (!view)
    {
        return {0.f, 0.f, -1.f};
    }
    const vector3 forward{-view[2], -view[6], -view[10]};
    const float length = std::sqrt(forward.lengthSquared());
    return length > 1e-6f ? forward * (1.f / length) : vector3{0.f, 0.f, -1.f};
}

// How much of a point the fog covers, 0 to 1, as fog.glsl works it out: the same numbers
// for the tests. background is a ray that leaves the scene through point.
inline float fogOpacity(const FogBlock& block, const vector3& point, bool background)
{
    const int mode = static_cast<int>(block.v[0][0] + 0.5f);
    if (mode <= 0)
    {
        return 0.f;
    }
    const vector3 camera{block.v[3][0], block.v[3][1], block.v[3][2]};
    const vector3 forward{block.v[4][0], block.v[4][1], block.v[4][2]};
    const vector3 ray = point - camera;
    const float distance = std::sqrt(ray.lengthSquared());
    const float maxOpacity = block.v[2][2];
    const float density = block.v[0][1];
    if (mode < static_cast<int>(FogMode::Height))
    {
        if (background)
        {
            return 0.f;
        }
        const float depth = std::fmax(ray.x * forward.x + ray.y * forward.y + ray.z * forward.z, 0.f);
        float visible = 1.f;
        if (mode == static_cast<int>(FogMode::Linear))
        {
            visible = (block.v[0][3] - depth) / (block.v[0][3] - block.v[0][2]);
            visible = visible < 0.f ? 0.f : (visible > 1.f ? 1.f : visible);
        }
        else if (mode == static_cast<int>(FogMode::Exponential))
        {
            visible = std::exp(-density * depth);
        }
        else
        {
            const float k = density * depth;
            visible = std::exp(-k * k);
        }
        return std::fmin(1.f - visible, maxOpacity);
    }
    if (!(density > 0.f) || distance < 1e-6f)
    {
        return 0.f;
    }
    const vector3 dir = ray * (1.f / distance);
    const float start = block.v[0][2];
    const float length = distance - start;
    if (!background && length <= 0.f)
    {
        return 0.f;
    }
    const float originY = camera.y + dir.y * start;
    const float falloff = block.v[2][1];
    const float atOrigin = density * std::exp(std::fmin(-falloff * (originY - block.v[2][0]), 60.f));
    const float k = falloff * dir.y;
    float optical = 0.f;
    if (background)
    {
        if (k <= 1e-5f)
        {
            return maxOpacity;
        }
        optical = atOrigin / k;
    }
    else
    {
        const float x = std::fmax(k * length, -60.f);
        const float term = std::fabs(x) > 1e-4f ? (1.f - std::exp(-x)) / x : 1.f - 0.5f * x;
        optical = atOrigin * length * term;
    }
    return std::fmin(1.f - std::exp(-optical), maxOpacity);
}

} // namespace mh
