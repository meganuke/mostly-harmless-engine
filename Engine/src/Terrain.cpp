#include "MostlyHarmless/Terrain.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#define STB_PERLIN_IMPLEMENTATION
#include "stb_perlin.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>
#include <vector>

namespace mh
{
namespace
{

float clampf(float v, float lo, float hi)
{
    return std::max(lo, std::min(hi, v));
}

int clampResolution(int resolution)
{
    return std::clamp(resolution, Terrain::kMinResolution, Terrain::kMaxResolution);
}

float fbm01(float x, float z, std::uint32_t seed, int octaves, float lacunarity, float gain)
{
    // Domain-offset by the full uint32 seed. stb_perlin_noise3_seed only uses the low 8 bits
    // of its seed argument, so truncating seed to a byte would make seed and seed+256 identical.
    const float ox = static_cast<float>(seed & 0xffffu);
    const float oz = static_cast<float>((seed >> 16) & 0xffffu);
    float sum = 0.f;
    float amp = 1.f;
    float freq = 1.f;
    float norm = 0.f;
    const int oct = std::max(1, octaves);
    for (int i = 0; i < oct; ++i)
    {
        const float octaveOx = ox + static_cast<float>(i) * 19.f;
        const float octaveOz = oz + static_cast<float>(i) * 47.f;
        const float n = stb_perlin_noise3(x * freq + octaveOx, 0.f, z * freq + octaveOz, 0, 0, 0);
        sum += n * amp;
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    if (norm <= 1e-8f)
    {
        return 0.5f;
    }
    return clampf((sum / norm) * 0.5f + 0.5f, 0.f, 1.f);
}

GameObject* findGameObject(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (GameObject* go = object ? object->asGameObject() : nullptr)
        {
            return go;
        }
    }
    return nullptr;
}

Collider* findCollider(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (Collider* collider = object ? object->asCollider() : nullptr)
        {
            return collider;
        }
    }
    return nullptr;
}

bool wantsTerrainLayerSync(Material* material, const std::string& materialId)
{
    if (!material)
    {
        return false;
    }
    return isTerrainShaderName(material->shader()) || material->terrainLayersActive()
        || materialId == "terrain_layered";
}

void writeTerrainLayers(Material& material, const Terrain& terrain, const Material* styleSource)
{
    material.setShader("gbuffer_terrain");
    // Documented: for gbuffer_terrain these slots are layer albedos (grass/dirt/rock/snow).
    material.setAlbedo(terrain.layerAlbedo(0));
    material.setNormal(terrain.layerAlbedo(1));
    material.setMetallicMap(terrain.layerAlbedo(2));
    material.setRoughnessMap(terrain.layerAlbedo(3));
    material.setTerrainBlend(
        terrain.maxHeight(),
        terrain.worldTiling(),
        terrain.heightDirtStart(),
        terrain.heightRockStart(),
        terrain.heightSnowStart(),
        terrain.slopeStart(),
        terrain.slopeFull(),
        terrain.triplanarStrength());
    // The drawn material is a per-object clone. Style scalars stay on the catalog
    // until this copy, so slider edits reach every terrain that shares the template.
    if (styleSource && styleSource != &material)
    {
        material.setAlbedoColor(styleSource->albedoColor());
        material.setEmissiveColor(styleSource->emissiveColor());
        material.setEmissiveIntensity(styleSource->emissiveIntensity());
        material.setMetallic(styleSource->metallic());
        material.setRoughness(styleSource->roughness());
    }
}


// How much of a brush reaches a place `distance` from its middle: all of it within
// (1 - falloff) of the radius, none at the rim.
float brushWeight(float distance, float radius, float falloff)
{
    if (radius <= 0.f || distance >= radius)
    {
        return 0.f;
    }
    const float inner = radius * (1.f - clampf(falloff, 0.f, 1.f));
    if (distance <= inner)
    {
        return 1.f;
    }
    const float t = 1.f - (distance - inner) / std::max(radius - inner, 1e-6f);
    return t * t * (3.f - 2.f * t);
}

// A grid of `from` samples a side brought to one of `to`, each new sample between the four
// old ones round it. `stride` values a sample.
template <typename T>
std::vector<T> resampleGrid(const std::vector<T>& source, int from, int to, int stride)
{
    std::vector<T> out(static_cast<std::size_t>(to) * static_cast<std::size_t>(to) * static_cast<std::size_t>(stride));
    if (from < 2 || to < 2 || source.size() < static_cast<std::size_t>(from) * static_cast<std::size_t>(from) * static_cast<std::size_t>(stride))
    {
        return out;
    }
    const float step = static_cast<float>(from - 1) / static_cast<float>(to - 1);
    for (int z = 0; z < to; ++z)
    {
        const float gz = static_cast<float>(z) * step;
        const int z0 = std::min(static_cast<int>(gz), from - 2);
        const float fz = gz - static_cast<float>(z0);
        for (int x = 0; x < to; ++x)
        {
            const float gx = static_cast<float>(x) * step;
            const int x0 = std::min(static_cast<int>(gx), from - 2);
            const float fx = gx - static_cast<float>(x0);
            for (int c = 0; c < stride; ++c)
            {
                const auto at = [&](int ix, int iz) {
                    return static_cast<float>(source[(static_cast<std::size_t>(iz) * static_cast<std::size_t>(from) + static_cast<std::size_t>(ix)) *
                                                         static_cast<std::size_t>(stride) + static_cast<std::size_t>(c)]);
                };
                const float low = at(x0, z0) + (at(x0 + 1, z0) - at(x0, z0)) * fx;
                const float high = at(x0, z0 + 1) + (at(x0 + 1, z0 + 1) - at(x0, z0 + 1)) * fx;
                const float value = low + (high - low) * fz;
                out[(static_cast<std::size_t>(z) * static_cast<std::size_t>(to) + static_cast<std::size_t>(x)) * static_cast<std::size_t>(stride) +
                    static_cast<std::size_t>(c)] = std::is_integral<T>::value ? static_cast<T>(value + 0.5f) : static_cast<T>(value);
            }
        }
    }
    return out;
}

// Bytes as text for a scene file: runs of one value (a count of 1 to 255, then the value),
// which is most of a map that was touched in a few places, then base64.
std::string packBytes(const std::vector<std::uint8_t>& bytes)
{
    std::vector<std::uint8_t> runs;
    for (std::size_t i = 0; i < bytes.size();)
    {
        std::size_t end = i + 1;
        while (end < bytes.size() && end - i < 255 && bytes[end] == bytes[i])
        {
            ++end;
        }
        runs.push_back(static_cast<std::uint8_t>(end - i));
        runs.push_back(bytes[i]);
        i = end;
    }
    static const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((runs.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < runs.size(); i += 3)
    {
        const std::uint32_t a = runs[i];
        const std::uint32_t b = i + 1 < runs.size() ? runs[i + 1] : 0u;
        const std::uint32_t c = i + 2 < runs.size() ? runs[i + 2] : 0u;
        const std::uint32_t word = (a << 16) | (b << 8) | c;
        text.push_back(kDigits[(word >> 18) & 63u]);
        text.push_back(kDigits[(word >> 12) & 63u]);
        text.push_back(i + 1 < runs.size() ? kDigits[(word >> 6) & 63u] : '=');
        text.push_back(i + 2 < runs.size() ? kDigits[word & 63u] : '=');
    }
    return text;
}

// False unless the text is what packBytes makes of exactly `expected` bytes.
bool unpackBytes(const std::string& text, std::size_t expected, std::vector<std::uint8_t>& out)
{
    out.clear();
    if (text.size() % 4 != 0)
    {
        return false;
    }
    const auto digit = [](char c) -> int {
        if (c >= 'A' && c <= 'Z')
        {
            return c - 'A';
        }
        if (c >= 'a' && c <= 'z')
        {
            return c - 'a' + 26;
        }
        if (c >= '0' && c <= '9')
        {
            return c - '0' + 52;
        }
        return c == '+' ? 62 : (c == '/' ? 63 : -1);
    };
    std::vector<std::uint8_t> runs;
    runs.reserve(text.size() / 4 * 3);
    for (std::size_t i = 0; i < text.size(); i += 4)
    {
        const bool last = i + 4 == text.size();
        const int pad = last ? (text[i + 3] == '=' ? (text[i + 2] == '=' ? 2 : 1) : 0) : 0;
        const int a = digit(text[i]);
        const int b = digit(text[i + 1]);
        const int c = pad >= 2 ? 0 : digit(text[i + 2]);
        const int d = pad >= 1 ? 0 : digit(text[i + 3]);
        if (a < 0 || b < 0 || c < 0 || d < 0)
        {
            return false;
        }
        const std::uint32_t word = (static_cast<std::uint32_t>(a) << 18) | (static_cast<std::uint32_t>(b) << 12) |
                                   (static_cast<std::uint32_t>(c) << 6) | static_cast<std::uint32_t>(d);
        runs.push_back(static_cast<std::uint8_t>(word >> 16));
        if (pad < 2)
        {
            runs.push_back(static_cast<std::uint8_t>(word >> 8));
        }
        if (pad < 1)
        {
            runs.push_back(static_cast<std::uint8_t>(word));
        }
    }
    if (runs.size() % 2 != 0)
    {
        return false;
    }
    out.reserve(expected);
    for (std::size_t i = 0; i < runs.size(); i += 2)
    {
        if (runs[i] == 0 || out.size() + runs[i] > expected)
        {
            out.clear();
            return false;
        }
        out.insert(out.end(), runs[i], runs[i + 1]);
    }
    if (out.size() != expected)
    {
        out.clear();
        return false;
    }
    return true;
}

// The mesh's vertices for a grid of heights: places, texture coordinates, normals by the
// heights either side (as the height field has them) and, where the ground is painted, the
// paint in the vertex colour: red, green and blue are each 1 less how much of the sample
// the first, second and third layer has, and alpha is 1 less how much of it is painted, the
// fourth layer having the rest. A vertex that is not painted is white and whole, as it was
// before there was paint, and what lies between a painted vertex and one that is not has
// less of the same paint, not another. Whole in alpha is not painted whatever the colour: a
// mesh with a colour of its own under a terrain material is drawn as it was.
std::vector<Vertex> terrainVertices(
    int n, float spacing, float uvTiles, const std::vector<float>& heights, const std::vector<float>& paint)
{
    std::vector<Vertex> vertices(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
    const bool painted = paint.size() == vertices.size() * 4u;
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x);
            Vertex& v = vertices[i];
            v.position = {static_cast<float>(x) * spacing, heights[i], static_cast<float>(z) * spacing};
            v.texCoord = {
                (static_cast<float>(x) / static_cast<float>(n - 1)) * uvTiles,
                (static_cast<float>(z) / static_cast<float>(n - 1)) * uvTiles};
            if (painted)
            {
                const float* p = &paint[i * 4u];
                v.color = {1.f - clampf(p[0], 0.f, 1.f), 1.f - clampf(p[1], 0.f, 1.f), 1.f - clampf(p[2], 0.f, 1.f)};
                v.alpha = 1.f - clampf(p[0] + p[1] + p[2] + p[3], 0.f, 1.f);
            }
            else
            {
                v.color = {1.f, 1.f, 1.f};
                v.alpha = 1.f;
            }

            // Central-difference normals (match heightfield).
            const int x0 = std::max(x - 1, 0);
            const int x1 = std::min(x + 1, n - 1);
            const int z0 = std::max(z - 1, 0);
            const int z1 = std::min(z + 1, n - 1);
            const float hL = heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x0)];
            const float hR = heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x1)];
            const float hD = heights[static_cast<std::size_t>(z0) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)];
            const float hU = heights[static_cast<std::size_t>(z1) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)];
            const float dx = static_cast<float>(x1 - x0) * spacing;
            const float dz = static_cast<float>(z1 - z0) * spacing;
            vector3 normal{-(hR - hL) / std::max(dx, 1e-8f), 1.f, -(hU - hD) / std::max(dz, 1e-8f)};
            const float len = normal.length();
            v.normal = len > 1e-8f ? normal * (1.f / len) : vector3{0.f, 1.f, 0.f};
            v.tangent = {1.f, 0.f, 0.f};
            v.bitangentSign = 1.f;
        }
    }
    return vertices;
}

// The samples a brush can reach, as a box of the grid. False when it reaches none, and for a
// place or a radius that is no number.
bool brushBox(float x, float z, float radius, float spacing, int n, int& x0, int& x1, int& z0, int& z1)
{
    if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(radius) || !(radius > 0.f) || n < 2)
    {
        return false;
    }
    const float last = static_cast<float>(n - 1);
    const float lowX = std::floor((x - radius) / spacing);
    const float highX = std::ceil((x + radius) / spacing);
    const float lowZ = std::floor((z - radius) / spacing);
    const float highZ = std::ceil((z + radius) / spacing);
    // Written so that a number too large to be one fails them.
    if (!(highX >= 0.f) || !(lowX <= last) || !(highZ >= 0.f) || !(lowZ <= last))
    {
        return false;
    }
    x0 = static_cast<int>(std::max(lowX, 0.f));
    x1 = static_cast<int>(std::min(highX, last));
    z0 = static_cast<int>(std::max(lowZ, 0.f));
    z1 = static_cast<int>(std::min(highZ, last));
    return x0 <= x1 && z0 <= z1;
}

// The sample nearest a place. False off the grid, and for a place that is no number.
bool nearestSample(float x, float z, float spacing, int n, int& gx, int& gz)
{
    const float fx = std::floor(x / spacing + 0.5f);
    const float fz = std::floor(z / spacing + 0.5f);
    const float last = static_cast<float>(n - 1);
    if (!(fx >= 0.f) || !(fz >= 0.f) || !(fx <= last) || !(fz <= last))
    {
        return false;
    }
    gx = static_cast<int>(fx);
    gz = static_cast<int>(fz);
    return true;
}

// The paint of the scene file, four bytes a sample (the share of the first three layers in
// the paint, the fourth having the rest, and 1 less how much of the sample is paint), from
// the amounts and back.
std::vector<std::uint8_t> paintBytes(const std::vector<float>& paint)
{
    std::vector<std::uint8_t> bytes(paint.size(), 255);
    const auto byte = [](float v) { return static_cast<std::uint8_t>(clampf(v, 0.f, 1.f) * 255.f + 0.5f); };
    for (std::size_t i = 0; i + 3 < paint.size(); i += 4)
    {
        const float covered = clampf(paint[i] + paint[i + 1] + paint[i + 2] + paint[i + 3], 0.f, 1.f);
        const std::uint8_t left = byte(1.f - covered);
        if (left == 255 || covered <= 0.f)
        {
            continue;
        }
        const float sum = paint[i] + paint[i + 1] + paint[i + 2] + paint[i + 3];
        bytes[i] = byte(paint[i] / sum);
        bytes[i + 1] = byte(paint[i + 1] / sum);
        bytes[i + 2] = byte(paint[i + 2] / sum);
        bytes[i + 3] = left;
    }
    return bytes;
}

std::vector<float> paintAmounts(const std::vector<std::uint8_t>& bytes)
{
    std::vector<float> paint(bytes.size(), 0.f);
    for (std::size_t i = 0; i + 3 < bytes.size(); i += 4)
    {
        const float covered = 1.f - static_cast<float>(bytes[i + 3]) / 255.f;
        if (covered <= 0.f)
        {
            continue;
        }
        float shares[4] = {
            static_cast<float>(bytes[i]) / 255.f, static_cast<float>(bytes[i + 1]) / 255.f, static_cast<float>(bytes[i + 2]) / 255.f, 0.f};
        shares[3] = std::max(0.f, 1.f - shares[0] - shares[1] - shares[2]);
        const float sum = std::max(shares[0] + shares[1] + shares[2] + shares[3], 1e-6f);
        for (int layer = 0; layer < 4; ++layer)
        {
            paint[i + static_cast<std::size_t>(layer)] = shares[layer] / sum * covered;
        }
    }
    return paint;
}

// Whether a material draws a terrain's paint: one of the terrain shaders. Any other takes
// the vertex colour for a tint.
bool drawsPaint(const Material* material)
{
    return material && (isTerrainShaderName(material->shader()) || material->terrainLayersActive());
}

} // namespace

// The generated heights of the last regenerate, and what was sculpted and painted over them.
// Each of the two edits is on a grid of its own until regenerate brings it to the terrain's.
struct Terrain::Edits
{
    int resolution = 0;
    std::vector<float> base;
    std::vector<float> offset;
    int offsetResolution = 0;
    // How much of each sample each of the four layers has, which add up to how much of it
    // is paint. Finer than the scene file's bytes, so that a weak brush adds up over its
    // touches and one that takes paint away comes to the end of it.
    std::vector<float> paint;
    int paintResolution = 0;
    // Whether any sample has paint, looked for when asked after a change.
    bool paintAny = false;
    bool paintAnyFresh = false;
    bool colliderStale = false;
    // The mesh's vertices carry the paint: the material is one that draws it.
    bool paintDrawn = false;
    // The mesh is without what it draws from far away, which a touch on the ground takes.
    bool meshBare = false;
    // Touches between beginTouches and endTouches leave the mesh for the end.
    int held = 0;
    bool heldMesh = false;
    bool heldGround = false;
    // Where the ground moved since the collider was made, in the terrain's own space, and
    // between which heights: what sleeps there is woken when the collider is made again.
    bool moved = false;
    float movedLow[3] = {0.f, 0.f, 0.f};
    float movedHigh[3] = {0.f, 0.f, 0.f};
    void noteMoved(float x0, float z0, float x1, float z1, float low, float high)
    {
        if (!moved)
        {
            movedLow[0] = x0;
            movedLow[1] = low;
            movedLow[2] = z0;
            movedHigh[0] = x1;
            movedHigh[1] = high;
            movedHigh[2] = z1;
            moved = true;
            return;
        }
        movedLow[0] = std::min(movedLow[0], x0);
        movedLow[1] = std::min(movedLow[1], low);
        movedLow[2] = std::min(movedLow[2], z0);
        movedHigh[0] = std::max(movedHigh[0], x1);
        movedHigh[1] = std::max(movedHigh[1], high);
        movedHigh[2] = std::max(movedHigh[2], z1);
    }
    bool anyPaint()
    {
        if (!paintAnyFresh)
        {
            // Less than half a step of the file's bytes is none: the file would not keep it.
            paintAny = false;
            for (std::size_t i = 0; i + 3 < paint.size() && !paintAny; i += 4)
            {
                paintAny = paint[i] + paint[i + 1] + paint[i + 2] + paint[i + 3] >= 0.5f / 255.f;
            }
            paintAnyFresh = true;
        }
        return paintAny;
    }
    // The edits as the scene file has them, kept until they change: the editor asks for them
    // whenever it looks at the scene for something to undo.
    std::string sculptText;
    float sculptScale = 0.f;
    bool sculptTextFresh = false;
    std::string paintText;
    bool paintTextFresh = false;

    bool onGrid(int n) const { return resolution == n && base.size() == static_cast<std::size_t>(n) * static_cast<std::size_t>(n); }
    std::vector<float> heights() const
    {
        std::vector<float> out = base;
        if (offset.size() == out.size())
        {
            for (std::size_t i = 0; i < out.size(); ++i)
            {
                out[i] += offset[i];
            }
        }
        return out;
    }
};

Terrain::Terrain()
    : NodeObject(NodeObjectKind::Terrain)
{
}

Terrain::~Terrain() = default;

Terrain::Edits& Terrain::edits()
{
    if (!m_edits)
    {
        m_edits = std::make_unique<Edits>();
    }
    return *m_edits;
}

void Terrain::setResolution(int resolution)
{
    m_resolution = clampResolution(resolution);
}

void Terrain::setMapSize(float mapSize)
{
    m_mapSize = std::max(mapSize, 0.01f);
}

void Terrain::setMaxHeight(float maxHeight)
{
    m_maxHeight = std::max(maxHeight, 0.f);
}

void Terrain::setSeed(std::uint32_t seed)
{
    m_seed = seed;
}

void Terrain::setNoiseScale(float noiseScale)
{
    m_noiseScale = std::max(noiseScale, 0.0001f);
}

void Terrain::setOctaves(int octaves)
{
    m_octaves = std::clamp(octaves, 1, 16);
}

void Terrain::setLacunarity(float lacunarity)
{
    m_lacunarity = std::max(lacunarity, 0.01f);
}

void Terrain::setGain(float gain)
{
    m_gain = clampf(gain, 0.f, 1.f);
}

void Terrain::setUvTiles(float uvTiles)
{
    m_uvTiles = std::max(uvTiles, 0.f);
}

void Terrain::setMaterialId(std::string materialId)
{
    m_materialId = std::move(materialId);
}

void Terrain::setMaterial(Material* material)
{
    m_material = material;
}

void Terrain::setLayer(std::uint32_t layer)
{
    m_layer = layer;
}


const char* Terrain::defaultLayerAlbedoFile(int index)
{
    static const char* kFiles[kLayerCount] = {
        "terrain/grass_albedo.png",
        "terrain/dirt_albedo.png",
        "terrain/rock_albedo.png",
        "terrain/snow_albedo.png",
    };
    if (index < 0 || index >= kLayerCount)
    {
        return kFiles[0];
    }
    return kFiles[index];
}

void Terrain::setLayerAlbedoId(int index, std::string file)
{
    if (index < 0 || index >= kLayerCount)
    {
        return;
    }
    m_layerAlbedoId[index] = std::move(file);
}

const std::string& Terrain::layerAlbedoId(int index) const
{
    static const std::string kEmpty;
    if (index < 0 || index >= kLayerCount)
    {
        return kEmpty;
    }
    return m_layerAlbedoId[index];
}

void Terrain::setLayerAlbedo(int index, Texture* texture)
{
    if (index < 0 || index >= kLayerCount)
    {
        return;
    }
    m_layerAlbedo[index] = texture;
}

Texture* Terrain::layerAlbedo(int index) const
{
    if (index < 0 || index >= kLayerCount)
    {
        return nullptr;
    }
    return m_layerAlbedo[index];
}

void Terrain::setWorldTiling(float tiling)
{
    m_worldTiling = std::max(tiling, 0.f);
}

void Terrain::setHeightDirtStart(float v)
{
    m_heightDirtStart = clampf(v, 0.f, 1.f);
}

void Terrain::setHeightRockStart(float v)
{
    m_heightRockStart = clampf(v, 0.f, 1.f);
}

void Terrain::setHeightSnowStart(float v)
{
    m_heightSnowStart = clampf(v, 0.f, 1.f);
}

void Terrain::setSlopeStart(float v)
{
    m_slopeStart = clampf(v, 0.f, 1.f);
}

void Terrain::setSlopeFull(float v)
{
    m_slopeFull = clampf(v, 0.f, 1.f);
}

void Terrain::setTriplanarStrength(float v)
{
    m_triplanarStrength = clampf(v, 0.f, 1.f);
}

void Terrain::ensureDefaultLayerIds()
{
    for (int i = 0; i < kLayerCount; ++i)
    {
        if (m_layerAlbedoId[i].empty())
        {
            m_layerAlbedoId[i] = defaultLayerAlbedoFile(i);
        }
    }
}

void Terrain::resolveLayerTextures(Scene& scene)
{
    ensureDefaultLayerIds();
    scene.resolveTerrainLayerTextures(*this);
}

void Terrain::syncMaterial()
{
    // Mutate a per-GO owned instance only. The catalog template is shared.
    Material* target = nullptr;
    Material* catalog = nullptr;
    Node* host = node();
    if (!host)
    {
        return;
    }
    GameObject* go = findGameObject(*host);
    Scene* scene = host->scene();

    if (scene && go)
    {
        if (!m_materialId.empty())
        {
            catalog = scene->material(m_materialId);
        }
        if (!catalog && m_material && !scene->idOf(m_material).empty() && !go->isOwnedInstance(m_material))
        {
            catalog = m_material;
        }
        Material* shared = go->sharedMaterial(0);
        const bool sharedLive = shared && !scene->idOf(shared).empty() && !go->isOwnedInstance(shared);
        if (catalog && !sharedLive)
        {
            go->setMaterial(catalog);
        }
        shared = go->sharedMaterial(0);
        if (shared && wantsTerrainLayerSync(shared, m_materialId))
        {
            target = go->ensureMaterialInstance(0);
        }
    }
    else if (go && go->usingMaterialInstance(0))
    {
        target = go->material(0);
    }

    if (!target && m_material && (!scene || scene->idOf(m_material).empty()))
    {
        if (!go || !go->isOwnedInstance(m_material))
        {
            target = m_material;
        }
    }
    if (!target)
    {
        return;
    }
    if (scene && !scene->idOf(target).empty())
    {
        return;
    }
    m_material = target;
    writeTerrainLayers(*target, *this, catalog);
}

bool Terrain::heightAt(float x, float z, float& height) const
{
    const int n = m_resolution;
    if (n < 2 || m_mesh.vertexCount() != static_cast<std::uint32_t>(n) * static_cast<std::uint32_t>(n))
    {
        return false;
    }
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    const float gx = x / spacing;
    const float gz = z / spacing;
    // Written so that a place that is no number is outside.
    if (!(gx >= 0.f) || !(gz >= 0.f) || !(gx <= static_cast<float>(n - 1)) || !(gz <= static_cast<float>(n - 1)))
    {
        return false;
    }
    const int x0 = std::min(static_cast<int>(gx), n - 2);
    const int z0 = std::min(static_cast<int>(gz), n - 2);
    const float fx = gx - static_cast<float>(x0);
    const float fz = gz - static_cast<float>(z0);
    const Vertex* vertices = m_mesh.vertices();
    const auto at = [&](int ix, int iz) {
        return vertices[static_cast<std::size_t>(iz) * static_cast<std::size_t>(n) + static_cast<std::size_t>(ix)].position.y;
    };
    // The cell's two triangles share the diagonal from (0, 0) to (1, 1), as the mesh has it.
    const float h00 = at(x0, z0);
    const float h11 = at(x0 + 1, z0 + 1);
    height = fx >= fz ? h00 + (at(x0 + 1, z0) - h00) * fx + (h11 - at(x0 + 1, z0)) * fz
                      : h00 + (at(x0, z0 + 1) - h00) * fz + (h11 - at(x0, z0 + 1)) * fx;
    return true;
}

void Terrain::regenerate()
{
    Node* host = node();
    if (!host)
    {
        logError("Terrain regenerate: no node");
        return;
    }

    const int n = clampResolution(m_resolution);
    m_resolution = n;
    const float mapSize = std::max(m_mapSize, 0.01f);
    m_mapSize = mapSize;
    const float spacing = mapSize / static_cast<float>(n - 1);
    const float noiseScale = std::max(m_noiseScale, 0.0001f);

    Edits& edited = edits();
    edited.base.assign(static_cast<std::size_t>(n) * static_cast<std::size_t>(n), 0.f);
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const float nx = (static_cast<float>(x) / static_cast<float>(n - 1)) * noiseScale;
            const float nz = (static_cast<float>(z) / static_cast<float>(n - 1)) * noiseScale;
            const float h01 = fbm01(nx, nz, m_seed, m_octaves, m_lacunarity, m_gain);
            edited.base[static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)] =
                h01 * m_maxHeight;
        }
    }
    edited.resolution = n;
    // What was sculpted and painted on another grid is brought to this one.
    if (!edited.offset.empty() && edited.offsetResolution != n)
    {
        edited.offset = resampleGrid(edited.offset, edited.offsetResolution, n, 1);
        edited.sculptTextFresh = false;
    }
    edited.offsetResolution = edited.offset.empty() ? 0 : n;
    if (!edited.paint.empty() && edited.paintResolution != n)
    {
        edited.paint = resampleGrid(edited.paint, edited.paintResolution, n, 4);
        edited.paintTextFresh = false;
        edited.paintAnyFresh = false;
    }
    edited.paintResolution = edited.paint.empty() ? 0 : n;
    const std::vector<float> heights = edited.heights();
    // Without the paint, which goes in once the material is known to be one that draws it.
    std::vector<Vertex> vertices = terrainVertices(n, spacing, m_uvTiles, heights, {});

    std::vector<std::uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(n - 1) * static_cast<std::size_t>(n - 1) * 6u);
    for (int z = 0; z < n - 1; ++z)
    {
        for (int x = 0; x < n - 1; ++x)
        {
            const std::uint32_t i00 = static_cast<std::uint32_t>(z * n + x);
            const std::uint32_t i10 = static_cast<std::uint32_t>(z * n + x + 1);
            const std::uint32_t i01 = static_cast<std::uint32_t>((z + 1) * n + x);
            const std::uint32_t i11 = static_cast<std::uint32_t>((z + 1) * n + x + 1);
            // Match Jolt HeightField GetSupportingFace diagonal (00-11), not 01-10.
            indices.push_back(i00);
            indices.push_back(i01);
            indices.push_back(i11);
            indices.push_back(i00);
            indices.push_back(i11);
            indices.push_back(i10);
        }
    }

    m_mesh.clear();
    m_mesh.setVertices(std::move(vertices));
    m_mesh.setIndices(std::move(indices));
    SubMesh sub;
    sub.material = m_materialId;
    sub.indexOffset = 0;
    sub.indexCount = m_mesh.indexCount();
    m_mesh.addSubMesh(std::move(sub));

    const std::uint32_t layer = m_layer ? m_layer : kLayerEnvironment;

    ensureDefaultLayerIds();
    Material* catalogMat = nullptr;
    Material* untextured = nullptr;
    if (Scene* scene = host->scene())
    {
        scene->resolveTerrainLayerTextures(*this);
        untextured = scene->untexturedMaterial();

        if (!m_materialId.empty())
        {
            catalogMat = scene->material(m_materialId);
        }
        // m_material may already be the catalog template (Create) or a prior GO instance.
        if (!catalogMat && m_material && !scene->idOf(m_material).empty())
        {
            catalogMat = m_material;
        }
        // Load builds the mesh before the pending catalog is committed. The held
        // template is not in the live scene yet, and it is not a GO-owned instance.
        if (!catalogMat && m_material && scene->idOf(m_material).empty())
        {
            GameObject* existingGo = findGameObject(*host);
            if (!existingGo || !existingGo->isOwnedInstance(m_material))
            {
                catalogMat = m_material;
            }
        }
        if (!catalogMat)
        {
            if (GameObject* existingGo = findGameObject(*host))
            {
                if (Material* shared = existingGo->sharedMaterial(0))
                {
                    if (!scene->idOf(shared).empty())
                    {
                        catalogMat = shared;
                    }
                }
            }
        }
        // Null material only (not explicit Inspector "(untextured)"): bind layered template.
        // Auto-upgrade of untextured->layered belongs on Create/Generate, not every regenerate.
        if (!catalogMat && !m_material)
        {
            catalogMat = scene->ensureTerrainLayeredMaterial();
            if (catalogMat)
            {
                const std::string id = scene->idOf(catalogMat);
                if (!id.empty())
                {
                    m_materialId = id;
                }
            }
            if (!catalogMat)
            {
                m_material = untextured;
            }
        }
    }

    Material* sharedBind = catalogMat;
    if (!sharedBind && m_material == untextured)
    {
        sharedBind = untextured;
    }

    GameObject* go = findGameObject(*host);
    if (!go)
    {
        auto owned = std::make_unique<GameObject>();
        go = static_cast<GameObject*>(host->attach(std::move(owned)));
    }
    if (go)
    {
        go->setMesh(&m_mesh);
        // Catalog / untextured shared pointers only -- never pass a GO-owned instance here.
        if (sharedBind)
        {
            go->setMaterial(sharedBind);
        }
        if (sharedBind && wantsTerrainLayerSync(sharedBind, m_materialId))
        {
            if (Material* instance = go->ensureMaterialInstance(0))
            {
                m_material = instance;
                writeTerrainLayers(*instance, *this, sharedBind);
            }
            else
            {
                m_material = sharedBind;
            }
        }
        else if (sharedBind)
        {
            m_material = sharedBind;
        }
        go->setLayer(layer);
    }

    Collider* collider = findCollider(*host);
    if (!collider)
    {
        auto owned = std::make_unique<Collider>();
        collider = static_cast<Collider*>(host->attach(std::move(owned)));
    }
    if (collider)
    {
        collider->setLayer(layer);
        collider->setFriction(0.8f);
        // setHeightField rebuilds the body when already bound; otherwise Scene/PhysicsWorld
        // bind on load commit or the next physics step.
        collider->setHeightField(heights, n, spacing);
    }
    edited.colliderStale = false;
    edited.meshBare = false;
    edited.moved = false;
    edited.heldMesh = false;
    edited.heldGround = false;
    edited.paintDrawn = drawsPaint(m_material);
    if (edited.paintDrawn && edited.paint.size() == heights.size() * 4u)
    {
        // The same vertices with their paint: the mesh keeps the rest of what it is.
        m_mesh.updateVertices(terrainVertices(n, spacing, m_uvTiles, heights, edited.paint));
    }
}

void Terrain::refreshMesh(bool ground)
{
    Edits& edited = edits();
    const int n = edited.resolution;
    if (!edited.onGrid(n) || n < 2)
    {
        return;
    }
    edited.colliderStale = edited.colliderStale || ground;
    if (edited.held > 0)
    {
        // The last of the touches held makes the mesh for all of them.
        edited.heldMesh = true;
        edited.heldGround = edited.heldGround || ground;
        return;
    }
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    edited.paintDrawn = drawsPaint(m_material);
    static const std::vector<float> kNoPaint;
    std::vector<Vertex> vertices =
        terrainVertices(n, spacing, m_uvTiles, edited.heights(), edited.paintDrawn ? edited.paint : kNoPaint);
    if (ground)
    {
        // The vertices alone: a brush touches the ground many times a second, and the
        // triangles are the same. What the mesh draws from far away goes with their places.
        m_mesh.setVertices(std::move(vertices));
        edited.meshBare = true;
    }
    else
    {
        // Paint moves nothing: the mesh keeps what it draws from far away.
        m_mesh.updateVertices(std::move(vertices));
    }
}

void Terrain::beginTouches()
{
    ++edits().held;
}

void Terrain::endTouches()
{
    if (!m_edits || m_edits->held <= 0)
    {
        return;
    }
    Edits& edited = *m_edits;
    if (--edited.held > 0 || !edited.heldMesh)
    {
        return;
    }
    const bool ground = edited.heldGround;
    edited.heldMesh = false;
    edited.heldGround = false;
    refreshMesh(ground);
}

bool Terrain::sculpt(TerrainSculpt mode, float x, float z, float radius, float amount, float falloff, float target)
{
    const int n = m_resolution;
    if (!m_edits || !m_edits->onGrid(n) || n < 2 || !std::isfinite(amount) || !std::isfinite(falloff) || !std::isfinite(target) ||
        m_mesh.vertexCount() != static_cast<std::uint32_t>(n) * static_cast<std::uint32_t>(n))
    {
        return false;
    }
    Edits& edited = *m_edits;
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    int x0 = 0;
    int x1 = 0;
    int z0 = 0;
    int z1 = 0;
    if (!brushBox(x, z, radius, spacing, n, x0, x1, z0, z1))
    {
        return false;
    }
    const std::size_t count = static_cast<std::size_t>(n) * static_cast<std::size_t>(n);
    if (!edited.offset.empty() && edited.offset.size() != count)
    {
        // Given on another grid and not yet brought to this one: regenerate first.
        return false;
    }
    const bool had = edited.offset.size() == count;
    const auto offsetAt = [&](std::size_t i) { return had ? edited.offset[i] : 0.f; };
    // Smoothing reads the ground as it was before this touch, not as the touch leaves it:
    // the samples the brush can reach and the ones round them.
    std::vector<float> before;
    const int beforeX = std::max(x0 - 1, 0);
    const int beforeZ = std::max(z0 - 1, 0);
    const int beforeWide = std::min(x1 + 1, n - 1) - beforeX + 1;
    const int beforeDeep = std::min(z1 + 1, n - 1) - beforeZ + 1;
    if (mode == TerrainSculpt::Smooth)
    {
        before.resize(static_cast<std::size_t>(beforeWide) * static_cast<std::size_t>(beforeDeep));
        for (int bz = 0; bz < beforeDeep; ++bz)
        {
            for (int bx = 0; bx < beforeWide; ++bx)
            {
                const std::size_t i = static_cast<std::size_t>(beforeZ + bz) * static_cast<std::size_t>(n) + static_cast<std::size_t>(beforeX + bx);
                before[static_cast<std::size_t>(bz) * static_cast<std::size_t>(beforeWide) + static_cast<std::size_t>(bx)] = edited.base[i] + offsetAt(i);
            }
        }
    }
    const float share = clampf(amount, 0.f, 1.f);
    bool touched = false;
    float lowest = 0.f;
    float highest = 0.f;
    std::vector<std::pair<std::size_t, float>> changes;
    for (int gz = z0; gz <= z1; ++gz)
    {
        for (int gx = x0; gx <= x1; ++gx)
        {
            const float dx = static_cast<float>(gx) * spacing - x;
            const float dz = static_cast<float>(gz) * spacing - z;
            const float weight = brushWeight(std::sqrt(dx * dx + dz * dz), radius, falloff);
            if (weight <= 0.f)
            {
                continue;
            }
            const std::size_t i = static_cast<std::size_t>(gz) * static_cast<std::size_t>(n) + static_cast<std::size_t>(gx);
            const float height = edited.base[i] + offsetAt(i);
            float wanted = height;
            switch (mode)
            {
            case TerrainSculpt::Raise:
                wanted = height + amount * weight;
                break;
            case TerrainSculpt::Lower:
                wanted = height - amount * weight;
                break;
            case TerrainSculpt::Smooth:
            {
                float sum = 0.f;
                int samples = 0;
                for (int oz = -1; oz <= 1; ++oz)
                {
                    for (int ox = -1; ox <= 1; ++ox)
                    {
                        const int sx = gx + ox;
                        const int sz = gz + oz;
                        if (sx >= 0 && sz >= 0 && sx < n && sz < n)
                        {
                            sum += before[static_cast<std::size_t>(sz - beforeZ) * static_cast<std::size_t>(beforeWide) + static_cast<std::size_t>(sx - beforeX)];
                            ++samples;
                        }
                    }
                }
                wanted = height + (sum / static_cast<float>(samples) - height) * share * weight;
                break;
            }
            case TerrainSculpt::Flatten:
                wanted = height + (target - height) * share * weight;
                break;
            }
            if (wanted != height)
            {
                lowest = changes.empty() ? std::min(height, wanted) : std::min(lowest, std::min(height, wanted));
                highest = changes.empty() ? std::max(height, wanted) : std::max(highest, std::max(height, wanted));
                changes.emplace_back(i, wanted - edited.base[i]);
            }
            touched = true;
        }
    }
    if (!touched)
    {
        return false;
    }
    if (!changes.empty())
    {
        if (!had)
        {
            edited.offset.assign(count, 0.f);
            edited.offsetResolution = n;
        }
        for (const auto& change : changes)
        {
            edited.offset[change.first] = change.second;
        }
        edited.sculptTextFresh = false;
        edited.noteMoved(
            static_cast<float>(x0) * spacing, static_cast<float>(z0) * spacing, static_cast<float>(x1) * spacing,
            static_cast<float>(z1) * spacing, lowest, highest);
        refreshMesh(true);
    }
    return true;
}

bool Terrain::paint(int layer, float x, float z, float radius, float opacity, float falloff)
{
    const int n = m_resolution;
    if (!m_edits || !m_edits->onGrid(n) || n < 2 || layer >= kLayerCount || !std::isfinite(opacity) || !std::isfinite(falloff) ||
        m_mesh.vertexCount() != static_cast<std::uint32_t>(n) * static_cast<std::uint32_t>(n))
    {
        return false;
    }
    Edits& edited = *m_edits;
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    int x0 = 0;
    int x1 = 0;
    int z0 = 0;
    int z1 = 0;
    if (!brushBox(x, z, radius, spacing, n, x0, x1, z0, z1))
    {
        return false;
    }
    const std::size_t count = static_cast<std::size_t>(n) * static_cast<std::size_t>(n);
    const bool erasing = layer < 0;
    if (!edited.paint.empty() && edited.paint.size() != count * 4u)
    {
        // Given on another grid and not yet brought to this one: regenerate first.
        return false;
    }
    const bool had = edited.paint.size() == count * 4u;
    const float strength = clampf(opacity, 0.f, 1.f);
    bool touched = false;
    bool changed = false;
    for (int gz = z0; gz <= z1; ++gz)
    {
        for (int gx = x0; gx <= x1; ++gx)
        {
            const float dx = static_cast<float>(gx) * spacing - x;
            const float dz = static_cast<float>(gz) * spacing - z;
            const float reach = brushWeight(std::sqrt(dx * dx + dz * dz), radius, falloff);
            touched = touched || reach > 0.f;
            const float touch = strength * reach;
            if (touch <= 0.f || (erasing && !had))
            {
                // Nothing to lay, or nothing painted to take away, though the brush is on the ground.
                continue;
            }
            if (edited.paint.size() != count * 4u)
            {
                edited.paint.assign(count * 4u, 0.f);
                edited.paintResolution = n;
            }
            float* p = &edited.paint[(static_cast<std::size_t>(gz) * static_cast<std::size_t>(n) + static_cast<std::size_t>(gx)) * 4u];
            // The paint there is, as how much of the sample each layer has. The new paint
            // goes over it as one coat over another: it takes its share of all of them.
            float now[kLayerCount] = {p[0] * (1.f - touch), p[1] * (1.f - touch), p[2] * (1.f - touch), p[3] * (1.f - touch)};
            if (erasing)
            {
                // Less than half a step of the scene file's bytes is none: taking paint away
                // comes to an end.
                if (now[0] + now[1] + now[2] + now[3] < 0.5f / 255.f)
                {
                    now[0] = 0.f;
                    now[1] = 0.f;
                    now[2] = 0.f;
                    now[3] = 0.f;
                }
            }
            else
            {
                now[layer] += touch;
            }
            if (now[0] != p[0] || now[1] != p[1] || now[2] != p[2] || now[3] != p[3])
            {
                p[0] = now[0];
                p[1] = now[1];
                p[2] = now[2];
                p[3] = now[3];
                changed = true;
            }
        }
    }
    if (!touched)
    {
        return false;
    }
    if (changed)
    {
        edited.paintTextFresh = false;
        edited.paintAnyFresh = false;
        if (erasing && !edited.anyPaint())
        {
            // The last of it went: as a terrain nobody painted.
            edited.paint.clear();
            edited.paint.shrink_to_fit();
            edited.paintResolution = 0;
        }
        // Paint moves no ground.
        refreshMesh(false);
    }
    return true;
}

void Terrain::rebuildCollider()
{
    Node* host = node();
    if (!host || !m_edits || !m_edits->onGrid(m_resolution))
    {
        return;
    }
    Edits& edited = *m_edits;
    if (edited.heldMesh)
    {
        // Asked for among touches that are held: the mesh of the ones so far is made first.
        const int held = edited.held;
        const bool ground = edited.heldGround;
        edited.held = 0;
        edited.heldMesh = false;
        edited.heldGround = false;
        refreshMesh(ground);
        edited.held = held;
    }
    const int n = edited.resolution;
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    if (Collider* collider = findCollider(*host))
    {
        collider->setHeightField(edited.heights(), n, spacing);
        // What slept on the ground that moved is woken: asleep it would stay where the old
        // ground left it, in the air or under the new one.
        PhysicsWorld* world = collider->world();
        if (world && edited.moved)
        {
            const Matrix4& placed = host->worldMatrix();
            // A body lying on the ground reaches a little under its own shape.
            constexpr float kReach = 0.25f;
            vector3 low;
            vector3 high;
            for (int corner = 0; corner < 8; ++corner)
            {
                const vector3 at{
                    (corner & 1) ? edited.movedHigh[0] : edited.movedLow[0],
                    (corner & 2) ? edited.movedHigh[1] + kReach : edited.movedLow[1] - kReach,
                    (corner & 4) ? edited.movedHigh[2] : edited.movedLow[2]};
                const vector3 there{
                    placed.m[0] * at.x + placed.m[4] * at.y + placed.m[8] * at.z + placed.m[12],
                    placed.m[1] * at.x + placed.m[5] * at.y + placed.m[9] * at.z + placed.m[13],
                    placed.m[2] * at.x + placed.m[6] * at.y + placed.m[10] * at.z + placed.m[14]};
                low = corner == 0 ? there : vector3{std::min(low.x, there.x), std::min(low.y, there.y), std::min(low.z, there.z)};
                high = corner == 0 ? there : vector3{std::max(high.x, there.x), std::max(high.y, there.y), std::max(high.z, there.z)};
            }
            world->wakeBodiesInBox(low, high);
        }
    }
    edited.moved = false;
    if (edited.meshBare)
    {
        // The mesh whole again, with what it draws from far away, which a touch on the
        // ground leaves out.
        std::vector<std::uint32_t> indices(m_mesh.indices(), m_mesh.indices() + m_mesh.indexCount());
        std::vector<Vertex> vertices(m_mesh.vertices(), m_mesh.vertices() + m_mesh.vertexCount());
        m_mesh.clear();
        m_mesh.setVertices(std::move(vertices));
        m_mesh.setIndices(std::move(indices));
        SubMesh sub;
        sub.material = m_materialId;
        sub.indexOffset = 0;
        sub.indexCount = m_mesh.indexCount();
        m_mesh.addSubMesh(std::move(sub));
        edited.meshBare = false;
    }
    edited.colliderStale = false;
}

bool Terrain::colliderStale() const
{
    return m_edits && m_edits->colliderStale;
}

bool Terrain::sculpted() const
{
    return m_edits && !m_edits->offset.empty();
}

bool Terrain::painted() const
{
    return m_edits && !m_edits->paint.empty() && m_edits->anyPaint();
}

void Terrain::clearSculpt()
{
    if (!m_edits || m_edits->offset.empty())
    {
        return;
    }
    float lowest = 0.f;
    float highest = 0.f;
    if (m_edits->offset.size() == m_edits->base.size())
    {
        for (std::size_t i = 0; i < m_edits->base.size(); ++i)
        {
            const float was = m_edits->base[i] + m_edits->offset[i];
            lowest = i == 0 ? std::min(was, m_edits->base[i]) : std::min(lowest, std::min(was, m_edits->base[i]));
            highest = i == 0 ? std::max(was, m_edits->base[i]) : std::max(highest, std::max(was, m_edits->base[i]));
        }
    }
    m_edits->offset.clear();
    m_edits->offsetResolution = 0;
    m_edits->sculptTextFresh = false;
    if (m_edits->onGrid(m_resolution))
    {
        m_edits->noteMoved(0.f, 0.f, m_mapSize, m_mapSize, lowest, highest);
        refreshMesh(true);
        rebuildCollider();
    }
}

void Terrain::clearPaint()
{
    if (!m_edits || m_edits->paint.empty())
    {
        return;
    }
    m_edits->paint.clear();
    m_edits->paintResolution = 0;
    m_edits->paintTextFresh = false;
    m_edits->paintAnyFresh = false;
    if (m_edits->onGrid(m_resolution))
    {
        refreshMesh(false);
    }
}

bool Terrain::sculptAt(float x, float z, float& offset) const
{
    offset = 0.f;
    const int n = m_resolution;
    if (!m_edits || !m_edits->onGrid(n) || n < 2)
    {
        return false;
    }
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    int gx = 0;
    int gz = 0;
    if (!nearestSample(x, z, spacing, n, gx, gz))
    {
        return false;
    }
    const std::size_t i = static_cast<std::size_t>(gz) * static_cast<std::size_t>(n) + static_cast<std::size_t>(gx);
    offset = m_edits->offset.size() == m_edits->base.size() ? m_edits->offset[i] : 0.f;
    return true;
}

bool Terrain::paintAt(float x, float z, float weights[kLayerCount], float& amount) const
{
    amount = 0.f;
    for (int i = 0; i < kLayerCount; ++i)
    {
        weights[i] = 0.f;
    }
    const int n = m_resolution;
    if (!m_edits || !m_edits->onGrid(n) || n < 2)
    {
        return false;
    }
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    int gx = 0;
    int gz = 0;
    if (!nearestSample(x, z, spacing, n, gx, gz))
    {
        return false;
    }
    const std::size_t i = static_cast<std::size_t>(gz) * static_cast<std::size_t>(n) + static_cast<std::size_t>(gx);
    if (m_edits->paint.size() != m_edits->base.size() * 4u)
    {
        return true;
    }
    const float* p = &m_edits->paint[i * 4u];
    const float sum = p[0] + p[1] + p[2] + p[3];
    amount = clampf(sum, 0.f, 1.f);
    if (sum > 0.f)
    {
        for (int layer = 0; layer < kLayerCount; ++layer)
        {
            weights[layer] = p[layer] / sum;
        }
    }
    return true;
}

bool Terrain::rayHit(const vector3& origin, const vector3& direction, float maxDistance, vector3& out) const
{
    const float length = direction.length();
    const int n = m_resolution;
    if (!std::isfinite(length) || length < 1e-8f || !(maxDistance > 0.f) || !std::isfinite(origin.x) || !std::isfinite(origin.y) ||
        !std::isfinite(origin.z) || n < 2 || m_mesh.vertexCount() != static_cast<std::uint32_t>(n) * static_cast<std::uint32_t>(n) ||
        m_mesh.bounds().empty)
    {
        return false;
    }
    const vector3 along = direction * (1.f / length);
    const float spacing = std::max(m_mapSize, 0.01f) / static_cast<float>(n - 1);
    // The part of the ray that is over the terrain and between its lowest and highest
    // ground, a little more each way: it meets the ground nowhere else, however long it is.
    const Aabb& box = m_mesh.bounds();
    const float boxLow[3] = {0.f, box.min.y - spacing, 0.f};
    const float boxHigh[3] = {m_mapSize, box.max.y + spacing, m_mapSize};
    const float from[3] = {origin.x, origin.y, origin.z};
    const float way[3] = {along.x, along.y, along.z};
    float first = 0.f;
    float last = std::isfinite(maxDistance) ? maxDistance : std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis)
    {
        if (std::fabs(way[axis]) < 1e-12f)
        {
            if (from[axis] < boxLow[axis] || from[axis] > boxHigh[axis])
            {
                return false;
            }
            continue;
        }
        const float a = (boxLow[axis] - from[axis]) / way[axis];
        const float b = (boxHigh[axis] - from[axis]) / way[axis];
        first = std::max(first, std::min(a, b));
        last = std::min(last, std::max(a, b));
    }
    if (!(first <= last))
    {
        return false;
    }
    // Steps of half a sample: the first place where the ray is under the ground, then the
    // crossing between it and the step before, by halves. As many steps as the terrain is
    // across at most, counted: a sum of small steps stops growing on a long ray.
    const float step = std::max(spacing * 0.5f, 1e-3f);
    const int steps = static_cast<int>(std::min((last - first) / step, 4.f * static_cast<float>(n) + 16.f)) + 1;
    const float stride = steps > 1 ? (last - first) / static_cast<float>(steps - 1) : 0.f;
    bool hadAbove = false;
    float above = 0.f;
    for (int index = 0; index < steps; ++index)
    {
        const float t = first + stride * static_cast<float>(index);
        const vector3 at = origin + along * t;
        float height = 0.f;
        if (!heightAt(at.x, at.z, height))
        {
            hadAbove = false;
            continue;
        }
        if (at.y > height)
        {
            hadAbove = true;
            above = t;
            continue;
        }
        if (!hadAbove)
        {
            // It starts under the ground, or comes in under it from the side: no face to it.
            return false;
        }
        float low = above;
        float high = t;
        for (int i = 0; i < 16; ++i)
        {
            const float middle = (low + high) * 0.5f;
            const vector3 probe = origin + along * middle;
            float ground = 0.f;
            if (heightAt(probe.x, probe.z, ground) && probe.y > ground)
            {
                low = middle;
            }
            else
            {
                high = middle;
            }
        }
        out = origin + along * high;
        float ground = 0.f;
        if (heightAt(out.x, out.z, ground))
        {
            out.y = ground;
        }
        return true;
    }
    return false;
}

int Terrain::editResolution() const
{
    if (!m_edits)
    {
        return 0;
    }
    return m_edits->offsetResolution > 0 ? m_edits->offsetResolution : m_edits->paintResolution;
}

std::string Terrain::sculptData(float& scale) const
{
    scale = 0.f;
    if (!m_edits || m_edits->offset.empty())
    {
        return {};
    }
    if (m_edits->sculptTextFresh)
    {
        scale = m_edits->sculptScale;
        return m_edits->sculptText;
    }
    m_edits->sculptTextFresh = true;
    m_edits->sculptText.clear();
    m_edits->sculptScale = 0.f;
    float most = 0.f;
    for (const float value : m_edits->offset)
    {
        most = std::max(most, std::fabs(value));
    }
    if (most <= 0.f)
    {
        return {};
    }
    // Sixteen bits a sample, the low halves of all of them and then the high ones: a map
    // touched in a few places is long runs of nothing in both.
    scale = most / 32767.f;
    const std::size_t count = m_edits->offset.size();
    std::vector<std::uint8_t> bytes(count * 2u);
    for (std::size_t i = 0; i < count; ++i)
    {
        const int steps = static_cast<int>(std::lround(m_edits->offset[i] / scale));
        const std::uint16_t word = static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(steps, -32767, 32767)));
        bytes[i] = static_cast<std::uint8_t>(word & 0xffu);
        bytes[count + i] = static_cast<std::uint8_t>(word >> 8);
    }
    m_edits->sculptScale = scale;
    m_edits->sculptText = packBytes(bytes);
    return m_edits->sculptText;
}

std::string Terrain::paintData() const
{
    if (!m_edits || m_edits->paint.empty())
    {
        return {};
    }
    if (!m_edits->paintTextFresh)
    {
        const std::vector<std::uint8_t> bytes = paintBytes(m_edits->paint);
        const bool any = std::any_of(bytes.begin(), bytes.end(), [](std::uint8_t value) { return value != 255; });
        m_edits->paintText = any ? packBytes(bytes) : std::string();
        m_edits->paintTextFresh = true;
    }
    return m_edits->paintText;
}

bool Terrain::setSculptData(const std::string& data, float scale, int resolution)
{
    Edits& edited = edits();
    edited.sculptTextFresh = false;
    if (data.empty())
    {
        edited.offset.clear();
        edited.offsetResolution = 0;
        return true;
    }
    if (resolution < kMinResolution || resolution > kMaxResolution || !(scale > 0.f))
    {
        return false;
    }
    const std::size_t count = static_cast<std::size_t>(resolution) * static_cast<std::size_t>(resolution);
    std::vector<std::uint8_t> bytes;
    if (!unpackBytes(data, count * 2u, bytes))
    {
        return false;
    }
    edited.offset.resize(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::uint16_t word = static_cast<std::uint16_t>(bytes[i] | (static_cast<std::uint16_t>(bytes[count + i]) << 8));
        edited.offset[i] = static_cast<float>(static_cast<std::int16_t>(word)) * scale;
    }
    edited.offsetResolution = resolution;
    return true;
}

bool Terrain::setPaintData(const std::string& data, int resolution)
{
    Edits& edited = edits();
    edited.paintTextFresh = false;
    edited.paintAnyFresh = false;
    if (data.empty())
    {
        edited.paint.clear();
        edited.paintResolution = 0;
        return true;
    }
    if (resolution < kMinResolution || resolution > kMaxResolution)
    {
        return false;
    }
    std::vector<std::uint8_t> bytes;
    if (!unpackBytes(data, static_cast<std::size_t>(resolution) * static_cast<std::size_t>(resolution) * 4u, bytes))
    {
        return false;
    }
    edited.paint = paintAmounts(bytes);
    edited.paintResolution = resolution;
    return true;
}

Node* GenerateTerrain(
    Scene& scene,
    Node* parent,
    float mapSize,
    float maxHeight,
    float noiseScale,
    int heightmapResolution,
    Material* material,
    std::uint32_t seed,
    const char* const* layerAlbedoFiles)
{
    Node* host = parent ? parent : &scene.root();
    Node* node = scene.createEmptyNode(host, "Terrain");
    if (!node)
    {
        return nullptr;
    }

    const float size = std::max(mapSize, 0.01f);
    node->setPosition({-size * 0.5f, 0.f, -size * 0.5f});

    auto terrain = std::make_unique<Terrain>();
    Terrain* raw = terrain.get();
    raw->setMapSize(size);
    raw->setMaxHeight(std::max(maxHeight, 0.f));
    raw->setNoiseScale(std::max(noiseScale, 0.0001f));
    raw->setResolution(heightmapResolution);
    raw->setSeed(seed);
    raw->setLayer(kLayerEnvironment);
    if (layerAlbedoFiles)
    {
        for (int i = 0; i < Terrain::kLayerCount; ++i)
        {
            if (layerAlbedoFiles[i] && layerAlbedoFiles[i][0] != '\0')
            {
                raw->setLayerAlbedoId(i, layerAlbedoFiles[i]);
            }
        }
    }
    raw->ensureDefaultLayerIds();
    // Create/Generate auto-upgrade: null material -> layered catalog template (not untextured).
    if (!material)
    {
        material = scene.ensureTerrainLayeredMaterial();
    }
    raw->setMaterial(material);
    if (material)
    {
        const std::string id = scene.idOf(material);
        if (!id.empty())
        {
            raw->setMaterialId(id);
        }
    }
    node->attach(std::move(terrain));
    raw->resolveLayerTextures(scene);
    // regenerate binds the catalog as GO shared, clones a per-GO instance, and syncs knobs
    // onto that instance (never the catalog template).
    raw->regenerate();
    return node;
}

} // namespace mh
