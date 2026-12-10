#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>

namespace mh
{

// Camera depth is reverse-Z. The classic standard-Z back-face GREATER test
// becomes LESS: a volume face passes when it is farther than the surface.
// Bits 0-3 keep the shading model written by the base pass. Bit 4 is the
// skin flag for the diffuse scatter pass. It is not another shading model,
// so lights still shade those pixels. Bit 7 is the per-light mark and is
// cleared before the next light. One shading model is in use.

constexpr int kStencilModelBits = 0x0F;
constexpr int kStencilModelLit = 1;
constexpr int kStencilSkinBit = 0x10;
constexpr int kStencilLightMark = 0x80;
constexpr int kStencilLightIndexAmbient = -1;
constexpr int kStencilLightIndexGrade = -2;
constexpr float kStencilVolumeMargin = 1.05f;
constexpr float kStencilDirectionalWindowDepth = 0.0002f;
constexpr int kStencilSphereStacks = 8;
constexpr int kStencilSphereSlices = 16;
constexpr int kStencilConeSlices = 16;

inline int stencilShadeReference(int modelId)
{
    return (modelId & kStencilModelBits) | kStencilLightMark;
}

// The light-volume shade test ignores the skin flag. A skin pixel still
// matches the lit model, and a pixel without the flag matches as before.
inline int stencilShadeCompareMask()
{
    return 0xFF & ~kStencilSkinBit;
}

inline int stencilShadeModelCount()
{
    return 1;
}

inline int stencilShadeModelId(int slot)
{
    return slot == 0 ? kStencilModelLit : 0;
}

// 0 sphere, 1 cone, 2 directional fullscreen, -1 skip (no finite range).
inline int stencilVolumeKind(int lightType, float outerDegrees, float range)
{
    if (lightType == 1)
    {
        return 2;
    }
    if (range <= 0.f)
    {
        return -1;
    }
    if (lightType == 2 && outerDegrees > 0.5f && outerDegrees < 80.f)
    {
        return 1;
    }
    return 0;
}

inline float stencilSphereRadius(float range)
{
    return range > 0.f ? range * kStencilVolumeMargin : 0.f;
}

inline float stencilConeRadius(float range, float outerDegrees)
{
    constexpr float kDegToRad = 3.14159265f / 180.f;
    float radians = outerDegrees * kDegToRad;
    if (radians < 0.01f)
    {
        radians = 0.01f;
    }
    if (radians > 1.4f)
    {
        radians = 1.4f;
    }
    return range * std::tan(radians) * kStencilVolumeMargin;
}

inline int stencilSphereVertexCount()
{
    return kStencilSphereStacks * kStencilSphereSlices * 6;
}

inline int stencilConeVertexCount()
{
    return kStencilConeSlices * 6;
}

// Reverse-Z LESS. True when the volume face is farther than the stored surface.
inline bool stencilVolumeFacePasses(float faceWindowDepth, float surfaceWindowDepth)
{
    return faceWindowDepth < surfaceWindowDepth;
}

// One passing face sets the mark. Two passing faces (in front of the volume)
// invert it back off. A clipped front face is the camera-inside case.
inline bool stencilVolumeMarked(float backFaceDepth, float frontFaceDepth, float surfaceDepth, bool frontClipped)
{
    const bool backPass = stencilVolumeFacePasses(backFaceDepth, surfaceDepth);
    const bool frontPass = !frontClipped && stencilVolumeFacePasses(frontFaceDepth, surfaceDepth);
    return backPass != frontPass;
}

inline vector3 stencilSpherePoint(int stack, int stacks, int slice, int slices)
{
    constexpr float kPi = 3.14159265f;
    const float phi = kPi * static_cast<float>(stack) / static_cast<float>(stacks);
    const float theta = (2.f * kPi * static_cast<float>(slice)) / static_cast<float>(slices);
    const float sp = std::sin(phi);
    return {sp * std::cos(theta), std::cos(phi), sp * std::sin(theta)};
}

// Outward winding: (stack,slice), (stack,slice+1), (stack+1,slice+1), then the other half.
inline vector3 stencilSphereVertex(int vertexId)
{
    const int tri = vertexId / 6;
    const int corner = vertexId - tri * 6;
    const int stack = tri / kStencilSphereSlices;
    const int slice = tri - stack * kStencilSphereSlices;
    if (corner == 0 || corner == 3)
    {
        return stencilSpherePoint(stack, kStencilSphereStacks, slice, kStencilSphereSlices);
    }
    if (corner == 1)
    {
        return stencilSpherePoint(stack, kStencilSphereStacks, slice + 1, kStencilSphereSlices);
    }
    if (corner == 5)
    {
        return stencilSpherePoint(stack + 1, kStencilSphereStacks, slice, kStencilSphereSlices);
    }
    return stencilSpherePoint(stack + 1, kStencilSphereStacks, slice + 1, kStencilSphereSlices);
}

// Fragment push for one lighting draw. x < 0 is ambient (or grade when -2).
struct StencilLightPush
{
    int lightIndex = -1;
    int pad0 = 0;
    int pad1 = 0;
    int pad2 = 0;
};
static_assert(sizeof(StencilLightPush) == 16, "stencil light push");

// Vertex push for the sphere or cone. kind.x is 0 sphere, 1 cone.
struct StencilVolumePush
{
    float viewProj[16]{};
    float centerRange[4]{};
    float directionRadius[4]{};
    float kind[4]{};
};
static_assert(sizeof(StencilVolumePush) == 112, "stencil volume push");


// Radius of a sphere around the light position that contains its stencil volume:
// the sphere itself, or the cone (apex at the light, length = sphere radius, base = cone radius).
inline float stencilVolumeBoundingRadius(int kind, float range, float outerDegrees)
{
    const float length = stencilSphereRadius(range);
    if (kind != 1)
    {
        return length;
    }
    const float base = stencilConeRadius(range, outerDegrees);
    return std::sqrt(length * length + base * base);
}

// Pixel rectangle, OpenGL convention: origin bottom-left, x1/y1 exclusive.
struct StencilScreenRect
{
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    bool empty() const { return x1 <= x0 || y1 <= y0; }
};

// Conservative screen rectangle of a light volume: the projected corners of the box around
// its bounding sphere, padded by a pixel. The volume's stencil marks all fall inside it, so
// the shade and restore passes can be scissored to it instead of covering the screen.
// False when the box reaches the camera plane (camera inside or beside the volume): use the
// full screen then. viewProj is column-major (m[col * 4 + row]) with clip w = viewProj row 3.
inline bool stencilLightScreenRect(
    const vector3& center,
    float radius,
    const Matrix4& viewProj,
    int width,
    int height,
    StencilScreenRect& out)
{
    if (width <= 0 || height <= 0 || !(radius > 0.f))
    {
        return false;
    }
    const float* m = viewProj.m;
    float minX = 1.0e30f;
    float minY = 1.0e30f;
    float maxX = -1.0e30f;
    float maxY = -1.0e30f;
    for (int corner = 0; corner < 8; ++corner)
    {
        const float px = center.x + ((corner & 1) ? radius : -radius);
        const float py = center.y + ((corner & 2) ? radius : -radius);
        const float pz = center.z + ((corner & 4) ? radius : -radius);
        const float cx = m[0] * px + m[4] * py + m[8] * pz + m[12];
        const float cy = m[1] * px + m[5] * py + m[9] * pz + m[13];
        const float cw = m[3] * px + m[7] * py + m[11] * pz + m[15];
        if (!(cw > 1.0e-4f))
        {
            return false;
        }
        const float nx = cx / cw;
        const float ny = cy / cw;
        minX = nx < minX ? nx : minX;
        minY = ny < minY ? ny : minY;
        maxX = nx > maxX ? nx : maxX;
        maxY = ny > maxY ? ny : maxY;
    }
    if (maxX < -1.f || minX > 1.f || maxY < -1.f || minY > 1.f)
    {
        // Entirely off screen: nothing to shade.
        out = StencilScreenRect{};
        return true;
    }
    auto toPixel = [](float ndc, int size) {
        const float clamped = ndc < -1.f ? -1.f : (ndc > 1.f ? 1.f : ndc);
        return (clamped * 0.5f + 0.5f) * static_cast<float>(size);
    };
    const int pad = 1;
    out.x0 = static_cast<int>(std::floor(toPixel(minX, width))) - pad;
    out.y0 = static_cast<int>(std::floor(toPixel(minY, height))) - pad;
    out.x1 = static_cast<int>(std::ceil(toPixel(maxX, width))) + pad;
    out.y1 = static_cast<int>(std::ceil(toPixel(maxY, height))) + pad;
    out.x0 = out.x0 < 0 ? 0 : out.x0;
    out.y0 = out.y0 < 0 ? 0 : out.y0;
    out.x1 = out.x1 > width ? width : out.x1;
    out.y1 = out.y1 > height ? height : out.y1;
    return true;
}

} // namespace mh
