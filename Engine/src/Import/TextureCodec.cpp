#include "MostlyHarmless/TextureCodec.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/VisualStyle.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>

namespace mh
{

namespace
{

// BC7 interpolation weights for 4-bit indices, out of 64.
const int kWeights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

// Two RGBA ends as the decoder sees them: 7 stored bits and the shared low bit, 0..255.
struct Ends
{
    int value[2][4]{};
};

void buildPalette(const Ends& ends, int palette[16][4])
{
    for (int i = 0; i < 16; ++i)
    {
        for (int c = 0; c < 4; ++c)
        {
            palette[i][c] = ((64 - kWeights[i]) * ends.value[0][c] + kWeights[i] * ends.value[1][c] + 32) >> 6;
        }
    }
}

int squaredError(const std::uint8_t* texel, const int* color)
{
    int total = 0;
    for (int c = 0; c < 4; ++c)
    {
        const int d = static_cast<int>(texel[c]) - color[c];
        total += d * d;
    }
    return total;
}

// Best index per texel for these ends, and the block's total squared error.
int assignIndices(const std::uint8_t* rgba, const Ends& ends, int indices[16])
{
    int palette[16][4];
    buildPalette(ends, palette);
    float axis[4];
    float lengthSq = 0.f;
    for (int c = 0; c < 4; ++c)
    {
        axis[c] = static_cast<float>(ends.value[1][c] - ends.value[0][c]);
        lengthSq += axis[c] * axis[c];
    }
    int total = 0;
    for (int texel = 0; texel < 16; ++texel)
    {
        const std::uint8_t* p = rgba + texel * 4;
        // The palette lies on one line, so the projection lands next to the best entry.
        int guess = 0;
        if (lengthSq > 0.f)
        {
            float along = 0.f;
            for (int c = 0; c < 4; ++c)
            {
                along += (static_cast<float>(p[c]) - static_cast<float>(ends.value[0][c])) * axis[c];
            }
            guess = static_cast<int>(std::lround(std::clamp(along / lengthSq, 0.f, 1.f) * 15.f));
        }
        int best = guess;
        int bestError = squaredError(p, palette[guess]);
        for (int candidate = guess - 1; candidate <= guess + 1; candidate += 2)
        {
            if (candidate < 0 || candidate > 15)
            {
                continue;
            }
            const int error = squaredError(p, palette[candidate]);
            if (error < bestError)
            {
                bestError = error;
                best = candidate;
            }
        }
        indices[texel] = best;
        total += bestError;
    }
    return total;
}

// Rounds two real-valued ends to what mode 6 can store. Each end shares one low bit across
// its four channels: the bit that loses less is kept.
Ends quantize(const float ends[2][4])
{
    Ends out;
    for (int e = 0; e < 2; ++e)
    {
        int best[4]{};
        float bestError = -1.f;
        for (int p = 0; p < 2; ++p)
        {
            int candidate[4];
            float error = 0.f;
            for (int c = 0; c < 4; ++c)
            {
                const float value = std::clamp(ends[e][c], 0.f, 255.f);
                const int stored = std::clamp(static_cast<int>(std::floor((value - static_cast<float>(p)) * 0.5f + 0.5f)), 0, 127);
                candidate[c] = stored * 2 + p;
                const float d = static_cast<float>(candidate[c]) - value;
                error += d * d;
            }
            if (bestError < 0.f || error < bestError)
            {
                bestError = error;
                std::memcpy(best, candidate, sizeof(best));
            }
        }
        std::memcpy(out.value[e], best, sizeof(best));
    }
    return out;
}

// Ends that minimise the squared error for the indices already chosen. False when every texel
// took the same index, which leaves the two ends undetermined.
bool refitEnds(const std::uint8_t* rgba, const int indices[16], float ends[2][4])
{
    float aa = 0.f;
    float ab = 0.f;
    float bb = 0.f;
    float ap[4]{};
    float bp[4]{};
    for (int texel = 0; texel < 16; ++texel)
    {
        const float b = static_cast<float>(kWeights[indices[texel]]) / 64.f;
        const float a = 1.f - b;
        aa += a * a;
        ab += a * b;
        bb += b * b;
        for (int c = 0; c < 4; ++c)
        {
            const float value = static_cast<float>(rgba[texel * 4 + c]);
            ap[c] += a * value;
            bp[c] += b * value;
        }
    }
    const float det = aa * bb - ab * ab;
    if (std::fabs(det) < 1.0e-4f)
    {
        return false;
    }
    for (int c = 0; c < 4; ++c)
    {
        ends[0][c] = (ap[c] * bb - bp[c] * ab) / det;
        ends[1][c] = (bp[c] * aa - ap[c] * ab) / det;
    }
    return true;
}

// Little-endian bit stream into the 16 bytes of a block, low bit first.
struct BitWriter
{
    std::uint8_t* bytes;
    int position = 0;

    void write(int value, int bits)
    {
        for (int i = 0; i < bits; ++i)
        {
            if ((value >> i) & 1)
            {
                bytes[position >> 3] = static_cast<std::uint8_t>(bytes[position >> 3] | (1u << (position & 7)));
            }
            ++position;
        }
    }
};

struct BitReader
{
    const std::uint8_t* bytes;
    int position = 0;

    int read(int bits)
    {
        int value = 0;
        for (int i = 0; i < bits; ++i)
        {
            value |= ((bytes[position >> 3] >> (position & 7)) & 1) << i;
            ++position;
        }
        return value;
    }
};

void writeMode6(Ends ends, int indices[16], std::uint8_t* block)
{
    // The first index is stored without its top bit, which must then be 0. Swapping the two
    // ends mirrors every index and keeps the same colours.
    if (indices[0] >= 8)
    {
        for (int c = 0; c < 4; ++c)
        {
            std::swap(ends.value[0][c], ends.value[1][c]);
        }
        for (int texel = 0; texel < 16; ++texel)
        {
            indices[texel] = 15 - indices[texel];
        }
    }
    std::memset(block, 0, 16);
    BitWriter out{block};
    out.write(1 << 6, 7); // mode 6: six zero bits, then a one
    for (int c = 0; c < 4; ++c)
    {
        out.write(ends.value[0][c] >> 1, 7);
        out.write(ends.value[1][c] >> 1, 7);
    }
    out.write(ends.value[0][0] & 1, 1);
    out.write(ends.value[1][0] & 1, 1);
    out.write(indices[0], 3);
    for (int texel = 1; texel < 16; ++texel)
    {
        out.write(indices[texel], 4);
    }
}

std::uint32_t fnv1a(std::uint32_t hash, const std::uint8_t* bytes, std::size_t count)
{
    for (std::size_t i = 0; i < count; ++i)
    {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

// sRGB byte to linear light and back, for averaging mip texels.
float srgbToLinear(int value)
{
    const float c = static_cast<float>(value) / 255.f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

int linearToSrgb(float value)
{
    const float c = std::clamp(value, 0.f, 1.f);
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
    return std::clamp(static_cast<int>(std::lround(s * 255.f)), 0, 255);
}

// Half-size copy of a level: each texel is the mean of the 2x2 above it. An odd edge repeats
// its last row or column.
void downsample(
    const std::vector<std::uint8_t>& from,
    int fromWidth,
    int fromHeight,
    bool srgb,
    std::vector<std::uint8_t>& to,
    int toWidth,
    int toHeight)
{
    static float toLinear[256];
    static std::atomic<bool> tableReady{false};
    if (!tableReady.load())
    {
        for (int i = 0; i < 256; ++i)
        {
            toLinear[i] = srgbToLinear(i);
        }
        tableReady.store(true);
    }
    to.resize(static_cast<std::size_t>(toWidth) * static_cast<std::size_t>(toHeight) * 4u);
    for (int y = 0; y < toHeight; ++y)
    {
        const int y0 = std::min(y * 2, fromHeight - 1);
        const int y1 = std::min(y * 2 + 1, fromHeight - 1);
        for (int x = 0; x < toWidth; ++x)
        {
            const int x0 = std::min(x * 2, fromWidth - 1);
            const int x1 = std::min(x * 2 + 1, fromWidth - 1);
            const std::uint8_t* taps[4] = {
                &from[(static_cast<std::size_t>(y0) * fromWidth + x0) * 4u],
                &from[(static_cast<std::size_t>(y0) * fromWidth + x1) * 4u],
                &from[(static_cast<std::size_t>(y1) * fromWidth + x0) * 4u],
                &from[(static_cast<std::size_t>(y1) * fromWidth + x1) * 4u]};
            std::uint8_t* out = &to[(static_cast<std::size_t>(y) * toWidth + x) * 4u];
            for (int c = 0; c < 4; ++c)
            {
                if (srgb && c < 3)
                {
                    const float sum = toLinear[taps[0][c]] + toLinear[taps[1][c]] + toLinear[taps[2][c]] +
                                      toLinear[taps[3][c]];
                    out[c] = static_cast<std::uint8_t>(linearToSrgb(sum * 0.25f));
                }
                else
                {
                    const int sum = taps[0][c] + taps[1][c] + taps[2][c] + taps[3][c];
                    out[c] = static_cast<std::uint8_t>((sum + 2) / 4);
                }
            }
        }
    }
}

// Compresses one level into its blocks. A level whose size is not a multiple of 4 repeats its
// edge texels into the last blocks.
// ---- BC5: two BC4 blocks, one for red and one for green.

// The eight values of a BC4 block whose first end is over its second: the two ends, then six
// between them.
void bc4Palette(int high, int low, int palette[8])
{
    palette[0] = high;
    palette[1] = low;
    for (int step = 1; step <= 6; ++step)
    {
        palette[step + 1] = ((7 - step) * high + step * low + 3) / 7;
    }
}

// The index of the nearest value for each texel, and the squared error of them all.
int bc4Assign(const std::uint8_t* values, int high, int low, int indices[16])
{
    int palette[8];
    bc4Palette(high, low, palette);
    int error = 0;
    for (int texel = 0; texel < 16; ++texel)
    {
        int best = 0;
        int bestDistance = 1 << 30;
        for (int entry = 0; entry < 8; ++entry)
        {
            const int distance = (values[texel] - palette[entry]) * (values[texel] - palette[entry]);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                best = entry;
            }
        }
        indices[texel] = best;
        error += bestDistance;
    }
    return error;
}

// One channel of 16 texels into 8 bytes. The ends are the largest and smallest value, then
// moved to where the indices they gave fit best, while that makes the error smaller.
void encodeBc4(const std::uint8_t* values, std::uint8_t* block)
{
    int high = values[0];
    int low = values[0];
    for (int texel = 1; texel < 16; ++texel)
    {
        high = std::max<int>(high, values[texel]);
        low = std::min<int>(low, values[texel]);
    }
    int indices[16]{};
    if (high == low)
    {
        // One value: both ends are it, and every index names the first.
        block[0] = static_cast<std::uint8_t>(high);
        block[1] = static_cast<std::uint8_t>(low);
        std::memset(block + 2, 0, 6);
        return;
    }
    int error = bc4Assign(values, high, low, indices);
    for (int round = 0; round < 4 && error > 0; ++round)
    {
        // Least squares: each texel is high * (1 - t) + low * t, t its index's share.
        double aa = 0.0;
        double ab = 0.0;
        double bb = 0.0;
        double av = 0.0;
        double bv = 0.0;
        for (int texel = 0; texel < 16; ++texel)
        {
            const int index = indices[texel];
            const double t = index == 0 ? 0.0 : (index == 1 ? 1.0 : static_cast<double>(index - 1) / 7.0);
            const double a = 1.0 - t;
            aa += a * a;
            ab += a * t;
            bb += t * t;
            av += a * values[texel];
            bv += t * values[texel];
        }
        const double det = aa * bb - ab * ab;
        if (std::fabs(det) < 1.0e-9)
        {
            break;
        }
        const int tryHigh = std::clamp(static_cast<int>(std::lround((av * bb - bv * ab) / det)), 0, 255);
        const int tryLow = std::clamp(static_cast<int>(std::lround((bv * aa - av * ab) / det)), 0, 255);
        if (tryHigh <= tryLow)
        {
            break;
        }
        int tryIndices[16];
        const int tryError = bc4Assign(values, tryHigh, tryLow, tryIndices);
        if (tryError >= error)
        {
            break;
        }
        error = tryError;
        high = tryHigh;
        low = tryLow;
        std::memcpy(indices, tryIndices, sizeof(indices));
    }
    block[0] = static_cast<std::uint8_t>(high);
    block[1] = static_cast<std::uint8_t>(low);
    std::uint64_t bits = 0;
    for (int texel = 0; texel < 16; ++texel)
    {
        bits |= static_cast<std::uint64_t>(indices[texel]) << (3 * texel);
    }
    for (int byte = 0; byte < 6; ++byte)
    {
        block[2 + byte] = static_cast<std::uint8_t>((bits >> (8 * byte)) & 0xFFu);
    }
}

void decodeBc4(const std::uint8_t* block, std::uint8_t values[16])
{
    const int first = block[0];
    const int second = block[1];
    int palette[8];
    if (first > second)
    {
        bc4Palette(first, second, palette);
    }
    else
    {
        // The other kind of block, which encodeBc4 writes only with both ends alike: four
        // values between the ends, then 0 and 255.
        palette[0] = first;
        palette[1] = second;
        for (int step = 1; step <= 4; ++step)
        {
            palette[step + 1] = ((5 - step) * first + step * second + 2) / 5;
        }
        palette[6] = 0;
        palette[7] = 255;
    }
    std::uint64_t bits = 0;
    for (int byte = 0; byte < 6; ++byte)
    {
        bits |= static_cast<std::uint64_t>(block[2 + byte]) << (8 * byte);
    }
    for (int texel = 0; texel < 16; ++texel)
    {
        values[texel] = static_cast<std::uint8_t>(palette[(bits >> (3 * texel)) & 0x7u]);
    }
}

void compressLevel(const std::uint8_t* pixels, int width, int height, std::uint8_t* blocks, unsigned threads, bool twoChannel = false)
{
    const int blocksX = (width + 3) / 4;
    const int blocksY = (height + 3) / 4;
    const auto rows = [&](int firstRow, int lastRow) {
        std::uint8_t texels[64];
        for (int by = firstRow; by < lastRow; ++by)
        {
            for (int bx = 0; bx < blocksX; ++bx)
            {
                for (int ty = 0; ty < 4; ++ty)
                {
                    const int y = std::min(by * 4 + ty, height - 1);
                    for (int tx = 0; tx < 4; ++tx)
                    {
                        const int x = std::min(bx * 4 + tx, width - 1);
                        std::memcpy(
                            texels + (ty * 4 + tx) * 4,
                            pixels + (static_cast<std::size_t>(y) * width + x) * 4u,
                            4);
                    }
                }
                std::uint8_t* block = blocks + (static_cast<std::size_t>(by) * blocksX + bx) * 16u;
                if (twoChannel)
                {
                    encodeBc5Block(texels, block);
                }
                else
                {
                    encodeBc7Block(texels, block);
                }
            }
        }
    };
    const unsigned workers = std::min<unsigned>(threads, static_cast<unsigned>(blocksY));
    if (workers <= 1 || blocksX * blocksY < 256)
    {
        rows(0, blocksY);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(workers);
    for (unsigned worker = 0; worker < workers; ++worker)
    {
        const int first = static_cast<int>(static_cast<std::uint64_t>(blocksY) * worker / workers);
        const int last = static_cast<int>(static_cast<std::uint64_t>(blocksY) * (worker + 1) / workers);
        pool.emplace_back(rows, first, last);
    }
    for (std::thread& thread : pool)
    {
        thread.join();
    }
}

// DDS layout: the magic, a 124-byte header, and the 20-byte DX10 extension.
constexpr std::uint32_t kDdsMagic = 0x20534444u; // "DDS "
constexpr std::uint32_t kDdsHeaderWords = 31;
constexpr std::uint32_t kDx10Words = 5;
constexpr std::uint32_t kDxgiBc5Unorm = 83;
constexpr std::uint32_t kDxgiBc7Unorm = 98;
constexpr std::uint32_t kDxgiBc7Srgb = 99;
constexpr std::uint32_t kSourceTag = 0x5854484Du; // "MHTX" in the first reserved word
constexpr std::size_t kDdsDataOffset = 4u + kDdsHeaderWords * 4u + kDx10Words * 4u;

std::uint32_t levelBytes(int width, int height)
{
    return static_cast<std::uint32_t>(((width + 3) / 4) * ((height + 3) / 4) * 16);
}

// Reads the header words and checks they describe a BC7 or a BC5 texture this file wrote or
// another tool could have. words holds the 36 words after the magic.
bool parseDdsHeader(const std::uint32_t* words, CompressedImage& out, std::uint32_t& mipCount)
{
    if (words[0] != 124u || words[18] != 32u || words[20] != 0x30315844u) // header size, pixel format size, "DX10"
    {
        return false;
    }
    const std::uint32_t format = words[kDdsHeaderWords];
    if ((format != kDxgiBc7Unorm && format != kDxgiBc7Srgb && format != kDxgiBc5Unorm) || words[kDdsHeaderWords + 1] != 3u)
    {
        return false;
    }
    out.twoChannel = format == kDxgiBc5Unorm;
    out.height = static_cast<int>(words[2]);
    out.width = static_cast<int>(words[3]);
    mipCount = words[6] == 0u ? 1u : words[6];
    out.srgb = format == kDxgiBc7Srgb;
    out.sourceBytes = 0;
    out.sourceHash = 0;
    if (words[7] == kSourceTag)
    {
        out.sourceBytes = static_cast<std::uint64_t>(words[8]) | (static_cast<std::uint64_t>(words[9]) << 32);
        out.sourceHash = words[10];
        // Zero in a copy written before these two were.
        out.sourceWidth = words[11] <= 65536u ? static_cast<int>(words[11]) : 0;
        out.sourceHeight = words[12] <= 65536u ? static_cast<int>(words[12]) : 0;
    }
    return out.width > 0 && out.height > 0 && out.width <= 16384 && out.height <= 16384 && mipCount <= 15u;
}

std::atomic<bool> g_textureCompression{false};
std::atomic<bool> g_uiSheetCompression{false};

} // namespace

void encodeBc7Block(const std::uint8_t* rgba, std::uint8_t* block)
{
    // The colour line: through the mean, along the direction the texels spread most.
    float mean[4]{};
    for (int texel = 0; texel < 16; ++texel)
    {
        for (int c = 0; c < 4; ++c)
        {
            mean[c] += static_cast<float>(rgba[texel * 4 + c]);
        }
    }
    for (int c = 0; c < 4; ++c)
    {
        mean[c] /= 16.f;
    }
    float covariance[4][4]{};
    for (int texel = 0; texel < 16; ++texel)
    {
        float d[4];
        for (int c = 0; c < 4; ++c)
        {
            d[c] = static_cast<float>(rgba[texel * 4 + c]) - mean[c];
        }
        for (int a = 0; a < 4; ++a)
        {
            for (int b = 0; b < 4; ++b)
            {
                covariance[a][b] += d[a] * d[b];
            }
        }
    }
    // Power iteration from the diagonal: the channel that varies most leads.
    float axis[4] = {covariance[0][0], covariance[1][1], covariance[2][2], covariance[3][3]};
    const float spread = axis[0] + axis[1] + axis[2] + axis[3];
    float ends[2][4];
    if (spread < 0.5f)
    {
        // One colour. Both ends are it.
        for (int c = 0; c < 4; ++c)
        {
            ends[0][c] = mean[c];
            ends[1][c] = mean[c];
        }
    }
    else
    {
        for (int iteration = 0; iteration < 8; ++iteration)
        {
            float next[4]{};
            float length = 0.f;
            for (int a = 0; a < 4; ++a)
            {
                for (int b = 0; b < 4; ++b)
                {
                    next[a] += covariance[a][b] * axis[b];
                }
                length += next[a] * next[a];
            }
            length = std::sqrt(length);
            if (length < 1.0e-6f)
            {
                break;
            }
            for (int c = 0; c < 4; ++c)
            {
                axis[c] = next[c] / length;
            }
        }
        float low = 0.f;
        float high = 0.f;
        for (int texel = 0; texel < 16; ++texel)
        {
            float along = 0.f;
            for (int c = 0; c < 4; ++c)
            {
                along += (static_cast<float>(rgba[texel * 4 + c]) - mean[c]) * axis[c];
            }
            low = texel == 0 ? along : std::min(low, along);
            high = texel == 0 ? along : std::max(high, along);
        }
        for (int c = 0; c < 4; ++c)
        {
            ends[0][c] = mean[c] + axis[c] * low;
            ends[1][c] = mean[c] + axis[c] * high;
        }
    }

    Ends best = quantize(ends);
    int bestIndices[16];
    int bestError = assignIndices(rgba, best, bestIndices);
    // Two rounds of refitting the ends to the chosen indices. Each is kept only if it helps.
    for (int round = 0; round < 2 && bestError > 0; ++round)
    {
        float refit[2][4];
        if (!refitEnds(rgba, bestIndices, refit))
        {
            break;
        }
        const Ends candidate = quantize(refit);
        int candidateIndices[16];
        const int candidateError = assignIndices(rgba, candidate, candidateIndices);
        if (candidateError >= bestError)
        {
            break;
        }
        best = candidate;
        bestError = candidateError;
        std::memcpy(bestIndices, candidateIndices, sizeof(bestIndices));
    }
    writeMode6(best, bestIndices, block);
}

bool decodeBc7Mode6Block(const std::uint8_t* block, std::uint8_t* rgba)
{
    BitReader in{block};
    if (in.read(7) != (1 << 6))
    {
        return false;
    }
    Ends ends;
    for (int c = 0; c < 4; ++c)
    {
        ends.value[0][c] = in.read(7) << 1;
        ends.value[1][c] = in.read(7) << 1;
    }
    const int low0 = in.read(1);
    const int low1 = in.read(1);
    for (int c = 0; c < 4; ++c)
    {
        ends.value[0][c] |= low0;
        ends.value[1][c] |= low1;
    }
    int palette[16][4];
    buildPalette(ends, palette);
    for (int texel = 0; texel < 16; ++texel)
    {
        const int index = in.read(texel == 0 ? 3 : 4);
        for (int c = 0; c < 4; ++c)
        {
            rgba[texel * 4 + c] = static_cast<std::uint8_t>(palette[index][c]);
        }
    }
    return true;
}

void encodeBc5Block(const std::uint8_t* rgba, std::uint8_t* block)
{
    std::uint8_t red[16];
    std::uint8_t green[16];
    for (int texel = 0; texel < 16; ++texel)
    {
        red[texel] = rgba[texel * 4];
        green[texel] = rgba[texel * 4 + 1];
    }
    encodeBc4(red, block);
    encodeBc4(green, block + 8);
}

void decodeBc5Block(const std::uint8_t* block, std::uint8_t* rgba)
{
    std::uint8_t red[16];
    std::uint8_t green[16];
    decodeBc4(block, red);
    decodeBc4(block + 8, green);
    for (int texel = 0; texel < 16; ++texel)
    {
        const float x = static_cast<float>(red[texel]) / 255.f * 2.f - 1.f;
        const float y = static_cast<float>(green[texel]) / 255.f * 2.f - 1.f;
        const float z = std::sqrt(std::max(1.f - x * x - y * y, 0.f));
        rgba[texel * 4] = red[texel];
        rgba[texel * 4 + 1] = green[texel];
        rgba[texel * 4 + 2] = static_cast<std::uint8_t>(std::lround((z * 0.5f + 0.5f) * 255.f));
        rgba[texel * 4 + 3] = 255;
    }
}

namespace
{

bool compressImage(const Image& image, CompressedImage& out, unsigned threads, bool twoChannel)
{
    out = CompressedImage{};
    const std::size_t expected =
        static_cast<std::size_t>(image.width > 0 ? image.width : 0) * static_cast<std::size_t>(image.height > 0 ? image.height : 0) * 4u;
    if (image.empty() || image.pixels.size() != expected)
    {
        return false;
    }
    if (threads == 0)
    {
        threads = std::max(1u, std::thread::hardware_concurrency());
    }
    out.width = image.width;
    out.height = image.height;
    // A two-channel image holds numbers, not colours.
    out.twoChannel = twoChannel;
    out.srgb = !twoChannel && image.format == PixelFormat::RGBA8Srgb;
    out.sourceWidth = image.width;
    out.sourceHeight = image.height;

    std::vector<std::uint8_t> current = image.pixels;
    int width = image.width;
    int height = image.height;
    for (;;)
    {
        CompressedImage::Level level;
        level.width = width;
        level.height = height;
        level.offset = static_cast<std::uint32_t>(out.data.size());
        level.size = levelBytes(width, height);
        out.data.resize(out.data.size() + level.size);
        compressLevel(current.data(), width, height, out.data.data() + level.offset, threads, twoChannel);
        out.levels.push_back(level);
        if (width == 1 && height == 1)
        {
            break;
        }
        const int nextWidth = std::max(1, width / 2);
        const int nextHeight = std::max(1, height / 2);
        std::vector<std::uint8_t> next;
        downsample(current, width, height, out.srgb, next, nextWidth, nextHeight);
        current.swap(next);
        width = nextWidth;
        height = nextHeight;
    }
    return true;
}

} // namespace

bool compressImageBc7(const Image& image, CompressedImage& out, unsigned threads)
{
    return compressImage(image, out, threads, false);
}

bool compressImageBc5(const Image& image, CompressedImage& out, unsigned threads)
{
    return compressImage(image, out, threads, true);
}

bool halveImage(const Image& image, Image& out)
{
    const std::size_t expected =
        static_cast<std::size_t>(image.width > 0 ? image.width : 0) * static_cast<std::size_t>(image.height > 0 ? image.height : 0) * 4u;
    if (image.empty() || image.pixels.size() != expected || (image.width == 1 && image.height == 1))
    {
        out = Image{};
        return false;
    }
    Image half;
    half.width = std::max(1, image.width / 2);
    half.height = std::max(1, image.height / 2);
    half.format = image.format;
    downsample(image.pixels, image.width, image.height, image.format == PixelFormat::RGBA8Srgb, half.pixels, half.width, half.height);
    out = std::move(half);
    return true;
}

int dropCompressedLevels(CompressedImage& image, int maxSize)
{
    if (image.empty() || maxSize < 1)
    {
        return 0;
    }
    std::size_t gone = 0;
    while (gone + 1 < image.levels.size() && std::max(image.levels[gone].width, image.levels[gone].height) > maxSize)
    {
        ++gone;
    }
    if (gone == 0)
    {
        return 0;
    }
    const std::uint32_t cut = image.levels[gone].offset;
    if (cut > image.data.size())
    {
        return 0;
    }
    // A copy that does not say how large its image was is as large as it: said now.
    if (image.sourceWidth <= 0 || image.sourceHeight <= 0)
    {
        image.sourceWidth = image.width;
        image.sourceHeight = image.height;
    }
    image.data.erase(image.data.begin(), image.data.begin() + cut);
    image.levels.erase(image.levels.begin(), image.levels.begin() + static_cast<std::ptrdiff_t>(gone));
    for (CompressedImage::Level& level : image.levels)
    {
        level.offset -= cut;
    }
    image.width = image.levels[0].width;
    image.height = image.levels[0].height;
    return static_cast<int>(gone);
}

bool decodeCompressedImage(const CompressedImage& compressed, Image& out)
{
    out = Image{};
    if (compressed.empty())
    {
        return false;
    }
    const CompressedImage::Level& level = compressed.levels[0];
    const int blocksX = (level.width + 3) / 4;
    const int blocksY = (level.height + 3) / 4;
    if (static_cast<std::size_t>(level.offset) + static_cast<std::size_t>(blocksX) * blocksY * 16u > compressed.data.size())
    {
        return false;
    }
    out.width = level.width;
    out.height = level.height;
    out.format = compressed.srgb ? PixelFormat::RGBA8Srgb : PixelFormat::RGBA8Unorm;
    out.pixels.resize(static_cast<std::size_t>(level.width) * static_cast<std::size_t>(level.height) * 4u);
    std::uint8_t texels[64];
    for (int by = 0; by < blocksY; ++by)
    {
        for (int bx = 0; bx < blocksX; ++bx)
        {
            const std::uint8_t* block = compressed.data.data() + level.offset + (static_cast<std::size_t>(by) * blocksX + bx) * 16u;
            if (compressed.twoChannel)
            {
                decodeBc5Block(block, texels);
            }
            else if (!decodeBc7Mode6Block(block, texels))
            {
                out = Image{};
                return false;
            }
            for (int ty = 0; ty < 4 && by * 4 + ty < level.height; ++ty)
            {
                for (int tx = 0; tx < 4 && bx * 4 + tx < level.width; ++tx)
                {
                    std::memcpy(
                        &out.pixels[(static_cast<std::size_t>(by * 4 + ty) * level.width + (bx * 4 + tx)) * 4u],
                        texels + (ty * 4 + tx) * 4,
                        4);
                }
            }
        }
    }
    return true;
}

bool loadImageFromCompressedCopy(const std::filesystem::path& texture, Image& out, ColorSpace space)
{
    const ColorSpace other = space == ColorSpace::sRGB ? ColorSpace::Linear : ColorSpace::sRGB;
    for (const ColorSpace tryThis : {space, other})
    {
        CompressedImage compressed;
        if (loadCompressedImage(compressedTexturePath(texture, tryThis), compressed) && decodeCompressedImage(compressed, out))
        {
            // The caller asked for this colour space. The stored bytes do not depend on it.
            out.format = space == ColorSpace::sRGB ? PixelFormat::RGBA8Srgb : PixelFormat::RGBA8Unorm;
            return true;
        }
    }
    out = Image{};
    return false;
}

bool saveCompressedImage(const std::filesystem::path& path, const CompressedImage& image)
{
    if (image.empty())
    {
        return false;
    }
    std::uint32_t words[kDdsHeaderWords + kDx10Words]{};
    words[0] = 124u;
    // caps, height, width, pixel format, mip count, linear size
    words[1] = 0x1u | 0x2u | 0x4u | 0x1000u | 0x20000u | 0x80000u;
    words[2] = static_cast<std::uint32_t>(image.height);
    words[3] = static_cast<std::uint32_t>(image.width);
    words[4] = image.levels[0].size;
    words[6] = static_cast<std::uint32_t>(image.levels.size());
    words[7] = kSourceTag;
    words[8] = static_cast<std::uint32_t>(image.sourceBytes & 0xFFFFFFFFu);
    words[9] = static_cast<std::uint32_t>(image.sourceBytes >> 32);
    words[10] = image.sourceHash;
    words[11] = static_cast<std::uint32_t>(std::max(image.sourceWidth, 0));
    words[12] = static_cast<std::uint32_t>(std::max(image.sourceHeight, 0));
    // Words 18 to 25 are the pixel format: its size, its flags, and the four-character code.
    words[18] = 32u;
    words[19] = 0x4u;
    words[20] = 0x30315844u; // "DX10"
    words[26] = 0x1000u | (image.levels.size() > 1 ? 0x400000u | 0x8u : 0u);
    words[kDdsHeaderWords] = image.twoChannel ? kDxgiBc5Unorm : (image.srgb ? kDxgiBc7Srgb : kDxgiBc7Unorm);
    words[kDdsHeaderWords + 1] = 3u; // a 2D texture
    words[kDdsHeaderWords + 3] = 1u; // one array slice

    // Written to a temporary name first, so a reader never finds half a file.
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            return false;
        }
        file.write(reinterpret_cast<const char*>(&kDdsMagic), 4);
        file.write(reinterpret_cast<const char*>(words), sizeof(words));
        file.write(reinterpret_cast<const char*>(image.data.data()), static_cast<std::streamsize>(image.data.size()));
        if (!file)
        {
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec)
    {
        std::filesystem::remove(path, ec);
        std::filesystem::rename(temporary, path, ec);
    }
    return !ec;
}

bool loadCompressedImage(const std::filesystem::path& path, CompressedImage& out)
{
    out = CompressedImage{};
    mh::files::Stream file(path);
    if (!file)
    {
        return false;
    }
    std::uint32_t magic = 0;
    std::uint32_t words[kDdsHeaderWords + kDx10Words]{};
    file.read(reinterpret_cast<char*>(&magic), 4);
    file.read(reinterpret_cast<char*>(words), sizeof(words));
    std::uint32_t mipCount = 0;
    if (!file || magic != kDdsMagic || !parseDdsHeader(words, out, mipCount))
    {
        out = CompressedImage{};
        return false;
    }
    std::size_t total = 0;
    int width = out.width;
    int height = out.height;
    for (std::uint32_t mip = 0; mip < mipCount; ++mip)
    {
        CompressedImage::Level level;
        level.width = width;
        level.height = height;
        level.offset = static_cast<std::uint32_t>(total);
        level.size = levelBytes(width, height);
        total += level.size;
        out.levels.push_back(level);
        width = std::max(1, width / 2);
        height = std::max(1, height / 2);
    }
    out.data.resize(total);
    file.read(reinterpret_cast<char*>(out.data.data()), static_cast<std::streamsize>(total));
    if (!file)
    {
        out = CompressedImage{};
        return false;
    }
    return true;
}

bool compressedImageTwoChannel(const std::filesystem::path& path)
{
    mh::files::Stream file(path);
    if (!file)
    {
        return false;
    }
    std::uint32_t magic = 0;
    std::uint32_t words[kDdsHeaderWords + kDx10Words]{};
    file.read(reinterpret_cast<char*>(&magic), 4);
    file.read(reinterpret_cast<char*>(words), sizeof(words));
    CompressedImage header;
    std::uint32_t mipCount = 0;
    return file && magic == kDdsMagic && parseDdsHeader(words, header, mipCount) && header.twoChannel;
}

bool compressedImageSource(const std::filesystem::path& path, std::uint64_t& bytes, std::uint32_t& hash)
{
    bytes = 0;
    hash = 0;
    // The header alone: a load asks this of every texture, and of most not to read them.
    std::uint32_t magic = 0;
    std::uint32_t words[kDdsHeaderWords + kDx10Words]{};
    std::vector<std::uint8_t> start;
    if (!mh::files::readStart(path, sizeof(magic) + sizeof(words), start) || start.size() < sizeof(magic) + sizeof(words))
    {
        return false;
    }
    std::memcpy(&magic, start.data(), sizeof(magic));
    std::memcpy(words, start.data() + sizeof(magic), sizeof(words));
    CompressedImage header;
    std::uint32_t mipCount = 0;
    if (magic != kDdsMagic || !parseDdsHeader(words, header, mipCount) || header.sourceBytes == 0)
    {
        return false;
    }
    bytes = header.sourceBytes;
    hash = header.sourceHash;
    return true;
}

std::uint64_t compressedImageSourceBytes(const std::filesystem::path& path)
{
    std::uint64_t bytes = 0;
    std::uint32_t hash = 0;
    return compressedImageSource(path, bytes, hash) ? bytes : 0;
}

bool compressedCopySource(
    const std::filesystem::path& texture, ColorSpace space, std::uint64_t& sourceBytes, std::uint32_t& sourceHash)
{
    if (!compressedImageSource(compressedTexturePath(texture, space), sourceBytes, sourceHash))
    {
        return false;
    }
    if (!files::exists(texture))
    {
        return true;
    }
    std::uint64_t actual = 0;
    return textureCompression() && files::size(texture, actual) && actual == sourceBytes;
}

bool compressedCopyReady(const std::filesystem::path& texture, ColorSpace space)
{
    std::uint64_t bytes = 0;
    std::uint32_t hash = 0;
    return compressedCopySource(texture, space, bytes, hash);
}

std::filesystem::path compressedTexturePath(const std::filesystem::path& texture, ColorSpace space)
{
    std::filesystem::path path = texture;
    path += space == ColorSpace::sRGB ? ".bc7s.dds" : ".bc7l.dds";
    return path;
}

bool hashFile(const std::filesystem::path& path, std::uint64_t& bytes, std::uint32_t& hash)
{
    bytes = 0;
    hash = 2166136261u;
    mh::files::Stream file(path);
    if (!file)
    {
        return false;
    }
    std::vector<std::uint8_t> buffer(1u << 16);
    for (;;)
    {
        file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = file.gcount();
        if (got <= 0)
        {
            break;
        }
        hash = fnv1a(hash, buffer.data(), static_cast<std::size_t>(got));
        bytes += static_cast<std::uint64_t>(got);
    }
    return true;
}

void setTextureCompression(bool enabled)
{
    g_textureCompression.store(enabled);
}

bool textureCompression()
{
    return g_textureCompression.load();
}

void setUiSheetCompression(bool enabled)
{
    g_uiSheetCompression.store(enabled);
}

bool uiSheetCompression()
{
    return g_uiSheetCompression.load();
}

ColorSpace materialTextureColorSpace(const char* slot, const char* shader)
{
    // Terrain shaders reuse the 4 material slots as layer albedos (all sRGB).
    if (shader && isTerrainShaderName(shader))
    {
        return ColorSpace::sRGB;
    }
    const std::string name = slot ? slot : "";
    if (name == "albedo" || name == "diffuse" || name == "baseColor")
    {
        return ColorSpace::sRGB;
    }
    return ColorSpace::Linear;
}

} // namespace mh
