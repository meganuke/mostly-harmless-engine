#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/VisualStyle.h"

#include <cstring>

namespace mh
{
namespace
{

enum class ColorProp
{
    None,
    Albedo,
    Emissive
};

enum class FloatProp
{
    None,
    EmissiveIntensity,
    Metallic,
    Roughness,
    Opacity,
    Transparent,
    Cutout,
    AlphaCutoff,
    DoubleSided,
    FaceShade,
    FaceFlat,
    LineWidth
};

ColorProp colorProp(const char* name)
{
    if (!name)
    {
        return ColorProp::None;
    }
    if (std::strcmp(name, "albedoColor") == 0 || std::strcmp(name, "_BaseColor") == 0
        || std::strcmp(name, "_Color") == 0 || std::strcmp(name, "color") == 0)
    {
        return ColorProp::Albedo;
    }
    if (std::strcmp(name, "emissive") == 0 || std::strcmp(name, "_EmissionColor") == 0)
    {
        return ColorProp::Emissive;
    }
    return ColorProp::None;
}

FloatProp floatProp(const char* name)
{
    if (!name)
    {
        return FloatProp::None;
    }
    if (std::strcmp(name, "emissiveIntensity") == 0)
    {
        return FloatProp::EmissiveIntensity;
    }
    if (std::strcmp(name, "metallic") == 0)
    {
        return FloatProp::Metallic;
    }
    if (std::strcmp(name, "roughness") == 0)
    {
        return FloatProp::Roughness;
    }
    if (std::strcmp(name, "opacity") == 0 || std::strcmp(name, "_Opacity") == 0)
    {
        return FloatProp::Opacity;
    }
    if (std::strcmp(name, "transparent") == 0)
    {
        return FloatProp::Transparent;
    }
    if (std::strcmp(name, "cutout") == 0)
    {
        return FloatProp::Cutout;
    }
    if (std::strcmp(name, "alphaCutoff") == 0)
    {
        return FloatProp::AlphaCutoff;
    }
    if (std::strcmp(name, "doubleSided") == 0)
    {
        return FloatProp::DoubleSided;
    }
    if (std::strcmp(name, "faceShade") == 0 || std::strcmp(name, "face") == 0)
    {
        return FloatProp::FaceShade;
    }
    if (std::strcmp(name, "faceFlat") == 0)
    {
        return FloatProp::FaceFlat;
    }
    if (std::strcmp(name, "lineWidth") == 0)
    {
        return FloatProp::LineWidth;
    }
    return FloatProp::None;
}

enum class TextureSlot
{
    None,
    Albedo,
    Normal,
    Metallic,
    Roughness,
    FaceMask
};

TextureSlot textureSlot(const char* slot)
{
    if (!slot)
    {
        return TextureSlot::None;
    }
    if (std::strcmp(slot, "albedo") == 0 || std::strcmp(slot, "diffuse") == 0 || std::strcmp(slot, "baseColor") == 0)
    {
        return TextureSlot::Albedo;
    }
    if (std::strcmp(slot, "normal") == 0)
    {
        return TextureSlot::Normal;
    }
    if (std::strcmp(slot, "metallic") == 0)
    {
        return TextureSlot::Metallic;
    }
    if (std::strcmp(slot, "roughness") == 0)
    {
        return TextureSlot::Roughness;
    }
    if (std::strcmp(slot, "faceMask") == 0)
    {
        return TextureSlot::FaceMask;
    }
    return TextureSlot::None;
}

} // namespace

bool Material::hasProperty(const char* name) const
{
    return colorProp(name) != ColorProp::None || floatProp(name) != FloatProp::None;
}

bool Material::setColor(const char* name, const vector3& rgb)
{
    switch (colorProp(name))
    {
    case ColorProp::Albedo:
        setAlbedoColor(rgb);
        return true;
    case ColorProp::Emissive:
        setEmissiveColor(rgb);
        return true;
    case ColorProp::None:
        break;
    }
    return false;
}

bool Material::getColor(const char* name, vector3& out) const
{
    switch (colorProp(name))
    {
    case ColorProp::Albedo:
        out = m_albedoColor;
        return true;
    case ColorProp::Emissive:
        out = m_emissiveColor;
        return true;
    case ColorProp::None:
        break;
    }
    return false;
}

bool Material::setFloat(const char* name, float v)
{
    switch (floatProp(name))
    {
    case FloatProp::EmissiveIntensity:
        setEmissiveIntensity(v);
        return true;
    case FloatProp::Metallic:
        setMetallic(v);
        return true;
    case FloatProp::Roughness:
        setRoughness(v);
        return true;
    case FloatProp::Opacity:
        setOpacity(v);
        return true;
    case FloatProp::Transparent:
        setTransparent(v >= 0.5f);
        return true;
    case FloatProp::Cutout:
        setCutout(v >= 0.5f);
        return true;
    case FloatProp::AlphaCutoff:
        setAlphaCutoff(v);
        return true;
    case FloatProp::DoubleSided:
        setDoubleSided(v >= 0.5f);
        return true;
    case FloatProp::FaceShade:
        setFaceShade(v);
        return true;
    case FloatProp::FaceFlat:
        setFaceFlat(v);
        return true;
    case FloatProp::LineWidth:
        setLineWidth(v);
        return true;
    case FloatProp::None:
        break;
    }
    return false;
}

bool Material::getFloat(const char* name, float& out) const
{
    switch (floatProp(name))
    {
    case FloatProp::EmissiveIntensity:
        out = m_emissiveIntensity;
        return true;
    case FloatProp::Metallic:
        out = m_metallic;
        return true;
    case FloatProp::Roughness:
        out = m_roughness;
        return true;
    case FloatProp::Opacity:
        out = m_opacity;
        return true;
    case FloatProp::Transparent:
        out = m_transparent ? 1.f : 0.f;
        return true;
    case FloatProp::Cutout:
        out = m_cutout ? 1.f : 0.f;
        return true;
    case FloatProp::AlphaCutoff:
        out = m_alphaCutoff;
        return true;
    case FloatProp::DoubleSided:
        out = m_doubleSided ? 1.f : 0.f;
        return true;
    case FloatProp::FaceShade:
        out = m_faceShade;
        return true;
    case FloatProp::FaceFlat:
        out = m_faceFlat;
        return true;
    case FloatProp::LineWidth:
        out = m_lineWidth;
        return true;
    case FloatProp::None:
        break;
    }
    return false;
}

bool Material::setSlotTexture(const char* slot, Texture* texture, Texture** previous)
{
    Texture** target = nullptr;
    switch (textureSlot(slot))
    {
    case TextureSlot::Albedo:
        target = &m_albedo;
        break;
    case TextureSlot::Normal:
        target = &m_normal;
        break;
    case TextureSlot::Metallic:
        target = &m_metallicMap;
        break;
    case TextureSlot::Roughness:
        target = &m_roughnessMap;
        break;
    case TextureSlot::FaceMask:
        target = &m_faceMaskMap;
        break;
    case TextureSlot::None:
        return false;
    }
    if (previous)
    {
        *previous = *target;
    }
    *target = texture;
    return true;
}

bool Material::slotTexture(const char* slot, Texture*& out) const
{
    switch (textureSlot(slot))
    {
    case TextureSlot::Albedo:
        out = m_albedo;
        return true;
    case TextureSlot::Normal:
        out = m_normal;
        return true;
    case TextureSlot::Metallic:
        out = m_metallicMap;
        return true;
    case TextureSlot::Roughness:
        out = m_roughnessMap;
        return true;
    case TextureSlot::FaceMask:
        out = m_faceMaskMap;
        return true;
    case TextureSlot::None:
        break;
    }
    return false;
}

bool Material::usesTexture(const Texture* texture) const
{
    return texture && (m_albedo == texture || m_normal == texture || m_metallicMap == texture ||
                       m_roughnessMap == texture || m_faceMaskMap == texture);
}


int mhPrepareTerrainDraw(const Material* material, TerrainGpuDraw* out)
{
    if (!material || !out)
    {
        return 0;
    }
    if (!isTerrainShaderName(material->shader()) && !material->terrainLayersActive())
    {
        return 0;
    }
    out->grass = material->albedo();
    out->dirt = material->normal();
    out->rock = material->metallicMap();
    out->snow = material->roughnessMap();
    const vector3 color = material->albedoColor();
    out->color[0] = color.x;
    out->color[1] = color.y;
    out->color[2] = color.z;
    out->terrain0[0] = material->terrainMaxHeight();
    out->terrain0[1] = material->terrainWorldTiling();
    out->terrain0[2] = material->terrainHeightDirtStart();
    out->terrain0[3] = material->terrainHeightRockStart();
    out->terrain1[0] = material->terrainHeightSnowStart();
    out->terrain1[1] = material->terrainSlopeStart();
    out->terrain1[2] = material->terrainSlopeFull();
    out->terrain1[3] = material->terrainTriplanarStrength();
    return 1;
}

void Material::setTerrainBlend(
    float maxHeight,
    float worldTiling,
    float heightDirtStart,
    float heightRockStart,
    float heightSnowStart,
    float slopeStart,
    float slopeFull,
    float triplanarStrength)
{
    m_terrainLayersActive = true;
    m_terrainMaxHeight = maxHeight < 0.f ? 0.f : maxHeight;
    m_terrainWorldTiling = worldTiling < 0.f ? 0.f : worldTiling;
    m_terrainHeightDirtStart = heightDirtStart;
    m_terrainHeightRockStart = heightRockStart;
    m_terrainHeightSnowStart = heightSnowStart;
    m_terrainSlopeStart = slopeStart;
    m_terrainSlopeFull = slopeFull;
    m_terrainTriplanarStrength = triplanarStrength < 0.f ? 0.f : (triplanarStrength > 1.f ? 1.f : triplanarStrength);
}
Material Material::clone() const
{
    Material copy;
    copy.m_name = m_name;
    copy.m_shader = m_shader;
    copy.m_albedo = m_albedo;
    copy.m_normal = m_normal;
    copy.m_metallicMap = m_metallicMap;
    copy.m_roughnessMap = m_roughnessMap;
    copy.m_metallic = m_metallic;
    copy.m_roughness = m_roughness;
    copy.m_albedoColor = m_albedoColor;
    copy.m_emissiveColor = m_emissiveColor;
    copy.m_emissiveIntensity = m_emissiveIntensity;
    copy.m_transparent = m_transparent;
    copy.m_opacity = m_opacity;
    copy.m_cutout = m_cutout;
    copy.m_alphaCutoff = m_alphaCutoff;
    copy.m_doubleSided = m_doubleSided;
    copy.m_terrainLayersActive = m_terrainLayersActive;
    copy.m_terrainMaxHeight = m_terrainMaxHeight;
    copy.m_terrainWorldTiling = m_terrainWorldTiling;
    copy.m_terrainHeightDirtStart = m_terrainHeightDirtStart;
    copy.m_terrainHeightRockStart = m_terrainHeightRockStart;
    copy.m_terrainHeightSnowStart = m_terrainHeightSnowStart;
    copy.m_terrainSlopeStart = m_terrainSlopeStart;
    copy.m_terrainSlopeFull = m_terrainSlopeFull;
    copy.m_terrainTriplanarStrength = m_terrainTriplanarStrength;
    copy.m_faceShade = m_faceShade;
    copy.m_faceFlat = m_faceFlat;
    copy.m_faceMaskMap = m_faceMaskMap;
    copy.m_lineWidth = m_lineWidth;
    return copy;
}

void mhMaterialDrawInfo(const Material* material, MaterialDrawInfo* out)
{
    if (!out)
    {
        return;
    }
    *out = MaterialDrawInfo{};
    if (!material)
    {
        return;
    }
    out->albedo = material->albedo();
    out->albedoColor = material->albedoColor();
    out->opacity = material->opacity();
    out->transparent = material->transparent();
    out->terrainShader = isTerrainShaderName(material->shader());
    out->normal = material->normal();
    out->metallicMap = material->metallicMap();
    out->roughnessMap = material->roughnessMap();
    out->metallic = material->metallic();
    out->roughness = material->roughness();
    out->alphaCutoff = material->alphaCutoff();
    out->faceMask = material->faceMaskMap();
    out->faceShade = material->faceShade();
    out->faceFlat = material->faceFlat();
}

} // namespace mh