#pragma once

#include "MostlyHarmless/Fog.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/VisualStyle.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace mh
{

// The point and spot lights a liquid takes one by one (LiquidSurfaceDraw::localLights), and
// the shadow maps they bring between them: one for a spot, six for a point light.
constexpr int kLiquidLamps = 6;
constexpr int kLiquidLampMaps = 12;
// The sun's three maps, then the lamps'.
constexpr int kLiquidShadowMaps = 3 + kLiquidLampMaps;

// The uniform block of liquid_surface.glsl (LIQUID_SURFACE_FIELDS), std140. The three
// renderers fill it the same way; only the matrices are each one's own.
struct LiquidSurfaceBlock
{
    float invViewProj[16];
    float viewProj[16];
    float boxMin[4];
    std::int32_t grid[4];
    float color[4];
    float shade[4];
    float camera[4];
    float sunDir[4];
    float sunColor[4];
    float sky[4];
    float shadowMap[kLiquidShadowMaps][16];
    float shadowTile[kLiquidShadowMaps][4];
    float shadowInfo[4];
    float fog[kFogBlockVectors][4];
    float lampPos[kLiquidLamps][4];
    float lampColor[kLiquidLamps][4];
    float lampDir[kLiquidLamps][4];
    float lampCone[kLiquidLamps][4];
};
static_assert(
    sizeof(LiquidSurfaceBlock) == 272 + kLiquidShadowMaps * 80 + kFogBlockVectors * 16 + kLiquidLamps * 64,
    "liquid_surface.glsl's block");

// The sun's three shadow maps for a liquid surface: where a renderer keeps their matrices
// (three mat4, one after the other) and their tiles (three vec4). Null matrices: the sun
// has none, and the surface is lit as if nothing stood in the way.
struct LiquidSunShadow
{
    const float* matrices = nullptr;
    const float* tiles = nullptr;
    float phase = 0.f;
    // The light the maps are of: its place among the lights given to fillLiquidSurfaceBlock.
    int light = -1;
    // Every map of the frame's atlas, for the point and spot lights of a liquid that takes
    // them one by one: the matrices one after the other and as many tiles, a light's at its
    // slot * 6 + face, and the slot of each light given to fillLiquidSurfaceBlock (-1: it
    // has none). Null: those lights cast no shadow on the liquid.
    const float* allMatrices = nullptr;
    const float* allTiles = nullptr;
    const int* slots = nullptr;
    int slotCount = 0;
};

// The styles that draw in flat tones: the liquid is then two tones and a hard highlight,
// and what is behind it does not bend.
inline bool liquidSurfaceFlat(VisualStyleId style)
{
    return style != VisualStyleId::Default && style != VisualStyleId::Disney;
}

inline LiquidSurfaceBlock fillLiquidSurfaceBlock(
    const LiquidSurfaceDraw& draw,
    const Matrix4& invViewProj,
    const Matrix4& viewProj,
    const vector3& camera,
    const LightData* lights,
    int lightCount,
    const vector3& ambient,
    VisualStyleId style,
    const FogBlock& fog,
    const LiquidSunShadow& shadow = LiquidSunShadow{})
{
    LiquidSurfaceBlock block{};
    std::memcpy(block.invViewProj, invViewProj.m, sizeof(block.invViewProj));
    std::memcpy(block.viewProj, viewProj.m, sizeof(block.viewProj));
    block.boxMin[0] = draw.boxMin[0];
    block.boxMin[1] = draw.boxMin[1];
    block.boxMin[2] = draw.boxMin[2];
    block.boxMin[3] = draw.cell;
    block.grid[0] = draw.grid[0];
    block.grid[1] = draw.grid[1];
    block.grid[2] = draw.grid[2];
    block.grid[3] = draw.kind;
    block.color[0] = draw.color[0];
    block.color[1] = draw.color[1];
    block.color[2] = draw.color[2];
    block.color[3] = draw.opacity;
    block.shade[0] = draw.kind == 1 ? draw.waveReach : draw.restDensity;
    block.shade[1] = draw.surfaceLevel;
    block.shade[2] = liquidSurfaceFlat(style) ? 1.f : 0.f;
    block.shade[3] = draw.refraction;
    block.camera[0] = camera.x;
    block.camera[1] = camera.y;
    block.camera[2] = camera.z;
    block.camera[3] = draw.solid ? 1.f : 0.f;
    // The sun: the directional light the shadow maps are of, so that what lights the liquid
    // is what shades it; with no maps, the first directional light that is not the sky's
    // occluder, as for the fog.
    const bool mapped = shadow.matrices && shadow.tiles && lights && shadow.light >= 0 && shadow.light < lightCount &&
                        lights[shadow.light].type == LightType::Directional;
    int sun = mapped ? shadow.light : -1;
    for (int i = 0; sun < 0 && lights && i < lightCount; ++i)
    {
        if (lights[i].type == LightType::Directional && !lights[i].skyOccluder)
        {
            sun = i;
        }
    }
    block.sunDir[1] = 1.f;
    if (sun >= 0)
    {
        const LightData& light = lights[sun];
        const vector3 toSun = (light.direction * -1.f).normalized();
        block.sunDir[0] = toSun.x;
        block.sunDir[1] = toSun.y;
        block.sunDir[2] = toSun.z;
        block.sunDir[3] = 1.f;
        block.sunColor[0] = light.color.x * light.intensity;
        block.sunColor[1] = light.color.y * light.intensity;
        block.sunColor[2] = light.color.z * light.intensity;
        if (mapped)
        {
            std::memcpy(block.shadowMap, shadow.matrices, sizeof(float) * 16 * 3);
            std::memcpy(block.shadowTile, shadow.tiles, sizeof(float) * 4 * 3);
            block.shadowInfo[0] = 1.f;
            block.shadowInfo[1] = shadow.phase;
            block.shadowInfo[2] = light.shadowStrength < 0.f ? 0.f : (light.shadowStrength > 1.f ? 1.f : light.shadowStrength);
        }
    }
    block.sunColor[3] = draw.reflection < 0.f ? 0.f : (draw.reflection > 1.f ? 1.f : draw.reflection);
    block.sky[0] = ambient.x;
    block.sky[1] = ambient.y;
    block.sky[2] = ambient.z;
    block.sky[3] = draw.waveRefraction ? 1.f : 0.f;
    if (draw.localLights)
    {
        // The lights that are not the sun, one by one: the first that reach the liquid's box,
        // which are the nearest to the camera, each with what the shader needs to light a
        // place as a surface there is lit, and its shadow maps while there is room for them.
        const bool field = draw.kind == 1;
        const vector3 low{draw.boxMin[0], field ? draw.boxMin[1] - draw.waveReach : draw.boxMin[1], draw.boxMin[2]};
        const vector3 high{
            draw.boxMin[0] + static_cast<float>(draw.grid[0]) * draw.cell,
            field ? draw.boxMin[1] + draw.waveReach : draw.boxMin[1] + static_cast<float>(draw.grid[1]) * draw.cell,
            draw.boxMin[2] + static_cast<float>(draw.grid[2]) * draw.cell};
        constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
        int lamps = 0;
        int maps = 0;
        for (int i = 0; lights && i < lightCount && lamps < kLiquidLamps; ++i)
        {
            const LightData& light = lights[i];
            if (light.type == LightType::Directional || light.skyOccluder || !(light.range > 0.f) || !(light.intensity > 0.f))
            {
                continue;
            }
            const auto held = [](float value, float least, float most) { return value < least ? least : (value > most ? most : value); };
            const vector3 nearest{
                held(light.position.x, low.x, high.x), held(light.position.y, low.y, high.y), held(light.position.z, low.z, high.z)};
            if ((light.position - nearest).length() >= light.range)
            {
                continue;
            }
            const bool spot = light.type == LightType::Spot;
            block.lampPos[lamps][0] = light.position.x;
            block.lampPos[lamps][1] = light.position.y;
            block.lampPos[lamps][2] = light.position.z;
            block.lampPos[lamps][3] = light.range;
            block.lampColor[lamps][0] = light.color.x * light.intensity;
            block.lampColor[lamps][1] = light.color.y * light.intensity;
            block.lampColor[lamps][2] = light.color.z * light.intensity;
            block.lampColor[lamps][3] = spot ? 2.f : 0.f;
            block.lampDir[lamps][0] = light.direction.x;
            block.lampDir[lamps][1] = light.direction.y;
            block.lampDir[lamps][2] = light.direction.z;
            block.lampCone[lamps][0] = std::cos(light.innerConeDegrees * kDegToRad);
            block.lampCone[lamps][1] = std::cos(light.outerConeDegrees * kDegToRad);
            block.lampCone[lamps][2] = -1.f;
            const int slot = shadow.slots && i < shadow.slotCount ? shadow.slots[i] : -1;
            const int needed = spot ? 1 : 6;
            const float strength = held(light.shadowStrength, 0.f, 1.f);
            if (light.castShadows && strength > 0.f && slot >= 0 && shadow.allMatrices && shadow.allTiles &&
                maps + needed <= kLiquidLampMaps)
            {
                std::memcpy(block.shadowMap[3 + maps], shadow.allMatrices + slot * 6 * 16, sizeof(float) * 16 * needed);
                std::memcpy(block.shadowTile[3 + maps], shadow.allTiles + slot * 6 * 4, sizeof(float) * 4 * needed);
                block.lampDir[lamps][3] = strength;
                block.lampCone[lamps][2] = static_cast<float>(3 + maps);
                // 0 a hard shadow, 1 to 3 a soft one at the light's quality.
                block.lampCone[lamps][3] =
                    light.shadowType == ShadowType::Soft ? 1.f + static_cast<float>(static_cast<int>(light.shadowQuality)) : 0.f;
                block.shadowInfo[1] = shadow.phase;
                maps += needed;
            }
            ++lamps;
        }
        block.shadowInfo[3] = static_cast<float>(lamps);
        std::memcpy(block.fog, fog.v, sizeof(block.fog));
        return block;
    }
    // The lights that are not the sun (a torch, a lamp) light the liquid too, taken at the
    // middle of its box: all of them together as light from all round, and, where there is
    // no sun, the strongest of them as the one whose side the liquid shows lit.
    const vector3 middle{
        draw.boxMin[0] + static_cast<float>(draw.grid[0]) * draw.cell * 0.5f,
        draw.boxMin[1] + static_cast<float>(draw.grid[1]) * draw.cell * 0.25f,
        draw.boxMin[2] + static_cast<float>(draw.grid[2]) * draw.cell * 0.5f};
    float strongest = 0.f;
    for (int i = 0; lights && i < lightCount; ++i)
    {
        const LightData& light = lights[i];
        if (light.type == LightType::Directional || light.range <= 0.f)
        {
            continue;
        }
        const vector3 toLight = light.position - middle;
        const float away = toLight.length();
        const float inside = 1.f - (away / light.range) * (away / light.range);
        if (inside <= 0.f)
        {
            continue;
        }
        const float reach = inside * inside * light.intensity;
        block.sky[0] += light.color.x * reach * 0.35f;
        block.sky[1] += light.color.y * reach * 0.35f;
        block.sky[2] += light.color.z * reach * 0.35f;
        if (block.sunDir[3] < 0.5f && reach > strongest && away > 1.0e-3f)
        {
            strongest = reach;
            block.sunDir[0] = toLight.x / away;
            block.sunDir[1] = toLight.y / away;
            block.sunDir[2] = toLight.z / away;
            block.sunColor[0] = light.color.x * reach;
            block.sunColor[1] = light.color.y * reach;
            block.sunColor[2] = light.color.z * reach;
        }
    }
    if (strongest > 0.f)
    {
        block.sunDir[3] = 1.f;
    }
    std::memcpy(block.fog, fog.v, sizeof(block.fog));
    return block;
}

// The uniform block of liquid_shadow.glsl (LIQUID_SHADOW_FIELDS), std140: a granular
// liquid cast into one map of the shadow atlas.
struct LiquidShadowBlock
{
    float toWorld[16];
    float toDepth[16];
    float boxMin[4];
    std::int32_t grid[4];
    float shade[4];
    float tile[4];
};
static_assert(sizeof(LiquidShadowBlock) == 192, "liquid_shadow.glsl's block");

// The pixels of the atlas a liquid's box covers in a map: what its shadow is drawn through.
struct LiquidShadowRect
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// Whether this liquid casts into the maps of the frame at all.
inline bool liquidCastsShadow(const LiquidSurfaceDraw& draw)
{
    return draw.castShadows && draw.kind == 0 && draw.solid;
}

// The block of one liquid for one map, and the pixels of the map's tile its box covers.
// False where the box is outside the map: then nothing is drawn.
// glViewProj is the map's matrix as shadowViewProjection gives it; tileX, tileY and
// tileSize are the map's tile in pixels of the atlas; pictureUp is 1 where a pixel's y
// grows as the clip's does (OpenGL; Vulkan with its clip's y down; WebGPU, whose casters
// are compiled with their clip's y turned over) and -1 where they go opposite ways.
inline bool fillLiquidShadowBlock(
    const LiquidSurfaceDraw& draw,
    const Matrix4& glViewProj,
    bool directional,
    int tileX,
    int tileY,
    int tileSize,
    float pictureUp,
    LiquidShadowBlock& block,
    LiquidShadowRect& rect)
{
    if (tileSize <= 0 || draw.cell <= 0.f)
    {
        return false;
    }
    // Depth 0 to 1, as every renderer's maps store it.
    Matrix4 zeroToOne = Matrix4::identity();
    zeroToOne.m[10] = 0.5f;
    zeroToOne.m[14] = 0.5f;
    const Matrix4 toDepth = zeroToOne * glViewProj;
    const Matrix4 toWorld = toDepth.inverse();

    // The box in the tile.
    const float size = static_cast<float>(tileSize);
    float lowX = size;
    float lowY = size;
    float highX = 0.f;
    float highY = 0.f;
    bool behind = false;
    bool ahead = false;
    for (int corner = 0; corner < 8; ++corner)
    {
        const float x = draw.boxMin[0] + ((corner & 1) ? static_cast<float>(draw.grid[0]) * draw.cell : 0.f);
        const float y = draw.boxMin[1] + ((corner & 2) ? static_cast<float>(draw.grid[1]) * draw.cell : 0.f);
        const float z = draw.boxMin[2] + ((corner & 4) ? static_cast<float>(draw.grid[2]) * draw.cell : 0.f);
        const float* m = toDepth.m;
        const float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
        const float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
        const float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
        if (cw <= 1.0e-4f)
        {
            behind = true;
            continue;
        }
        ahead = true;
        const float px = (cx / cw * 0.5f + 0.5f) * size;
        const float py = (cy / cw * pictureUp * 0.5f + 0.5f) * size;
        lowX = px < lowX ? px : lowX;
        lowY = py < lowY ? py : lowY;
        highX = px > highX ? px : highX;
        highY = py > highY ? py : highY;
    }
    if (!ahead)
    {
        return false;
    }
    if (behind)
    {
        // Part of the box is behind a light that has a place: the whole tile.
        lowX = 0.f;
        lowY = 0.f;
        highX = size;
        highY = size;
    }
    const int x0 = static_cast<int>(lowX < 0.f ? 0.f : lowX);
    const int y0 = static_cast<int>(lowY < 0.f ? 0.f : lowY);
    const int x1 = static_cast<int>(highX > size ? size : highX + 1.f);
    const int y1 = static_cast<int>(highY > size ? size : highY + 1.f);
    if (x1 <= x0 || y1 <= y0)
    {
        return false;
    }
    rect.x = tileX + x0;
    rect.y = tileY + y0;
    rect.width = (x1 < tileSize ? x1 : tileSize) - x0;
    rect.height = (y1 < tileSize ? y1 : tileSize) - y0;

    block = LiquidShadowBlock{};
    std::memcpy(block.toWorld, toWorld.m, sizeof(block.toWorld));
    std::memcpy(block.toDepth, toDepth.m, sizeof(block.toDepth));
    block.boxMin[0] = draw.boxMin[0];
    block.boxMin[1] = draw.boxMin[1];
    block.boxMin[2] = draw.boxMin[2];
    block.boxMin[3] = draw.cell;
    block.grid[0] = draw.grid[0];
    block.grid[1] = draw.grid[1];
    block.grid[2] = draw.grid[2];
    block.shade[0] = draw.restDensity * draw.surfaceLevel;
    // Behind the surface by a cell, and by what a pixel of the map is across where the map
    // is coarse (the sun's far ones): the lit side of the heap then reads itself as lit.
    float push = 1.f;
    if (directional)
    {
        const float* m = toWorld.m;
        const float across = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) * 2.f / size;
        push += 1.5f * across / draw.cell;
    }
    block.shade[1] = push;
    block.shade[2] = pictureUp;
    block.shade[3] = directional ? 1.f : 0.f;
    block.tile[0] = static_cast<float>(tileX);
    block.tile[1] = static_cast<float>(tileY);
    block.tile[2] = 1.f / size;
    block.tile[3] = 1.f / size;
    return true;
}

} // namespace mh
