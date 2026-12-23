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
    float sunShadow[3][16];
    float sunTile[3][4];
    float shadowInfo[4];
    float fog[kFogBlockVectors][4];
};
static_assert(sizeof(LiquidSurfaceBlock) == 512 + kFogBlockVectors * 16, "liquid_surface.glsl's block");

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
            std::memcpy(block.sunShadow, shadow.matrices, sizeof(block.sunShadow));
            std::memcpy(block.sunTile, shadow.tiles, sizeof(block.sunTile));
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
