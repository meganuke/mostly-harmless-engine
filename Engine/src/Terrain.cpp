#include "MostlyHarmless/Terrain.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#define STB_PERLIN_IMPLEMENTATION
#include "stb_perlin.h"

#include <algorithm>
#include <cmath>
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

} // namespace

Terrain::Terrain()
    : NodeObject(NodeObjectKind::Terrain)
{
}

Terrain::~Terrain() = default;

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
    if (gx < 0.f || gz < 0.f || gx > static_cast<float>(n - 1) || gz > static_cast<float>(n - 1))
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

    std::vector<float> heights(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const float nx = (static_cast<float>(x) / static_cast<float>(n - 1)) * noiseScale;
            const float nz = (static_cast<float>(z) / static_cast<float>(n - 1)) * noiseScale;
            const float h01 = fbm01(nx, nz, m_seed, m_octaves, m_lacunarity, m_gain);
            heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)] =
                h01 * m_maxHeight;
        }
    }

    std::vector<Vertex> vertices(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x);
            Vertex& v = vertices[i];
            v.position = {static_cast<float>(x) * spacing, heights[i], static_cast<float>(z) * spacing};
            v.texCoord = {
                (static_cast<float>(x) / static_cast<float>(n - 1)) * m_uvTiles,
                (static_cast<float>(z) / static_cast<float>(n - 1)) * m_uvTiles};
            v.color = {1.f, 1.f, 1.f};
            v.alpha = 1.f;
        }
    }

    // Central-difference normals (match heightfield).
    for (int z = 0; z < n; ++z)
    {
        for (int x = 0; x < n; ++x)
        {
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
            if (len > 1e-8f)
            {
                normal = normal * (1.f / len);
            }
            else
            {
                normal = {0.f, 1.f, 0.f};
            }
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x);
            vertices[i].normal = normal;
            vertices[i].tangent = {1.f, 0.f, 0.f};
            vertices[i].bitangentSign = 1.f;
        }
    }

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
