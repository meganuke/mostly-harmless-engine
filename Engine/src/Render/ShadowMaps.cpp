#include "Render/ShadowMaps.h"

#include "MostlyHarmless/FaceShade.h"

#include <cmath>

namespace mh
{

int shadowLayer(int lightIndex, int face)
{
    return lightIndex * kShadowFaces + face;
}

int shadowFaceCount(LightType type)
{
    if (type == LightType::Point)
    {
        return kShadowFaces;
    }
    if (type == LightType::Directional)
    {
        return kDirectionalCascades;
    }
    return 1;
}

void shadowCubeFace(int face, vector3& forward, vector3& up)
{
    switch (face)
    {
    case 0:
        forward = {1.f, 0.f, 0.f};
        up = {0.f, -1.f, 0.f};
        break;
    case 1:
        forward = {-1.f, 0.f, 0.f};
        up = {0.f, -1.f, 0.f};
        break;
    case 2:
        forward = {0.f, 1.f, 0.f};
        up = {0.f, 0.f, 1.f};
        break;
    case 3:
        forward = {0.f, -1.f, 0.f};
        up = {0.f, 0.f, -1.f};
        break;
    case 4:
        forward = {0.f, 0.f, 1.f};
        up = {0.f, -1.f, 0.f};
        break;
    default:
        forward = {0.f, 0.f, -1.f};
        up = {0.f, -1.f, 0.f};
        break;
    }
}

namespace
{

vector3 lightDirection(const LightData& light)
{
    if (light.direction.lengthSquared() < 0.0001f)
    {
        return {0.f, -1.f, 0.f};
    }
    return light.direction.normalized();
}

float shadowFar(const LightData& light)
{
    return light.range > 1.f ? light.range : 1.f;
}

// The 16 m and 64 m maps share the depth window the 64 m map already used.
// The 256 m map fits a sphere of its own radius around the focus.
constexpr float kDirectionalStableEye = 80.f;
constexpr float kDirectionalStableDepth = 200.f;
constexpr float kDirectionalShadowNear = 1.f;

vector3 shadowUp(const vector3& direction)
{
    vector3 up{0.f, 1.f, 0.f};
    if (std::fabs(dot(direction, up)) > 0.9f)
    {
        up = {1.f, 0.f, 0.f};
    }
    return up;
}

float directionalEyeDistance(int cascade)
{
    if (cascade < 2)
    {
        return kDirectionalStableEye;
    }
    return directionalCascadeRadius(cascade) + 16.f;
}

float directionalOrthoFar(int cascade)
{
    if (cascade < 2)
    {
        return kDirectionalStableDepth;
    }
    return directionalEyeDistance(cascade) + directionalCascadeRadius(cascade) + 16.f;
}

// Quantize on the light's plane so a moving camera does not swim the texels.
// Each cascade snaps to its own texel so a wider map is not stuck to a tighter grid.
vector3 snappedDirectionalFocus(const vector3& direction, const vector3& focus, float radius, int mapSize)
{
    const vector3 zAxis = -direction;
    const vector3 xAxis = cross(shadowUp(direction), zAxis).normalized();
    const vector3 yAxis = cross(zAxis, xAxis);
    const float texel = (2.f * radius) / static_cast<float>(mapSize > 0 ? mapSize : kShadowMapSize);
    const float lx = std::floor(dot(xAxis, focus) / texel + 0.5f) * texel;
    const float ly = std::floor(dot(yAxis, focus) / texel + 0.5f) * texel;
    const float lz = dot(zAxis, focus);
    return xAxis * lx + yAxis * ly + zAxis * lz;
}

} // namespace

float shadowFarPlane(const LightData& light)
{
    return shadowFar(light);
}

Matrix4 shadowView(const LightData& light, int face, const vector3& focus)
{
    return shadowView(light, face, focus, kShadowMapSize);
}

Matrix4 shadowView(const LightData& light, int face, const vector3& focus, int mapSize)
{
    const vector3 direction = lightDirection(light);
    const vector3 up = shadowUp(direction);

    if (light.type == LightType::Directional)
    {
        const float radius = directionalCascadeRadius(face);
        const vector3 snapped = snappedDirectionalFocus(direction, focus, radius, mapSize);
        return Matrix4::lookAt(snapped - direction * directionalEyeDistance(face), snapped, up);
    }
    if (light.type == LightType::Spot)
    {
        return Matrix4::lookAt(light.position, light.position + direction, up);
    }

    vector3 forward;
    vector3 faceUp;
    shadowCubeFace(face, forward, faceUp);
    return Matrix4::lookAt(light.position, light.position + forward, faceUp);
}

Matrix4 shadowProjection(const LightData& light, int face)
{
    return shadowProjection(light, face, kShadowCubeFovDegrees);
}

Matrix4 shadowProjection(const LightData& light, int face, float cubeFovDegrees)
{
    if (light.type == LightType::Directional)
    {
        const float radius = directionalCascadeRadius(face);
        return Matrix4::ortho(
            -radius, radius, -radius, radius, kDirectionalShadowNear, directionalOrthoFar(face));
    }
    if (light.type == LightType::Spot)
    {
        const float fov = light.outerConeDegrees * 2.f > 10.f ? light.outerConeDegrees * 2.f : 10.f;
        return Matrix4::perspective(fov, 1.f, 0.02f, shadowFar(light));
    }
    return Matrix4::perspective(cubeFovDegrees, 1.f, 0.02f, shadowFar(light));
}

Matrix4 faceShadowWorld(const LightData& light, const Matrix4& world, const vector3& casterCenter, float distance)
{
    vector3 away = lightDirection(light);
    if (light.type != LightType::Directional)
    {
        away = casterCenter - light.position;
        if (away.lengthSquared() < 0.000001f)
        {
            return world;
        }
        away = away.normalized();
    }
    return Matrix4::translation(away * distance) * world;
}

Matrix4 casterShadowWorld(
    const LightData& light, const Matrix4& world, const vector3& casterCenter, float casterRadius, float distance)
{
    if (light.type == LightType::Directional)
    {
        return Matrix4::translation(lightDirection(light) * distance) * world;
    }
    const float reach = std::max((casterCenter - light.position).length(), casterRadius);
    if (reach < 0.001f || distance <= 0.f)
    {
        return world;
    }
    const float grow = 1.f + distance / reach;
    return Matrix4::translation(light.position) * Matrix4::scale(vector3{grow, grow, grow}) *
           Matrix4::translation(light.position * -1.f) * world;
}

vector3 shadowFocus(const LightData& light, int face, const vector3& camera, const Matrix4& cameraView)
{
    if (light.type != LightType::Directional)
    {
        return camera;
    }
    // The third row of a view matrix is the camera's backward axis in world space.
    vector3 forward{-cameraView.m[2], -cameraView.m[6], -cameraView.m[10]};
    const vector3 direction = lightDirection(light);
    forward = forward - direction * dot(forward, direction);
    return camera + forward * (directionalCascadeRadius(face) * kDirectionalCascadeLead);
}

Matrix4 shadowViewProjection(const LightData& light, int face, const vector3& focus)
{
    return shadowProjection(light, face) * shadowView(light, face, focus);
}

Matrix4 shadowViewProjection(
    const LightData& light, int face, const vector3& focus, int mapSize, float cubeFovDegrees)
{
    return shadowProjection(light, face, cubeFovDegrees) * shadowView(light, face, focus, mapSize);
}

} // namespace mh
