#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/FaceShade.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Matrix4.h"

namespace mh
{

// Soft PCF radii in directional_cascade.glsl are 1, 2, and 3 texels of this
// map (Low, Medium, High). Hard is one texel. Keep the divisor matched.
constexpr int kShadowMapSize = 2048;
constexpr int kShadowFaces = 6;
// The shadow maps a frame can have, and the size of the shadow-matrix uniform: one
// matrix a map, at slot * 6 + face. On OpenGL and Vulkan each map is a tile of the
// shadow atlas (ShadowAtlas.h).
constexpr int kShadowLayers = kMaxShadowLights * kShadowFaces;
static_assert(kShadowFaces == 6, "lighting shaders index shadow faces as lightIndex * 6");
constexpr float kShadowCubeFovDegrees = 90.f;
// Directional light: three orthographic cascades, maps 0, 1, and 2 of its slot.
// Half-extents in world units, centered on the camera. 8 is 16 m, 32 is 64 m,
// 128 is 256 m. The shaders read them at slot * 6 + cascade.
constexpr int kDirectionalCascades = 3;
constexpr float kDirectionalCascadeRadius0 = 8.f;
constexpr float kDirectionalCascadeRadius1 = 32.f;
constexpr float kDirectionalCascadeRadius2 = 128.f;
static_assert(kDirectionalCascades == 3, "lighting shaders pack three directional cascades");
static_assert(kDirectionalCascades <= kShadowFaces, "each cascade needs its own cube face");
// Projected shadows. OpenGL passes these to glPolygonOffset(slope, constant).
// Vulkan uses the same pair as depthBiasSlopeFactor and depthBiasConstantFactor.
// Both passes leave face culling off. A point light replaces the depth, so this
// bias does not apply to it.
constexpr float kShadowBiasSlope = 4.f;
constexpr float kShadowBiasConstant = 2.5f;

inline float directionalCascadeRadius(int cascade)
{
    if (cascade <= 0)
    {
        return kDirectionalCascadeRadius0;
    }
    if (cascade == 1)
    {
        return kDirectionalCascadeRadius1;
    }
    return kDirectionalCascadeRadius2;
}

inline bool shadowMatrixMatches(const Matrix4& a, const Matrix4& b)
{
    for (int i = 0; i < 16; ++i)
    {
        if (a.m[i] != b.m[i])
        {
            return false;
        }
    }
    return true;
}

// The 256 m cascade. Redraw after the shadow image is replaced, when the texel
// snap moves, and every fourth frame so moving casters update.
inline bool redrawFarCascade(bool historyValid, bool matrixSame, unsigned frame)
{
    if (!historyValid || !matrixSame)
    {
        return true;
    }
    return (frame & 3u) == 0u;
}

int shadowLayer(int lightIndex, int face);
MH_API int shadowFaceCount(LightType type);
void shadowCubeFace(int face, vector3& forward, vector3& up);
MH_API float shadowFarPlane(const LightData& light);
Matrix4 shadowView(const LightData& light, int face, const vector3& focus);
Matrix4 shadowProjection(const LightData& light, int face);
MH_API Matrix4 shadowViewProjection(const LightData& light, int face, const vector3& focus);
// The same for a map that is not a 2048 cube face. mapSize is the edge of the map in
// texels: a cascade snaps to its texel. cubeFovDegrees is the opening of a point light's
// face: 90 fills a cube face exactly, and the shadow atlas draws a little wider
// (kShadowAtlasCubeFovDegrees) so a filter tap at the edge of a face has texels to read.
Matrix4 shadowView(const LightData& light, int face, const vector3& focus, int mapSize);
Matrix4 shadowProjection(const LightData& light, int face, float cubeFovDegrees);
MH_API Matrix4 shadowViewProjection(
    const LightData& light, int face, const vector3& focus, int mapSize, float cubeFovDegrees);

// A cascade centred on the camera spends half of its map behind the view. Its centre
// leads the camera by this fraction of the cascade half-extent, along the view direction.
// The window still holds the camera: 0.4 of the half-extent stays behind it.
constexpr float kDirectionalCascadeLead = 0.6f;
// The focus to pass to shadowView and shadowViewProjection for this face. A directional
// cascade leads the camera. The part of the view direction that runs along the light is
// dropped, so the depth window of the map stays centred on the camera. Other lights
// ignore the focus and get the camera back. cameraView is the camera view matrix.
MH_API vector3 shadowFocus(const LightData& light, int face, const vector3& camera, const Matrix4& cameraView);

// The world matrix a face casts with into this light's maps (FaceShade.h, FaceShadowCast):
// world moved kFaceShadowPush away from the light. Along a directional light that is the
// light's direction, which moves every point along its own ray and leaves the shadow where
// it falls; from a spot or a point light it is the direction from the light to
// casterCenter (the draw's world bounds), the same for the whole face, which strays from
// each point's own ray by a few millimetres at a face's size. A caster at the light stays.
// distance is another push than a face's (RenderSystem::drawShadowCaster).
MH_API Matrix4 faceShadowWorld(
    const LightData& light, const Matrix4& world, const vector3& casterCenter, float distance = kFaceShadowPush);

// The world matrix a caster of any size casts with when it is pushed back from the light by
// distance (RenderSystem::drawShadowCaster: the coarse form of a virtual mesh). Along a
// directional light it is moved along the light, as a face is. From a spot or a point light
// it grows about the light's place instead: every point goes away from the light along its
// own ray, so the shadow falls where it did, and no part of the caster comes nearer the
// light, which one direction for the whole caster would do to the far side of a mesh the
// light is in or beside. A point as far from the light as the caster's centre, or as its
// radius when the light is nearer than that, moves by distance; nearer points move less.
MH_API Matrix4 casterShadowWorld(
    const LightData& light, const Matrix4& world, const vector3& casterCenter, float casterRadius, float distance);

} // namespace mh
