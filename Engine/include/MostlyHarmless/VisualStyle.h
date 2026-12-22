#pragma once

#include "MostlyHarmless/Api.h"

#include <string>

namespace mh
{

enum class VisualStyleId
{
    Default = 0,
    Disney,
    Toon,
    Comic,
    ComicNoNormal,
    WatercolorComic,
    // Two soft tones with a tinted shade (SoftToon.h). It draws the Toon style's
    // materials: the G-buffer is the same, and only the lighting pass differs. Last, so
    // the numbers of the styles before it do not change.
    SoftToon,
    // A pencil drawing filled with opaque paint (Pencil.h). It draws the Watercolor comic
    // style's materials with that style's shaders, which paint it from its own settings.
    PencilComic
};

constexpr int kVisualStyleCount = 8;

// Watercolor comic and Pencil comic: the two styles that draw every surface with the
// Watercolor G-buffer shaders and light it with lighting_watercolor.
inline bool visualStyleIsPainted(VisualStyleId id)
{
    return id == VisualStyleId::WatercolorComic || id == VisualStyleId::PencilComic;
}

struct VisualStyleSlot
{
    const char* name = nullptr;
    const char* label = nullptr;
};

struct VisualStyleShader
{
    const char* id = nullptr;
    VisualStyleSlot slots[8]{};
    int slotCount = 0;
    bool implemented = false;
};

struct VisualStyleDesc
{
    VisualStyleId id = VisualStyleId::Default;
    const char* jsonId = "default";
    const char* displayName = "Default";
    VisualStyleShader shaders[4]{};
    int shaderCount = 0;
};

MH_API const char* visualStyleJsonId(VisualStyleId id);
MH_API const char* visualStyleDisplayName(VisualStyleId id);
MH_API VisualStyleId visualStyleFromJsonId(const std::string& id);
MH_API const VisualStyleDesc& visualStyleDesc(VisualStyleId id);
MH_API const VisualStyleShader* visualStyleShader(const std::string& shaderId);
MH_API const char* visualStyleLightingShader(VisualStyleId id);
MH_API const char* visualStyleGeometryShader(VisualStyleId id);
// What a G-buffer shader packs beside the albedo and the normal, by its name, for a renderer
// that draws several of them with one program and a mode (the virtual geometry's resolve,
// WebGPU's meshes). 0: default. 1: the metallic and roughness maps as they are (Disney,
// Comic, Watercolor). 2: Toon. 3: Disney's skin, which is mode 1 with the skin mark.
// readNormalMap, when given, is false for the shaders that use the vertex normal. Null is 0.
MH_API int visualStyleSurfaceMode(const char* shaderName, bool* readNormalMap = nullptr);
// Opaque surface shader for a style. Fresnel and decal effects do not change this name.
MH_API const char* visualStyleSurfaceShader(VisualStyleId id);
// Cutout surface for this style. Every style has its own discard shader, so a
// cutout keeps what the style packs into the G-buffer (specular, rim, ink, masks).
MH_API const char* surfaceCutoutShader(VisualStyleId id);
// Draw decision shared by the opaque pass and projected shadows. A shader name
// that already discards stays, except the plain gbuffer_cutout under Toon and the
// Comic styles, which draws with that style's cutout. The cutout flag on any other
// name selects the style cutout shader. Skip this when a style geometry shader already replaced
// the name.
MH_API const char* resolveCutoutShader(const char* shaderName, bool cutout, VisualStyleId style);
// Shader to store so the cutout flag and the shader name agree. The flag wins:
// on selects a cutout shader, off returns the style surface when the name discards.
MH_API const char* storedCutoutShader(const char* shaderName, bool cutout, VisualStyleId style);

// Catalog materials stay on gbuffer_terrain. Draw binds the style's terrain variant.
MH_API const char* visualStyleTerrainShader(VisualStyleId id);

// Diffuse indirect pass. Only Disney turns it on; other styles return false.
// The pass itself does not know the style.
MH_API bool visualStyleHasIndirect(VisualStyleId id);
// Albedo alpha is metallic for Disney. Other styles keep a diffuse weight of 1.
MH_API bool visualStyleIndirectUsesMetallic(VisualStyleId id);
// Diffuse weight for the indirect apply. Non-positive and NaN alpha count as 0.
MH_API float visualStyleIndirectWeight(VisualStyleId id, float albedoAlpha);
// Disney indirect gathers. 0 adds no indirect light, 1 gathers the direct light once, and
// each extra pass reads the previous pass in the same frame. A scene names its own (globalLighting.disney); one that
// names none takes project.json's graphics.indirectBounces, and indirectBounceCount is the
// value when that key is missing too.
inline constexpr int kIndirectBounceMin = 0;
inline constexpr int kIndirectBounceMax = 4;
MH_API int clampIndirectBounces(int bounces);
MH_API int indirectBounceCount();
inline constexpr float kIndirectDistance = 12.f;

// Surface shader stored for a fresnel shader id. Null when `shader` is not one.
MH_API const char* fresnelBaseShader(const char* shader);
// The fresnel shader id for a surface shader. Null for skin, terrain, decals, and unknown names.
MH_API const char* fresnelShaderName(const char* baseShader);
// File stem for an opaque program. Skin and Fresnel reuse the style's G-buffer shader.
MH_API const char* opaqueShaderSource(const char* shader);

inline bool isTerrainShaderName(const std::string& shader)
{
    return shader == "gbuffer_terrain" ||
        (shader.size() > 16 && shader.compare(0, 16, "gbuffer_terrain_") == 0);
}

} // namespace mh
