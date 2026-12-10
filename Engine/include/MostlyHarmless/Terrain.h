#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"

#include <cstdint>
#include <string>

namespace mh
{

class Material;
class Node;
class Scene;
class Texture;

/// Procedural heightmap terrain: seeded Perlin/FBM -> grid Mesh + Jolt HeightField.
/// Defaults lean toward playable cost (257). API accepts up to 4097 (multi-GB peak RAM + long regen).
/// Height/slope layered albedos via gbuffer_terrain (no splat paint).
class MH_API Terrain : public NodeObject
{
public:
    /// Lean default (Unity-scale 4097 is accepted but multi-GB peak -- prefer <=1025 for authoring).
    static constexpr int kDefaultResolution = 257;
    /// Jolt HeightField createBody rejects sampleCount < 4.
    static constexpr int kMinResolution = 4;
    static constexpr int kMaxResolution = 4097;
    static constexpr float kDefaultMapSize = 64.f;
    static constexpr float kDefaultMaxHeight = 8.f;
    /// Unity-shaped: noise coordinates span this many units across the map (larger -> more hills).
    static constexpr float kDefaultNoiseScale = 4.f;
    static constexpr int kDefaultOctaves = 4;
    static constexpr float kDefaultLacunarity = 2.f;
    static constexpr float kDefaultGain = 0.5f;
    static constexpr float kDefaultUvTiles = 8.f;
    static constexpr std::uint32_t kDefaultSeed = 1;

    static constexpr int kLayerCount = 4;
    static constexpr float kDefaultWorldTiling = 0.2f;
    static constexpr float kDefaultHeightDirtStart = 0.30f;
    static constexpr float kDefaultHeightRockStart = 0.55f;
    static constexpr float kDefaultHeightSnowStart = 0.80f;
    static constexpr float kDefaultSlopeStart = 0.35f;
    static constexpr float kDefaultSlopeFull = 0.70f;
    static constexpr float kDefaultTriplanarStrength = 0.85f;

    static const char* defaultLayerAlbedoFile(int index);

    Terrain();
    ~Terrain() override;

    void setResolution(int resolution);
    int resolution() const { return m_resolution; }

    void setMapSize(float mapSize);
    float mapSize() const { return m_mapSize; }

    void setMaxHeight(float maxHeight);
    float maxHeight() const { return m_maxHeight; }

    void setSeed(std::uint32_t seed);
    std::uint32_t seed() const { return m_seed; }

    void setNoiseScale(float noiseScale);
    float noiseScale() const { return m_noiseScale; }

    void setOctaves(int octaves);
    int octaves() const { return m_octaves; }

    void setLacunarity(float lacunarity);
    float lacunarity() const { return m_lacunarity; }

    void setGain(float gain);
    float gain() const { return m_gain; }

    void setUvTiles(float uvTiles);
    float uvTiles() const { return m_uvTiles; }

    void setMaterialId(std::string materialId);
    const std::string& materialId() const { return m_materialId; }

    void setMaterial(Material* material);
    Material* material() const { return m_material; }

    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }

    void setLayerAlbedoId(int index, std::string file);
    const std::string& layerAlbedoId(int index) const;
    void setLayerAlbedo(int index, Texture* texture);
    Texture* layerAlbedo(int index) const;

    void setWorldTiling(float tiling);
    float worldTiling() const { return m_worldTiling; }

    void setHeightDirtStart(float v);
    float heightDirtStart() const { return m_heightDirtStart; }
    void setHeightRockStart(float v);
    float heightRockStart() const { return m_heightRockStart; }
    void setHeightSnowStart(float v);
    float heightSnowStart() const { return m_heightSnowStart; }

    void setSlopeStart(float v);
    float slopeStart() const { return m_slopeStart; }
    void setSlopeFull(float v);
    float slopeFull() const { return m_slopeFull; }

    void setTriplanarStrength(float v);
    float triplanarStrength() const { return m_triplanarStrength; }

    /// Fill empty layer file ids with Content/terrain defaults.
    void ensureDefaultLayerIds();
    /// Resolve layer Texture* from Scene file cache (sRGB) when RenderSystem is available.
    void resolveLayerTextures(Scene& scene);
    /// Push layer textures + blend floats onto the per-GO material instance
    /// (shader gbuffer_terrain). Never mutates the shared catalog template.
    void syncMaterial();

    /// Rebuild heights -> mesh -> HeightField collider (and ensure GameObject on the same node).
    void regenerate();

    /// The ground's height at a point of the terrain's own space (x and z in metres from its
    /// node, as its mesh lies), between the samples around it. False outside the terrain or
    /// before regenerate has built it.
    bool heightAt(float x, float z, float& height) const;

    Mesh* mesh() { return &m_mesh; }
    const Mesh* mesh() const { return &m_mesh; }

private:
    int m_resolution = kDefaultResolution;
    float m_mapSize = kDefaultMapSize;
    float m_maxHeight = kDefaultMaxHeight;
    std::uint32_t m_seed = kDefaultSeed;
    float m_noiseScale = kDefaultNoiseScale;
    int m_octaves = kDefaultOctaves;
    float m_lacunarity = kDefaultLacunarity;
    float m_gain = kDefaultGain;
    float m_uvTiles = kDefaultUvTiles;
    std::string m_materialId;
    Material* m_material = nullptr;
    std::uint32_t m_layer = 0; // 0 -> Environment at regenerate
    Mesh m_mesh;

    std::string m_layerAlbedoId[kLayerCount];
    Texture* m_layerAlbedo[kLayerCount]{};
    float m_worldTiling = kDefaultWorldTiling;
    float m_heightDirtStart = kDefaultHeightDirtStart;
    float m_heightRockStart = kDefaultHeightRockStart;
    float m_heightSnowStart = kDefaultHeightSnowStart;
    float m_slopeStart = kDefaultSlopeStart;
    float m_slopeFull = kDefaultSlopeFull;
    float m_triplanarStrength = kDefaultTriplanarStrength;
};

/// Unity GenerateTerrain-shaped runtime helper. Creates a Terrain node under parent,
/// positions it at (-mapSize/2, 0, -mapSize/2), layers Environment, and regenerates.
/// material may be null -> Scene layered default (gbuffer_terrain), not flat untextured.
/// layerAlbedoFiles, when set, is four project-relative paths (grass, dirt, rock, snow).
/// A null entry keeps the engine default for that layer.
/// Returns the created node, or null on failure.
MH_API Node* GenerateTerrain(
    Scene& scene,
    Node* parent,
    float mapSize,
    float maxHeight,
    float noiseScale,
    int heightmapResolution,
    Material* material,
    std::uint32_t seed = Terrain::kDefaultSeed,
    const char* const* layerAlbedoFiles = nullptr);

} // namespace mh