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

// The stretch of one side of its cell that a slope's solid part lies along, from lo to hi:
// 0 the left side and 1 the right (going up them), 2 the bottom and 3 the top (going across).
// False when it has none of that side.
bool slopeSide(const TilemapSlopeShape& shape, int side, float& lo, float& hi)
{
    lo = 2.f;
    hi = -1.f;
    const float wanted = (side == 0 || side == 2) ? 0.f : 1.f;
    for (int i = 0; i < shape.count; ++i)
    {
        const float across = side < 2 ? shape.x[i] : shape.y[i];
        const float along = side < 2 ? shape.y[i] : shape.x[i];
        if (across == wanted)
        {
            lo = std::min(lo, along);
            hi = std::max(hi, along);
        }
    }
    return hi > lo;
}

// How far up its cell a slope's solid part reaches at `fx` across it: from lo to hi. False
// where it has nothing.
bool slopeSpan(const TilemapSlopeShape& shape, float fx, float& lo, float& hi)
{
    lo = 2.f;
    hi = -1.f;
    for (int i = 0; i < shape.count; ++i)
    {
        const int j = (i + 1) % shape.count;
        const float x0 = shape.x[i];
        const float x1 = shape.x[j];
        const float y0 = shape.y[i];
        const float y1 = shape.y[j];
        if (fx < std::min(x0, x1) || fx > std::max(x0, x1))
        {
            continue;
        }
        if (x0 == x1)
        {
            lo = std::min(lo, std::min(y0, y1));
            hi = std::max(hi, std::max(y0, y1));
            continue;
        }
        const float y = y0 + (y1 - y0) * (fx - x0) / (x1 - x0);
        lo = std::min(lo, y);
        hi = std::max(hi, y);
    }
    return hi >= lo;
}

// How steep the top of a slope's solid part is at `fx`: how much it rises or falls for a
// step across. 0 for a level top.
float slopeSteepness(const TilemapSlopeShape& shape, float fx)
{
    float lo = 0.f;
    float hi = 0.f;
    if (!slopeSpan(shape, fx, lo, hi))
    {
        return 0.f;
    }
    float steepness = 0.f;
    for (int i = 0; i < shape.count; ++i)
    {
        const int j = (i + 1) % shape.count;
        const float x0 = shape.x[i];
        const float x1 = shape.x[j];
        if (x0 == x1 || fx < std::min(x0, x1) || fx > std::max(x0, x1))
        {
            continue;
        }
        const float rise = (shape.y[j] - shape.y[i]) / (x1 - x0);
        const float y = shape.y[i] + rise * (fx - x0);
        if (y >= hi - 1.0e-5f)
        {
            steepness = std::max(steepness, std::fabs(rise));
        }
    }
    return steepness;
}

// Whether a solid tile is left out of what stops a box: it is beside the slope under the
// box's middle line, in the same row, on a side where that slope stands as tall as the cell.
// The slope leads onto the tile, and the box's side hangs over it meanwhile.
bool slopeShelters(const Tilemap& map, int column, int row, float middleX)
{
    const int spine = floorCell(middleX, map.tileSize());
    if (column == spine)
    {
        return false;
    }
    TilemapSlopeShape shape;
    if (!map.slopeAt(spine, row, shape))
    {
        return false;
    }
    float lo = 0.f;
    float hi = 0.f;
    return slopeSide(shape, column > spine ? 1 : 0, lo, hi) && lo <= 1.0e-4f && hi >= 1.f - 1.0e-4f;
}

// The upright face a slope's solid part ends with across its cell: at the least of its reach
// (`far` false) or at the most (`far` true). Where across, and from lo to hi. False when it
// comes to a point there.
bool slopeFace(const TilemapSlopeShape& shape, bool far, float& across, float& lo, float& hi)
{
    across = far ? -1.f : 2.f;
    for (int i = 0; i < shape.count; ++i)
    {
        across = far ? std::max(across, shape.x[i]) : std::min(across, shape.x[i]);
    }
    lo = 2.f;
    hi = -1.f;
    for (int i = 0; i < shape.count; ++i)
    {
        if (shape.x[i] == across)
        {
            lo = std::min(lo, shape.y[i]);
            hi = std::max(hi, shape.y[i]);
        }
    }
    return hi > lo;
}

bool sameSlopeShape(const TilemapSlopeShape& a, const TilemapSlopeShape& b)
{
    if (a.count != b.count)
    {
        return false;
    }
    for (int i = 0; i < a.count; ++i)
    {
        if (a.x[i] != b.x[i] || a.y[i] != b.y[i])
        {
            return false;
        }
    }
    return true;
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
    m_cellKindsValid = false;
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
    // Only a cell that turns solid or a platform, stops being it, or whose slope is another
    // (one laid, taken away, or turned over) changes what the map stops.
    const bool tracked = m_collision != TilemapCollision::None;
    const std::size_t at = static_cast<std::size_t>(y * m_width + x);
    if (tracked && m_cellKindsValid && m_cellKinds.size() == m_cells.size())
    {
        // What the cell was is at hand, and what it is now is kept for the next time.
        const std::uint8_t before = m_cellKinds[at];
        TilemapSlopeShape slopeBefore;
        if (before == kCellSlope)
        {
            slopeAt(x, y, slopeBefore);
        }
        cell = tile;
        markCell(x, y);
        const std::uint8_t now = cellKindOf(x, y);
        m_cellKinds[at] = now;
        bool changed = now != before;
        if (!changed && now == kCellSlope)
        {
            TilemapSlopeShape slopeNow;
            slopeAt(x, y, slopeNow);
            changed = !sameSlopeShape(slopeBefore, slopeNow);
        }
        if (changed)
        {
            noteCollisionChanged(x, y);
        }
        return true;
    }
    const bool wasSolid = tracked && solidAt(x, y);
    const bool wasOneWay = tracked && oneWayAt(x, y);
    TilemapSlopeShape slopeBefore;
    const bool wasSlope = tracked && slopeAt(x, y, slopeBefore);
    cell = tile;
    markCell(x, y);
    if (tracked)
    {
        TilemapSlopeShape slopeNow;
        const bool isSlope = slopeAt(x, y, slopeNow);
        if (wasSolid != solidAt(x, y) || wasOneWay != oneWayAt(x, y) || wasSlope != isSlope ||
            (isSlope && !sameSlopeShape(slopeBefore, slopeNow)))
        {
            noteCollisionChanged(x, y);
        }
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

void Tilemap::setLayerName(int layer, std::string name)
{
    if (layer < 0 || layer >= layerCount())
    {
        return;
    }
    if (name.size() > static_cast<std::size_t>(kMaxLayerName))
    {
        // Not through the middle of a character.
        std::size_t cut = static_cast<std::size_t>(kMaxLayerName);
        while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0u) == 0x80u)
        {
            --cut;
        }
        name.resize(cut);
    }
    m_layerNames[static_cast<std::size_t>(layer)] = std::move(name);
}

const std::string& Tilemap::layerName(int layer) const
{
    static const std::string none;
    return layer >= 0 && layer < layerCount() ? m_layerNames[static_cast<std::size_t>(layer)] : none;
}

int Tilemap::findLayer(const std::string& name) const
{
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        if (m_layerNames[static_cast<std::size_t>(layer)] == name)
        {
            return layer;
        }
    }
    return -1;
}

void Tilemap::setLayerVisible(int layer, bool visible)
{
    if (layer < 0 || layer >= layerCount() || layerVisible(layer) == visible)
    {
        return;
    }
    m_layerHidden[static_cast<std::size_t>(layer)] = visible ? 0 : 1;
    markAll();
}

bool Tilemap::layerVisible(int layer) const
{
    return layer < 0 || layer >= layerCount() || m_layerHidden[static_cast<std::size_t>(layer)] == 0;
}

void Tilemap::setLayerCount(int count)
{
    count = std::clamp(count, 1, kMaxLayers);
    if (count == layerCount())
    {
        return;
    }
    m_upper.resize(static_cast<std::size_t>(count - 1));
    m_layerNames.resize(static_cast<std::size_t>(count));
    m_layerHidden.resize(static_cast<std::size_t>(count), 0);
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

void Tilemap::setSlopes(std::vector<TilemapSlope> slopes)
{
    std::vector<TilemapSlope> kept;
    for (TilemapSlope& slope : slopes)
    {
        if (kept.size() >= static_cast<std::size_t>(kMaxSlopes))
        {
            break;
        }
        if (slope.tile < 0 || slope.tile > kTileMask)
        {
            continue;
        }
        // Not a number counts as the bottom.
        slope.left = slope.left > 0.f ? std::min(slope.left, 1.f) : 0.f;
        slope.right = slope.right > 0.f ? std::min(slope.right, 1.f) : 0.f;
        TilemapSlopeShape shape;
        const bool twice =
            std::any_of(kept.begin(), kept.end(), [&slope](const TilemapSlope& other) { return other.tile == slope.tile; });
        if (twice || !slopeShape(slope, 0, shape))
        {
            continue;
        }
        kept.push_back(slope);
    }
    std::sort(kept.begin(), kept.end(), [](const TilemapSlope& a, const TilemapSlope& b) { return a.tile < b.tile; });
    m_slopes = std::move(kept);
    noteCollisionChanged();
}

const TilemapSlope* Tilemap::slopeOf(int tile) const
{
    if (m_slopes.empty() || tile < 0)
    {
        return nullptr;
    }
    const auto found = std::lower_bound(
        m_slopes.begin(), m_slopes.end(), tile, [](const TilemapSlope& slope, int wanted) { return slope.tile < wanted; });
    return found != m_slopes.end() && found->tile == tile ? &*found : nullptr;
}

bool Tilemap::slopeShape(const TilemapSlope& slope, int flips, TilemapSlopeShape& out)
{
    // Round anticlockwise as the tile is on the sheet: under the line, or over it.
    float px[4] = {0.f, 1.f, 1.f, 0.f};
    float py[4] = {0.f, 0.f, slope.right, slope.left};
    if (slope.ceiling)
    {
        py[0] = slope.left;
        py[1] = slope.right;
        py[2] = 1.f;
        py[3] = 1.f;
    }
    // Then as the cell lays the tile, in the order rebuildPart turns its picture: across
    // the diagonal, from left to right, from top to bottom.
    int turns = 0;
    for (int flag : {kFlipDiagonal, kFlipX, kFlipY})
    {
        turns += (flips & flag) ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i)
    {
        if (flips & kFlipDiagonal)
        {
            const float x = px[i];
            px[i] = 1.f - py[i];
            py[i] = 1.f - x;
        }
        if (flips & kFlipX)
        {
            px[i] = 1.f - px[i];
        }
        if (flips & kFlipY)
        {
            py[i] = 1.f - py[i];
        }
    }
    // Each turning over makes the round go the other way: taken backwards, it is anticlockwise
    // again. A corner that is where the one before it is, or where the first is, is left out.
    out.count = 0;
    for (int k = 0; k < 4; ++k)
    {
        const int i = (turns & 1) ? 3 - k : k;
        const bool asLast = out.count > 0 && px[i] == out.x[out.count - 1] && py[i] == out.y[out.count - 1];
        const bool asFirst = out.count > 0 && k == 3 && px[i] == out.x[0] && py[i] == out.y[0];
        if (asLast || asFirst)
        {
            continue;
        }
        out.x[out.count] = px[i];
        out.y[out.count] = py[i];
        ++out.count;
    }
    float area = 0.f;
    for (int i = 0; i < out.count; ++i)
    {
        const int j = (i + 1) % out.count;
        area += out.x[i] * out.y[j] - out.x[j] * out.y[i];
    }
    if (out.count < 3 || !(area > 1.0e-6f))
    {
        out.count = 0;
        return false;
    }
    return true;
}

bool Tilemap::oneWayTile(int tile) const
{
    tile = tileOf(tile);
    return m_collision != TilemapCollision::None && tile >= 0 && listed(m_oneWayTiles, tile) && !slopeOf(tile);
}

bool Tilemap::solidTile(int tile) const
{
    tile = tileOf(tile);
    if (m_collision == TilemapCollision::None || tile < 0 || listed(m_oneWayTiles, tile) || slopeOf(tile))
    {
        return false;
    }
    return m_solidTiles.empty() || listed(m_solidTiles, tile);
}

bool Tilemap::slopeTile(int tile) const
{
    return m_collision != TilemapCollision::None && slopeOf(tileOf(tile)) != nullptr;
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
        if (solidTile(tile) || slopeTile(tile))
        {
            return false;
        }
        oneWay = oneWay || oneWayTile(tile);
    }
    return oneWay;
}

bool Tilemap::slopeAt(int x, int y, TilemapSlopeShape& shape) const
{
    shape.count = 0;
    if (m_slopes.empty() || m_collision == TilemapCollision::None || x < 0 || y < 0 || x >= m_width || y >= m_height)
    {
        return false;
    }
    const TilemapSlope* found = nullptr;
    int flips = 0;
    for (int layer = layerCount() - 1; layer >= 0; --layer)
    {
        const int cell = grid(layer)[static_cast<std::size_t>(y * m_width + x)];
        if (cell < 0)
        {
            continue;
        }
        if (solidTile(cell))
        {
            return false;
        }
        if (!found)
        {
            found = slopeOf(tileOf(cell));
            flips = flipsOf(cell);
        }
    }
    return found && slopeShape(*found, flips, shape);
}

std::uint8_t Tilemap::cellKindOf(int x, int y) const
{
    // A solid tile in any layer makes the cell solid; with none, a slope in any makes it a
    // slope; with neither, a platform in any makes it one.
    if (m_collision == TilemapCollision::None)
    {
        return kCellNothing;
    }
    const std::size_t at = static_cast<std::size_t>(y * m_width + x);
    bool slope = false;
    bool oneWay = false;
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        const int cell = grid(layer)[at];
        if (cell < 0)
        {
            continue;
        }
        if (solidTile(cell))
        {
            return kCellSolid;
        }
        slope = slope || slopeTile(cell);
        oneWay = oneWay || oneWayTile(cell);
    }
    return slope ? kCellSlope : (oneWay ? kCellOneWay : kCellNothing);
}

const std::vector<std::uint8_t>& Tilemap::cellKinds() const
{
    const std::size_t count = static_cast<std::size_t>(m_width * m_height);
    if (!m_cellKindsValid || m_cellKinds.size() != count)
    {
        m_cellKinds.assign(count, kCellNothing);
        if (m_collision != TilemapCollision::None)
        {
            for (int y = 0; y < m_height; ++y)
            {
                for (int x = 0; x < m_width; ++x)
                {
                    m_cellKinds[static_cast<std::size_t>(y * m_width + x)] = cellKindOf(x, y);
                }
            }
        }
        m_cellKindsValid = true;
    }
    return m_cellKinds;
}

bool Tilemap::CollisionSlope::operator==(const CollisionSlope& other) const
{
    if (x != other.x || y != other.y || shape.count != other.shape.count)
    {
        return false;
    }
    for (int i = 0; i < shape.count; ++i)
    {
        if (shape.x[i] != other.shape.x[i] || shape.y[i] != other.shape.y[i])
        {
            return false;
        }
    }
    return true;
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
    // A map with no platform listed has none to look for.
    if (m_collision == TilemapCollision::None || (oneWay && m_oneWayTiles.empty()))
    {
        return;
    }
    const std::vector<std::uint8_t>& kinds = cellKinds();
    const std::uint8_t wanted = oneWay ? kCellOneWay : kCellSolid;
    const int endX = m_width;
    for (int y = 0; y < m_height; ++y)
    {
        const std::uint8_t* line = kinds.data() + static_cast<std::size_t>(y * m_width);
        const auto counts = [line, wanted](int x, int) { return line[x] == wanted; };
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

void Tilemap::collectOutline(std::vector<CollisionWall>& walls, std::vector<CollisionSlope>& slopes) const
{
    walls.clear();
    slopes.clear();
    if (m_collision == TilemapCollision::None)
    {
        return;
    }
    // What each cell is: nothing (a platform is nothing here), a solid tile, or a slope.
    // The slopes are found in the order of their cells, so the slope of a cell is looked up
    // by its place among them.
    const std::vector<std::uint8_t>& kinds = cellKinds();
    std::vector<std::uint32_t> slopeCells;
    for (int y = 0; y < m_height; ++y)
    {
        const std::uint8_t* line = kinds.data() + static_cast<std::size_t>(y * m_width);
        for (int x = 0; x < m_width; ++x)
        {
            CollisionSlope slope;
            if (line[x] == kCellSlope && slopeAt(x, y, slope.shape))
            {
                slope.x = x;
                slope.y = y;
                slopeCells.push_back(static_cast<std::uint32_t>(y * m_width + x));
                slopes.push_back(slope);
            }
        }
    }
    // 0 nothing, 1 a solid tile, 2 a slope; nothing outside the map.
    const auto kindAt = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= m_width || y >= m_height)
        {
            return 0;
        }
        const std::uint8_t kind = kinds[static_cast<std::size_t>(y * m_width + x)];
        return kind == kCellSolid ? 1 : (kind == kCellSlope ? 2 : 0);
    };
    // How much of one side of a cell is solid, from lo to hi along it.
    const auto solidSide = [&](int x, int y, int kind, int side, float& lo, float& hi) {
        if (kind == 1)
        {
            lo = 0.f;
            hi = 1.f;
            return true;
        }
        if (kind != 2)
        {
            return false;
        }
        const std::uint32_t cell = static_cast<std::uint32_t>(y * m_width + x);
        const auto found = std::lower_bound(slopeCells.begin(), slopeCells.end(), cell);
        return found != slopeCells.end() && *found == cell &&
               slopeSide(slopes[static_cast<std::size_t>(found - slopeCells.begin())].shape, side, lo, hi);
    };
    // Where a cell is solid along a side and the cell across is not: the edge, in at most
    // two stretches. How many, each as its two ends.
    const auto bare = [](bool has, float lo, float hi, bool across, float acrossLo, float acrossHi, float out[4]) {
        int count = 0;
        if (!has)
        {
            return count;
        }
        if (!across)
        {
            out[0] = lo;
            out[1] = hi;
            return 1;
        }
        if (acrossLo > lo)
        {
            out[count * 2] = lo;
            out[count * 2 + 1] = std::min(hi, acrossLo);
            count += out[count * 2 + 1] > out[count * 2] ? 1 : 0;
        }
        if (acrossHi < hi)
        {
            out[count * 2] = std::max(lo, acrossHi);
            out[count * 2 + 1] = hi;
            count += out[count * 2 + 1] > out[count * 2] ? 1 : 0;
        }
        return count;
    };
    // A stretch of edge along a line, growing while the next one begins where it ends.
    struct Run
    {
        bool open = false;
        float from = 0.f;
        float to = 0.f;
    };

    // The upright lines: the solid on the left looks right, the solid on the right looks left.
    for (int line = 0; line <= m_width; ++line)
    {
        Run runs[2];
        const auto close = [&](int facing) {
            Run& run = runs[facing];
            if (!run.open)
            {
                return;
            }
            const float at = static_cast<float>(line);
            // The solid is on the left of the way a wall runs.
            walls.push_back(facing == 0 ? CollisionWall{at, run.from, at, run.to} : CollisionWall{at, run.to, at, run.from});
            run.open = false;
        };
        for (int y = 0; y < m_height; ++y)
        {
            // Two tiles, or nothing on either side: no edge between them, which is most of
            // a map.
            const int leftKind = kindAt(line - 1, y);
            const int rightKind = kindAt(line, y);
            if (leftKind == rightKind && leftKind != 2)
            {
                continue;
            }
            float leftLo = 0.f;
            float leftHi = 0.f;
            float rightLo = 0.f;
            float rightHi = 0.f;
            const bool left = solidSide(line - 1, y, leftKind, 1, leftLo, leftHi);
            const bool right = solidSide(line, y, rightKind, 0, rightLo, rightHi);
            for (int facing = 0; facing < 2; ++facing)
            {
                float pieces[4];
                const int count = facing == 0 ? bare(left, leftLo, leftHi, right, rightLo, rightHi, pieces)
                                              : bare(right, rightLo, rightHi, left, leftLo, leftHi, pieces);
                for (int i = 0; i < count; ++i)
                {
                    const float from = static_cast<float>(y) + pieces[i * 2];
                    const float to = static_cast<float>(y) + pieces[i * 2 + 1];
                    if (runs[facing].open && runs[facing].to == from)
                    {
                        runs[facing].to = to;
                        continue;
                    }
                    close(facing);
                    runs[facing] = {true, from, to};
                }
            }
        }
        close(0);
        close(1);
    }
    // The level lines: the solid below looks up, the solid above looks down.
    for (int line = 0; line <= m_height; ++line)
    {
        Run runs[2];
        const auto close = [&](int facing) {
            Run& run = runs[facing];
            if (!run.open)
            {
                return;
            }
            const float at = static_cast<float>(line);
            walls.push_back(facing == 0 ? CollisionWall{run.to, at, run.from, at} : CollisionWall{run.from, at, run.to, at});
            run.open = false;
        };
        for (int x = 0; x < m_width; ++x)
        {
            const int belowKind = kindAt(x, line - 1);
            const int aboveKind = kindAt(x, line);
            if (belowKind == aboveKind && belowKind != 2)
            {
                continue;
            }
            float belowLo = 0.f;
            float belowHi = 0.f;
            float aboveLo = 0.f;
            float aboveHi = 0.f;
            const bool below = solidSide(x, line - 1, belowKind, 3, belowLo, belowHi);
            const bool above = solidSide(x, line, aboveKind, 2, aboveLo, aboveHi);
            for (int facing = 0; facing < 2; ++facing)
            {
                float pieces[4];
                const int count = facing == 0 ? bare(below, belowLo, belowHi, above, aboveLo, aboveHi, pieces)
                                              : bare(above, aboveLo, aboveHi, below, belowLo, belowHi, pieces);
                for (int i = 0; i < count; ++i)
                {
                    const float from = static_cast<float>(x) + pieces[i * 2];
                    const float to = static_cast<float>(x) + pieces[i * 2 + 1];
                    if (runs[facing].open && runs[facing].to == from)
                    {
                        runs[facing].to = to;
                        continue;
                    }
                    close(facing);
                    runs[facing] = {true, from, to};
                }
            }
        }
        close(0);
        close(1);
    }

    // The slopes' own lines, the ones that cross their cells. Those that follow each other
    // straight, tile after tile, are one wall: a ramp of many tiles is one face.
    struct Slant
    {
        CollisionWall wall;
        int next = -1;
        bool follows = false;
    };
    std::vector<Slant> slants;
    for (const CollisionSlope& slope : slopes)
    {
        for (int i = 0; i < slope.shape.count; ++i)
        {
            const int j = (i + 1) % slope.shape.count;
            const float x0 = slope.shape.x[i];
            const float y0 = slope.shape.y[i];
            const float x1 = slope.shape.x[j];
            const float y1 = slope.shape.y[j];
            const bool onSide = (x0 == x1 && (x0 == 0.f || x0 == 1.f)) || (y0 == y1 && (y0 == 0.f || y0 == 1.f));
            if (onSide)
            {
                continue;
            }
            Slant slant;
            slant.wall = {static_cast<float>(slope.x) + x0, static_cast<float>(slope.y) + y0, static_cast<float>(slope.x) + x1,
                          static_cast<float>(slope.y) + y1};
            slants.push_back(slant);
        }
    }
    const auto place = [](float x, float y) {
        const auto px = static_cast<std::int64_t>(std::llround(static_cast<double>(x) * 4096.0));
        const auto py = static_cast<std::int64_t>(std::llround(static_cast<double>(y) * 4096.0));
        return (px << 32) ^ (py & 0xffffffffll);
    };
    std::vector<std::pair<std::int64_t, int>> starts;
    starts.reserve(slants.size());
    for (std::size_t i = 0; i < slants.size(); ++i)
    {
        starts.emplace_back(place(slants[i].wall.ax, slants[i].wall.ay), static_cast<int>(i));
    }
    std::sort(starts.begin(), starts.end());
    for (std::size_t i = 0; i < slants.size(); ++i)
    {
        const CollisionWall& wall = slants[i].wall;
        const std::int64_t end = place(wall.bx, wall.by);
        for (auto at = std::lower_bound(starts.begin(), starts.end(), std::make_pair(end, -1)); at != starts.end() && at->first == end; ++at)
        {
            Slant& other = slants[static_cast<std::size_t>(at->second)];
            const float dx = wall.bx - wall.ax;
            const float dy = wall.by - wall.ay;
            const float otherDx = other.wall.bx - other.wall.ax;
            const float otherDy = other.wall.by - other.wall.ay;
            const float turn = dx * otherDy - dy * otherDx;
            const float along = dx * otherDx + dy * otherDy;
            if (!other.follows && at->second != static_cast<int>(i) && std::fabs(turn) <= 1.0e-5f * std::max(along, 1.0e-6f) && along > 0.f)
            {
                slants[i].next = at->second;
                other.follows = true;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < slants.size(); ++i)
    {
        if (slants[i].follows)
        {
            continue;
        }
        CollisionWall wall = slants[i].wall;
        for (int next = slants[i].next; next >= 0; next = slants[static_cast<std::size_t>(next)].next)
        {
            wall.bx = slants[static_cast<std::size_t>(next)].wall.bx;
            wall.by = slants[static_cast<std::size_t>(next)].wall.by;
        }
        walls.push_back(wall);
    }
}

void Tilemap::collectShapes(bool oneWay, CollisionShapes& out) const
{
    out = CollisionShapes{};
    collectBoxes(oneWay, out.boxes);
    // With slopes listed the solid tiles are an outline, slopes and all. The platforms are
    // boxes always: a slope is no platform.
    if (!oneWay && !m_slopes.empty() && m_collision != TilemapCollision::None)
    {
        out.outline = true;
        collectOutline(out.walls, out.slopes);
    }
}

void Tilemap::buildCollisionMesh(const CollisionShapes& shapes, Mesh& out) const
{
    const float size = m_tileSize;
    const float half = (m_collisionDepth > 0.f ? m_collisionDepth : m_tileSize) * 0.5f;
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::size_t slopeCorners = 0;
    for (const CollisionSlope& slope : shapes.slopes)
    {
        slopeCorners += static_cast<std::size_t>(slope.shape.count);
    }
    vertices.reserve(shapes.boxes.size() * 8 + shapes.walls.size() * 4 + slopeCorners * 2);
    indices.reserve(shapes.boxes.size() * (shapes.outline ? 12 : 36) + shapes.walls.size() * 6 + slopeCorners * 6);
    const auto corner = [&vertices](float x, float y, float z) {
        Vertex vertex;
        vertex.position = {x, y, z};
        vertices.push_back(vertex);
    };
    for (const CollisionBox& box : shapes.boxes)
    {
        const float x0 = static_cast<float>(box.x) * size;
        const float x1 = static_cast<float>(box.x + box.width) * size;
        const float y0 = static_cast<float>(box.y) * size;
        const float y1 = static_cast<float>(box.y + box.height) * size;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        const vector3 corners[8] = {{x0, y0, -half}, {x1, y0, -half}, {x1, y1, -half}, {x0, y1, -half},
                                    {x0, y0, half},  {x1, y0, half},  {x1, y1, half},  {x0, y1, half}};
        for (const vector3& at : corners)
        {
            corner(at.x, at.y, at.z);
        }
        // Each face seen from outside goes round anticlockwise. The first two are the ones
        // across the map's plane, which are all an outline takes of a box.
        static const std::uint32_t faces[36] = {4, 5, 6, 4, 6, 7, 1, 0, 3, 1, 3, 2, 0, 4, 7, 0, 7, 3,
                                                5, 1, 2, 5, 2, 6, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2};
        const int count = shapes.outline ? 12 : 36;
        for (int i = 0; i < count; ++i)
        {
            indices.push_back(base + faces[i]);
        }
    }
    for (const CollisionWall& wall : shapes.walls)
    {
        // The solid is on the left of the way the wall runs, so it is seen from the right.
        const auto base = static_cast<std::uint32_t>(vertices.size());
        corner(wall.ax * size, wall.ay * size, -half);
        corner(wall.bx * size, wall.by * size, -half);
        corner(wall.bx * size, wall.by * size, half);
        corner(wall.ax * size, wall.ay * size, half);
        for (std::uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
        {
            indices.push_back(base + index);
        }
    }
    for (const CollisionSlope& slope : shapes.slopes)
    {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        const auto count = static_cast<std::uint32_t>(slope.shape.count);
        for (float z : {-half, half})
        {
            for (std::uint32_t i = 0; i < count; ++i)
            {
                corner((static_cast<float>(slope.x) + slope.shape.x[i]) * size, (static_cast<float>(slope.y) + slope.shape.y[i]) * size, z);
            }
        }
        for (std::uint32_t i = 1; i + 1 < count; ++i)
        {
            // The face in front, then the one behind, which goes round the other way.
            indices.push_back(base + count);
            indices.push_back(base + count + i);
            indices.push_back(base + count + i + 1);
            indices.push_back(base);
            indices.push_back(base + i + 1);
            indices.push_back(base + i);
        }
    }
    out.clear();
    out.setVertices(std::move(vertices));
    out.setIndices(std::move(indices));
}

void Tilemap::refreshPartBoxes(bool oneWay)
{
    CollisionShapes all;
    collectShapes(oneWay, all);
    // A box goes whole to the part its first cell is in: cut at the parts' edges, a floor
    // would be a row of boxes side by side, and what slides along it catches on each edge.
    // A wall goes whole to the part it begins in, for the same reason.
    std::vector<CollisionShapes> shared(m_parts.size());
    const int across = (m_width + kPartEdge - 1) / kPartEdge;
    const auto partOf = [&](int x, int y) {
        x = std::clamp(x, 0, m_width - 1);
        y = std::clamp(y, 0, m_height - 1);
        const std::size_t index = m_parts.size() == 1 ? 0 : static_cast<std::size_t>((y / kPartEdge) * across + x / kPartEdge);
        return std::min(index, shared.size() - 1);
    };
    for (CollisionShapes& part : shared)
    {
        part.outline = all.outline;
    }
    for (const CollisionBox& box : all.boxes)
    {
        shared[partOf(box.x, box.y)].boxes.push_back(box);
    }
    for (const CollisionWall& wall : all.walls)
    {
        shared[partOf(static_cast<int>(std::floor(wall.ax)), static_cast<int>(std::floor(wall.ay)))].walls.push_back(wall);
    }
    for (const CollisionSlope& slope : all.slopes)
    {
        shared[partOf(slope.x, slope.y)].slopes.push_back(slope);
    }
    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        Part& part = *m_parts[i];
        CollisionShapes& made = oneWay ? part.oneWayShapes : part.solidShapes;
        Mesh& mesh = oneWay ? part.oneWay : part.solid;
        bool& dirty = oneWay ? part.oneWayDirty : part.solidDirty;
        // As it was: the mesh stays, and whoever holds it sees no change.
        const bool same = made == shared[i] && (!dirty || (shared[i].empty() && mesh.indexCount() == 0));
        dirty = false;
        if (same)
        {
            continue;
        }
        buildCollisionMesh(shared[i], mesh);
        made = std::move(shared[i]);
    }
    (oneWay ? m_oneWayPartsStale : m_solidPartsStale) = false;
}

const Mesh& Tilemap::collisionMesh()
{
    if (m_solidMeshDirty)
    {
        CollisionShapes shapes;
        collectShapes(false, shapes);
        buildCollisionMesh(shapes, m_solidMesh);
        m_solidMeshDirty = false;
    }
    return m_solidMesh;
}

const Mesh& Tilemap::oneWayMesh()
{
    if (m_oneWayMeshDirty)
    {
        CollisionShapes shapes;
        collectShapes(true, shapes);
        buildCollisionMesh(shapes, m_oneWayMesh);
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
    const bool slopes = !m_slopes.empty();
    for (int y = std::max(y0, 0); y <= std::min(y1, m_height - 1); ++y)
    {
        for (int x = std::max(x0, 0); x <= std::min(x1, m_width - 1); ++x)
        {
            // Beside the slope under the box's middle line a tile is not in the box's way,
            // as moveBox has it.
            if (solidAt(x, y) && !(slopes && slopeShelters(*this, x, y, at.x)))
            {
                return true;
            }
        }
        // A slope counts where the middle line goes through its solid part.
        TilemapSlopeShape shape;
        const int column = floorCell(at.x, m_tileSize);
        float lo = 0.f;
        float hi = 0.f;
        if (slopes && slopeAt(column, y, shape) &&
            slopeSpan(shape, std::clamp(at.x / m_tileSize - static_cast<float>(column), 0.f, 1.f), lo, hi) &&
            (static_cast<float>(y) + hi) * m_tileSize > at.y - halfHeight + skin &&
            (static_cast<float>(y) + lo) * m_tileSize < at.y + halfHeight - skin)
        {
            return true;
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
    if (!m_slopes.empty())
    {
        return moveBoxOnSlopes(at, moveX, moveY, halfWidth, halfHeight, hitX, hitY);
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

vector3 Tilemap::moveBoxOnSlopes(
    vector3 at, float moveX, float moveY, float halfWidth, float halfHeight, bool* hitX, bool* hitY) const
{
    const float size = m_tileSize;
    const float skin = size * 1.0e-4f;
    // The steepest ground a box is lifted along or keeps to: four up for one across.
    constexpr float kSteepest = 4.f;
    // A slope's solid part under a place across the map, from lo up to hi, in the map's own
    // lengths; and how steep its top is there.
    const auto span = [&](int column, int row, float x, float& lo, float& hi, float* steepness = nullptr) {
        TilemapSlopeShape shape;
        if (!slopeAt(column, row, shape))
        {
            return false;
        }
        const float fx = std::clamp(x / size - static_cast<float>(column), 0.f, 1.f);
        if (!slopeSpan(shape, fx, lo, hi))
        {
            return false;
        }
        if (steepness)
        {
            *steepness = slopeSteepness(shape, fx);
        }
        lo = (static_cast<float>(row) + lo) * size;
        hi = (static_cast<float>(row) + hi) * size;
        return true;
    };
    const auto blockedColumn = [&](int column, float middleX, float middleY) {
        const int y0 = floorCell(middleY - halfHeight + skin, size);
        const int y1 = floorCell(middleY + halfHeight - skin, size);
        for (int y = std::max(y0, 0); y <= std::min(y1, m_height - 1); ++y)
        {
            if (solidAt(column, y) && !slopeShelters(*this, column, y, middleX))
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
            if ((solidAt(x, row) || (comingDown && oneWayAt(x, row))) && !slopeShelters(*this, x, row, middleX))
            {
                return true;
            }
        }
        return false;
    };
    // Puts the foot on the slope under the box's middle line, when it is in one: the slope
    // of `column`, which is the one x is in but at the edge of a cell, where it is the cell
    // the box is leaving. `most` is how far it may be lifted. False when it cannot be there:
    // a slope that comes down into the box, a lift past `most` (a slope's upright side), a
    // lift onto a top steeper than the steepest ground (unless `anyTop`), or no room over
    // the head.
    const auto rest = [&](int column, float x, float& y, float most, bool anyTop) {
        float lifted = 0.f;
        for (int pass = 0; pass < 4; ++pass)
        {
            const float foot = y - halfHeight;
            const float head = y + halfHeight;
            float lift = 0.f;
            float steep = 0.f;
            const int r0 = std::max(floorCell(foot + skin, size), 0);
            const int r1 = std::min(floorCell(head - skin, size), m_height - 1);
            for (int row = r0; row <= r1; ++row)
            {
                float lo = 0.f;
                float hi = 0.f;
                float steepness = 0.f;
                if (!span(column, row, x, lo, hi, &steepness) || hi <= foot + skin || lo >= head - skin)
                {
                    continue;
                }
                if (lo > foot + skin)
                {
                    return false;
                }
                if (hi - foot > lift)
                {
                    lift = hi - foot;
                    steep = steepness;
                }
            }
            if (lift <= 0.f)
            {
                return true;
            }
            // No lift at all onto a top that is too steep: one of a hair at every move
            // would take a box that is pushed at the face up it little by little.
            if (!anyTop && steep > kSteepest * 1.001f)
            {
                return false;
            }
            lifted += lift;
            if (lifted > most)
            {
                return false;
            }
            for (int row = std::max(floorCell(head - skin, size) + 1, 0); row <= std::min(floorCell(head + lift - skin, size), m_height - 1); ++row)
            {
                if (blockedRow(row, x, false))
                {
                    return false;
                }
            }
            y += lift;
        }
        return true;
    };

    float x = at.x;
    float y = at.y;
    // A box that begins in a slope is put on it. One that begins a hair inside a face it
    // could not have gone up is not in the slope: it was stopped against that face, and the
    // place it was left at has come back a hair off (through the node's matrix and back).
    // It is put beside the face again.
    {
        const float hair = skin * 2.f + std::fabs(x) * 2.0e-6f;
        const float little = hair * kSteepest + skin * 4.f;
        float settled = y;
        if (rest(floorCell(x, size), x, settled, little, true))
        {
            y = settled;
        }
        else
        {
            bool beside = false;
            for (const float side : {-hair, hair})
            {
                // Not into a tile that would stop its side.
                const float lead = side < 0.f ? skin - halfWidth : halfWidth - skin;
                const int column = floorCell(x + side + lead, size);
                float besideY = y;
                if (rest(floorCell(x + side, size), x + side, besideY, little, true) &&
                    (column == floorCell(x + lead, size) || column < 0 || column >= m_width || !blockedColumn(column, x + side, besideY)))
                {
                    x += side;
                    y = besideY;
                    beside = true;
                    break;
                }
            }
            if (!beside)
            {
                rest(floorCell(x, size), x, y, 1.0e30f, true);
            }
        }
    }

    // Whether it stands on something as it begins, and how steep that is.
    bool grounded = false;
    float steepBefore = 0.f;
    {
        const float foot = y - halfHeight;
        const int column = floorCell(x, size);
        const int rows[2] = {floorCell(foot + skin, size), floorCell(foot - skin, size)};
        for (int i = 0; i < (rows[0] == rows[1] ? 1 : 2); ++i)
        {
            float lo = 0.f;
            float hi = 0.f;
            float steepness = 0.f;
            if (span(column, rows[i], x, lo, hi, &steepness) && std::fabs(hi - foot) <= skin * 4.f)
            {
                grounded = true;
                steepBefore = std::max(steepBefore, steepness);
            }
        }
        const int under = static_cast<int>(std::lround(foot / size)) - 1;
        if (!grounded && std::fabs(foot - static_cast<float>(under + 1) * size) <= skin * 4.f && under >= 0 && under < m_height)
        {
            grounded = blockedRow(under, x, true);
        }
    }

    // ---- Along x, from one place where something may change to the next: where the box's
    // leading side comes to a column, and where its middle line does.
    const float startX = x;
    bool stoppedX = false;
    if (moveX != 0.f)
    {
        const float target = x + moveX;
        const bool right = moveX > 0.f;
        struct Stop
        {
            float at = 0.f;
            int column = 0;
            bool middle = false;
        };
        // Sorted along the way. The middle line comes to a place before the leading side
        // does, when both come to the same one (a box whose half width is a whole number of
        // tiles): the slope the middle line leaves has lifted the box by the time its side
        // is asked about.
        std::vector<Stop> stops;
        if (right)
        {
            const int lastSide = std::min(floorCell(target + halfWidth - skin, size), m_width - 1);
            for (int column = std::max(floorCell(x + halfWidth - skin, size) + 1, 0); column <= lastSide; ++column)
            {
                stops.push_back({static_cast<float>(column) * size - halfWidth, column, false});
            }
            const int lastMiddle = std::min(floorCell(target, size), m_width - 1);
            for (int column = std::max(floorCell(x, size) + 1, 0); column <= lastMiddle; ++column)
            {
                stops.push_back({static_cast<float>(column) * size, column, true});
            }
            std::stable_sort(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) {
                return a.at < b.at || (a.at == b.at && a.middle && !b.middle);
            });
        }
        else
        {
            const int lastSide = std::max(floorCell(target - halfWidth + skin, size), 0);
            for (int column = std::min(floorCell(x - halfWidth + skin, size) - 1, m_width - 1); column >= lastSide; --column)
            {
                stops.push_back({static_cast<float>(column + 1) * size + halfWidth, column, false});
            }
            const int lastMiddle = std::max(floorCell(target, size), 0);
            for (int column = std::min(floorCell(x, size) - 1, m_width - 1); column >= lastMiddle; --column)
            {
                stops.push_back({static_cast<float>(column + 1) * size, column, true});
            }
            std::stable_sort(stops.begin(), stops.end(), [](const Stop& a, const Stop& b) {
                return a.at > b.at || (a.at == b.at && a.middle && !b.middle);
            });
        }
        // One step to a place of a column, the slope under the foot lifting it. When it
        // cannot be there, as far towards it as it can be.
        const auto step = [&](float to, int column) {
            float lifted = y;
            if (rest(column, to, lifted, std::fabs(to - x) * kSteepest + skin * 4.f, false))
            {
                x = to;
                y = lifted;
                return true;
            }
            float reached = x;
            float reachedY = y;
            float refused = to;
            for (int i = 0; i < 10; ++i)
            {
                const float middle = (reached + refused) * 0.5f;
                float middleY = y;
                if (rest(column, middle, middleY, std::fabs(middle - x) * kSteepest + skin * 4.f, false))
                {
                    reached = middle;
                    reachedY = middleY;
                }
                else
                {
                    refused = middle;
                }
            }
            x = reached;
            y = reachedY;
            return false;
        };
        // Goes on to a place. `leaving` is the column whose slope lifts it, for a place on
        // the edge of that column; the column the way there is in otherwise. The way is
        // taken from one corner of that column's slopes to the next. Between two corners a
        // slope's top is one straight line, so what stops the box is how steep the line is
        // and not how long the step: a fast box stops where a slow one does. And at a
        // corner where a slope begins with an upright face inside its cell, the face is a
        // wall, as its side on the edge of the cell is.
        constexpr int kOwnColumn = -2147483647;
        std::vector<float> cuts;
        const auto advance = [&](float to, int leaving) {
            const int column = leaving == kOwnColumn ? floorCell((x + to) * 0.5f, size) : leaving;
            const float base = static_cast<float>(column) * size;
            const float low = std::min(x, to);
            const float high = std::max(x, to);
            cuts.clear();
            {
                const int r0 = std::max(floorCell(y - halfHeight + skin, size), 0);
                const int r1 = std::min(floorCell(y + halfHeight + (high - low) * kSteepest + skin * 4.f, size), m_height - 1);
                for (int row = r0; row <= r1; ++row)
                {
                    TilemapSlopeShape shape;
                    if (!slopeAt(column, row, shape))
                    {
                        continue;
                    }
                    float faceAt = 0.f;
                    float faceLo = 0.f;
                    float faceHi = 0.f;
                    const bool face = slopeFace(shape, !right, faceAt, faceLo, faceHi);
                    for (int i = 0; i < shape.count; ++i)
                    {
                        const float place = base + shape.x[i] * size;
                        // On the way; or where the way ends, when the slope begins there
                        // with an upright face. A box is never put on a face's own line,
                        // where the slope would lift it its whole height: a side that comes
                        // to a column as the middle line comes to the face (a box as wide
                        // as a tile, and a face half way across its cell) ends there.
                        if ((place > low && place < high) || (place == to && to != x && face && shape.x[i] == faceAt))
                        {
                            cuts.push_back(place);
                        }
                    }
                }
            }
            std::sort(cuts.begin(), cuts.end());
            cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
            if (!right)
            {
                std::reverse(cuts.begin(), cuts.end());
            }
            for (const float cut : cuts)
            {
                // To a hair before the corner.
                const float before = right ? cut - skin : cut + skin;
                if ((right ? before > x : before < x) && !step(before, column))
                {
                    return false;
                }
                const float foot = y - halfHeight;
                const float head = y + halfHeight;
                for (int row = std::max(floorCell(foot + skin, size), 0); row <= std::min(floorCell(head - skin, size), m_height - 1); ++row)
                {
                    TilemapSlopeShape shape;
                    float across = 0.f;
                    float lo = 0.f;
                    float hi = 0.f;
                    if (!slopeAt(column, row, shape) || !slopeFace(shape, !right, across, lo, hi) || base + across * size != cut)
                    {
                        continue;
                    }
                    lo = (static_cast<float>(row) + lo) * size;
                    hi = (static_cast<float>(row) + hi) * size;
                    if (hi > foot + skin && lo < head - skin)
                    {
                        return false;
                    }
                }
            }
            return (right ? to > x : to < x) ? step(to, column) : true;
        };
        for (const Stop& stop : stops)
        {
            if (!stop.middle)
            {
                // The leading side at a column: the tiles of the rows the box is in stop it.
                const bool there = right ? x >= stop.at : x <= stop.at;
                if (!there && !advance(stop.at, kOwnColumn))
                {
                    stoppedX = true;
                    break;
                }
                if (blockedColumn(stop.column, x, y))
                {
                    if (there)
                    {
                        x = stop.at;
                    }
                    stoppedX = true;
                    break;
                }
                continue;
            }
            // The middle line at a column. First to the edge of the cell it leaves, lifted by
            // that cell's slope all it will be: to the very edge, or the foot would be left a
            // hair under the top of the tile the slope leads onto. Then the side of the cell
            // it comes to: a slope that stands there higher than the foot is a wall.
            if (!advance(stop.at, right ? stop.column - 1 : stop.column + 1))
            {
                stoppedX = true;
                break;
            }
            const float foot = y - halfHeight;
            const float head = y + halfHeight;
            bool wall = false;
            for (int row = std::max(floorCell(foot + skin, size), 0); row <= std::min(floorCell(head - skin, size), m_height - 1) && !wall; ++row)
            {
                TilemapSlopeShape shape;
                float lo = 0.f;
                float hi = 0.f;
                if (slopeAt(stop.column, row, shape) && slopeSide(shape, right ? 0 : 1, lo, hi))
                {
                    lo = (static_cast<float>(row) + lo) * size;
                    hi = (static_cast<float>(row) + hi) * size;
                    wall = hi > foot + skin && lo < head - skin;
                }
            }
            if (wall)
            {
                // Still in the cell it was leaving, a hair from the side either way: the
                // place it is left at never reads as one inside the slope.
                x = right ? stop.at - skin : stop.at + skin;
                stoppedX = true;
                break;
            }
            // Into the cell.
            x = right ? stop.at : std::max(target, stop.at - skin);
        }
        if (!stoppedX && x != target && (right ? target > x : target < x))
        {
            stoppedX = !advance(target, kOwnColumn);
        }
    }
    if (hitX)
    {
        *hitX = stoppedX;
    }

    // ---- Along y, from where x left it: the tiles under the whole box or over it, and the
    // slope under the middle of its foot or over the middle of its head.
    float newY = y + moveY;
    bool stoppedY = false;
    const int column = floorCell(x, size);
    if (moveY > 0.f)
    {
        const int last = std::min(floorCell(y + halfHeight + moveY - skin, size), m_height - 1);
        for (int row = std::max(floorCell(y + halfHeight - skin, size) + 1, 0); row <= last; ++row)
        {
            if (blockedRow(row, x, false))
            {
                newY = static_cast<float>(row) * size - halfHeight;
                stoppedY = true;
                break;
            }
        }
        const float head = y + halfHeight;
        for (int row = std::max(floorCell(head - skin, size), 0); row <= std::min(floorCell(newY + halfHeight - skin, size), m_height - 1); ++row)
        {
            float lo = 0.f;
            float hi = 0.f;
            if (span(column, row, x, lo, hi) && lo >= head - skin && lo < newY + halfHeight)
            {
                newY = lo - halfHeight;
                stoppedY = true;
                break;
            }
        }
    }
    else if (moveY < 0.f)
    {
        const int last = std::max(floorCell(y - halfHeight + moveY + skin, size), 0);
        for (int row = std::min(floorCell(y - halfHeight + skin, size) - 1, m_height - 1); row >= last; --row)
        {
            if (blockedRow(row, x, true))
            {
                newY = static_cast<float>(row + 1) * size + halfHeight;
                stoppedY = true;
                break;
            }
        }
        const float foot = y - halfHeight;
        for (int row = std::min(floorCell(foot + skin, size), m_height - 1); row >= std::max(floorCell(newY - halfHeight, size), 0); --row)
        {
            float lo = 0.f;
            float hi = 0.f;
            if (span(column, row, x, lo, hi) && hi <= foot + skin && hi > newY - halfHeight)
            {
                newY = hi + halfHeight;
                stoppedY = true;
                break;
            }
        }
    }

    // ---- A box that stood on the ground and is not going up keeps to ground that falls away
    // under it, as steep as the slope it was on or the one it comes to.
    if (grounded && moveY <= 0.f && !stoppedY)
    {
        const float foot = newY - halfHeight;
        const float across = std::fabs(x - startX);
        const float reach = across * kSteepest + skin * 4.f;
        for (int row = std::min(floorCell(foot + skin, size), m_height - 1); row >= std::max(floorCell(foot - reach - skin, size), 0); --row)
        {
            // The highest thing of this row that is under the foot: the slope under its
            // middle, or the tiles under the box.
            bool found = false;
            float ground = 0.f;
            float steepness = 0.f;
            float lo = 0.f;
            float hi = 0.f;
            float slopeSteep = 0.f;
            if (span(column, row, x, lo, hi, &slopeSteep) && hi <= foot + skin)
            {
                found = true;
                ground = hi;
                steepness = slopeSteep;
            }
            const float top = static_cast<float>(row + 1) * size;
            if (top <= foot + skin && (!found || top > ground) && blockedRow(row, x, true))
            {
                found = true;
                ground = top;
                steepness = 0.f;
            }
            if (!found)
            {
                continue;
            }
            // Ground it already stands on, with nothing to come down, is no stop.
            const float gap = foot - ground;
            if (gap <= across * std::min(std::max(steepBefore, steepness), kSteepest) + skin * 4.f && (moveY < 0.f || gap > skin))
            {
                newY = ground + halfHeight;
                stoppedY = true;
            }
            break;
        }
    }
    if (hitY)
    {
        *hitY = stoppedY;
    }
    at.x = x;
    at.y = newY;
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
        if (!layerVisible(layer))
        {
            continue;
        }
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
    // One that is not visible leaves nothing.
    for (int layer = 0; layer < layerCount(); ++layer)
    {
        if (!layerVisible(layer))
        {
            continue;
        }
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
