#include "MostlyHarmless/VisualStyle.h"

#include "MostlyHarmless/DepthPrepass.h"

#include <cstring>

namespace mh
{
namespace
{

const VisualStyleDesc kStyles[kVisualStyleCount] = {
    {VisualStyleId::Default,
     "default",
     "Default",
     {{"gbuffer", {{"albedo", "Albedo"}, {"normal", "Normal"}}, 2, true},
       {"gbuffer_fresnel", {{"albedo", "Albedo"}, {"normal", "Normal"}}, 2, true},
       {"gbuffer_cutout",
        {{"albedo", "Albedo"}, {"normal", "Normal"}, {"metallic", "Metallic"}, {"roughness", "Roughness"}},
        4,
        true}},
     3},
    {VisualStyleId::Disney,
     "disney",
     "Disney",
     {{"gbuffer_disney",
       {{"baseColor", "Base Color"},
        {"metallic", "Metallic"},
        {"roughness", "Roughness"},
        {"normal", "Normal"}},
       4,
       true},
      {"gbuffer_skin",
       {{"baseColor", "Base Color"},
        {"metallic", "Metallic"},
        {"roughness", "Roughness"},
        {"normal", "Normal"}},
       4,
       true},
      {"gbuffer_fresnel_disney",
       {{"baseColor", "Base Color"},
        {"metallic", "Metallic"},
        {"roughness", "Roughness"},
        {"normal", "Normal"}},
       4,
       true},
      {"gbuffer_disney_cutout",
       {{"baseColor", "Base Color"},
        {"metallic", "Metallic"},
        {"roughness", "Roughness"},
        {"normal", "Normal"}},
       4,
       true}},
     4},
    {VisualStyleId::Toon,
     "toon",
     "Toon",
     {{"gbuffer_toon", {{"albedo", "Albedo"}, {"normal", "Normal"}, {"faceMask", "Face mask"}, {"metallic", "Specular map"}, {"roughness", "Rim map"}}, 5, true},
       {"gbuffer_fresnel_toon", {{"albedo", "Albedo"}, {"normal", "Normal"}, {"faceMask", "Face mask"}, {"metallic", "Specular map"}, {"roughness", "Rim map"}}, 5, true},
       {"gbuffer_toon_cutout", {{"albedo", "Albedo"}, {"normal", "Normal"}, {"faceMask", "Face mask"}, {"metallic", "Specular map"}, {"roughness", "Rim map"}}, 5, true}},
     3},
    {VisualStyleId::Comic,
     "comic",
     "Comic book",
     {{"gbuffer_comic", {{"albedo", "Albedo"}, {"normal", "Normal"}}, 2, true},
       {"gbuffer_fresnel_comic", {{"albedo", "Albedo"}, {"normal", "Normal"}}, 2, true},
       {"gbuffer_comic_cutout", {{"albedo", "Albedo"}, {"normal", "Normal"}}, 2, true}},
     3},
    {VisualStyleId::ComicNoNormal,
     "comic_no_normal",
     "Comic no-normal",
     {{"gbuffer_comic_nonormal", {{"albedo", "Albedo"}}, 1, true},
       {"gbuffer_fresnel_comic_nonormal", {{"albedo", "Albedo"}}, 1, true},
       {"gbuffer_comic_nonormal_cutout", {{"albedo", "Albedo"}}, 1, true}},
     3},
    {VisualStyleId::WatercolorComic,
     "watercolor_comic",
     "Watercolor comic",
     {{"gbuffer_watercolor", {{"albedo", "Albedo"}}, 1, true},
       {"gbuffer_fresnel_watercolor", {{"albedo", "Albedo"}}, 1, true},
       {"gbuffer_watercolor_cutout", {{"albedo", "Albedo"}}, 1, true}},
     3},
    // The Toon style's shaders: a material made under one style draws under the other.
    {VisualStyleId::SoftToon,
     "soft_toon",
     "Soft toon",
     // The roughness slot is the Cel here (Toon reads it as the rim). The editor shows
     // this label under Soft toon: visualStyleShader finds the Toon entry first.
     {{"gbuffer_toon", {{"albedo", "Albedo"}, {"normal", "Normal"}, {"faceMask", "Face mask"}, {"metallic", "Specular map"}, {"roughness", "Cel map"}}, 5, true},
       {"gbuffer_fresnel_toon", {{"albedo", "Albedo"}, {"normal", "Normal"}, {"faceMask", "Face mask"}, {"metallic", "Specular map"}, {"roughness", "Cel map"}}, 5, true},
       {"gbuffer_toon_cutout", {{"albedo", "Albedo"}, {"normal", "Normal"}, {"faceMask", "Face mask"}, {"metallic", "Specular map"}, {"roughness", "Cel map"}}, 5, true}},
     3},
    // The Watercolor comic style's shaders: a material made under one style draws under the other.
    {VisualStyleId::PencilComic,
     "pencil_comic",
     "Pencil comic",
     {{"gbuffer_watercolor", {{"albedo", "Albedo"}}, 1, true},
       {"gbuffer_fresnel_watercolor", {{"albedo", "Albedo"}}, 1, true},
       {"gbuffer_watercolor_cutout", {{"albedo", "Albedo"}}, 1, true}},
     3},
};

int indexOf(VisualStyleId id)
{
    const int i = static_cast<int>(id);
    if (i < 0 || i >= kVisualStyleCount)
    {
        return 0;
    }
    return i;
}

} // namespace

const char* visualStyleJsonId(VisualStyleId id)
{
    return kStyles[indexOf(id)].jsonId;
}

const char* visualStyleDisplayName(VisualStyleId id)
{
    return kStyles[indexOf(id)].displayName;
}

VisualStyleId visualStyleFromJsonId(const std::string& id)
{
    for (const auto& style : kStyles)
    {
        if (id == style.jsonId)
        {
            return style.id;
        }
    }
    return VisualStyleId::Default;
}

const VisualStyleDesc& visualStyleDesc(VisualStyleId id)
{
    return kStyles[indexOf(id)];
}

const VisualStyleShader* visualStyleShader(const std::string& shaderId)
{
    for (const auto& style : kStyles)
    {
        for (int i = 0; i < style.shaderCount; ++i)
        {
            if (style.shaders[i].id && shaderId == style.shaders[i].id)
            {
                return &style.shaders[i];
            }
        }
    }
    return nullptr;
}

bool visualStyleHasIndirect(VisualStyleId id)
{
    return id == VisualStyleId::Disney;
}

bool visualStyleIndirectUsesMetallic(VisualStyleId id)
{
    return id == VisualStyleId::Disney;
}

float visualStyleIndirectWeight(VisualStyleId id, float albedoAlpha)
{
    if (!(albedoAlpha > 0.f))
    {
        albedoAlpha = 0.f;
    }
    if (albedoAlpha > 1.f)
    {
        albedoAlpha = 1.f;
    }
    if (!visualStyleIndirectUsesMetallic(id))
    {
        return 1.f;
    }
    return 1.f - albedoAlpha;
}

int clampIndirectBounces(int bounces)
{
    if (bounces < kIndirectBounceMin)
    {
        return kIndirectBounceMin;
    }
    if (bounces > kIndirectBounceMax)
    {
        return kIndirectBounceMax;
    }
    return bounces;
}

int indirectBounceCount()
{
    return clampIndirectBounces(2);
}

const char* visualStyleLightingShader(VisualStyleId id)
{
    switch (id)
    {
    case VisualStyleId::Disney:
        return "lighting_disney";
    case VisualStyleId::Toon:
        return "lighting_toon";
    case VisualStyleId::SoftToon:
        return "lighting_soft_toon";
    case VisualStyleId::Comic:
    case VisualStyleId::ComicNoNormal:
        return "lighting_comic";
    case VisualStyleId::WatercolorComic:
    case VisualStyleId::PencilComic:
        return "lighting_watercolor";
    default:
        return "deferred_light";
    }
}

int visualStyleSurfaceMode(const char* shaderName, bool* readNormalMap)
{
    bool unused = true;
    bool& normalMap = readNormalMap ? *readNormalMap : unused;
    normalMap = true;
    if (!shaderName)
    {
        return 0;
    }
    if (std::strcmp(shaderName, "gbuffer_skin") == 0)
    {
        return 3;
    }
    if (std::strstr(shaderName, "watercolor") || std::strstr(shaderName, "comic_nonormal"))
    {
        normalMap = false;
        return 1;
    }
    if (std::strstr(shaderName, "toon"))
    {
        return 2;
    }
    if (std::strstr(shaderName, "disney") || std::strstr(shaderName, "comic"))
    {
        return 1;
    }
    return 0;
}

const char* visualStyleGeometryShader(VisualStyleId id)
{
    if (visualStyleIsPainted(id))
    {
        return "gbuffer_watercolor";
    }
    return nullptr;
}

const char* visualStyleSurfaceShader(VisualStyleId id)
{
    switch (id)
    {
    case VisualStyleId::Disney:
        return "gbuffer_disney";
    case VisualStyleId::Toon:
    case VisualStyleId::SoftToon:
        return "gbuffer_toon";
    case VisualStyleId::Comic:
        return "gbuffer_comic";
    case VisualStyleId::ComicNoNormal:
        return "gbuffer_comic_nonormal";
    case VisualStyleId::WatercolorComic:
    case VisualStyleId::PencilComic:
        return "gbuffer_watercolor";
    default:
        return "gbuffer";
    }
}

const char* surfaceCutoutShader(VisualStyleId id)
{
    if (id == VisualStyleId::Disney)
    {
        return "gbuffer_disney_cutout";
    }
    if (visualStyleIsPainted(id))
    {
        // Watercolor packs the object's key and the outline mask into the G-buffer; gbuffer_cutout does not.
        return "gbuffer_watercolor_cutout";
    }
    // These write the style's specular and its rim or ink like the solid shader does.
    if (id == VisualStyleId::Toon || id == VisualStyleId::SoftToon)
    {
        return "gbuffer_toon_cutout";
    }
    if (id == VisualStyleId::Comic)
    {
        return "gbuffer_comic_cutout";
    }
    if (id == VisualStyleId::ComicNoNormal)
    {
        return "gbuffer_comic_nonormal_cutout";
    }
    return "gbuffer_cutout";
}

const char* resolveCutoutShader(const char* shaderName, bool cutout, VisualStyleId style)
{
    // A material stored as the plain cutout draws with the style's own cutout under the
    // Toon and Comic styles, so it keeps specular, rim and ink.
    if (shaderName && std::strcmp(shaderName, "gbuffer_cutout") == 0 &&
        (style == VisualStyleId::Toon || style == VisualStyleId::SoftToon || style == VisualStyleId::Comic ||
         style == VisualStyleId::ComicNoNormal))
    {
        return surfaceCutoutShader(style);
    }
    if (shaderAlphaTested(shaderName))
    {
        return shaderName;
    }
    if (!cutout)
    {
        return shaderName;
    }
    return surfaceCutoutShader(style);
}

const char* storedCutoutShader(const char* shaderName, bool cutout, VisualStyleId style)
{
    if (cutout)
    {
        if (shaderAlphaTested(shaderName))
        {
            return shaderName;
        }
        return surfaceCutoutShader(style);
    }
    if (shaderAlphaTested(shaderName))
    {
        return visualStyleSurfaceShader(style);
    }
    return shaderName ? shaderName : visualStyleSurfaceShader(style);
}

const char* fresnelBaseShader(const char* shader)
{
    if (!shader || shader[0] == '\0')
    {
        return nullptr;
    }
    if (std::strcmp(shader, "gbuffer_fresnel") == 0)
    {
        return "gbuffer";
    }
    if (std::strcmp(shader, "gbuffer_fresnel_disney") == 0)
    {
        return "gbuffer_disney";
    }
    if (std::strcmp(shader, "gbuffer_fresnel_toon") == 0)
    {
        return "gbuffer_toon";
    }
    if (std::strcmp(shader, "gbuffer_fresnel_comic") == 0)
    {
        return "gbuffer_comic";
    }
    if (std::strcmp(shader, "gbuffer_fresnel_comic_nonormal") == 0)
    {
        return "gbuffer_comic_nonormal";
    }
    if (std::strcmp(shader, "gbuffer_fresnel_watercolor") == 0)
    {
        return "gbuffer_watercolor";
    }
    return nullptr;
}

const char* fresnelShaderName(const char* baseShader)
{
    if (!baseShader)
    {
        return nullptr;
    }
    if (std::strcmp(baseShader, "gbuffer") == 0)
    {
        return "gbuffer_fresnel";
    }
    if (std::strcmp(baseShader, "gbuffer_disney") == 0)
    {
        return "gbuffer_fresnel_disney";
    }
    if (std::strcmp(baseShader, "gbuffer_toon") == 0)
    {
        return "gbuffer_fresnel_toon";
    }
    if (std::strcmp(baseShader, "gbuffer_comic") == 0)
    {
        return "gbuffer_fresnel_comic";
    }
    if (std::strcmp(baseShader, "gbuffer_comic_nonormal") == 0)
    {
        return "gbuffer_fresnel_comic_nonormal";
    }
    if (std::strcmp(baseShader, "gbuffer_watercolor") == 0)
    {
        return "gbuffer_fresnel_watercolor";
    }
    return nullptr;
}

const char* opaqueShaderSource(const char* shader)
{
    if (!shader)
    {
        return nullptr;
    }
    if (std::strcmp(shader, "gbuffer_skin") == 0)
    {
        return "gbuffer_disney";
    }
    if (const char* base = fresnelBaseShader(shader))
    {
        return base;
    }
    return shader;
}

const char* visualStyleTerrainShader(VisualStyleId id)
{
    switch (id)
    {
    case VisualStyleId::Disney:
        return "gbuffer_terrain_disney";
    case VisualStyleId::Toon:
    case VisualStyleId::SoftToon:
        return "gbuffer_terrain_toon";
    case VisualStyleId::Comic:
        return "gbuffer_terrain_comic";
    case VisualStyleId::ComicNoNormal:
        return "gbuffer_terrain_comic_nonormal";
    case VisualStyleId::WatercolorComic:
    case VisualStyleId::PencilComic:
        return "gbuffer_terrain_watercolor";
    default:
        return "gbuffer_terrain";
    }
}

} // namespace mh
