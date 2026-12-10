#include "MostlyHarmless/SkyImage.h"

#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Paths.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <thread>

namespace mh
{
namespace
{

constexpr float kPi = 3.14159265358979f;
const char* const kFaceNames[kSkyFaceCount] = {"right", "left", "up", "down", "front", "back"};

// The axes of each face picture as Unity places it: the way it looks, its up and its
// right, in the engine's axes.
struct FaceAxes
{
    vector3 forward;
    vector3 up;
    vector3 right;
};
const FaceAxes kFaceAxes[kSkyFaceCount] = {
    {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}},
    {{-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}},
    {{0.f, 1.f, 0.f}, {0.f, 0.f, -1.f}, {-1.f, 0.f, 0.f}},
    {{0.f, -1.f, 0.f}, {0.f, 0.f, 1.f}, {-1.f, 0.f, 0.f}},
    {{0.f, 0.f, 1.f}, {0.f, 1.f, 0.f}, {-1.f, 0.f, 0.f}},
    {{0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}},
};

float dot3(const vector3& a, const vector3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

const std::array<float, 256>& decodeTable()
{
    static const std::array<float, 256> table = [] {
        std::array<float, 256> values{};
        for (int i = 0; i < 256; ++i)
        {
            const float c = static_cast<float>(i) / 255.f;
            values[static_cast<std::size_t>(i)] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return values;
    }();
    return table;
}

// Linear to an sRGB byte through a table of 65536 steps over 0..1: a byte decoded and
// encoded again comes back unchanged.
constexpr int kEncodeSteps = 65536;
const std::vector<std::uint8_t>& encodeTable()
{
    static const std::vector<std::uint8_t> table = [] {
        std::vector<std::uint8_t> values(kEncodeSteps);
        for (int i = 0; i < kEncodeSteps; ++i)
        {
            const float l = (static_cast<float>(i) + 0.5f) / static_cast<float>(kEncodeSteps);
            const float c = l <= 0.0031308f ? l * 12.92f : 1.055f * std::pow(l, 1.f / 2.4f) - 0.055f;
            values[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(std::clamp(c * 255.f + 0.5f, 0.f, 255.f));
        }
        return values;
    }();
    return table;
}

std::uint8_t encode(float linear)
{
    if (!(linear > 0.f))
    {
        return 0;
    }
    if (linear >= 1.f)
    {
        return 255;
    }
    return encodeTable()[static_cast<std::size_t>(linear * static_cast<float>(kEncodeSteps))];
}

vector3 decodeTexel(const std::uint8_t* p)
{
    const std::array<float, 256>& table = decodeTable();
    return {table[p[0]], table[p[1]], table[p[2]]};
}

void storeTexel(std::uint8_t* p, const vector3& linear)
{
    p[0] = encode(linear.x);
    p[1] = encode(linear.y);
    p[2] = encode(linear.z);
    p[3] = 255;
}

int powerOfTwoNear(float edge)
{
    const float clamped = std::clamp(edge, static_cast<float>(kSkyFaceMin), static_cast<float>(kSkyFaceMax));
    const int exponent = static_cast<int>(std::lround(std::log2(clamped)));
    return std::clamp(1 << exponent, kSkyFaceMin, kSkyFaceMax);
}

int levelCount(int size)
{
    int levels = 1;
    while ((size >> (levels - 1)) > 1)
    {
        ++levels;
    }
    return levels;
}

// The GPU cube face and the s, t on it a direction lands at (the OpenGL and Vulkan table).
int cubeFace(const vector3& d, float& s, float& t)
{
    const float ax = std::fabs(d.x);
    const float ay = std::fabs(d.y);
    const float az = std::fabs(d.z);
    float sc = 0.f;
    float tc = 0.f;
    float ma = 1.f;
    int face = 0;
    if (ax >= ay && ax >= az)
    {
        face = d.x >= 0.f ? 0 : 1;
        ma = ax;
        sc = d.x >= 0.f ? -d.z : d.z;
        tc = -d.y;
    }
    else if (ay >= az)
    {
        face = d.y >= 0.f ? 2 : 3;
        ma = ay;
        sc = d.x;
        tc = d.y >= 0.f ? d.z : -d.z;
    }
    else
    {
        face = d.z >= 0.f ? 4 : 5;
        ma = az;
        sc = d.z >= 0.f ? d.x : -d.x;
        tc = -d.y;
    }
    if (!(ma > 0.f))
    {
        s = t = 0.5f;
        return 0;
    }
    s = (sc / ma + 1.f) * 0.5f;
    t = (tc / ma + 1.f) * 0.5f;
    return face;
}

// A cube in linear colour, for the blurred levels and the harmonics.
struct FloatCube
{
    int size = 0;
    std::vector<float> rgb;

    float* texel(int face, int x, int y)
    {
        return &rgb[((static_cast<std::size_t>(face) * size + y) * size + x) * 3u];
    }
    const float* texel(int face, int x, int y) const
    {
        return &rgb[((static_cast<std::size_t>(face) * size + y) * size + x) * 3u];
    }
    vector3 bilinear(int face, float s, float t) const
    {
        const float x = std::clamp(s * static_cast<float>(size) - 0.5f, 0.f, static_cast<float>(size - 1));
        const float y = std::clamp(t * static_cast<float>(size) - 0.5f, 0.f, static_cast<float>(size - 1));
        const int x0 = static_cast<int>(x);
        const int y0 = static_cast<int>(y);
        const int x1 = std::min(x0 + 1, size - 1);
        const int y1 = std::min(y0 + 1, size - 1);
        const float fx = x - static_cast<float>(x0);
        const float fy = y - static_cast<float>(y0);
        const float* a = texel(face, x0, y0);
        const float* b = texel(face, x1, y0);
        const float* c = texel(face, x0, y1);
        const float* d = texel(face, x1, y1);
        vector3 out;
        out.x = (a[0] * (1.f - fx) + b[0] * fx) * (1.f - fy) + (c[0] * (1.f - fx) + d[0] * fx) * fy;
        out.y = (a[1] * (1.f - fx) + b[1] * fx) * (1.f - fy) + (c[1] * (1.f - fx) + d[1] * fx) * fy;
        out.z = (a[2] * (1.f - fx) + b[2] * fx) * (1.f - fy) + (c[2] * (1.f - fx) + d[2] * fx) * fy;
        return out;
    }
};

FloatCube halveCube(const FloatCube& from)
{
    FloatCube to;
    to.size = std::max(1, from.size / 2);
    to.rgb.assign(static_cast<std::size_t>(kSkyFaceCount) * to.size * to.size * 3u, 0.f);
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        for (int y = 0; y < to.size; ++y)
        {
            for (int x = 0; x < to.size; ++x)
            {
                float* out = to.texel(face, x, y);
                for (int c = 0; c < 3; ++c)
                {
                    out[c] = 0.25f * (from.texel(face, 2 * x, 2 * y)[c] + from.texel(face, 2 * x + 1, 2 * y)[c] +
                                      from.texel(face, 2 * x, 2 * y + 1)[c] + from.texel(face, 2 * x + 1, 2 * y + 1)[c]);
                }
            }
        }
    }
    return to;
}

// Trilinear over a chain of cubes, lod in chain levels.
vector3 sampleChain(const std::vector<FloatCube>& chain, const vector3& direction, float lod)
{
    float s = 0.f;
    float t = 0.f;
    const int face = cubeFace(direction, s, t);
    const float top = static_cast<float>(chain.size() - 1);
    const float level = std::clamp(lod, 0.f, top);
    const int l0 = static_cast<int>(level);
    const int l1 = std::min(l0 + 1, static_cast<int>(chain.size()) - 1);
    const float f = level - static_cast<float>(l0);
    const vector3 a = chain[static_cast<std::size_t>(l0)].bilinear(face, s, t);
    if (f <= 0.f || l1 == l0)
    {
        return a;
    }
    const vector3 b = chain[static_cast<std::size_t>(l1)].bilinear(face, s, t);
    return a * (1.f - f) + b * f;
}

// Runs body(face) for the six faces on threads of their own. The web player is built
// without threads, and its renderer draws no sky picture: there they run one after another.
template <typename Body>
void forEachFace(const Body& body)
{
#ifdef __EMSCRIPTEN__
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        body(face);
    }
#else
    std::vector<std::thread> workers;
    workers.reserve(kSkyFaceCount);
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        workers.emplace_back([&body, face] { body(face); });
    }
    for (std::thread& worker : workers)
    {
        worker.join();
    }
#endif
}

std::uint8_t* levelFace(SkyCube& cube, int level, int face)
{
    const int edge = std::max(1, cube.info.size >> level);
    return cube.pixels.data() + skyCubeLevelOffset(cube.info.size, level) +
           static_cast<std::size_t>(face) * edge * edge * 4u;
}

// A level from the one above it: each texel the mean of four, in linear colour.
void halveLevel(SkyCube& cube, int level)
{
    const int edge = std::max(1, cube.info.size >> level);
    const int above = std::max(1, cube.info.size >> (level - 1));
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        const std::uint8_t* from = levelFace(cube, level - 1, face);
        std::uint8_t* to = levelFace(cube, level, face);
        for (int y = 0; y < edge; ++y)
        {
            for (int x = 0; x < edge; ++x)
            {
                const int x0 = std::min(2 * x, above - 1);
                const int y0 = std::min(2 * y, above - 1);
                const int x1 = std::min(2 * x + 1, above - 1);
                const int y1 = std::min(2 * y + 1, above - 1);
                const vector3 sum = decodeTexel(from + (static_cast<std::size_t>(y0) * above + x0) * 4u) +
                                    decodeTexel(from + (static_cast<std::size_t>(y0) * above + x1) * 4u) +
                                    decodeTexel(from + (static_cast<std::size_t>(y1) * above + x0) * 4u) +
                                    decodeTexel(from + (static_cast<std::size_t>(y1) * above + x1) * 4u);
                storeTexel(to + (static_cast<std::size_t>(y) * edge + x) * 4u, sum * 0.25f);
            }
        }
    }
}

FloatCube floatLevel(SkyCube& cube, int level)
{
    FloatCube out;
    out.size = std::max(1, cube.info.size >> level);
    out.rgb.resize(static_cast<std::size_t>(kSkyFaceCount) * out.size * out.size * 3u);
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        const std::uint8_t* from = levelFace(cube, level, face);
        for (int i = 0; i < out.size * out.size; ++i)
        {
            const vector3 c = decodeTexel(from + static_cast<std::size_t>(i) * 4u);
            float* to = out.texel(face, i % out.size, i / out.size);
            to[0] = c.x;
            to[1] = c.y;
            to[2] = c.z;
        }
    }
    return out;
}

float radicalInverse(std::uint32_t bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

// One level blurred for a roughness, from the chain that starts at the 128 texel level.
// The GGX lobe of the Disney style (alpha = roughness squared), seen straight on, by
// importance sampling: each sample reads the chain at the level whose texels are as large
// as the solid angle the sample stands for, so 64 samples come out smooth.
void blurLevel(SkyCube& cube, int level, float roughness, const std::vector<FloatCube>& chain)
{
    struct Sample
    {
        vector3 local;
        float weight = 0.f;
        float lod = 0.f;
    };
    constexpr int kSamples = 64;
    const float alpha = std::max(roughness * roughness, 0.001f);
    const float alpha2 = alpha * alpha;
    const float texelAngle = 4.f * kPi / (6.f * static_cast<float>(chain[0].size) * static_cast<float>(chain[0].size));
    std::vector<Sample> samples;
    samples.reserve(kSamples);
    for (int i = 0; i < kSamples; ++i)
    {
        const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(kSamples);
        const float v = radicalInverse(static_cast<std::uint32_t>(i));
        const float phi = 2.f * kPi * u;
        const float cosH = std::sqrt((1.f - v) / (1.f + (alpha2 - 1.f) * v));
        const float sinH = std::sqrt(std::max(0.f, 1.f - cosH * cosH));
        const vector3 h{sinH * std::cos(phi), sinH * std::sin(phi), cosH};
        // The light direction for a view along the normal: the half vector's mirror.
        const vector3 l{2.f * cosH * h.x, 2.f * cosH * h.y, 2.f * cosH * h.z - 1.f};
        if (l.z <= 0.f)
        {
            continue;
        }
        const float denom = cosH * cosH * (alpha2 - 1.f) + 1.f;
        const float d = alpha2 / (kPi * denom * denom);
        const float pdf = d * 0.25f;
        const float sampleAngle = 1.f / (static_cast<float>(kSamples) * std::max(pdf, 1e-6f));
        Sample sample;
        sample.local = l;
        sample.weight = l.z;
        sample.lod = std::max(0.f, 0.5f * std::log2(sampleAngle / texelAngle) + 1.f);
        samples.push_back(sample);
    }
    const int edge = std::max(1, cube.info.size >> level);
    forEachFace([&](int face) {
        std::uint8_t* to = levelFace(cube, level, face);
        for (int y = 0; y < edge; ++y)
        {
            for (int x = 0; x < edge; ++x)
            {
                const vector3 n = skyCubeDirection(
                    face,
                    (static_cast<float>(x) + 0.5f) / static_cast<float>(edge),
                    (static_cast<float>(y) + 0.5f) / static_cast<float>(edge));
                const vector3 up = std::fabs(n.y) < 0.999f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f};
                const vector3 tangent = cross(up, n).normalized();
                const vector3 bitangent = cross(n, tangent);
                vector3 sum;
                float weight = 0.f;
                for (const Sample& sample : samples)
                {
                    const vector3 l = tangent * sample.local.x + bitangent * sample.local.y + n * sample.local.z;
                    sum = sum + sampleChain(chain, l, sample.lod) * sample.weight;
                    weight += sample.weight;
                }
                storeTexel(to + (static_cast<std::size_t>(y) * edge + x) * 4u, weight > 0.f ? sum / weight : sum);
            }
        }
    });
}

// The nine harmonics of the diffuse light over pi, from a small cube in linear colour.
void projectHarmonics(const FloatCube& cube, SkyImageInfo& info)
{
    double sums[9][3]{};
    double total = 0.0;
    const float edge = static_cast<float>(cube.size);
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        for (int y = 0; y < cube.size; ++y)
        {
            for (int x = 0; x < cube.size; ++x)
            {
                const float s = (static_cast<float>(x) + 0.5f) / edge;
                const float t = (static_cast<float>(y) + 0.5f) / edge;
                const float a = 2.f * s - 1.f;
                const float b = 2.f * t - 1.f;
                // The solid angle of the texel: its area on the unit cube over the cube of
                // its distance.
                const float r2 = 1.f + a * a + b * b;
                const double weight = (4.f / (edge * edge)) / (r2 * std::sqrt(r2));
                const vector3 d = skyCubeDirection(face, s, t).normalized();
                const float basis[9] = {
                    0.282095f,
                    0.488603f * d.y,
                    0.488603f * d.z,
                    0.488603f * d.x,
                    1.092548f * d.x * d.y,
                    1.092548f * d.y * d.z,
                    0.315392f * (3.f * d.z * d.z - 1.f),
                    1.092548f * d.x * d.z,
                    0.546274f * (d.x * d.x - d.y * d.y)};
                const float* c = cube.texel(face, x, y);
                for (int i = 0; i < 9; ++i)
                {
                    for (int k = 0; k < 3; ++k)
                    {
                        sums[i][k] += static_cast<double>(c[k]) * basis[i] * weight;
                    }
                }
                total += weight;
            }
        }
    }
    // The texel areas sum to 4 pi up to rounding: scale them to it exactly.
    const double fix = total > 0.0 ? 4.0 * 3.14159265358979 / total : 0.0;
    // The cosine lobe over pi per band (1, 2/3, 1/4) times the constant of each term, so
    // the shader evaluates a plain polynomial.
    const float fold[9] = {
        1.f * 0.282095f,
        (2.f / 3.f) * 0.488603f,
        (2.f / 3.f) * 0.488603f,
        (2.f / 3.f) * 0.488603f,
        0.25f * 1.092548f,
        0.25f * 1.092548f,
        0.25f * 0.315392f,
        0.25f * 1.092548f,
        0.25f * 0.546274f};
    for (int i = 0; i < 9; ++i)
    {
        for (int k = 0; k < 3; ++k)
        {
            info.harmonics[i][k] = static_cast<float>(sums[i][k] * fix) * fold[i];
        }
    }
}

// The levels after level 0: smaller copies, the blurred levels, the harmonics.
void finishCube(SkyCube& cube)
{
    const int size = cube.info.size;
    cube.info.roughLevel = levelCount(size) - 7;
    for (int level = 1; level < cube.info.roughLevel; ++level)
    {
        halveLevel(cube, level);
    }
    // The blurred levels read the picture at 128 texels and the chain under it.
    std::vector<FloatCube> chain;
    chain.push_back(floatLevel(cube, cube.info.roughLevel - 1));
    while (chain.back().size > 1)
    {
        chain.push_back(halveCube(chain.back()));
    }
    for (int step = 0; step < kSkyRoughLevels; ++step)
    {
        blurLevel(cube, cube.info.roughLevel + step, kSkyRoughStep * static_cast<float>(step + 1), chain);
    }
    for (int level = cube.info.roughLevel + kSkyRoughLevels; level < cube.info.levels; ++level)
    {
        halveLevel(cube, level);
    }
    // 32 texels a face: plenty for nine harmonics.
    projectHarmonics(chain[2], cube.info);
}

void startCube(SkyCube& cube, int size)
{
    cube.info = SkyImageInfo{};
    cube.info.size = size;
    cube.info.levels = levelCount(size);
    cube.pixels.assign(skyCubeBytes(size, cube.info.levels), 0);
}

// A picture made half as large, in linear colour.
Image halveImage(const Image& from)
{
    Image to;
    to.width = std::max(1, from.width / 2);
    to.height = std::max(1, from.height / 2);
    to.format = from.format;
    to.pixels.resize(static_cast<std::size_t>(to.width) * to.height * 4u);
    for (int y = 0; y < to.height; ++y)
    {
        for (int x = 0; x < to.width; ++x)
        {
            const int x0 = std::min(2 * x, from.width - 1);
            const int x1 = std::min(2 * x + 1, from.width - 1);
            const int y0 = std::min(2 * y, from.height - 1);
            const int y1 = std::min(2 * y + 1, from.height - 1);
            const auto at = [&from](int px, int py) {
                return decodeTexel(&from.pixels[(static_cast<std::size_t>(py) * from.width + px) * 4u]);
            };
            const vector3 sum = at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1);
            storeTexel(&to.pixels[(static_cast<std::size_t>(y) * to.width + x) * 4u], sum * 0.25f);
        }
    }
    return to;
}

// Bilinear in linear colour. u wraps around a panorama; v, and u on a face, clamp.
vector3 pictureBilinear(const Image& image, float u, float v, bool wrapU)
{
    const float x = u * static_cast<float>(image.width) - 0.5f;
    const float y = std::clamp(v * static_cast<float>(image.height) - 0.5f, 0.f, static_cast<float>(image.height - 1));
    const int y0 = static_cast<int>(y);
    const int y1 = std::min(y0 + 1, image.height - 1);
    const float fy = y - static_cast<float>(y0);
    int x0 = 0;
    int x1 = 0;
    float fx = 0.f;
    if (wrapU)
    {
        const float floorX = std::floor(x);
        fx = x - floorX;
        x0 = static_cast<int>(floorX) % image.width;
        if (x0 < 0)
        {
            x0 += image.width;
        }
        x1 = (x0 + 1) % image.width;
    }
    else
    {
        const float cx = std::clamp(x, 0.f, static_cast<float>(image.width - 1));
        x0 = static_cast<int>(cx);
        x1 = std::min(x0 + 1, image.width - 1);
        fx = cx - static_cast<float>(x0);
    }
    const auto at = [&image](int px, int py) {
        return decodeTexel(&image.pixels[(static_cast<std::size_t>(py) * image.width + px) * 4u]);
    };
    return (at(x0, y0) * (1.f - fx) + at(x1, y0) * fx) * (1.f - fy) + (at(x0, y1) * (1.f - fx) + at(x1, y1) * fx) * fy;
}

bool fail(std::string* error, const std::string& reason)
{
    if (error)
    {
        *error = reason;
    }
    return false;
}

} // namespace

const char* skyFaceName(int face)
{
    return face >= 0 && face < kSkyFaceCount ? kFaceNames[face] : nullptr;
}

std::size_t skyCubeLevelOffset(int size, int level)
{
    std::size_t offset = 0;
    for (int l = 0; l < level; ++l)
    {
        const std::size_t edge = static_cast<std::size_t>(std::max(1, size >> l));
        offset += edge * edge * 4u * kSkyFaceCount;
    }
    return offset;
}

std::size_t skyCubeBytes(int size, int levels)
{
    return skyCubeLevelOffset(size, levels);
}

vector3 skyCubeDirection(int face, float s, float t)
{
    const float sc = 2.f * s - 1.f;
    const float tc = 2.f * t - 1.f;
    switch (face)
    {
    case 0:
        return {1.f, -tc, -sc};
    case 1:
        return {-1.f, -tc, sc};
    case 2:
        return {sc, 1.f, tc};
    case 3:
        return {sc, -1.f, -tc};
    case 4:
        return {sc, -tc, 1.f};
    case 5:
    default:
        return {-sc, -tc, -1.f};
    }
}

int skyFacePicture(const vector3& direction, float& u, float& v)
{
    int best = 0;
    float most = -1.f;
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        const float along = dot3(direction, kFaceAxes[face].forward);
        if (along > most)
        {
            most = along;
            best = face;
        }
    }
    const FaceAxes& axes = kFaceAxes[best];
    const float along = most > 0.f ? most : 1.f;
    u = 0.5f + 0.5f * dot3(direction, axes.right) / along;
    v = 0.5f - 0.5f * dot3(direction, axes.up) / along;
    return best;
}

void skyPanoramaPicture(const vector3& direction, float& u, float& v)
{
    const float length = std::sqrt(dot3(direction, direction));
    const vector3 d = length > 0.f ? direction / length : vector3{0.f, 0.f, -1.f};
    u = 0.5f - std::atan2(d.z, -d.x) / (2.f * kPi);
    u -= std::floor(u);
    v = std::acos(std::clamp(d.y, -1.f, 1.f)) / kPi;
}

vector3 skyHarmonicsLight(const SkyImageInfo& info, const vector3& n)
{
    const float terms[9] = {
        1.f, n.y, n.z, n.x, n.x * n.y, n.y * n.z, 3.f * n.z * n.z - 1.f, n.x * n.z, n.x * n.x - n.y * n.y};
    vector3 sum;
    for (int i = 0; i < 9; ++i)
    {
        sum.x += info.harmonics[i][0] * terms[i];
        sum.y += info.harmonics[i][1] * terms[i];
        sum.z += info.harmonics[i][2] * terms[i];
    }
    return {std::max(sum.x, 0.f), std::max(sum.y, 0.f), std::max(sum.z, 0.f)};
}

vector3 skyCubeTexel(const SkyCube& cube, const vector3& direction, int level)
{
    if (cube.info.size <= 0 || level < 0 || level >= cube.info.levels || cube.pixels.empty())
    {
        return {};
    }
    float s = 0.f;
    float t = 0.f;
    const int face = cubeFace(direction, s, t);
    const int edge = std::max(1, cube.info.size >> level);
    const int x = std::clamp(static_cast<int>(s * static_cast<float>(edge)), 0, edge - 1);
    const int y = std::clamp(static_cast<int>(t * static_cast<float>(edge)), 0, edge - 1);
    const std::size_t at = skyCubeLevelOffset(cube.info.size, level) +
                           (static_cast<std::size_t>(face) * edge * edge + static_cast<std::size_t>(y) * edge + x) * 4u;
    return decodeTexel(cube.pixels.data() + at);
}

bool buildSkyCubeFromPanorama(const Image& panorama, SkyCube& out, std::string* error)
{
    if (panorama.empty() || panorama.pixels.size() < static_cast<std::size_t>(panorama.width) * panorama.height * 4u)
    {
        return fail(error, "the panorama is empty");
    }
    const float ratio = static_cast<float>(panorama.width) / static_cast<float>(panorama.height);
    if (ratio < 1.5f || ratio > 2.5f)
    {
        return fail(error, "a panorama is twice as wide as it is high; this one is " + std::to_string(panorama.width) +
                               " x " + std::to_string(panorama.height));
    }
    // A quarter of the width covers the 90 degrees of a face.
    const int size = powerOfTwoNear(static_cast<float>(panorama.width) / 4.f);
    // Bilinear reads four texels: make a picture much larger than the cube smaller first,
    // so none of it is skipped.
    Image smaller;
    const Image* source = &panorama;
    while (source->width > size * 8)
    {
        smaller = halveImage(*source);
        source = &smaller;
    }
    startCube(out, size);
    forEachFace([&](int face) {
        std::uint8_t* to = levelFace(out, 0, face);
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                const vector3 d = skyCubeDirection(
                    face,
                    (static_cast<float>(x) + 0.5f) / static_cast<float>(size),
                    (static_cast<float>(y) + 0.5f) / static_cast<float>(size));
                float u = 0.f;
                float v = 0.f;
                skyPanoramaPicture(d, u, v);
                storeTexel(to + (static_cast<std::size_t>(y) * size + x) * 4u, pictureBilinear(*source, u, v, true));
            }
        }
    });
    finishCube(out);
    return true;
}

bool buildSkyCubeFromFaces(const Image* faces, SkyCube& out, std::string* error)
{
    if (!faces)
    {
        return fail(error, "no faces");
    }
    const int edge = faces[0].width;
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        const Image& image = faces[face];
        if (image.empty() || image.pixels.size() < static_cast<std::size_t>(image.width) * image.height * 4u)
        {
            return fail(error, std::string("the ") + kFaceNames[face] + " face is empty");
        }
        if (image.width != image.height || image.width != edge)
        {
            return fail(error, std::string("the faces are square and of one size; ") + kFaceNames[face] + " is " +
                                   std::to_string(image.width) + " x " + std::to_string(image.height) + " and right is " +
                                   std::to_string(edge) + " x " + std::to_string(faces[0].height));
        }
    }
    const int size = powerOfTwoNear(static_cast<float>(edge));
    startCube(out, size);
    forEachFace([&](int face) {
        std::uint8_t* to = levelFace(out, 0, face);
        if (edge == size)
        {
            // The same size: a GPU face is its picture mirrored left to right (the cube
            // table reads a face as seen from outside), so each row is copied backwards.
            const std::uint8_t* from = faces[face].pixels.data();
            for (int y = 0; y < size; ++y)
            {
                for (int x = 0; x < size; ++x)
                {
                    const std::uint8_t* texel = from + (static_cast<std::size_t>(y) * size + (size - 1 - x)) * 4u;
                    std::uint8_t* dest = to + (static_cast<std::size_t>(y) * size + x) * 4u;
                    dest[0] = texel[0];
                    dest[1] = texel[1];
                    dest[2] = texel[2];
                    dest[3] = 255;
                }
            }
            return;
        }
        Image smaller;
        const Image* source = &faces[face];
        while (source->width > size * 2)
        {
            smaller = halveImage(*source);
            source = &smaller;
        }
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                const vector3 d = skyCubeDirection(
                    face,
                    (static_cast<float>(x) + 0.5f) / static_cast<float>(size),
                    (static_cast<float>(y) + 0.5f) / static_cast<float>(size));
                float u = 0.f;
                float v = 0.f;
                // A direction through this face lands in its own picture.
                skyFacePicture(d, u, v);
                storeTexel(to + (static_cast<std::size_t>(y) * size + x) * 4u, pictureBilinear(*source, u, v, false));
            }
        }
    });
    finishCube(out);
    return true;
}

bool loadSkyCube(const SkyImageSettings& settings, const std::filesystem::path& folder, SkyCube& out, std::string* error)
{
    const auto resolve = [&folder](const std::string& file) {
        std::filesystem::path path = pathFromUtf8(file);
        return path.is_relative() ? folder / path : path;
    };
    if (settings.hasPanorama())
    {
        Image panorama;
        if (!loadImage(resolve(settings.panorama), panorama, ColorSpace::sRGB))
        {
            return fail(error, "could not read '" + settings.panorama + "'");
        }
        std::string reason;
        if (!buildSkyCubeFromPanorama(panorama, out, &reason))
        {
            return fail(error, "'" + settings.panorama + "': " + reason);
        }
        return true;
    }
    if (!settings.hasFaces())
    {
        return fail(error, "the sky names no panorama and not all six faces");
    }
    Image faces[kSkyFaceCount];
    for (int face = 0; face < kSkyFaceCount; ++face)
    {
        if (!loadImage(resolve(settings.faces[face]), faces[face], ColorSpace::sRGB))
        {
            return fail(error, std::string("could not read the ") + kFaceNames[face] + " face '" + settings.faces[face] + "'");
        }
    }
    return buildSkyCubeFromFaces(faces, out, error);
}

} // namespace mh
