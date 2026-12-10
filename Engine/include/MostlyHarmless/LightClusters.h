#pragma once

#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Matrix4.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace mh
{

// Clustered lights: the view is cut into screen tiles and depth slices, and each cluster
// lists the lights whose range can reach it. A lighting pass looks up the cluster of a pixel
// and walks only that list, so one fullscreen pass shades every light.
//
// The grid is one array of 32-bit words, read by light_clusters.glsl:
//   0 cols, 1 rows, 2 slices, 3 global light count
//   4..7 the view depth plane as float bits: depth = -(dot(plane.xyz, world) + plane.w)
//   8 zNear, 9 slices / log(zFar / zNear), both as float bits
//   10 offset of the global list (directional lights: every pixel reads them)
//   16.. two words per cluster: offset and count of its list
//   then the lists, one light index per word
constexpr int kClusterCols = 16;
constexpr int kClusterRows = 9;
constexpr int kClusterSlices = 24;
constexpr int kClusterCount = kClusterCols * kClusterRows * kClusterSlices;
constexpr int kClusterHeaderWords = 16;
constexpr int kClusterTableWords = kClusterCount * 2;
// Room for the lists. A light that would not fit is left out of the frame.
constexpr int kClusterIndexCapacity = 120000;
constexpr int kClusterMaxWords = kClusterHeaderWords + kClusterTableWords + kClusterIndexCapacity;
// Slices are exponential between these view depths. Nearer falls in the first, farther in the last.
constexpr float kClusterNear = 0.25f;
constexpr float kClusterFar = 400.f;

struct LightClusterScratch
{
    struct Span
    {
        int light = 0;
        int minCol = 0;
        int maxCol = 0;
        int minRow = 0;
        int maxRow = 0;
        int slice = 0;
    };
    std::vector<Span> spans;
    std::vector<std::uint32_t> fill;
};

// MH_LIGHT_VOLUMES in the environment turns the clustered pass off: OpenGL and Vulkan then draw
// one stencil volume per light. For comparing the two.
inline bool clusteredLightsEnabled()
{
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    static const bool enabled = std::getenv("MH_LIGHT_VOLUMES") == nullptr;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    return enabled;
}

inline float clusterSliceScale()
{
    return static_cast<float>(kClusterSlices) / std::log(kClusterFar / kClusterNear);
}

inline int clusterSlice(float viewDepth)
{
    if (!(viewDepth > kClusterNear))
    {
        return 0;
    }
    const int slice = static_cast<int>(std::log(viewDepth / kClusterNear) * clusterSliceScale());
    return slice < 0 ? 0 : (slice >= kClusterSlices ? kClusterSlices - 1 : slice);
}

// view is world to view (the camera looks down -Z) and proj is view to clip with y up. The
// tile of a pixel is taken from uv = (ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) of proj * view,
// the uv the lighting shaders rebuild the world position from. A point or spot light is its
// range sphere. In each depth slice it is bound by the box around the part of the sphere
// inside that slice: loose, but it never misses a pixel. Lights enter each list in index
// order. out holds only the words in use.
inline void buildLightClusters(
    const LightData* lights,
    int count,
    const Matrix4& view,
    const Matrix4& proj,
    std::vector<std::uint32_t>& out,
    LightClusterScratch& scratch)
{
    const int tableStart = kClusterHeaderWords;
    const int listStart = tableStart + kClusterTableWords;
    out.assign(static_cast<std::size_t>(listStart), 0u);
    scratch.spans.clear();

    auto floatBits = [](float value) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    };
    const float* v = view.m;
    out[0] = static_cast<std::uint32_t>(kClusterCols);
    out[1] = static_cast<std::uint32_t>(kClusterRows);
    out[2] = static_cast<std::uint32_t>(kClusterSlices);
    out[4] = floatBits(v[2]);
    out[5] = floatBits(v[6]);
    out[6] = floatBits(v[10]);
    out[7] = floatBits(v[14]);
    out[8] = floatBits(kClusterNear);
    out[9] = floatBits(clusterSliceScale());

    // Pass 1: the cluster box of each light, and how many lights each cluster holds.
    std::vector<std::uint32_t>& fill = scratch.fill;
    fill.assign(static_cast<std::size_t>(kClusterCount), 0u);
    int globals = 0;
    int total = 0;
    const float* m = proj.m;
    const float invScale = 1.f / clusterSliceScale();
    for (int index = 0; lights && index < count; ++index)
    {
        const LightData& light = lights[index];
        // The sky occluder adds no light. No pixel walks it.
        if (light.skyOccluder)
        {
            continue;
        }
        if (light.type == LightType::Directional)
        {
            ++globals;
            continue;
        }
        const float r = light.range;
        if (!(r > 0.f))
        {
            continue;
        }
        const vector3& p = light.position;
        const float viewX = v[0] * p.x + v[4] * p.y + v[8] * p.z + v[12];
        const float viewY = v[1] * p.x + v[5] * p.y + v[9] * p.z + v[13];
        const float depth = -(v[2] * p.x + v[6] * p.y + v[10] * p.z + v[14]);
        if (depth + r <= 0.f)
        {
            continue;
        }
        // The shader takes its slice from a log of its own: leave a margin at both ends.
        const float nearDepth = (depth - r) * 0.999f;
        const int minSlice = clusterSlice(nearDepth > 0.f ? nearDepth : 0.f);
        const int maxSlice = clusterSlice((depth + r) * 1.001f);
        for (int slice = minSlice; slice <= maxSlice; ++slice)
        {
            // The slab of this slice, cut to the sphere.
            float slabNear = slice == 0 ? 0.f : kClusterNear * std::exp(static_cast<float>(slice) * invScale) * 0.999f;
            float slabFar = slice == kClusterSlices - 1
                ? depth + r
                : kClusterNear * std::exp(static_cast<float>(slice + 1) * invScale) * 1.001f;
            slabNear = slabNear > depth - r ? slabNear : depth - r;
            slabFar = slabFar < depth + r ? slabFar : depth + r;
            if (slabFar < slabNear)
            {
                continue;
            }
            // Widest the sphere gets inside the slab.
            float away = 0.f;
            if (depth < slabNear)
            {
                away = slabNear - depth;
            }
            else if (depth > slabFar)
            {
                away = depth - slabFar;
            }
            const float reachSq = r * r - away * away;
            const float reach = reachSq > 0.f ? std::sqrt(reachSq) : 0.f;

            LightClusterScratch::Span span;
            span.light = index;
            span.slice = slice;
            span.maxCol = kClusterCols - 1;
            span.maxRow = kClusterRows - 1;
            // A slab that starts at the camera has no finite screen rectangle: every tile.
            if (slabNear > 1.0e-3f)
            {
                float minX = 1.f;
                float maxX = -1.f;
                float minY = 1.f;
                float maxY = -1.f;
                for (int corner = 0; corner < 8; ++corner)
                {
                    const float x = viewX + ((corner & 1) ? reach : -reach);
                    const float y = viewY + ((corner & 2) ? reach : -reach);
                    const float z = -((corner & 4) ? slabFar : slabNear);
                    const float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
                    const float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
                    const float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
                    const float nx = cx / cw;
                    const float ny = cy / cw;
                    minX = nx < minX ? nx : minX;
                    maxX = nx > maxX ? nx : maxX;
                    minY = ny < minY ? ny : minY;
                    maxY = ny > maxY ? ny : maxY;
                }
                if (maxX < -1.f || minX > 1.f || maxY < -1.f || minY > 1.f)
                {
                    continue;
                }
                auto tile = [](float uv, int cells) {
                    int cell = static_cast<int>(uv * static_cast<float>(cells));
                    if (uv < 0.f || cell < 0)
                    {
                        cell = 0;
                    }
                    return cell >= cells ? cells - 1 : cell;
                };
                span.minCol = tile(minX * 0.5f + 0.5f, kClusterCols);
                span.maxCol = tile(maxX * 0.5f + 0.5f, kClusterCols);
                span.minRow = tile(0.5f - maxY * 0.5f, kClusterRows);
                span.maxRow = tile(0.5f - minY * 0.5f, kClusterRows);
            }
            const int area = (span.maxCol - span.minCol + 1) * (span.maxRow - span.minRow + 1);
            if (total + area > kClusterIndexCapacity - kMaxLights)
            {
                continue;
            }
            total += area;
            scratch.spans.push_back(span);
            for (int row = span.minRow; row <= span.maxRow; ++row)
            {
                std::uint32_t* cell = fill.data() + ((slice * kClusterRows + row) * kClusterCols + span.minCol);
                for (int col = span.minCol; col <= span.maxCol; ++col)
                {
                    ++(*cell++);
                }
            }
        }
    }

    // The global list first, then one list per cluster.
    out.resize(static_cast<std::size_t>(listStart + globals + total), 0u);
    out[3] = static_cast<std::uint32_t>(globals);
    out[10] = static_cast<std::uint32_t>(listStart);
    int cursor = listStart;
    for (int index = 0; lights && index < count; ++index)
    {
        if (lights[index].type == LightType::Directional && !lights[index].skyOccluder)
        {
            out[static_cast<std::size_t>(cursor++)] = static_cast<std::uint32_t>(index);
        }
    }
    for (int cluster = 0; cluster < kClusterCount; ++cluster)
    {
        const std::uint32_t size = fill[static_cast<std::size_t>(cluster)];
        out[static_cast<std::size_t>(tableStart + cluster * 2)] = static_cast<std::uint32_t>(cursor);
        out[static_cast<std::size_t>(tableStart + cluster * 2 + 1)] = size;
        // fill becomes the write cursor of the cluster.
        fill[static_cast<std::size_t>(cluster)] = static_cast<std::uint32_t>(cursor);
        cursor += static_cast<int>(size);
    }
    // Pass 2: the spans are in light order, so each list comes out in light order.
    for (const LightClusterScratch::Span& span : scratch.spans)
    {
        for (int row = span.minRow; row <= span.maxRow; ++row)
        {
            std::uint32_t* cell = fill.data() + ((span.slice * kClusterRows + row) * kClusterCols + span.minCol);
            for (int col = span.minCol; col <= span.maxCol; ++col)
            {
                out[(*cell++)++] = static_cast<std::uint32_t>(span.light);
            }
        }
    }
}

} // namespace mh
