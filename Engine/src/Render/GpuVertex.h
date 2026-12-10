#pragma once

#include "MostlyHarmless/Types.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mh
{

// The vertex as OpenGL and Vulkan store it: 40 bytes instead of mh::Vertex's 64.
// The shaders read floats: every packed attribute is normalized to float on fetch.
//   position       float3            12  (offset 0)
//   texCoord       float2             8  (offset 12) - full float: terrain UVs run large
//   normal         snorm 10:10:10:2   4  (offset 20)
//   tangent        snorm 10:10:10:2   4  (offset 24)
//   color + alpha  half4              8  (offset 28) - half keeps HDR particle colors above 1
//   bitangentSign  snorm8             1  (offset 36) + 3 padding
// WebGPU keeps mh::Vertex: it has no snorm 10:10:10:2 vertex format.
struct GpuVertex
{
    float position[3];
    float texCoord[2];
    std::uint32_t normal;
    std::uint32_t tangent;
    std::uint16_t color[4];
    std::int8_t bitangentSign;
    std::uint8_t pad[3];
};
static_assert(sizeof(GpuVertex) == 40, "GpuVertex is 40 bytes");
static_assert(offsetof(GpuVertex, texCoord) == 12, "GpuVertex layout");
static_assert(offsetof(GpuVertex, normal) == 20, "GpuVertex layout");
static_assert(offsetof(GpuVertex, tangent) == 24, "GpuVertex layout");
static_assert(offsetof(GpuVertex, color) == 28, "GpuVertex layout");
static_assert(offsetof(GpuVertex, bitangentSign) == 36, "GpuVertex layout");

namespace gpuvertex
{

// x in bits 0-9, y 10-19, z 20-29, w 30-31: GL_INT_2_10_10_10_REV and
// VK_FORMAT_A2B10G10R10_SNORM_PACK32 read the same bits. -1 is stored as the most
// negative code so both OpenGL's old (2c+1)/(2^b-1) rule and the c/max rule decode it as -1.
inline std::uint32_t snorm10(float v)
{
    if (!(v == v))
    {
        v = 0.f;
    }
    v = std::clamp(v, -1.f, 1.f);
    const int code = v <= -1.f ? -512 : static_cast<int>(std::lround(v * 511.f));
    return static_cast<std::uint32_t>(code) & 0x3FFu;
}

inline std::uint32_t packSnorm1010102(const vector3& v)
{
    return snorm10(v.x) | (snorm10(v.y) << 10) | (snorm10(v.z) << 20);
}

inline std::int8_t snorm8(float v)
{
    if (!(v == v))
    {
        return 0;
    }
    v = std::clamp(v, -1.f, 1.f);
    return v <= -1.f ? static_cast<std::int8_t>(-128) : static_cast<std::int8_t>(std::lround(v * 127.f));
}

// IEEE half, round to nearest. Overflow saturates to the largest finite half (65504),
// values below the smallest normal flush to zero. Enough for colors and alpha.
inline std::uint16_t toHalf(float value)
{
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    const std::uint32_t absBits = bits & 0x7FFFFFFFu;
    if (absBits >= 0x7F800000u)
    {
        // Inf stays inf; NaN becomes a quiet NaN.
        return static_cast<std::uint16_t>(sign | 0x7C00u | (absBits > 0x7F800000u ? 0x200u : 0u));
    }
    if (absBits >= 0x477FF000u)
    {
        return static_cast<std::uint16_t>(sign | 0x7BFFu);
    }
    if (absBits < 0x38800000u)
    {
        return static_cast<std::uint16_t>(sign);
    }
    // Rebias the exponent (127 -> 15) and round the 23-bit mantissa to 10 bits.
    const std::uint32_t rounded = absBits + 0x00000FFFu + ((absBits >> 13) & 1u);
    return static_cast<std::uint16_t>(sign | ((rounded - 0x38000000u) >> 13));
}

inline void pack(const Vertex& in, GpuVertex& out)
{
    out.position[0] = in.position.x;
    out.position[1] = in.position.y;
    out.position[2] = in.position.z;
    out.texCoord[0] = in.texCoord.x;
    out.texCoord[1] = in.texCoord.y;
    out.normal = packSnorm1010102(in.normal);
    out.tangent = packSnorm1010102(in.tangent);
    out.color[0] = toHalf(in.color.x);
    out.color[1] = toHalf(in.color.y);
    out.color[2] = toHalf(in.color.z);
    out.color[3] = toHalf(in.alpha);
    out.bitangentSign = snorm8(in.bitangentSign);
    out.pad[0] = 0;
    out.pad[1] = 0;
    out.pad[2] = 0;
}

inline void packAll(const Vertex* in, std::size_t count, GpuVertex* out)
{
    for (std::size_t i = 0; i < count; ++i)
    {
        pack(in[i], out[i]);
    }
}

// The ink line's normals (computeHullNormals) in the three bytes after bitangentSign, as
// snorm8. The line's vertex shader reads those four bytes as one attribute (location 8:
// bitangentSign, then x, y, z) and takes yzw; zero there, which pack writes, means the
// vertex's own normal. A mesh refilled every frame (particles, lines) is left at zero.
inline void packHullNormals(const vector3* hull, std::size_t count, GpuVertex* out)
{
    for (std::size_t i = 0; i < count; ++i)
    {
        out[i].pad[0] = static_cast<std::uint8_t>(snorm8(hull[i].x));
        out[i].pad[1] = static_cast<std::uint8_t>(snorm8(hull[i].y));
        out[i].pad[2] = static_cast<std::uint8_t>(snorm8(hull[i].z));
    }
}

} // namespace gpuvertex
} // namespace mh
