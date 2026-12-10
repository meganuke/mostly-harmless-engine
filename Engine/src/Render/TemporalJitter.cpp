#include "Render/TemporalJitter.h"

#include "MostlyHarmless/Types.h"

#include <algorithm>
#include <cmath>

namespace mh
{

float haltonSequence(std::uint32_t index, std::uint32_t base)
{
    if (base < 2u)
    {
        return 0.f;
    }
    float result = 0.f;
    float fraction = 1.f / static_cast<float>(base);
    while (index > 0u)
    {
        result += static_cast<float>(index % base) * fraction;
        index /= base;
        fraction /= static_cast<float>(base);
    }
    return result;
}

void taaJitterPixels(std::uint32_t frame, float& x, float& y)
{
    taaJitterPixels(frame, kTaaJitterCount, x, y);
}

void taaJitterPixels(std::uint32_t frame, int count, float& x, float& y)
{
    // Halton starts at index 1: index 0 is the corner of the pixel on both axes.
    const std::uint32_t cycle = static_cast<std::uint32_t>(count > 0 ? count : 1);
    const std::uint32_t index = frame % cycle + 1u;
    x = haltonSequence(index, 2u) - 0.5f;
    y = haltonSequence(index, 3u) - 0.5f;
}

int taaJitterCount(float renderScale)
{
    const float scale = clampRenderScale(renderScale);
    const int count = static_cast<int>(std::ceil(static_cast<float>(kTaaJitterCount) / (scale * scale)));
    return std::clamp(count, kTaaJitterCount, 32);
}

void scaledRenderSize(int outputWidth, int outputHeight, float renderScale, int& width, int& height)
{
    const float scale = clampRenderScale(renderScale);
    width = std::max(1, static_cast<int>(std::lround(static_cast<float>(outputWidth) * scale)));
    height = std::max(1, static_cast<int>(std::lround(static_cast<float>(outputHeight) * scale)));
    // Never above the picture, also after rounding.
    width = std::min(width, std::max(1, outputWidth));
    height = std::min(height, std::max(1, outputHeight));
}

Matrix4 jitteredClip(const Matrix4& matrix, float ndcX, float ndcY)
{
    // Column-major: m[column * 4 + row]. Row 0 gains ndcX times row 3, row 1 gains ndcY
    // times row 3, which is a translation of clip space applied after the matrix.
    Matrix4 out = matrix;
    for (int column = 0; column < 4; ++column)
    {
        const float w = matrix.m[column * 4 + 3];
        out.m[column * 4 + 0] += ndcX * w;
        out.m[column * 4 + 1] += ndcY * w;
    }
    return out;
}

} // namespace mh
