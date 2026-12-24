#include "MostlyHarmless/Tilemap.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mh
{

namespace
{

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

// A list of tiles as it is kept: no tile twice, in order, so one is found by halves.
std::vector<int> tidyTiles(std::vector<int> tiles)
{
    tiles.erase(std::remove_if(tiles.begin(), tiles.end(), [](int tile) { return tile < 0; }), tiles.end());
    std::sort(tiles.begin(), tiles.end());
    tiles.erase(std::unique(tiles.begin(), tiles.end()), tiles.end());
    if (tiles.size() > static_cast<std::size_t>(Tilemap::kMaxListedTiles))
    {
        tiles.resize(static_cast<std::size_t>(Tilemap::kMaxListedTiles));
    }
    return tiles;
}

bool listed(const std::vector<int>& tiles, int tile)
{
    return std::binary_search(tiles.begin(), tiles.end(), tile);
}

// A neighbourhood with the corners that do not count taken out: a corner is seen only
// when the two cells beside it are of the set too.
int reducedBlobMask(int mask)
{
    mask &= 255;
    if ((mask & 1) == 0 || (mask & 4) == 0)
    {
        mask &= ~2;
    }
    if ((mask & 4) == 0 || (mask & 16) == 0)
    {
        mask &= ~8;
    }
    if ((mask & 16) == 0 || (mask & 64) == 0)
    {
        mask &= ~32;
    }
    if ((mask & 64) == 0 || (mask & 1) == 0)
    {
        mask &= ~128;
    }
    return mask;
}

struct BlobTable
{
    int indexOf[256];
    int maskOf[47];

    BlobTable()
    {
        int count = 0;
        for (int mask = 0; mask < 256; ++mask)
        {
            indexOf[mask] = -1;
            if (reducedBlobMask(mask) == mask && count < 47)
            {
                indexOf[mask] = count;
                maskOf[count++] = mask;
            }
        }
    }
};

const BlobTable& blobTable()
{
    static const BlobTable table;
    return table;
}

int floorCell(float value, float size)
{
    return static_cast<int>(std::floor(value / size));
}

} // namespace

Tilemap::Tilemap()
    : NodeObject(NodeObjectKind::Tilemap)
    , m_cells(static_cast<std::size_t>(m_width * m_height), -1)
{
    layoutParts();
    rebuildShown();
}

Tilemap::~Tilemap() = default;

void Tilemap::onAttached(Node* node)
{
    m_owner = node;
}

void Tilemap::onDetached()
{
    // A Collider the scene gave this map's boxes holds a pointer to them: it lets go of
    // it. They are on the node the map was on, or on a node right under it.
    Node* owner = m_owner;
    m_owner = nullptr;
    m_boundVersion = 0;
    releaseColliders(owner, Release::Gone);
}

void Tilemap::releaseColliders(Node* owner, Release release)
{
    if (!owner)
    {
        return;
    }
    const auto mine = [this](const Mesh* mesh) {
        for (const auto& part : m_parts)
        {
            if (mesh == &part->solid || mesh == &part->oneWay)
            {
                return true;
            }
        }
        return false;
    };
    const auto let = [&](Node& node) {
        for (const auto& object : node.objects())
        {
            Collider* collider = object ? object->asCollider() : nullptr;
            if (!collider)
            {
                continue;
            }
            const Mesh* whole = collider->collisionMesh();
            if (whole && (whole == &m_solidMesh || whole == &m_oneWayMesh))
            {
                if (release == Release::Gone)
                {
                    collider->setCollisionMesh(collider->collisionMeshId(), nullptr);
                }
                else if (release == Release::ToPieces)
                {
                    // The map gives pieces from now on: the collider waits for them as one
                    // that had pieces does, with no body and nothing amiss.
                    collider->setCollisionMeshParts({nullptr});
                }
            }
            bool pieces = false;
            for (const Mesh* piece : collider->collisionMeshParts())
            {
                pieces = pieces || mine(piece);
            }
            if (pieces)
            {
                // A piece that is nothing: no body, until the scene gives the new pieces.
                collider->setCollisionMeshParts({nullptr});
            }
        }
    };
    let(*owner);
    for (const auto& child : owner->children())
    {
        if (child)
        {
            let(*child);
        }
    }
}

void Tilemap::setColumns(int columns)
{
    m_columns = std::max(1, columns);
    rebuildShown();
    markAll();
}

void Tilemap::setRows(int rows)
{
    m_rows = std::max(1, rows);
    rebuildShown();
    markAll();
}

void Tilemap::setTileSize(float size)
{
    if (size < 0.01f)
    {
        size = 0.01f;
    }
    if (size == m_tileSize)
    {
        return;
    }
    m_tileSize = size;
    markAll();
    noteCollisionChanged();
}

void Tilemap::setMapSize(int width, int height)
{
    if (width < 1)
    {
        width = 1;
    }
    if (height < 1)
    {
        height = 1;
    }
    if (width > kMaxEdge)
    {
        width = kMaxEdge;
    }
    if (height > kMaxEdge)
    {
        height = kMaxEdge;
    }
    while (width * height > kMaxCells && height > 1)
    {
        --height;
    }
    while (width * height > kMaxCells && width > 1)
    {
        --width;
    }
    if (width == m_width && height == m_height)
    {
        return;
    }
    const int copyW = std::min(width, m_width);
    const int copyH = std::min(height, m_height);
    const auto resized = [&](const std::vector<int>& from) {
        std::vector<int> next(static_cast<std::size_t>(width * height), -1);
        for (int y = 0; y < copyH; ++y)
        {
            for (int x = 0; x < copyW; ++x)
            {
                next[static_cast<std::size_t>(y * width + x)] = from[static_cast<std::size_t>(y * m_width + x)];
            }
        }
        return next;
    };
    std::vector<int> first = resized(m_cells);
    for (std::vector<int>& layer : m_upper)
    {
        layer = resized(layer);
    }
    m_width = width;
    m_height = height;
    m_cells = std::move(first);
    layoutParts();
    noteCollisionChanged();
}

void Tilemap::layoutParts()
{
    // The parts' boxes go with them: whoever holds them lets go first. The whole map's
    // boxes stay where they are, and a collider made of those keeps them while the map is
    // still one part; a map that is to be in several gives pieces, so it lets go as well.
    const bool whole = m_width * m_height <= kWholeCells;
    releaseColliders(m_owner, whole ? Release::Pieces : Release::ToPieces);
    m_parts.clear();
    m_solidPartsStale = true;
    m_oneWayPartsStale = true;
    const int stepX = whole ? m_width : kPartEdge;
    const int stepY = whole ? m_height : kPartEdge;
    for (int y = 0; y < m_height; y += stepY)
    {
        for (int x = 0; x < m_width; x += stepX)
        {
            auto part = std::make_unique<Part>();
            part->x = x;
            part->y = y;
            part->width = std::min(stepX, m_width - x);
            part->height = std::min(stepY, m_height - y);
            m_parts.push_back(std::move(part));
        }
    }
}

void Tilemap::markCell(int x, int y)
{
    if (m_parts.size() == 1)
    {
        m_parts.front()->dirty = true;
        return;
    }
    const int across = (m_width + kPartEdge - 1) / kPartEdge;
    const std::size_t index = static_cast<std::size_t>((y / kPartEdge) * across + x / kPartEdge);
    if (index < m_parts.size())
    {
        m_parts[index]->dirty = true;
    }
}

void Tilemap::markAll()
{
    for (const auto& part : m_parts)
    {
        part->dirty = true;
    }
}

void Tilemap::noteCollisionChanged()
{
    m_solidMeshDirty = true;
    m_oneWayMeshDirty = true;
    m_solidPartsStale = true;
    m_oneWayPartsStale = true;
    for (const auto& part : m_parts)
    {
        part->solidDirty = true;
        part->oneWayDirty = true;
    }
    ++m_collisionVersion;
    // Anywhere: the map as large as one can be, since it may have been larger a moment ago.
    m_changeX0 = 0;
    m_changeY0 = 0;
    m_changeX1 = kMaxEdge - 1;
    m_changeY1 = kMaxEdge - 1;
}

void Tilemap::noteCollisionChanged(int x, int y)
{
    m_solidMeshDirty = true;
    m_oneWayMeshDirty = true;
    // The boxes are shared out again, and a piece is made again only when its own changed.
    m_solidPartsStale = true;
    m_oneWayPartsStale = true;
    ++m_collisionVersion;
    if (m_changeX1 < m_changeX0)
    {
        m_changeX0 = m_changeX1 = x;
        m_changeY0 = m_changeY1 = y;
        return;
    }
    m_changeX0 = std::min(m_changeX0, x);
    m_changeY0 = std::min(m_changeY0, y);
    m_changeX1 = std::max(m_changeX1, x);
    m_changeY1 = std::max(m_changeY1, y);
}

bool Tilemap::takeCollisionChange(int& x0, int& y0, int& x1, int& y1)
{
    if (m_changeX1 < m_changeX0)
    {
        return false;
    }
    x0 = m_changeX0;
    y0 = m_changeY0;
    x1 = m_changeX1;
    y1 = m_changeY1;
    m_changeX0 = 0;
    m_changeY0 = 0;
    m_changeX1 = -1;
    m_changeY1 = -1;
    return true;
}

int Tilemap::turnedClockwise(int cell)
{
    if (cell < 0)
    {
        return -1;
    }
    // Which corner of the tile each corner of the cell shows (bottom left, bottom right,
    // top right, top left), for a way of laying it: as rebuildPart lays it.
    const auto laid = [](int flips, int out[4]) {
        out[0] = 0;
        out[1] = 1;
        out[2] = 2;
        out[3] = 3;
        if (flips & kFlipDiagonal)
        {
            std::swap(out[0], out[2]);
        }
        if (flips & kFlipX)
        {
            std::swap(out[0], out[1]);
            std::swap(out[3], out[2]);
        }
        if (flips & kFlipY)
        {
            std::swap(out[0], out[3]);
            std::swap(out[1], out[2]);
        }
    };
    int now[4];
    laid(flipsOf(cell), now);
    // Turned: what was at the top left is at the top right, and so on round.
    const int turned[4] = {now[1], now[2], now[3], now[0]};
    for (int flips = 0; flips < 8; ++flips)
    {
        const int candidate = ((flips & 1) ? kFlipX : 0) | ((flips & 2) ? kFlipY : 0) | ((flips & 4) ? kFlipDiagonal : 0);
        int tried[4];
        laid(candidate, tried);
        if (tried[0] == turned[0] && tried[1] == turned[1] && tried[2] == turned[2] && tried[3] == turned[3])
        {
            return tileOf(cell) | candidate;
        }
    }
    return cell;
}

bool Tilemap::setTile(int x, int y, int tile)
{
    return setTile(0, x, y, tile);
}

bool Tilemap::setTile(int layer, int x, int y, int tile)
{
    if (layer < 0 || layer >= layerCount() || x < 0 || y < 0 || x >= m_width || y >= m_height)
    {
        return false;
    }
    if (tile < -1)
    {
        tile = -1;
    }
    int& cell = grid(layer)[static_cast<std::size_t>(y * m_width + x)];
    if (cell == tile)
    {
        return true;
    }
    // Only a cell that turns solid, or stops being it, changes what the map stops.
    const bool tracked = m_collision != TilemapCollision::None;
    const bool wasSolid = tracked && solidAt(x, y);
    const bool wasOneWay = tracked && oneWayAt(x, y);
    cell = tile;
    markCell(x, y);
    if (tracked && (wasSolid != solidAt(x, y) || wasOneWay != oneWayAt(x, y)))
    {
        noteCollisionChanged(x, y);
    }
    return true;
}

int Tilemap::tileAt(int x, int y) const
{
    return tileAt(0, x, y);
}

int Tilemap::tileAt(int layer, int x, int y) const
{
    if (layer < 0 || layer >= layerCount() || x < 0 || y < 0 || x >= m_width || y >= m_height)
    {
        return -1;
    }
    return grid(layer)[static_cast<std::size_t>(y * m_width + x)];
}

int Tilemap::fillTiles(int x, int y, int width, int height, int tile)
{
    return fillTiles(0, x, y, width, height, tile);
}

int Tilemap::fillTiles(int layer, int x, int y, int width, int height, int tile)
{
    if (layer < 0 || layer >= layerCount())
    {
        return 0;
    }
    int changed = 0;
    for (int cy = std::max(y, 0); cy < std::min(y + height, m_height); ++cy)
    {
        for (int cx = std::max(x, 0); cx < std::min(x + width, m_width); ++cx)
        {
            if (tileAt(layer, cx, cy) != (tile < -1 ? -1 : tile) && setTile(layer, cx, cy, tile))
            {
                ++changed;
            }
        }
    }
    return changed;
}

bool Tilemap::setCells(const std::vector<int>& cells)
{
    return setLayerCells(0, cells);
}

bool Tilemap::setLayerCells(int layer, const std::vector<int>& cells)
{
    if (layer < 0 || layer >= layerCount() || static_cast<int>(cells.size()) != m_width * m_height)
    {
        return false;
    }
    std::vector<int>& mine = grid(layer);
    mine = cells;
    for (int& cell : mine)
    {
        if (cell < -1)
        {
            cell = -1;
        }
    }
    markAll();
    noteCollisionChanged();
    return true;
}

const std::vector<int>& Tilemap::layerCells(int layer) const
{
    return layer > 0 && layer < layerCount() ? grid(layer) : m_cells;
}

void Tilemap::setLayerCount(int count)
{
    count = std::clamp(count, 1, kMaxLayers);
    if (count == layerCount())
    {
        return;
    }
    m_upper.resize(static_cast<std::size_t>(count - 1));
    for (std::vector<int>& layer : m_upper)
    {
        if (layer.size() != m_cells.size())
        {
            layer.assign(m_cells.size(), -1);
        }
    }
    markAll();
    noteCollisionChanged();
}

void Tilemap::setSortingOrder(int order)
{
    if (order < -100000)
    {
        order = -100000;
    }
    if (order > 100000)
    {
        order = 100000;
    }
    m_sortingOrder = order;
}

// ---- Tiles that join by themselves.

void Tilemap::setTerrains(std::vector<TilemapTerrain> terrains)
{
    m_terrains.clear();
    for (TilemapTerrain& terrain : terrains)
    {
        if (terrain.name.empty() || terrain.firstTile < 0 || (terrain.tiles != 16 && terrain.tiles != 47) || findTerrain(terrain.name) >= 0 ||
            static_cast<int>(m_terrains.size()) >= kMaxTerrains)
        {
            continue;
        }
        m_terrains.push_back(std::move(terrain));
    }
}

int Tilemap::terrainOf(int tile) const
{
    tile = tileOf(tile);
    for (std::size_t i = 0; tile >= 0 && i < m_terrains.size(); ++i)
    {
        if (tile >= m_terrains[i].firstTile && tile < m_terrains[i].firstTile + m_terrains[i].tiles)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int Tilemap::findTerrain(const std::string& name) const
{
    for (std::size_t i = 0; i < m_terrains.size(); ++i)
    {
        if (m_terrains[i].name == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int Tilemap::blobIndex(int mask)
{
    return blobTable().indexOf[reducedBlobMask(mask)];
}

int Tilemap::blobMask(int index)
{
    return index >= 0 && index < 47 ? blobTable().maskOf[index] : 0;
}

bool Tilemap::sameTerrain(int layer, int x, int y, int terrain) const
{
    // Past the edge of the map the terrain goes on.
    if (x < 0 || y < 0 || x >= m_width || y >= m_height)
    {
        return true;
    }
    return terrainOf(grid(layer)[static_cast<std::size_t>(y * m_width + x)]) == terrain;
}

int Tilemap::terrainTile(int layer, int x, int y, int terrain) const
{
    const TilemapTerrain& set = m_terrains[static_cast<std::size_t>(terrain)];
    const bool up = sameTerrain(layer, x, y + 1, terrain);
    const bool right = sameTerrain(layer, x + 1, y, terrain);
    const bool down = sameTerrain(layer, x, y - 1, terrain);
    const bool left = sameTerrain(layer, x - 1, y, terrain);
    if (set.tiles == 16)
    {
        return set.firstTile + (up ? 1 : 0) + (right ? 2 : 0) + (down ? 4 : 0) + (left ? 8 : 0);
    }
    int mask = (up ? 1 : 0) | (right ? 4 : 0) | (down ? 16 : 0) | (left ? 64 : 0);
    mask |= up && right && sameTerrain(layer, x + 1, y + 1, terrain) ? 2 : 0;
    mask |= right && down && sameTerrain(layer, x + 1, y - 1, terrain) ? 8 : 0;
    mask |= down && left && sameTerrain(layer, x - 1, y - 1, terrain) ? 32 : 0;
    mask |= left && up && sameTerrain(layer, x - 1, y + 1, terrain) ? 128 : 0;
    return set.firstTile + blobIndex(mask);
}

void Tilemap::fixTerrainAt(int layer, int x, int y)
{
    const int terrain = terrainOf(tileAt(layer, x, y));
    if (terrain >= 0)
    {
        setTile(layer, x, y, terrainTile(layer, x, y, terrain));
    }
}

bool Tilemap::paintTerrain(int x, int y, int terrain)
{
    return paintTerrain(0, x, y, terrain);
}

bool Tilemap::paintTerrain(int layer, int x, int y, int terrain)
{
    if (layer < 0 || layer >= layerCount() || x < 0 || y < 0 || x >= m_width || y >= m_height || terrain < -1 ||
        terrain >= static_cast<int>(m_terrains.size()))
    {
        return false;
    }
    setTile(layer, x, y, terrain < 0 ? -1 : m_terrains[static_cast<std::size_t>(terrain)].firstTile);
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            fixTerrainAt(layer, x + dx, y + dy);
        }
    }
    return true;
}

int Tilemap::fillTerrain(int x, int y, int width, int height, int terrain)
{
    return fillTerrain(0, x, y, width, height, terrain);
}

int Tilemap::fillTerrain(int layer, int x, int y, int width, int height, int terrain)
{
    if (layer < 0 || layer >= layerCount() || terrain < -1 || terrain >= static_cast<int>(m_terrains.size()))
    {
        return 0;
    }
    const int x0 = std::max(x, 0);
    const int y0 = std::max(y, 0);
    const int x1 = std::min(x + width, m_width);
    const int y1 = std::min(y + height, m_height);
    int painted = 0;
    for (int cy = y0; cy < y1; ++cy)
    {
        for (int cx = x0; cx < x1; ++cx)
        {
            setTile(layer, cx, cy, terrain < 0 ? -1 : m_terrains[static_cast<std::size_t>(terrain)].firstTile);
            ++painted;
        }
    }
    for (int cy = y0 - 1; cy <= y1; ++cy)
    {
        for (int cx = x0 - 1; cx <= x1; ++cx)
        {
            fixTerrainAt(layer, cx, cy);
        }
    }
    return painted;
}

void Tilemap::retile()
{
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        for (int y = 0; y < m_height; ++y)
        {
            for (int x = 0; x < m_width; ++x)
            {
                fixTerrainAt(layer, x, y);
            }
        }
    }
}

// ---- Tiles that change by themselves.

void Tilemap::setAnimations(std::vector<TilemapAnimation> animations)
{
    m_animations.clear();
    for (TilemapAnimation& animation : animations)
    {
        bool taken = false;
        for (const TilemapAnimation& other : m_animations)
        {
            taken = taken || other.tile == animation.tile;
        }
        if (taken || animation.tile < 0 || animation.frames.empty() || !(animation.fps > 0.f) ||
            static_cast<int>(m_animations.size()) >= kMaxAnimations)
        {
            continue;
        }
        if (animation.frames.size() > static_cast<std::size_t>(kMaxAnimationFrames))
        {
            animation.frames.resize(static_cast<std::size_t>(kMaxAnimationFrames));
        }
        m_animations.push_back(std::move(animation));
    }
    m_animationFrame.assign(m_animations.size(), 0);
    m_time = 0.0;
    rebuildShown();
    markAll();
}

void Tilemap::rebuildShown()
{
    // For each animation, the tile its frame shows now. Nothing here is as long as the sheet:
    // a sheet may be said to have any number of columns and rows.
    const long long sheet = static_cast<long long>(std::max(1, m_columns)) * static_cast<long long>(std::max(1, m_rows));
    m_shown.assign(m_animations.size(), -1);
    for (std::size_t i = 0; i < m_animations.size(); ++i)
    {
        const TilemapAnimation& animation = m_animations[i];
        const std::size_t at = i < m_animationFrame.size() ? static_cast<std::size_t>(std::max(0, m_animationFrame[i])) : 0;
        const int frame = animation.frames[at % animation.frames.size()];
        // A frame that is not on the sheet shows nothing.
        m_shown[i] = frame >= 0 && frame < sheet ? frame : -1;
    }
}

void Tilemap::update(float dt)
{
    if (m_animations.empty() || !(dt > 0.f))
    {
        return;
    }
    m_time += static_cast<double>(dt);
    bool changed = false;
    for (std::size_t i = 0; i < m_animations.size(); ++i)
    {
        const TilemapAnimation& animation = m_animations[i];
        const int frame = static_cast<int>(std::fmod(m_time * static_cast<double>(animation.fps), static_cast<double>(animation.frames.size())));
        if (frame != m_animationFrame[i])
        {
            m_animationFrame[i] = frame;
            changed = true;
        }
    }
    if (!changed)
    {
        return;
    }
    rebuildShown();
    for (const auto& part : m_parts)
    {
        part->dirty = part->dirty || part->animated;
    }
}

// ---- Collision.

void Tilemap::setCollision(TilemapCollision collision)
{
    if (collision == m_collision)
    {
        return;
    }
    m_collision = collision;
    noteCollisionChanged();
}

void Tilemap::setSolidTiles(std::vector<int> tiles)
{
    m_solidTiles = tidyTiles(std::move(tiles));
    noteCollisionChanged();
}

void Tilemap::setOneWayTiles(std::vector<int> tiles)
{
    m_oneWayTiles = tidyTiles(std::move(tiles));
    noteCollisionChanged();
}

void Tilemap::setCollisionDepth(float depth)
{
    depth = depth > 0.f ? depth : 0.f;
    if (depth == m_collisionDepth)
    {
        return;
    }
    m_collisionDepth = depth;
    noteCollisionChanged();
}

bool Tilemap::oneWayTile(int tile) const
{
    tile = tileOf(tile);
    return m_collision != TilemapCollision::None && tile >= 0 && listed(m_oneWayTiles, tile);
}

bool Tilemap::solidTile(int tile) const
{
    tile = tileOf(tile);
    if (m_collision == TilemapCollision::None || tile < 0 || listed(m_oneWayTiles, tile))
    {
        return false;
    }
    return m_solidTiles.empty() || listed(m_solidTiles, tile);
}

bool Tilemap::solidAt(int x, int y) const
{
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        if (solidTile(tileAt(layer, x, y)))
        {
            return true;
        }
    }
    return false;
}

bool Tilemap::oneWayAt(int x, int y) const
{
    bool oneWay = false;
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        const int tile = tileAt(layer, x, y);
        if (solidTile(tile))
        {
            return false;
        }
        oneWay = oneWay || oneWayTile(tile);
    }
    return oneWay;
}

void Tilemap::collectBoxes(bool oneWay, std::vector<CollisionBox>& boxes) const
{
    // As few boxes as cover the tiles: each row cut into runs, and a run that the row
    // above repeats exactly is the same box, taller.
    boxes.clear();
    // The boxes that end on the row below, from left to right: the only ones a run of this
    // row can make taller. Both lists are in order of x, so they are walked together.
    std::vector<std::size_t> below;
    std::vector<std::size_t> row;
    const auto counts = [this, oneWay](int x, int y) { return oneWay ? oneWayAt(x, y) : solidAt(x, y); };
    const int endX = m_width;
    for (int y = 0; y < m_height && m_collision != TilemapCollision::None; ++y)
    {
        row.clear();
        std::size_t at = 0;
        for (int x = 0; x < endX;)
        {
            if (!counts(x, y))
            {
                ++x;
                continue;
            }
            int end = x + 1;
            while (end < endX && counts(end, y))
            {
                ++end;
            }
            while (at < below.size() && boxes[below[at]].x < x)
            {
                ++at;
            }
            if (at < below.size() && boxes[below[at]].x == x && boxes[below[at]].width == end - x)
            {
                ++boxes[below[at]].height;
                row.push_back(below[at]);
            }
            else
            {
                row.push_back(boxes.size());
                boxes.push_back({x, y, end - x, 1});
            }
            x = end;
        }
        below.swap(row);
    }
}

void Tilemap::buildBoxMesh(const std::vector<CollisionBox>& boxes, Mesh& out) const
{
    const float size = m_tileSize;
    const float half = (m_collisionDepth > 0.f ? m_collisionDepth : m_tileSize) * 0.5f;
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(boxes.size() * 8);
    indices.reserve(boxes.size() * 36);
    for (const CollisionBox& box : boxes)
    {
        const float x0 = static_cast<float>(box.x) * size;
        const float x1 = static_cast<float>(box.x + box.width) * size;
        const float y0 = static_cast<float>(box.y) * size;
        const float y1 = static_cast<float>(box.y + box.height) * size;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        const vector3 corners[8] = {{x0, y0, -half}, {x1, y0, -half}, {x1, y1, -half}, {x0, y1, -half},
                                    {x0, y0, half},  {x1, y0, half},  {x1, y1, half},  {x0, y1, half}};
        for (const vector3& corner : corners)
        {
            Vertex vertex;
            vertex.position = corner;
            vertices.push_back(vertex);
        }
        // Each face seen from outside goes round anticlockwise.
        static const std::uint32_t faces[36] = {4, 5, 6, 4, 6, 7, 1, 0, 3, 1, 3, 2, 0, 4, 7, 0, 7, 3,
                                                5, 1, 2, 5, 2, 6, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2};
        for (std::uint32_t index : faces)
        {
            indices.push_back(base + index);
        }
    }
    out.clear();
    out.setVertices(std::move(vertices));
    out.setIndices(std::move(indices));
}

void Tilemap::refreshPartBoxes(bool oneWay)
{
    std::vector<CollisionBox> all;
    collectBoxes(oneWay, all);
    // A box goes whole to the part its first cell is in: cut at the parts' edges, a floor
    // would be a row of boxes side by side, and what slides along it catches on each edge.
    std::vector<std::vector<CollisionBox>> shared(m_parts.size());
    const int across = (m_width + kPartEdge - 1) / kPartEdge;
    for (const CollisionBox& box : all)
    {
        const std::size_t index =
            m_parts.size() == 1 ? 0 : static_cast<std::size_t>((box.y / kPartEdge) * across + box.x / kPartEdge);
        if (index < shared.size())
        {
            shared[index].push_back(box);
        }
    }
    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        Part& part = *m_parts[i];
        std::vector<CollisionBox>& made = oneWay ? part.oneWayBoxes : part.solidBoxes;
        Mesh& mesh = oneWay ? part.oneWay : part.solid;
        bool& dirty = oneWay ? part.oneWayDirty : part.solidDirty;
        // As it was: the mesh stays, and whoever holds it sees no change.
        const bool same = made == shared[i] && (!dirty || (shared[i].empty() && mesh.indexCount() == 0));
        dirty = false;
        if (same)
        {
            continue;
        }
        buildBoxMesh(shared[i], mesh);
        made = std::move(shared[i]);
    }
    (oneWay ? m_oneWayPartsStale : m_solidPartsStale) = false;
}

const Mesh& Tilemap::collisionMesh()
{
    if (m_solidMeshDirty)
    {
        std::vector<CollisionBox> boxes;
        collectBoxes(false, boxes);
        buildBoxMesh(boxes, m_solidMesh);
        m_solidMeshDirty = false;
    }
    return m_solidMesh;
}

const Mesh& Tilemap::oneWayMesh()
{
    if (m_oneWayMeshDirty)
    {
        std::vector<CollisionBox> boxes;
        collectBoxes(true, boxes);
        buildBoxMesh(boxes, m_oneWayMesh);
        m_oneWayMeshDirty = false;
    }
    return m_oneWayMesh;
}

const Mesh& Tilemap::collisionPartMesh(int part)
{
    if (m_solidPartsStale)
    {
        refreshPartBoxes(false);
    }
    return m_parts[static_cast<std::size_t>(std::clamp(part, 0, static_cast<int>(m_parts.size()) - 1))]->solid;
}

const Mesh& Tilemap::oneWayPartMesh(int part)
{
    if (m_oneWayPartsStale)
    {
        refreshPartBoxes(true);
    }
    return m_parts[static_cast<std::size_t>(std::clamp(part, 0, static_cast<int>(m_parts.size()) - 1))]->oneWay;
}

// ---- Where things are on the map.

vector3 Tilemap::toLocal(const vector3& world) const
{
    const Node* owner = node();
    return owner ? transformPoint(owner->worldMatrix().inverse(), world) : world;
}

vector3 Tilemap::toWorld(const vector3& local) const
{
    const Node* owner = node();
    return owner ? transformPoint(owner->worldMatrix(), local) : local;
}

bool Tilemap::worldToCell(const vector3& world, int& x, int& y) const
{
    const vector3 local = toLocal(world);
    x = floorCell(local.x, m_tileSize);
    y = floorCell(local.y, m_tileSize);
    return x >= 0 && y >= 0 && x < m_width && y < m_height;
}

vector3 Tilemap::cellToWorld(int x, int y) const
{
    return toWorld({(static_cast<float>(x) + 0.5f) * m_tileSize, (static_cast<float>(y) + 0.5f) * m_tileSize, 0.f});
}

bool Tilemap::boxOverlapsSolid(const vector3& center, float halfWidth, float halfHeight) const
{
    if (m_collision == TilemapCollision::None)
    {
        return false;
    }
    const vector3 at = toLocal(center);
    // A box that only touches a tile's side is not in it.
    const float skin = m_tileSize * 1.0e-4f;
    const int x0 = floorCell(at.x - halfWidth + skin, m_tileSize);
    const int x1 = floorCell(at.x + halfWidth - skin, m_tileSize);
    const int y0 = floorCell(at.y - halfHeight + skin, m_tileSize);
    const int y1 = floorCell(at.y + halfHeight - skin, m_tileSize);
    for (int y = std::max(y0, 0); y <= std::min(y1, m_height - 1); ++y)
    {
        for (int x = std::max(x0, 0); x <= std::min(x1, m_width - 1); ++x)
        {
            if (solidAt(x, y))
            {
                return true;
            }
        }
    }
    return false;
}

vector3 Tilemap::moveBox(
    const vector3& center, float halfWidth, float halfHeight, const vector3& move, bool* hitX, bool* hitY) const
{
    if (hitX)
    {
        *hitX = false;
    }
    if (hitY)
    {
        *hitY = false;
    }
    vector3 at = toLocal(center);
    const vector3 to = toLocal(center + move);
    const float moveX = to.x - at.x;
    const float moveY = to.y - at.y;
    at.z = to.z;
    if (m_collision == TilemapCollision::None)
    {
        at.x = to.x;
        at.y = to.y;
        return toWorld(at);
    }
    const float size = m_tileSize;
    const float skin = size * 1.0e-4f;
    const auto blockedColumn = [&](int column, float middleY) {
        const int y0 = floorCell(middleY - halfHeight + skin, size);
        const int y1 = floorCell(middleY + halfHeight - skin, size);
        for (int y = std::max(y0, 0); y <= std::min(y1, m_height - 1); ++y)
        {
            if (solidAt(column, y))
            {
                return true;
            }
        }
        return false;
    };
    const auto blockedRow = [&](int row, float middleX, bool comingDown) {
        const int x0 = floorCell(middleX - halfWidth + skin, size);
        const int x1 = floorCell(middleX + halfWidth - skin, size);
        for (int x = std::max(x0, 0); x <= std::min(x1, m_width - 1); ++x)
        {
            if (solidAt(x, row) || (comingDown && oneWayAt(x, row)))
            {
                return true;
            }
        }
        return false;
    };

    // Along x: the columns the leading side comes to, one by one.
    float x = at.x + moveX;
    if (moveX > 0.f)
    {
        const int last = std::min(floorCell(at.x + halfWidth + moveX - skin, size), m_width - 1);
        for (int column = std::max(floorCell(at.x + halfWidth - skin, size) + 1, 0); column <= last; ++column)
        {
            if (blockedColumn(column, at.y))
            {
                x = static_cast<float>(column) * size - halfWidth;
                if (hitX)
                {
                    *hitX = true;
                }
                break;
            }
        }
    }
    else if (moveX < 0.f)
    {
        const int last = std::max(floorCell(at.x - halfWidth + moveX + skin, size), 0);
        for (int column = std::min(floorCell(at.x - halfWidth + skin, size) - 1, m_width - 1); column >= last; --column)
        {
            if (blockedColumn(column, at.y))
            {
                x = static_cast<float>(column + 1) * size + halfWidth;
                if (hitX)
                {
                    *hitX = true;
                }
                break;
            }
        }
    }
    at.x = x;

    // Then along y, from where x left it.
    float y = at.y + moveY;
    if (moveY > 0.f)
    {
        const int last = std::min(floorCell(at.y + halfHeight + moveY - skin, size), m_height - 1);
        for (int row = std::max(floorCell(at.y + halfHeight - skin, size) + 1, 0); row <= last; ++row)
        {
            if (blockedRow(row, at.x, false))
            {
                y = static_cast<float>(row) * size - halfHeight;
                if (hitY)
                {
                    *hitY = true;
                }
                break;
            }
        }
    }
    else if (moveY < 0.f)
    {
        const int last = std::max(floorCell(at.y - halfHeight + moveY + skin, size), 0);
        for (int row = std::min(floorCell(at.y - halfHeight + skin, size) - 1, m_height - 1); row >= last; --row)
        {
            if (blockedRow(row, at.x, true))
            {
                y = static_cast<float>(row + 1) * size + halfHeight;
                if (hitY)
                {
                    *hitY = true;
                }
                break;
            }
        }
    }
    at.y = y;
    return toWorld(at);
}

// ---- Drawing.

void Tilemap::rebuildPart(Part& part)
{
    const int cols = std::max(1, m_columns);
    const int rows = std::max(1, m_rows);
    const long long sheet = static_cast<long long>(cols) * static_cast<long long>(rows);
    const float size = m_tileSize;
    const float tw = 1.f / static_cast<float>(cols);
    const float th = 1.f / static_cast<float>(rows);

    // Room for the cells that show a tile and no more: the mesh keeps what is set aside
    // here, and the upper layers of a map are mostly empty.
    std::size_t shown = 0;
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        const std::vector<int>& cells = grid(layer);
        for (int y = part.y; y < part.y + part.height; ++y)
        {
            const int* row = cells.data() + static_cast<std::size_t>(y * m_width + part.x);
            for (int x = 0; x < part.width; ++x)
            {
                const int tile = tileOf(row[x]);
                shown += tile >= 0 && tile < sheet ? 1u : 0u;
            }
        }
    }
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(shown * 4);
    indices.reserve(shown * 6);
    part.animated = false;

    // A layer after another, so the triangles of an upper one are drawn over the lower's.
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        const std::vector<int>& cells = grid(layer);
        for (int y = part.y; y < part.y + part.height; ++y)
        {
            for (int x = part.x; x < part.x + part.width; ++x)
            {
                const int cell = cells[static_cast<std::size_t>(y * m_width + x)];
                int tile = tileOf(cell);
                if (tile < 0 || tile >= sheet)
                {
                    continue;
                }
                // What the tile shows now: itself, or the frame its animation is on.
                for (std::size_t i = 0; i < m_animations.size() && i < m_shown.size(); ++i)
                {
                    if (m_animations[i].tile == tile)
                    {
                        part.animated = true;
                        tile = m_shown[i];
                        break;
                    }
                }
                if (tile < 0 || tile >= sheet)
                {
                    continue;
                }
                const int col = tile % cols;
                const int row = tile / cols;
                const float u0 = static_cast<float>(col) * tw;
                const float u1 = u0 + tw;
                // v=0 is the top row of the PNG. The cell's top edge carries the smaller v.
                const float v1 = static_cast<float>(row) * th;
                const float v0 = v1 + th;
                const float x0 = static_cast<float>(x) * size;
                const float x1 = x0 + size;
                const float y0 = static_cast<float>(y) * size;
                const float y1 = y0 + size;
                const auto base = static_cast<std::uint32_t>(vertices.size());
                // The tile's four corners as the cell's show them: bottom left, bottom right,
                // top right, top left. Laid over its diagonal first (the top right and the
                // bottom left change places), then from left to right, then from top to bottom.
                float uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
                const auto change = [&uv](int a, int b) {
                    std::swap(uv[a][0], uv[b][0]);
                    std::swap(uv[a][1], uv[b][1]);
                };
                if (cell & kFlipDiagonal)
                {
                    change(0, 2);
                }
                if (cell & kFlipX)
                {
                    change(0, 1);
                    change(3, 2);
                }
                if (cell & kFlipY)
                {
                    change(0, 3);
                    change(1, 2);
                }

                Vertex vertex;
                vertex.normal = {0.f, 0.f, 1.f};
                vertex.position = {x0, y0, 0.f};
                vertex.texCoord = {uv[0][0], uv[0][1]};
                vertices.push_back(vertex);
                vertex.position = {x1, y0, 0.f};
                vertex.texCoord = {uv[1][0], uv[1][1]};
                vertices.push_back(vertex);
                vertex.position = {x1, y1, 0.f};
                vertex.texCoord = {uv[2][0], uv[2][1]};
                vertices.push_back(vertex);
                vertex.position = {x0, y1, 0.f};
                vertex.texCoord = {uv[3][0], uv[3][1]};
                vertices.push_back(vertex);
                indices.push_back(base);
                indices.push_back(base + 1);
                indices.push_back(base + 2);
                indices.push_back(base);
                indices.push_back(base + 2);
                indices.push_back(base + 3);
            }
    }
    }

    part.mesh.setVertices(std::move(vertices));
    part.mesh.setIndices(std::move(indices));
    part.dirty = false;
}

void Tilemap::rebuildMesh()
{
    for (const auto& part : m_parts)
    {
        if (part->dirty)
        {
            rebuildPart(*part);
        }
    }
}

void Tilemap::submit(RenderSystem& renderSystem, Texture* texture)
{
    rebuildMesh();
    const Node* owner = node();
    const Matrix4 world = owner ? owner->worldMatrix() : Matrix4::identity();
    const float color[4] = {1.f, 1.f, 1.f, 1.f};
    for (const auto& part : m_parts)
    {
        if (part->mesh.indexCount() == 0)
        {
            continue;
        }
        // A map in parts draws only those in view.
        if (m_parts.size() > 1 && !renderSystem.boxInView(transformAabb(world, part->mesh.bounds())))
        {
            continue;
        }
        renderSystem.drawTransparent(
            part->mesh, texture, world, 0, part->mesh.indexCount(), TransparentBlend::Alpha, color);
        if (m_sortingOrder != 0)
        {
            renderSystem.tagTransparentOrder(m_sortingOrder, 0.f);
        }
    }
}

} // namespace mh
