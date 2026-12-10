#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

#include <string>

namespace mh
{

class Texture;
class Material;

// grass/dirt/rock/snow and the two blend vectors. color is the albedo tint.
struct TerrainGpuDraw
{
    Texture* grass = nullptr;
    Texture* dirt = nullptr;
    Texture* rock = nullptr;
    Texture* snow = nullptr;
    float color[3]{1.f, 1.f, 1.f};
    float terrain0[4]{8.f, 0.2f, 0.30f, 0.55f};
    float terrain1[4]{0.80f, 0.35f, 0.70f, 0.85f};
};

MH_API int mhPrepareTerrainDraw(const Material* material, TerrainGpuDraw* out);

class MH_API Material
{
public:
    void setName(std::string name) { m_name = std::move(name); }
    const std::string& name() const { return m_name; }

    void setShader(std::string shader) { m_shader = std::move(shader); }
    const std::string& shader() const { return m_shader; }

    void setAlbedo(Texture* texture) { m_albedo = texture; }
    Texture* albedo() const { return m_albedo; }

    void setNormal(Texture* texture) { m_normal = texture; }
    Texture* normal() const { return m_normal; }

    void setMetallicMap(Texture* texture) { m_metallicMap = texture; }
    Texture* metallicMap() const { return m_metallicMap; }
    void setRoughnessMap(Texture* texture) { m_roughnessMap = texture; }
    Texture* roughnessMap() const { return m_roughnessMap; }

    void setMetallic(float value) { m_metallic = value; }
    float metallic() const { return m_metallic; }
    void setRoughness(float value) { m_roughness = value; }
    float roughness() const { return m_roughness; }

    void setAlbedoColor(vector3 color) { m_albedoColor = color; }
    const vector3& albedoColor() const { return m_albedoColor; }

    // The face shade of the Toon materials, which the Toon and Soft toon styles draw
    // (FaceShade.h): how much of the surface takes the light by a simple shape in place of
    // its own normals, 0 to 1, so a face keeps no shadow of its nose or cheeks. The shape
    // is a sphere round the face at faceFlat 0 and a plane facing forward at 1, where the
    // whole face is one tone. The face mask, when there is one, multiplies faceShade by its
    // red channel, so a texture says which part of the surface is the face.
    void setFaceShade(float value) { m_faceShade = clamp01(value); }
    float faceShade() const { return m_faceShade; }
    void setFaceFlat(float value) { m_faceFlat = clamp01(value); }
    float faceFlat() const { return m_faceFlat; }
    void setFaceMaskMap(Texture* texture) { m_faceMaskMap = texture; }
    Texture* faceMaskMap() const { return m_faceMaskMap; }

    // The Soft toon ink line of this material, as a share of the scene's (its line width
    // times the material's Cel): 1 the scene's, 0 none, up to kMaterialLineWidthMax. A NaN
    // is 1.
    static constexpr float kMaterialLineWidthMax = 4.f;
    void setLineWidth(float value)
    {
        m_lineWidth = value == value ? (value < 0.f ? 0.f : (value > kMaterialLineWidthMax ? kMaterialLineWidthMax : value)) : 1.f;
    }
    float lineWidth() const { return m_lineWidth; }

    // The texture of a named slot: albedo (also diffuse and baseColor), normal, metallic,
    // roughness or faceMask. An unknown name returns false and changes nothing.
    bool setSlotTexture(const char* slot, Texture* texture, Texture** previous = nullptr);
    bool slotTexture(const char* slot, Texture*& out) const;
    // True when any slot holds texture.
    bool usesTexture(const Texture* texture) const;

    // Unity rendering mode. Off keeps the solid g-buffer shader. On blends the
    // albedo color over the picture. A texture is optional.
    void setTransparent(bool on) { m_transparent = on; }
    bool transparent() const { return m_transparent; }
    void setOpacity(float value)
    {
        if (value < 0.f)
        {
            value = 0.f;
        }
        if (value > 1.f)
        {
            value = 1.f;
        }
        m_opacity = value;
    }
    float opacity() const { return m_opacity; }

    // Alpha test at 0.5 in the cutout shaders. The stored cutoff is the authored value.
    void setCutout(bool on) { m_cutout = on; }
    bool cutout() const { return m_cutout; }
    void setAlphaCutoff(float value)
    {
        if (value < 0.f)
        {
            value = 0.f;
        }
        if (value > 1.f)
        {
            value = 1.f;
        }
        m_alphaCutoff = value;
    }
    float alphaCutoff() const { return m_alphaCutoff; }
    void setDoubleSided(bool on) { m_doubleSided = on; }
    bool doubleSided() const { return m_doubleSided; }

    void setEmissiveColor(vector3 color) { m_emissiveColor = color; }
    const vector3& emissiveColor() const { return m_emissiveColor; }

    void setEmissiveIntensity(float value)
    {
        if (value < 0.f)
        {
            value = 0.f;
        }
        if (value > 16.f)
        {
            value = 16.f;
        }
        m_emissiveIntensity = value;
    }
    float emissiveIntensity() const { return m_emissiveIntensity; }

    // Named property façade (Unity-ish aliases → fixed fields). Unknown names → false.
    bool hasProperty(const char* name) const;
    bool setColor(const char* name, const vector3& rgb);
    bool getColor(const char* name, vector3& out) const;
    bool setFloat(const char* name, float v);
    bool getFloat(const char* name, float& out) const;


    // Terrain: when shader is gbuffer_terrain, albedo/normal/metallicMap/roughnessMap
    // are layer albedos (grass/dirt/rock/snow). Blend floats travel via drawMesh uniforms/push.
    bool terrainLayersActive() const { return m_terrainLayersActive; }
    void setTerrainLayersActive(bool active) { m_terrainLayersActive = active; }

    void setTerrainBlend(
        float maxHeight,
        float worldTiling,
        float heightDirtStart,
        float heightRockStart,
        float heightSnowStart,
        float slopeStart,
        float slopeFull,
        float triplanarStrength);
    float terrainMaxHeight() const { return m_terrainMaxHeight; }
    float terrainWorldTiling() const { return m_terrainWorldTiling; }
    float terrainHeightDirtStart() const { return m_terrainHeightDirtStart; }
    float terrainHeightRockStart() const { return m_terrainHeightRockStart; }
    float terrainHeightSnowStart() const { return m_terrainHeightSnowStart; }
    float terrainSlopeStart() const { return m_terrainSlopeStart; }
    float terrainSlopeFull() const { return m_terrainSlopeFull; }
    float terrainTriplanarStrength() const { return m_terrainTriplanarStrength; }
    // Shallow Texture* copy — GPU textures stay shared.
    Material clone() const;

private:
    static float clamp01(float value)
    {
        // A NaN fails both tests and becomes 0.
        if (!(value > 0.f))
        {
            return 0.f;
        }
        return value > 1.f ? 1.f : value;
    }

    std::string m_name;
    std::string m_shader;
    Texture* m_albedo = nullptr;
    Texture* m_normal = nullptr;
    Texture* m_metallicMap = nullptr;
    Texture* m_roughnessMap = nullptr;
    float m_metallic = 0.f;
    float m_roughness = 0.5f;
    vector3 m_albedoColor{1.f, 1.f, 1.f};
    vector3 m_emissiveColor{0.f, 0.f, 0.f};
    float m_emissiveIntensity = 0.f;
    bool m_transparent = false;
    float m_opacity = 1.f;
    bool m_cutout = false;
    float m_alphaCutoff = 0.5f;
    bool m_doubleSided = false;

    bool m_terrainLayersActive = false;
    float m_terrainMaxHeight = 8.f;
    float m_terrainWorldTiling = 0.2f;
    float m_terrainHeightDirtStart = 0.30f;
    float m_terrainHeightRockStart = 0.55f;
    float m_terrainHeightSnowStart = 0.80f;
    float m_terrainSlopeStart = 0.35f;
    float m_terrainSlopeFull = 0.70f;
    float m_terrainTriplanarStrength = 0.85f;
    float m_faceShade = 0.f;
    float m_faceFlat = 0.f;
    Texture* m_faceMaskMap = nullptr;
    // Appended, so the members a behaviour built on an older header reads stay where they were.
    float m_lineWidth = 1.f;
};

// What a draw reads from a material, as plain data. Material starts with two
// std::string members, so a backend built with another CRT sees every other
// member at the wrong offset and must not call the inline accessors.
struct MaterialDrawInfo
{
    Texture* albedo = nullptr;
    vector3 albedoColor{1.f, 1.f, 1.f};
    float opacity = 1.f;
    bool transparent = false;
    bool terrainShader = false;
    Texture* normal = nullptr;
    Texture* metallicMap = nullptr;
    Texture* roughnessMap = nullptr;
    float metallic = 0.f;
    float roughness = 0.5f;
    float alphaCutoff = 0.5f;
    // The face shade (Material::faceShade). A null mask reads as white.
    Texture* faceMask = nullptr;
    float faceShade = 0.f;
    float faceFlat = 0.f;
};

// Defined in the engine DLL. A null material leaves the defaults.
MH_API void mhMaterialDrawInfo(const Material* material, MaterialDrawInfo* out);

} // namespace mh