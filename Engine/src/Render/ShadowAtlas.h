#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Mesh.h"
#include "Render/ShadowMaps.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mh
{

// The shadow atlas. Every shadow map of a frame is a square tile of one depth image:
// a cascade of a directional light, the one map of a spot, each of the six faces of a
// point light. OpenGL, Vulkan and WebGPU use it.
//
// A light takes the tiles it draws, at a size that fits what it is, out of one image of
// 128 MB.
//
// A tile keeps its place while its light keeps casting at the same size, so a map that
// has not changed can stay as it is from one frame to the next (ShadowAtlas::drawn).
constexpr int kShadowAtlasWidth = 8192;
constexpr int kShadowAtlasHeight = 4096;
// The atlas is a grid of cells this wide. A tile is a square of 1, 2, 4 or 8 cells, at a
// corner that is a multiple of its own size, so tiles of one size never straddle.
constexpr int kShadowAtlasCell = 256;
constexpr int kShadowAtlasColumns = kShadowAtlasWidth / kShadowAtlasCell;
constexpr int kShadowAtlasRows = kShadowAtlasHeight / kShadowAtlasCell;
constexpr int kShadowTileMin = kShadowAtlasCell;
constexpr int kShadowTileMax = kShadowMapSize;
// The smallest tile a cascade of a directional light is ever given. Under it the 64 m
// cascade has a texel wider than its own soft edge.
constexpr int kShadowCascadeTileMin = 512;
static_assert(kShadowTileMax % kShadowAtlasCell == 0, "a cascade tile is a whole number of cells");
static_assert(kShadowAtlasWidth % kShadowTileMax == 0 && kShadowAtlasHeight % kShadowTileMax == 0,
              "the largest tile divides the atlas, so a repack from scratch never fragments");

// The global shadow quality (graphics.shadowQuality, RenderSystem::setShadowQuality). High
// is the atlas above. Medium halves the atlas on each side and every tile in it with it: a
// quarter of the memory (32 MB) and of the texels drawn, and the tiles pack as at High.
// Low is Medium with two cascades: a directional light draws its 16 m and 64 m maps, and
// its shadow fades out over the 64 m one's outer ring (directional_cascade.glsl). A
// light's own quality picks its tile inside that (shadowTileSize).
struct ShadowAtlasLayout
{
    int width = kShadowAtlasWidth;
    int height = kShadowAtlasHeight;
    // The edge of a cell of the grid, which is also the smallest tile.
    int cell = kShadowAtlasCell;
    // The cascades a directional light draws. The sky occluder draws its 256 m one alone
    // at any quality.
    int cascades = kDirectionalCascades;
};
MH_API ShadowAtlasLayout shadowAtlasLayout(ShadowQuality quality);

// The six faces of a point light are drawn a little wider than a quarter turn. A filter
// tap near the edge of a face then reads texels that were drawn, not the next tile.
constexpr float kShadowAtlasCubeFovDegrees = 92.f;

// Tiles and matrices are indexed slot * kShadowFaces + face, the slot being the one
// assignShadowCubeSlots gave the light.
constexpr int kShadowAtlasMaps = kMaxShadowLights * kShadowFaces;

// What the shaders turn the shadow filter by, besides the pixel (shadowPixelTurn in
// directional_cascade.glsl). 0 while no pass averages frames: the grain of the filter
// then stays put. Under TAA the number of the frame, in a cycle of 64: every frame
// draws another grain and the resolve averages them.
constexpr unsigned kShadowFilterPhases = 64;
inline float shadowFilterPhase(bool temporal, unsigned frame)
{
    return temporal ? static_cast<float>(frame % kShadowFilterPhases) : 0.f;
}

struct ShadowTile
{
    // Corner and edge, in texels of the atlas. An edge of 0 is no tile.
    int x = 0;
    int y = 0;
    int size = 0;
    bool valid() const { return size > 0; }
};

// The edge of the tile each map of this light asks for at the global quality High. A
// cascade asks for 2048 whatever the light's quality. A spot is 2048, 1024 or 512 for
// High, Medium and Low, and a face of a point light 1024, 512 or 256: six of them cover
// what one spot map does, and a quarter turn at 1024 is already finer than the filter.
// Under a lower global quality every size is scaled as the atlas is (ShadowAtlasLayout).
MH_API int shadowTileSize(const LightData& light);
MH_API int shadowTileSize(const LightData& light, const ShadowAtlasLayout& layout);

// A tile as the shaders take it: xy its corner and zw its size, in uv of an atlas laid
// out as layout says. All zero for no tile.
MH_API void shadowTileRect(const ShadowTile& tile, const ShadowAtlasLayout& layout, float rect[4]);

// A hash of these bytes, continued from seed, eight bytes a step. For the content key of
// a tile: it only has to tell two frames apart, and it is the same on every run.
MH_API std::uint64_t shadowHash(std::uint64_t seed, const void* data, std::size_t size);
constexpr std::uint64_t kShadowHashSeed = 1469598103934665603ull;

// The pose of a skinned draw, for its content key: a hash of the palette it is drawn with
// (one matrix a bone). The same palette gives the same key, so a character that stands
// still, or an animation held on a frame, leaves the tiles it is in as they are. 0 for no
// palette.
inline std::uint64_t shadowPoseKey(const Matrix4* palette, std::uint32_t count)
{
    if (!palette || count == 0)
    {
        return 0;
    }
    const std::uint64_t key = shadowHash(kShadowHashSeed, palette, sizeof(Matrix4) * count);
    return shadowHash(key, &count, sizeof(count));
}

// What one caster adds to the content key of a tile it is drawn into. Draw is a
// renderer's shadow draw: the mesh, by its id and the version of its vertices, where it
// stands, and everything else its shadow depends on. A skinned draw (skinOffset not 0)
// also takes its pose (poseKey, shadowPoseKey).
template <typename Draw>
std::uint64_t shadowHashCaster(std::uint64_t seed, const Draw& draw)
{
    std::uint64_t key = seed;
    const std::uint64_t mesh = draw.mesh ? draw.mesh->gpuId() : 0u;
    const std::uint32_t version = draw.mesh ? draw.mesh->contentVersion() : 0u;
    key = shadowHash(key, &mesh, sizeof(mesh));
    key = shadowHash(key, &version, sizeof(version));
    key = shadowHash(key, draw.world.m, sizeof(draw.world.m));
    key = shadowHash(key, &draw.indexOffset, sizeof(draw.indexOffset));
    key = shadowHash(key, &draw.indexCount, sizeof(draw.indexCount));
    key = shadowHash(key, &draw.lodFade, sizeof(draw.lodFade));
    key = shadowHash(key, &draw.lodInvert, sizeof(draw.lodInvert));
    key = shadowHash(key, &draw.dissolve, sizeof(draw.dissolve));
    key = shadowHash(key, &draw.dissolveStyle, sizeof(draw.dissolveStyle));
    const unsigned char cutout = draw.cutout ? 1 : 0;
    key = shadowHash(key, &cutout, sizeof(cutout));
    if (draw.cutout)
    {
        key = shadowHash(key, &draw.alphaCutoff, sizeof(draw.alphaCutoff));
        key = shadowHash(key, &draw.albedo, sizeof(draw.albedo));
    }
    // A masked face clips its shadow by the mask, one draw each way (FaceShade.h).
    if (draw.faceShade != 0.f)
    {
        key = shadowHash(key, &draw.faceShade, sizeof(draw.faceShade));
        key = shadowHash(key, &draw.faceMask, sizeof(draw.faceMask));
    }
    // And a face casts pushed back along the light: the same light gives the same push.
    const unsigned char pushed = draw.facePush ? 1 : 0;
    key = shadowHash(key, &pushed, sizeof(pushed));
    // Or by a distance of its own (RenderSystem::drawShadowCaster).
    if (draw.push != 0.f)
    {
        key = shadowHash(key, &draw.push, sizeof(draw.push));
    }
    if (draw.skinOffset != 0)
    {
        key = shadowHash(key, &draw.poseKey, sizeof(draw.poseKey));
    }
    return key;
}

// The key of every caster of the frame, in the order of draws. Once a frame: a caster's
// key is the same in every map it is drawn into.
template <typename Draw>
void shadowCasterKeys(const std::vector<Draw>& draws, std::vector<std::uint64_t>& keys)
{
    keys.resize(draws.size());
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        keys[i] = shadowHashCaster(kShadowHashSeed, draws[i]);
    }
}

// The content key of a map: view, the key of its matrix, and the casters its frustum
// holds. The keys are summed, so the order the casters come in does not matter, and a
// caster that enters or leaves the frustum changes the key.
template <typename Draw>
std::uint64_t shadowContentKey(
    std::uint64_t view, const Frustum& frustum, const std::vector<Draw>& draws, const std::vector<std::uint64_t>& keys)
{
    std::uint64_t sum = 0;
    std::uint64_t count = 0;
    for (std::size_t i = 0; i < draws.size() && i < keys.size(); ++i)
    {
        if (draws[i].mesh && frustumContains(frustum, draws[i].bounds))
        {
            sum += keys[i];
            ++count;
        }
    }
    std::uint64_t key = shadowHash(view, &sum, sizeof(sum));
    return shadowHash(key, &count, sizeof(count));
}

// Places the maps of a frame in the atlas and remembers what each tile last held.
class MH_API ShadowAtlas
{
public:
    // lights and slots are the frame's lights and the slot of each (-1: does not cast),
    // nearest first, as assignShadowCubeSlots left them. Earlier lights are kept at
    // their size when the atlas is full: the tiles of the later ones are halved, the
    // largest first. The cascades of a directional light keep their full size (2048 at
    // the global quality High) while a spot or a point light can still give way, and are
    // halved after that, down to kShadowCascadeTileMin scaled as the layout is. Only
    // when every tile is at its smallest does a light lose its shadow, the last first.
    // The renderer draws each map through the matrix of a
    // map the size of its tile (shadowViewProjection), so a smaller cascade snaps to
    // its own texel.
    void assign(const LightData* lights, const int* slots, int lightCount);

    // The global quality. Another one forgets every tile and what it held: the renderer
    // makes its image again at layout().width by layout().height before it draws into it.
    // High until set.
    void setQuality(ShadowQuality quality);
    ShadowQuality quality() const { return m_quality; }
    const ShadowAtlasLayout& layout() const { return m_layout; }

    // The tile of a map, or one of size 0.
    const ShadowTile& tile(int slot, int face) const;

    // True when the tile already holds this content: the caller can leave it as it is.
    // key is a hash of everything the map is drawn from (shadowHash): its matrix and
    // what casts into it. False always for a tile that moved, changed size, or was never
    // drawn.
    bool holds(int slot, int face, std::uint64_t key) const;
    // True when the tile was last drawn through this matrix, whatever it held. view is
    // a hash of the matrix alone. The far cascade uses it to let casters that moved
    // wait a few frames (redrawFarCascade).
    bool holdsView(int slot, int face, std::uint64_t view) const;
    // Call after drawing a tile.
    void drawn(int slot, int face, std::uint64_t key, std::uint64_t view);
    // The image was lost or made again: nothing is held.
    void invalidate();

private:
    struct Entry
    {
        std::uint64_t light = 0;
        int face = 0;
        ShadowTile tile;
        std::uint64_t key = 0;
        std::uint64_t view = 0;
        bool held = false;
        bool used = false;
    };

    bool place(int cells, ShadowTile& out);
    void mark(const ShadowTile& tile, bool taken);

    ShadowQuality m_quality = ShadowQuality::High;
    ShadowAtlasLayout m_layout;

    Entry m_entries[kShadowAtlasMaps]{};
    // Entry index per slot * kShadowFaces + face of this frame, or -1.
    int m_map[kShadowAtlasMaps]{};
    bool m_taken[kShadowAtlasRows][kShadowAtlasColumns]{};
    bool m_mapped = false;
};

} // namespace mh
