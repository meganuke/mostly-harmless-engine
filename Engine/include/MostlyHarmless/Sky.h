#pragma once

#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>
#include <cstring>

namespace mh
{

// A procedural sky: three colours over the vertical and the disc of the first directional
// light. Off by default. When it is on it sets three things that are otherwise constants: the
// colour behind the scene (the camera background), the ambient light (a hemisphere of sky
// above and ground below, by the surface normal), and the Disney reflection fallback (the
// sky along the reflected ray, blurred by roughness). Colours are linear and may exceed 1.
//
// A scene can give the sky a picture instead of the three colours (SkyImage.h): the same
// three uses then read the picture, and the sun's disc is still drawn over it.
struct SkySettings
{
    bool enabled = false;
    vector3 zenith{0.12f, 0.26f, 0.62f};
    vector3 horizon{0.55f, 0.66f, 0.80f};
    // What lies below the horizon. It is also the light that reaches a surface facing down.
    vector3 ground{0.20f, 0.18f, 0.16f};
    // Scales the three colours.
    float intensity = 1.f;
    // How much of that sky lights the scene: it scales the ambient light and the reflection,
    // not the sky the camera sees. A sky bright enough to look right behind the scene would
    // fill every shadow if it lit the scene at full strength.
    float ambientIntensity = 0.4f;
    // Angular radius of the sun disc, in degrees. 0 hides the disc and its glow.
    float sunSize = 1.5f;
    // Whether what stands above a surface blocks the sky from it. On, a room under a roof
    // falls back to the scene's flat ambient and loses the sky reflection. It costs one
    // shadow slot and one 256 m shadow map of the scene seen from straight above. Off, every
    // surface is lit as if it stood in the open.
    bool occlusion = true;
};

constexpr int kSkyBlockVectors = 20;
// How much brighter than its light the sun disc is drawn.
constexpr float kSkySunDiscGain = 12.f;
// The roughness the first blurred level of a sky picture's cube is made for, and the step
// to each of the four after it: 0.2, 0.4, 0.6, 0.8, 1.
constexpr float kSkyRoughStep = 0.2f;
constexpr int kSkyRoughLevels = 5;

// What a renderer needs of the sky's picture besides the cube itself (SkyImage.h makes
// both). Plain data, so RenderSystem can hold it.
struct SkyImageInfo
{
    // Texels along the edge of a face at level 0, and how many levels the cube has. Level
    // n is size >> n texels wide. 0: no picture.
    int size = 0;
    int levels = 0;
    // The first level blurred for roughness: kSkyRoughStep, and the four after it for the
    // next steps. The levels above it are the picture made smaller.
    int roughLevel = 0;
    // Degrees about +Y. The same angle as the Rotation of a Unity skybox material.
    float rotation = 0.f;
    // The diffuse light the picture gives, over pi: the radiance that multiplies a base
    // colour, as the three colours give it. Nine spherical harmonics, rgb, with the constant
    // of each term folded in, so sky.glsl evaluates them as a polynomial of the normal:
    //   h0 + h1 y + h2 z + h3 x + h4 xy + h5 yz + h6 (3 z z - 1) + h7 xz + h8 (x x - y y)
    // Linear, before the sky's intensity.
    float harmonics[9][3]{};
};

// What the shaders read (sky.glsl), twenty vec4:
//   0     zenith rgb * intensity,  a = 1 when the sky is on
//   1     horizon rgb * intensity, a = cosine of the sun disc radius (2 when there is no disc)
//   2     ground rgb * intensity,  a = ambientIntensity
//   3     unit vector toward the sun (zero when the scene has no directional light),
//         a = 1 + the index of the sky occluder's shadow map (0 when nothing blocks the sky)
//   4     sun disc radiance rgb
//   5..8  the sky occluder's shadow matrix, by columns (sky_visibility.glsl)
//   9     x = 1 when the sky is a picture, y = its cube's first level blurred for
//         roughness, z = its last level, w = the level the camera's view reads
//   10    x, y = cosine and sine of the picture's turn about +Y, z = intensity
//   11..19 the picture's diffuse light: the nine harmonics times intensity (SkyImageInfo)
// A sky that is off is all zeros. A sky without a picture has zeros from 9 on.
struct SkyBlock
{
    float v[kSkyBlockVectors][4]{};
};

// The cube level a camera's view reads, so a picture larger than the screen is not
// sampled sparsely: log2 of the face texels under one pixel at the centre of the picture.
// projection is the camera's, 16 floats by columns; height is the picture's in pixels. An
// orthographic camera, whose rays are parallel, reads level 0.
inline float skyViewLevel(int faceSize, const float* projection, int height)
{
    if (!projection || faceSize <= 0 || height <= 0 || std::fabs(projection[15]) > 0.5f)
    {
        return 0.f;
    }
    // A pixel at the centre spans 2 / (yy * height) radians, a texel at a face's centre
    // 2 / faceSize. The y scale is negative where a backend flips the picture.
    const float yy = std::fabs(projection[5]);
    if (!(yy > 0.f))
    {
        return 0.f;
    }
    const float texelsPerPixel = static_cast<float>(faceSize) / (yy * static_cast<float>(height));
    return texelsPerPixel > 1.f ? std::log2(texelsPerPixel) : 0.f;
}

// Fills slots 9 to 19 from the sky's picture. Null, an empty picture or a sky that is off
// leaves them zero: the three colours. viewLevel is skyViewLevel for this frame's camera.
inline void fillSkyImage(SkyBlock& block, const SkySettings& sky, const SkyImageInfo* image, float viewLevel)
{
    for (int i = 9; i < kSkyBlockVectors; ++i)
    {
        block.v[i][0] = block.v[i][1] = block.v[i][2] = block.v[i][3] = 0.f;
    }
    if (!image || image->size <= 0 || image->levels <= 0 || block.v[0][3] < 0.5f || !sky.enabled)
    {
        return;
    }
    const float last = static_cast<float>(image->levels - 1);
    block.v[9][0] = 1.f;
    block.v[9][1] = std::fmin(static_cast<float>(image->roughLevel), last);
    block.v[9][2] = last;
    block.v[9][3] = std::fmin(std::fmax(viewLevel, 0.f), last);
    const float turn = image->rotation * 0.0174532925f;
    block.v[10][0] = std::cos(turn);
    block.v[10][1] = std::sin(turn);
    const float gain = sky.intensity > 0.f ? sky.intensity : 0.f;
    block.v[10][2] = gain;
    for (int i = 0; i < 9; ++i)
    {
        block.v[11 + i][0] = image->harmonics[i][0] * gain;
        block.v[11 + i][1] = image->harmonics[i][1] * gain;
        block.v[11 + i][2] = image->harmonics[i][2] * gain;
    }
}

// lights is the frame's light list. The first directional light that is not the sky occluder
// is the sun.
inline SkyBlock buildSkyBlock(const SkySettings& sky, const LightData* lights, int count)
{
    SkyBlock block;
    if (!sky.enabled)
    {
        return block;
    }
    const float gain = sky.intensity > 0.f ? sky.intensity : 0.f;
    const vector3 colors[3] = {sky.zenith, sky.horizon, sky.ground};
    for (int i = 0; i < 3; ++i)
    {
        block.v[i][0] = colors[i].x * gain;
        block.v[i][1] = colors[i].y * gain;
        block.v[i][2] = colors[i].z * gain;
    }
    block.v[0][3] = 1.f;
    block.v[1][3] = 2.f;
    block.v[2][3] = sky.ambientIntensity > 0.f ? sky.ambientIntensity : 0.f;
    if (!lights || count <= 0 || !(sky.sunSize > 0.f))
    {
        return block;
    }
    for (int i = 0; i < count; ++i)
    {
        const LightData& light = lights[i];
        if (light.type != LightType::Directional || light.skyOccluder || light.direction.lengthSquared() < 0.0001f)
        {
            continue;
        }
        const vector3 toward = (light.direction * -1.f).normalized();
        block.v[3][0] = toward.x;
        block.v[3][1] = toward.y;
        block.v[3][2] = toward.z;
        const float radius = (sky.sunSize < 45.f ? sky.sunSize : 45.f) * 0.0174532925f;
        block.v[1][3] = std::cos(radius);
        const float disc = light.intensity * kSkySunDiscGain;
        block.v[4][0] = light.color.x * disc;
        block.v[4][1] = light.color.y * disc;
        block.v[4][2] = light.color.z * disc;
        break;
    }
    return block;
}

// The sky occluder is a light the scene does not hold: a directional that points straight
// down, adds no light, and casts a shadow. Its shadow map is the scene seen from above, and
// a surface it shadows does not see the sky. A renderer draws only its 256 m cascade.
inline LightData skyOccluderLight()
{
    LightData light;
    light.type = LightType::Directional;
    light.direction = {0.f, -1.f, 0.f};
    light.color = {0.f, 0.f, 0.f};
    light.intensity = 0.f;
    light.castShadows = true;
    light.shadowType = ShadowType::Soft;
    light.shadowStrength = 1.f;
    light.shadowQuality = ShadowQuality::High;
    light.skyOccluder = true;
    return light;
}

// Adds the sky occluder to a frame's lights when the sky asks for occlusion and the renderer
// can use it. It goes right after the directional lights, which come first, so it gets one of
// the shadow slots. At the cap the farthest local light gives way. Returns the new count.
inline int addSkyOccluder(const SkySettings& sky, bool supported, LightData* lights, int count, int cap)
{
    if (!sky.enabled || !sky.occlusion || !supported || !lights || cap <= 0)
    {
        return count;
    }
    int at = 0;
    while (at < count && lights[at].type == LightType::Directional)
    {
        ++at;
    }
    if (at >= cap || at >= kMaxShadowLights)
    {
        return count;
    }
    const int last = count < cap ? count : cap - 1;
    for (int i = last; i > at; --i)
    {
        lights[i] = lights[i - 1];
    }
    lights[at] = skyOccluderLight();
    return count < cap ? count + 1 : cap;
}

// Index of the sky occluder in a frame's lights, or -1.
inline int skyOccluderIndex(const LightData* lights, int count)
{
    for (int i = 0; lights && i < count; ++i)
    {
        if (lights[i].skyOccluder)
        {
            return i;
        }
    }
    return -1;
}

// Records where the shaders find the occluder's shadow: the index of its 256 m cascade
// among the frame's shadow maps (its tile and matrix are at that index), and that matrix
// as the backend's shadow pass used it (16 floats by columns).
inline void setSkyOccluder(SkyBlock& block, int mapIndex, const float* matrix)
{
    if (mapIndex < 0 || !matrix || block.v[0][3] < 0.5f)
    {
        block.v[3][3] = 0.f;
        return;
    }
    block.v[3][3] = static_cast<float>(mapIndex + 1);
    std::memcpy(block.v[5], matrix, sizeof(float) * 16);
}

} // namespace mh
