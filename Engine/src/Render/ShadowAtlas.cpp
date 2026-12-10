#include "Render/ShadowAtlas.h"

#include <algorithm>
#include <cstring>

namespace mh
{

namespace
{

constexpr int kAtlasCells = kShadowAtlasColumns * kShadowAtlasRows;

struct Request
{
    std::uint64_t light = 0;
    int slot = -1;
    // Bit per face this light draws.
    unsigned faces = 0;
    int size = 0;
    // The smallest tile this light is given while another light can still shrink.
    int floor = 0;
    // The smallest it is given at all, before it loses its shadow.
    int last = 0;
};

int faceCount(unsigned faces)
{
    int count = 0;
    for (int face = 0; face < kShadowFaces; ++face)
    {
        count += (faces >> face) & 1u;
    }
    return count;
}

int cellsOf(const Request& request, int cell)
{
    const int edge = request.size / cell;
    return faceCount(request.faces) * edge * edge;
}

// A light the scene gave no id is told apart by what it is and where it stands. It keeps
// its tiles while it does not move.
std::uint64_t lightKey(const LightData& light)
{
    if (light.id != 0)
    {
        return light.id;
    }
    std::uint64_t key = kShadowHashSeed;
    const int type = static_cast<int>(light.type);
    key = shadowHash(key, &type, sizeof(type));
    key = shadowHash(key, &light.position, sizeof(light.position));
    key = shadowHash(key, &light.direction, sizeof(light.direction));
    key = shadowHash(key, &light.range, sizeof(light.range));
    const unsigned char occluder = light.skyOccluder ? 1 : 0;
    key = shadowHash(key, &occluder, sizeof(occluder));
    return key != 0 ? key : 1;
}

} // namespace

ShadowAtlasLayout shadowAtlasLayout(ShadowQuality quality)
{
    ShadowAtlasLayout layout;
    if (quality == ShadowQuality::High)
    {
        return layout;
    }
    layout.width = kShadowAtlasWidth / 2;
    layout.height = kShadowAtlasHeight / 2;
    layout.cell = kShadowAtlasCell / 2;
    layout.cascades = quality == ShadowQuality::Low ? 2 : kDirectionalCascades;
    return layout;
}

int shadowTileSize(const LightData& light, const ShadowAtlasLayout& layout)
{
    return shadowTileSize(light) * layout.cell / kShadowAtlasCell;
}

int shadowTileSize(const LightData& light)
{
    if (light.type == LightType::Directional)
    {
        return kShadowTileMax;
    }
    const int quality = static_cast<int>(light.shadowQuality);
    if (light.type == LightType::Spot)
    {
        return quality >= 2 ? 2048 : (quality == 1 ? 1024 : 512);
    }
    return quality >= 2 ? 1024 : (quality == 1 ? 512 : 256);
}

void shadowTileRect(const ShadowTile& tile, const ShadowAtlasLayout& layout, float rect[4])
{
    if (!tile.valid() || layout.width <= 0 || layout.height <= 0)
    {
        rect[0] = rect[1] = rect[2] = rect[3] = 0.f;
        return;
    }
    rect[0] = static_cast<float>(tile.x) / static_cast<float>(layout.width);
    rect[1] = static_cast<float>(tile.y) / static_cast<float>(layout.height);
    rect[2] = static_cast<float>(tile.size) / static_cast<float>(layout.width);
    rect[3] = static_cast<float>(tile.size) / static_cast<float>(layout.height);
}

std::uint64_t shadowHash(std::uint64_t seed, const void* data, std::size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    std::uint64_t hash = seed;
    while (size > 0)
    {
        // The last step may be short: the missing bytes are zero, and the length goes in
        // with it, so one zero byte and two zero bytes differ.
        const std::size_t step = size < sizeof(std::uint64_t) ? size : sizeof(std::uint64_t);
        std::uint64_t word = 0;
        std::memcpy(&word, bytes, step);
        hash = (hash ^ word ^ (static_cast<std::uint64_t>(step) << 56)) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 29;
        bytes += step;
        size -= step;
    }
    return hash;
}

void ShadowAtlas::setQuality(ShadowQuality quality)
{
    if (quality == m_quality)
    {
        return;
    }
    m_quality = quality;
    m_layout = shadowAtlasLayout(quality);
    // Every tile size changed, and the renderer makes the image again: nothing stays.
    for (Entry& entry : m_entries)
    {
        entry = Entry{};
    }
    for (int& index : m_map)
    {
        index = -1;
    }
    std::memset(m_taken, 0, sizeof(m_taken));
    m_mapped = false;
}

void ShadowAtlas::mark(const ShadowTile& tile, bool taken)
{
    const int cell = m_layout.cell;
    const int x0 = tile.x / cell;
    const int y0 = tile.y / cell;
    const int edge = tile.size / cell;
    for (int y = y0; y < y0 + edge && y < kShadowAtlasRows; ++y)
    {
        for (int x = x0; x < x0 + edge && x < kShadowAtlasColumns; ++x)
        {
            m_taken[y][x] = taken;
        }
    }
}

bool ShadowAtlas::place(int cells, ShadowTile& out)
{
    for (int y = 0; y + cells <= kShadowAtlasRows; y += cells)
    {
        for (int x = 0; x + cells <= kShadowAtlasColumns; x += cells)
        {
            bool free = true;
            for (int cy = y; cy < y + cells && free; ++cy)
            {
                for (int cx = x; cx < x + cells; ++cx)
                {
                    if (m_taken[cy][cx])
                    {
                        free = false;
                        break;
                    }
                }
            }
            if (free)
            {
                out.x = x * m_layout.cell;
                out.y = y * m_layout.cell;
                out.size = cells * m_layout.cell;
                mark(out, true);
                return true;
            }
        }
    }
    return false;
}

void ShadowAtlas::assign(const LightData* lights, const int* slots, int lightCount)
{
    Request requests[kMaxShadowLights];
    int requestCount = 0;
    for (int i = 0; lights && slots && i < lightCount && i < kMaxShadowLights; ++i)
    {
        const int slot = slots[i];
        if (slot < 0 || slot >= kMaxShadowLights || requestCount >= kMaxShadowLights)
        {
            continue;
        }
        const LightData& light = lights[i];
        Request& request = requests[requestCount++];
        request.light = lightKey(light);
        request.slot = slot;
        request.size = shadowTileSize(light, m_layout);
        request.floor = m_layout.cell;
        request.last = m_layout.cell;
        if (light.type == LightType::Directional)
        {
            // The sky occluder is read through its 256 m cascade only, at any quality.
            request.faces = light.skyOccluder ? (1u << (kDirectionalCascades - 1)) : ((1u << m_layout.cascades) - 1u);
            // The sun is the shadow a scene is read by: its cascades keep their size
            // until nothing else can give way.
            request.floor = request.size;
            request.last = kShadowCascadeTileMin * m_layout.cell / kShadowAtlasCell;
        }
        else if (light.type == LightType::Spot)
        {
            request.faces = 1u;
        }
        else
        {
            request.faces = (1u << kShadowFaces) - 1u;
        }
    }

    // Sizes first. Squares whose edges are powers of two, placed largest first at corners
    // that are multiples of their edge, fill the grid with no gap, so what fits by area
    // fits. While it does not, the largest tile that can still shrink is halved, the
    // later light first among equals: first down to the size each light holds on to,
    // then down to the smallest it takes. When nothing can shrink, the last light goes.
    for (;;)
    {
        int total = 0;
        for (int i = 0; i < requestCount; ++i)
        {
            total += cellsOf(requests[i], m_layout.cell);
        }
        if (total <= kAtlasCells)
        {
            break;
        }
        int shrink = -1;
        for (int pass = 0; pass < 2 && shrink < 0; ++pass)
        {
            for (int i = 0; i < requestCount; ++i)
            {
                const int least = pass == 0 ? requests[i].floor : requests[i].last;
                if (requests[i].size > least && requests[i].size > m_layout.cell &&
                    (shrink < 0 || requests[i].size >= requests[shrink].size))
                {
                    shrink = i;
                }
            }
        }
        if (shrink >= 0)
        {
            requests[shrink].size /= 2;
            continue;
        }
        int last = -1;
        for (int i = 0; i < requestCount; ++i)
        {
            if (requests[i].size > 0)
            {
                last = i;
            }
        }
        if (last < 0)
        {
            break;
        }
        requests[last].size = 0;
    }

    // Then places. A map that had a tile of this size keeps it, with what it holds.
    Entry next[kShadowAtlasMaps]{};
    int nextCount = 0;
    int pending[kShadowAtlasMaps];
    int pendingCount = 0;
    std::memset(m_taken, 0, sizeof(m_taken));
    for (Entry& entry : m_entries)
    {
        entry.used = false;
    }
    for (int i = 0; i < kShadowAtlasMaps; ++i)
    {
        m_map[i] = -1;
    }
    for (int i = 0; i < requestCount; ++i)
    {
        const Request& request = requests[i];
        if (request.size <= 0)
        {
            continue;
        }
        for (int face = 0; face < kShadowFaces; ++face)
        {
            if (((request.faces >> face) & 1u) == 0u || nextCount >= kShadowAtlasMaps)
            {
                continue;
            }
            Entry& entry = next[nextCount];
            entry.light = request.light;
            entry.face = face;
            entry.tile = ShadowTile{0, 0, request.size};
            entry.used = false;
            for (Entry& old : m_entries)
            {
                if (m_mapped && !old.used && old.tile.valid() && old.light == request.light && old.face == face &&
                    old.tile.size == request.size)
                {
                    old.used = true;
                    entry.tile = old.tile;
                    entry.key = old.key;
                    entry.view = old.view;
                    entry.held = old.held;
                    entry.used = true;
                    mark(entry.tile, true);
                    break;
                }
            }
            if (!entry.used)
            {
                pending[pendingCount++] = nextCount;
            }
            m_map[request.slot * kShadowFaces + face] = nextCount;
            ++nextCount;
        }
    }

    std::stable_sort(pending, pending + pendingCount, [&](int a, int b) {
        return next[a].tile.size > next[b].tile.size;
    });
    bool placed = true;
    for (int i = 0; i < pendingCount && placed; ++i)
    {
        Entry& entry = next[pending[i]];
        placed = place(entry.tile.size / m_layout.cell, entry.tile);
    }
    if (!placed)
    {
        // The tiles that stayed left gaps of the wrong shape. Everything is placed again
        // from an empty atlas, which always fits, and nothing is held any more.
        int order[kShadowAtlasMaps];
        for (int i = 0; i < nextCount; ++i)
        {
            order[i] = i;
        }
        std::stable_sort(order, order + nextCount, [&](int a, int b) {
            return next[a].tile.size > next[b].tile.size;
        });
        std::memset(m_taken, 0, sizeof(m_taken));
        for (int i = 0; i < nextCount; ++i)
        {
            Entry& entry = next[order[i]];
            const int cells = entry.tile.size / m_layout.cell;
            if (!place(cells, entry.tile))
            {
                entry.tile = ShadowTile{};
            }
            entry.held = false;
        }
    }

    for (int i = 0; i < kShadowAtlasMaps; ++i)
    {
        m_entries[i] = i < nextCount ? next[i] : Entry{};
        m_entries[i].used = false;
    }
    m_mapped = true;
}

const ShadowTile& ShadowAtlas::tile(int slot, int face) const
{
    static const ShadowTile none{};
    if (slot < 0 || slot >= kMaxShadowLights || face < 0 || face >= kShadowFaces)
    {
        return none;
    }
    const int index = m_map[slot * kShadowFaces + face];
    if (!m_mapped || index < 0 || index >= kShadowAtlasMaps)
    {
        return none;
    }
    return m_entries[index].tile;
}

bool ShadowAtlas::holds(int slot, int face, std::uint64_t key) const
{
    if (slot < 0 || slot >= kMaxShadowLights || face < 0 || face >= kShadowFaces || !m_mapped)
    {
        return false;
    }
    const int index = m_map[slot * kShadowFaces + face];
    if (index < 0 || index >= kShadowAtlasMaps)
    {
        return false;
    }
    const Entry& entry = m_entries[index];
    return entry.tile.valid() && entry.held && entry.key == key;
}

bool ShadowAtlas::holdsView(int slot, int face, std::uint64_t view) const
{
    if (slot < 0 || slot >= kMaxShadowLights || face < 0 || face >= kShadowFaces || !m_mapped)
    {
        return false;
    }
    const int index = m_map[slot * kShadowFaces + face];
    if (index < 0 || index >= kShadowAtlasMaps)
    {
        return false;
    }
    const Entry& entry = m_entries[index];
    return entry.tile.valid() && entry.held && entry.view == view;
}

void ShadowAtlas::drawn(int slot, int face, std::uint64_t key, std::uint64_t view)
{
    if (slot < 0 || slot >= kMaxShadowLights || face < 0 || face >= kShadowFaces || !m_mapped)
    {
        return;
    }
    const int index = m_map[slot * kShadowFaces + face];
    if (index < 0 || index >= kShadowAtlasMaps)
    {
        return;
    }
    m_entries[index].key = key;
    m_entries[index].view = view;
    m_entries[index].held = true;
}

void ShadowAtlas::invalidate()
{
    for (Entry& entry : m_entries)
    {
        entry.held = false;
    }
}

} // namespace mh
