#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>
#include <cstring>

namespace mh
{

class Mesh;
class Material;
class Texture;

// A material shader whose name contains "decal" is not drawn as opaque geometry.
// Its mesh bounds, in the node transform, are the oriented volume. The draw
// writes the existing albedo target. There is no decal buffer.
inline bool isDecalShader(const char* name)
{
    return name && std::strstr(name, "decal") != nullptr;
}

// Unit cube [-0.5, 0.5]. Winding matches occlusion_box: from outside the -Z
// face the first triangle is counter-clockwise, so the front face points into
// the volume. Culling front faces keeps the far wall.
inline constexpr int kDecalBoxVertexCount = 36;

// Angle fade shared with the decal shaders. 0 at a grazing surface, 1 when
// the surface normal matches the volume's local +Z.
inline constexpr float kDecalFadeStart = 0.15f;
inline constexpr float kDecalFadeFull = 0.45f;

// clipFromUnit, three inverse rows, tint.rgb + opacity. Vulkan's minimum
// push-constant size is 128 bytes, so this block cannot grow.
struct DecalPush
{
    float clipFromUnit[16]{};
    float invX[4]{};
    float invY[4]{};
    float invZ[4]{};
    float colorOpacity[4]{1.f, 1.f, 1.f, 1.f};
};
static_assert(sizeof(DecalPush) == 128, "Decal push must stay within the Vulkan minimum");

inline vector3 decalBoxVertex(int vertexId)
{
    constexpr int kIndex[kDecalBoxVertexCount] = {
        0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1, 1, 5, 6, 1, 6, 2, 3, 2, 6, 3, 6, 7, 0, 3, 7, 0, 7, 4};
    constexpr float kCorner[8][3] = {
        {0.f, 0.f, 0.f},
        {1.f, 0.f, 0.f},
        {1.f, 1.f, 0.f},
        {0.f, 1.f, 0.f},
        {0.f, 0.f, 1.f},
        {1.f, 0.f, 1.f},
        {1.f, 1.f, 1.f},
        {0.f, 1.f, 1.f}};
    const int id = vertexId < 0 ? 0 : (vertexId >= kDecalBoxVertexCount ? kDecalBoxVertexCount - 1 : vertexId);
    const int corner = kIndex[id];
    return {kCorner[corner][0] - 0.5f, kCorner[corner][1] - 0.5f, kCorner[corner][2] - 0.5f};
}

// Maps the unit cube onto the mesh bounds, then into the world. A flat box
// cannot contain a surface, so it is rejected.
inline bool decalToWorld(const Matrix4& world, const Aabb& local, Matrix4& toWorld, Matrix4& inv)
{
    if (local.empty)
    {
        return false;
    }
    const vector3 size = local.max - local.min;
    if (size.x < 1e-4f || size.y < 1e-4f || size.z < 1e-4f)
    {
        return false;
    }
    const vector3 center = (local.min + local.max) * 0.5f;
    toWorld = world * Matrix4::translation(center) * Matrix4::scale(size);
    inv = toWorld.inverse();
    return true;
}

inline vector3 decalLocalPoint(const Matrix4& inv, const vector3& worldPoint)
{
    return {
        inv.m[0] * worldPoint.x + inv.m[4] * worldPoint.y + inv.m[8] * worldPoint.z + inv.m[12],
        inv.m[1] * worldPoint.x + inv.m[5] * worldPoint.y + inv.m[9] * worldPoint.z + inv.m[13],
        inv.m[2] * worldPoint.x + inv.m[6] * worldPoint.y + inv.m[10] * worldPoint.z + inv.m[14]};
}

inline bool decalInside(const vector3& local)
{
    return std::fabs(local.x) <= 0.5f && std::fabs(local.y) <= 0.5f && std::fabs(local.z) <= 0.5f;
}

inline vector3 decalUv(const vector3& local)
{
    return {local.x + 0.5f, local.y + 0.5f, 0.f};
}

inline void decalStoreRow(float out[4], const Matrix4& inv, int row)
{
    out[0] = inv.m[row];
    out[1] = inv.m[4 + row];
    out[2] = inv.m[8 + row];
    out[3] = inv.m[12 + row];
}

inline bool fillDecalPush(
    DecalPush& push,
    const Matrix4& viewProj,
    const Matrix4& world,
    const Aabb& local,
    const vector3& color)
{
    Matrix4 toWorld;
    Matrix4 inv;
    if (!decalToWorld(world, local, toWorld, inv))
    {
        return false;
    }
    const Matrix4 clip = viewProj * toWorld;
    std::memcpy(push.clipFromUnit, clip.m, sizeof(clip.m));
    decalStoreRow(push.invX, inv, 0);
    decalStoreRow(push.invY, inv, 1);
    decalStoreRow(push.invZ, inv, 2);
    push.colorOpacity[0] = color.x;
    push.colorOpacity[1] = color.y;
    push.colorOpacity[2] = color.z;
    push.colorOpacity[3] = 1.f;
    return true;
}

inline float decalFacing(const vector3& worldNormal, const float invZ[4])
{
    const float lenSq = invZ[0] * invZ[0] + invZ[1] * invZ[1] + invZ[2] * invZ[2];
    const float normalLenSq = worldNormal.x * worldNormal.x + worldNormal.y * worldNormal.y + worldNormal.z * worldNormal.z;
    if (lenSq <= 0.f || normalLenSq <= 0.f)
    {
        return 0.f;
    }
    const float invLen = 1.f / std::sqrt(lenSq);
    const float normalLen = 1.f / std::sqrt(normalLenSq);
    return (worldNormal.x * invZ[0] + worldNormal.y * invZ[1] + worldNormal.z * invZ[2]) * invLen * normalLen;
}

inline float decalAngleFade(float facing)
{
    float t = (facing - kDecalFadeStart) / (kDecalFadeFull - kDecalFadeStart);
    if (t <= 0.f)
    {
        return 0.f;
    }
    if (t >= 1.f)
    {
        return 1.f;
    }
    return t * t * (3.f - 2.f * t);
}

// 0 draws the mesh. 1 fills the box for a stamp. 2 is a decal the box cannot
// contain, so the caller draws nothing. effectObject is the GameObject submit
// passes, or null. Runs in the engine DLL: a backend built with another CRT
// must not read the material, the mesh bounds, or GameObject::decal itself.
MH_API int mhPrepareDecalDraw(
    const Mesh* mesh,
    const Material* material,
    const void* effectObject,
    Aabb* localOut,
    vector3* colorOut,
    Texture** albedoOut,
    Texture** normalOut);

} // namespace mh
