#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"

#include <cstdint>

namespace mh
{

class Mesh;

// One vertex's four influences. joints[i] indexes the palette. 0xFFFF is unused.
// 24 bytes: uint16x4 then floatx4, so the weight offset is 8 and the stride is 4-aligned.
struct SkinInfluence
{
    std::uint16_t joints[4]{};
    float weights[4]{};
};
static_assert(sizeof(SkinInfluence) == 24, "skin influence must stay 24 bytes");

// std140: four ints, then mat4 bones[128]. Column-major, matching Matrix4.
// 256 mat4s would fill the 16384-byte UBO minimum, so the cap stays at 128.
inline constexpr std::uint32_t kMaxSkinBones = 128;
// Slot 0 is the empty palette. 2048 covers 1500 posed characters plus extra
// draws in the same frame. A draw past the end is a failed test, not a silent bind pose.
inline constexpr std::uint32_t kMaxSkinDraws = 2048;

struct SkinPaletteBlock
{
    std::int32_t count = 0;
    std::int32_t pad[3]{};
    Matrix4 bones[kMaxSkinBones]{};
};
static_assert(sizeof(SkinPaletteBlock) == 16 + 128 * 64, "skin palette must match std140");

inline std::uint32_t skinPaletteStride(std::uint32_t alignment)
{
    if (alignment < 1)
    {
        alignment = 1;
    }
    const std::uint32_t block = static_cast<std::uint32_t>(sizeof(SkinPaletteBlock));
    return (block + alignment - 1u) & ~(alignment - 1u);
}

inline void fillSkinPaletteBlock(SkinPaletteBlock& block, const Matrix4* palette, std::uint32_t count)
{
    block = {};
    if (!palette || count == 0)
    {
        return;
    }
    if (count > kMaxSkinBones)
    {
        count = kMaxSkinBones;
    }
    block.count = static_cast<std::int32_t>(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        block.bones[i] = palette[i];
    }
}

// Writes vertexCount influences. Missing or mismatched skin becomes zeros, which the
// shader treats as an unskinned vertex.
MH_API void packSkinInfluences(const Mesh& mesh, SkinInfluence* out, std::uint32_t count);

} // namespace mh
