#include "MostlyHarmless/Navigation.h"

#include "MostlyHarmless/Jobs.h"
#include "MostlyHarmless/Log.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

namespace mh
{
namespace
{

// The side of a tile, in cells. A tile is built on its own, so a large level is many small
// jobs and no one of them runs into Detour's limit of points in a tile.
constexpr int kTileCells = 64;
// Bits of a polygon's reference that say which tile and which polygon (the rest is a salt).
constexpr int kRefBits = 22;
constexpr int kMaxTileBits = 14;
// The most cells a side: a mistyped size would take all the memory.
constexpr int kMaxMeshCells = 16384;
// Polygons a path may cross, and points it may have.
constexpr int kMaxPathPolys = 2048;
constexpr int kMaxPathPoints = 512;
constexpr unsigned short kWalkFlag = 1;

// Recast's objects are freed by their own calls: these hold one until the scope ends.
struct HeightfieldHold
{
    rcHeightfield* p = rcAllocHeightfield();
    ~HeightfieldHold() { rcFreeHeightField(p); }
};
struct CompactHold
{
    rcCompactHeightfield* p = rcAllocCompactHeightfield();
    ~CompactHold() { rcFreeCompactHeightfield(p); }
};
struct ContourHold
{
    rcContourSet* p = rcAllocContourSet();
    ~ContourHold() { rcFreeContourSet(p); }
};
struct PolyHold
{
    rcPolyMesh* p = rcAllocPolyMesh();
    ~PolyHold() { rcFreePolyMesh(p); }
};
struct DetailHold
{
    rcPolyMeshDetail* p = rcAllocPolyMeshDetail();
    ~DetailHold() { rcFreePolyMeshDetail(p); }
};

float usable(float value, float low, float high, float fallback)
{
    if (!(value >= low))
    {
        return value < low ? low : fallback;
    }
    return value > high ? high : value;
}

} // namespace

struct NavMesh::Impl
{
    dtNavMesh* mesh = nullptr;
    dtNavMeshQuery* query = nullptr;
    dtQueryFilter filter;
    // What it was built with, kept for rebuild.
    NavMeshSettings settings;
    float bmin[3] = {0.f, 0.f, 0.f};
    float bmax[3] = {0.f, 0.f, 0.f};
    int tileCells = kTileCells;
    int tilesX = 0;
    int tilesZ = 0;
    int polyBits = 0;
    std::vector<NavMeshLink> links;
    std::vector<NavMeshArea> areas;
    // The cost of each area id from 1 up (0 is no floor, RC_WALKABLE_AREA plain floor).
    std::vector<float> costs;
    // A path's working memory.
    mutable std::vector<dtPolyRef> polys;
    // How many polygons of floor the tiles have, counted when it is first asked after the
    // tiles changed: -1 until then. Whoever asks whether there is a floor asks often.
    mutable int polygons = -1;

    ~Impl() { release(); }

    void release()
    {
        dtFreeNavMeshQuery(query);
        dtFreeNavMesh(mesh);
        query = nullptr;
        mesh = nullptr;
        polygons = -1;
        tilesX = 0;
        tilesZ = 0;
        links.clear();
        areas.clear();
        costs.clear();
    }

    int count(bool ofPolygons) const
    {
        if (ofPolygons && polygons >= 0)
        {
            return polygons;
        }
        int total = 0;
        const dtNavMesh* built = mesh;
        for (int t = 0; built && t < built->getMaxTiles(); ++t)
        {
            const dtMeshTile* tile = built->getTile(t);
            if (tile && tile->header)
            {
                // The polygons of the floor: those after them stand for the links.
                total += ofPolygons ? tile->header->offMeshBase : 1;
            }
        }
        if (ofPolygons)
        {
            polygons = total;
        }
        return total;
    }

    bool ready() const { return mesh && query; }

    int walkableRadius() const { return std::max(0, static_cast<int>(std::ceil(settings.agentRadius / settings.cellSize))); }
    int border() const { return walkableRadius() + 3; }
    float tileSide() const { return static_cast<float>(tileCells) * settings.cellSize; }

    unsigned char areaOf(float cost) const
    {
        if (!(cost > 0.f))
        {
            return RC_NULL_AREA;
        }
        for (std::size_t i = 0; i < costs.size(); ++i)
        {
            if (costs[i] == cost)
            {
                return static_cast<unsigned char>(i + 1u);
            }
        }
        return RC_WALKABLE_AREA;
    }

    // A tile's data for Detour, from the triangles that touch it. Null when the tile has no
    // floor. Called from several threads at once: it changes nothing of the mesh.
    unsigned char* tileData(const std::vector<vector3>& triangles, const std::vector<int>& mine, int tx, int tz, int& dataSize) const
    {
        dataSize = 0;
        if (mine.empty())
        {
            return nullptr;
        }
        const float cs = settings.cellSize;
        const float ch = settings.cellHeight;
        const int walkableHeight = std::max(1, static_cast<int>(std::ceil(settings.agentHeight / ch)));
        const int walkableClimb = std::max(0, static_cast<int>(std::floor(settings.stepHeight / ch)));
        const int edge = border();
        const float reach = static_cast<float>(edge) * cs;
        const float side = tileSide();

        rcConfig config;
        std::memset(&config, 0, sizeof(config));
        config.cs = cs;
        config.ch = ch;
        config.walkableSlopeAngle = settings.maxSlope;
        config.walkableHeight = walkableHeight;
        config.walkableClimb = walkableClimb;
        config.walkableRadius = walkableRadius();
        config.maxEdgeLen = static_cast<int>(12.f / cs);
        config.maxSimplificationError = 1.3f;
        config.minRegionArea = 8 * 8;
        config.mergeRegionArea = 20 * 20;
        config.maxVertsPerPoly = DT_VERTS_PER_POLYGON;
        config.tileSize = tileCells;
        config.borderSize = edge;
        config.width = tileCells + edge * 2;
        config.height = tileCells + edge * 2;
        config.detailSampleDist = cs * 6.f;
        config.detailSampleMaxError = ch;
        config.bmin[0] = bmin[0] + static_cast<float>(tx) * side - reach;
        config.bmin[1] = bmin[1];
        config.bmin[2] = bmin[2] + static_cast<float>(tz) * side - reach;
        config.bmax[0] = bmin[0] + static_cast<float>(tx + 1) * side + reach;
        config.bmax[1] = bmax[1];
        config.bmax[2] = bmin[2] + static_cast<float>(tz + 1) * side + reach;

        // What a triangle is: floor where it is level enough, an obstacle where not.
        const float level = std::cos(settings.maxSlope * 0.0174532925f);
        std::vector<float> corners;
        std::vector<unsigned char> kinds;
        corners.reserve(mine.size() * 9u);
        kinds.reserve(mine.size());
        for (const int index : mine)
        {
            const vector3& a = triangles[static_cast<std::size_t>(index) * 3u];
            const vector3& b = triangles[static_cast<std::size_t>(index) * 3u + 1u];
            const vector3& c = triangles[static_cast<std::size_t>(index) * 3u + 2u];
            for (const vector3* corner : {&a, &b, &c})
            {
                corners.push_back(corner->x);
                corners.push_back(corner->y);
                corners.push_back(corner->z);
            }
            const vector3 e0 = b - a;
            const vector3 e1 = c - a;
            const vector3 normal{e0.y * e1.z - e0.z * e1.y, e0.z * e1.x - e0.x * e1.z, e0.x * e1.y - e0.y * e1.x};
            const float length = normal.length();
            kinds.push_back(length > 1e-12f && normal.y / length > level ? RC_WALKABLE_AREA : RC_NULL_AREA);
        }

        rcContext context(false);
        HeightfieldHold solid;
        CompactHold compact;
        ContourHold contours;
        PolyHold made;
        DetailHold detail;
        if (!solid.p || !compact.p || !contours.p || !made.p || !detail.p)
        {
            return nullptr;
        }
        if (!rcCreateHeightfield(&context, *solid.p, config.width, config.height, config.bmin, config.bmax, cs, ch) ||
            !rcRasterizeTriangles(&context, corners.data(), kinds.data(), static_cast<int>(mine.size()), *solid.p, walkableClimb))
        {
            return nullptr;
        }
        rcFilterLowHangingWalkableObstacles(&context, walkableClimb, *solid.p);
        rcFilterLedgeSpans(&context, walkableHeight, walkableClimb, *solid.p);
        rcFilterWalkableLowHeightSpans(&context, walkableHeight, *solid.p);
        if (!rcBuildCompactHeightfield(&context, walkableHeight, walkableClimb, *solid.p, *compact.p) ||
            !rcErodeWalkableArea(&context, config.walkableRadius, *compact.p))
        {
            return nullptr;
        }
        for (const NavMeshArea& area : areas)
        {
            float outline[12];
            for (int i = 0; i < 4; ++i)
            {
                outline[i * 3] = area.corners[i].x;
                outline[i * 3 + 1] = area.low;
                outline[i * 3 + 2] = area.corners[i].z;
            }
            rcMarkConvexPolyArea(&context, outline, 4, area.low, area.high, areaOf(area.cost), *compact.p);
        }
        if (!rcBuildDistanceField(&context, *compact.p) ||
            !rcBuildRegions(&context, *compact.p, edge, config.minRegionArea, config.mergeRegionArea) ||
            !rcBuildContours(&context, *compact.p, config.maxSimplificationError, config.maxEdgeLen, *contours.p) ||
            contours.p->nconts == 0 ||
            !rcBuildPolyMesh(&context, *contours.p, config.maxVertsPerPoly, *made.p) ||
            !rcBuildPolyMeshDetail(&context, *made.p, *compact.p, config.detailSampleDist, config.detailSampleMaxError, *detail.p))
        {
            return nullptr;
        }
        if (made.p->npolys == 0)
        {
            return nullptr;
        }
        if (made.p->nverts >= 0xffff || made.p->npolys + static_cast<int>(links.size()) > (1 << polyBits))
        {
            logError("NavMesh: tile %d, %d has too many polygons (%d) and is left out", tx, tz, made.p->npolys);
            return nullptr;
        }
        for (int i = 0; i < made.p->npolys; ++i)
        {
            made.p->flags[i] = made.p->areas[i] != RC_NULL_AREA ? kWalkFlag : 0;
        }
        // Every link is offered to every tile: Detour keeps those that start in it.
        std::vector<float> linkEnds;
        std::vector<float> linkRadius;
        std::vector<unsigned char> linkWays;
        std::vector<unsigned char> linkAreas;
        std::vector<unsigned short> linkFlags;
        std::vector<unsigned int> linkIds;
        for (std::size_t i = 0; i < links.size(); ++i)
        {
            const NavMeshLink& link = links[i];
            for (const float value : {link.from.x, link.from.y, link.from.z, link.to.x, link.to.y, link.to.z})
            {
                linkEnds.push_back(value);
            }
            linkRadius.push_back(std::max(0.05f, link.radius));
            linkWays.push_back(link.bothWays ? static_cast<unsigned char>(DT_OFFMESH_CON_BIDIR) : static_cast<unsigned char>(0));
            linkAreas.push_back(RC_WALKABLE_AREA);
            linkFlags.push_back(kWalkFlag);
            linkIds.push_back(static_cast<unsigned int>(i));
        }
        dtNavMeshCreateParams params;
        std::memset(&params, 0, sizeof(params));
        params.verts = made.p->verts;
        params.vertCount = made.p->nverts;
        params.polys = made.p->polys;
        params.polyAreas = made.p->areas;
        params.polyFlags = made.p->flags;
        params.polyCount = made.p->npolys;
        params.nvp = made.p->nvp;
        params.detailMeshes = detail.p->meshes;
        params.detailVerts = detail.p->verts;
        params.detailVertsCount = detail.p->nverts;
        params.detailTris = detail.p->tris;
        params.detailTriCount = detail.p->ntris;
        if (!links.empty())
        {
            params.offMeshConVerts = linkEnds.data();
            params.offMeshConRad = linkRadius.data();
            params.offMeshConDir = linkWays.data();
            params.offMeshConAreas = linkAreas.data();
            params.offMeshConFlags = linkFlags.data();
            params.offMeshConUserID = linkIds.data();
            params.offMeshConCount = static_cast<int>(links.size());
        }
        params.walkableHeight = settings.agentHeight;
        params.walkableRadius = settings.agentRadius;
        params.walkableClimb = settings.stepHeight;
        params.tileX = tx;
        params.tileY = tz;
        params.tileLayer = 0;
        rcVcopy(params.bmin, made.p->bmin);
        rcVcopy(params.bmax, made.p->bmax);
        params.cs = cs;
        params.ch = ch;
        params.buildBvTree = true;
        unsigned char* data = nullptr;
        if (!dtCreateNavMeshData(&params, &data, &dataSize))
        {
            dataSize = 0;
            return nullptr;
        }
        return data;
    }

    // Builds the tiles from (x0, z0) to (x1, z1), each in place of what was there. The
    // tiles are worked out on the job threads and put into the mesh here, one after another.
    void buildTiles(const std::vector<vector3>& triangles, int x0, int z0, int x1, int z1)
    {
        x0 = std::max(0, x0);
        z0 = std::max(0, z0);
        x1 = std::min(tilesX - 1, x1);
        z1 = std::min(tilesZ - 1, z1);
        if (x1 < x0 || z1 < z0)
        {
            return;
        }
        const int across = x1 - x0 + 1;
        const int deep = z1 - z0 + 1;
        const float side = tileSide();
        const float reach = static_cast<float>(border()) * settings.cellSize;
        // The triangles each tile has a part of, its border counted.
        std::vector<std::vector<int>> perTile(static_cast<std::size_t>(across) * static_cast<std::size_t>(deep));
        const int triangleCount = static_cast<int>(triangles.size() / 3u);
        for (int i = 0; i < triangleCount; ++i)
        {
            const vector3* corner = &triangles[static_cast<std::size_t>(i) * 3u];
            const float lowX = std::min({corner[0].x, corner[1].x, corner[2].x}) - reach;
            const float highX = std::max({corner[0].x, corner[1].x, corner[2].x}) + reach;
            const float lowZ = std::min({corner[0].z, corner[1].z, corner[2].z}) - reach;
            const float highZ = std::max({corner[0].z, corner[1].z, corner[2].z}) + reach;
            const int tx0 = std::max(x0, static_cast<int>(std::floor((lowX - bmin[0]) / side)));
            const int tx1 = std::min(x1, static_cast<int>(std::floor((highX - bmin[0]) / side)));
            const int tz0 = std::max(z0, static_cast<int>(std::floor((lowZ - bmin[2]) / side)));
            const int tz1 = std::min(z1, static_cast<int>(std::floor((highZ - bmin[2]) / side)));
            for (int z = tz0; z <= tz1; ++z)
            {
                for (int x = tx0; x <= tx1; ++x)
                {
                    perTile[static_cast<std::size_t>(z - z0) * static_cast<std::size_t>(across) + static_cast<std::size_t>(x - x0)].push_back(i);
                }
            }
        }
        struct Made
        {
            unsigned char* data = nullptr;
            int size = 0;
        };
        std::vector<Made> made(perTile.size());
        parallelFor(static_cast<std::uint32_t>(perTile.size()), 1, [&](std::uint32_t begin, std::uint32_t end, unsigned) {
            for (std::uint32_t i = begin; i < end; ++i)
            {
                const int tx = x0 + static_cast<int>(i % static_cast<std::uint32_t>(across));
                const int tz = z0 + static_cast<int>(i / static_cast<std::uint32_t>(across));
                made[i].data = tileData(triangles, perTile[i], tx, tz, made[i].size);
            }
        });
        // The tiles change: their polygons are counted again when next asked.
        polygons = -1;
        for (std::size_t i = 0; i < made.size(); ++i)
        {
            const int tx = x0 + static_cast<int>(i % static_cast<std::size_t>(across));
            const int tz = z0 + static_cast<int>(i / static_cast<std::size_t>(across));
            if (const dtTileRef old = mesh->getTileRefAt(tx, tz, 0))
            {
                mesh->removeTile(old, nullptr, nullptr);
            }
            if (made[i].data && dtStatusFailed(mesh->addTile(made[i].data, made[i].size, DT_TILE_FREE_DATA, 0, nullptr)))
            {
                dtFree(made[i].data);
            }
        }
    }

    // The polygon nearest a point and the point on it.
    dtPolyRef locate(const vector3& at, float reach, float reachUp, float* on, bool* over = nullptr) const
    {
        const float centre[3] = {at.x, at.y, at.z};
        const float extents[3] = {reach, reachUp, reach};
        dtPolyRef ref = 0;
        bool isOver = false;
        if (dtStatusFailed(query->findNearestPoly(centre, extents, &filter, &ref, on, &isOver)))
        {
            return 0;
        }
        if (over)
        {
            *over = isOver;
        }
        return ref;
    }
};

NavMesh::NavMesh() : m_impl(std::make_unique<Impl>()) {}

NavMesh::~NavMesh() = default;

void NavMesh::clear()
{
    m_impl->release();
}

bool NavMesh::empty() const
{
    return !m_impl->ready() || m_impl->count(true) == 0;
}

int NavMesh::polygonCount() const
{
    return m_impl->count(true);
}

int NavMesh::tileCount() const
{
    return m_impl->count(false);
}

float NavMesh::rebuildMargin() const
{
    return m_impl->mesh ? static_cast<float>(m_impl->border()) * m_impl->settings.cellSize : 0.f;
}

bool NavMesh::build(
    const std::vector<vector3>& triangles,
    const vector3& boxMin,
    const vector3& boxMax,
    const NavMeshSettings& asked,
    const std::vector<NavMeshLink>& links,
    const std::vector<NavMeshArea>& areas)
{
    clear();
    if (triangles.size() < 3u || !(boxMax.x > boxMin.x) || !(boxMax.y > boxMin.y) || !(boxMax.z > boxMin.z))
    {
        return false;
    }
    Impl& impl = *m_impl;
    NavMeshSettings settings = asked;
    settings.cellSize = usable(settings.cellSize, 0.02f, 100.f, 0.2f);
    settings.cellHeight = usable(settings.cellHeight, 0.02f, 100.f, 0.1f);
    settings.agentRadius = usable(settings.agentRadius, 0.f, 100.f, 0.4f);
    settings.agentHeight = usable(settings.agentHeight, 0.05f, 100.f, 1.8f);
    settings.stepHeight = usable(settings.stepHeight, 0.f, 100.f, 0.4f);
    settings.maxSlope = usable(settings.maxSlope, 0.f, 89.f, 45.f);

    impl.bmin[0] = boxMin.x;
    impl.bmin[1] = boxMin.y;
    impl.bmin[2] = boxMin.z;
    impl.bmax[0] = boxMax.x;
    impl.bmax[1] = boxMax.y;
    impl.bmax[2] = boxMax.z;
    int gridWidth = 0;
    int gridHeight = 0;
    rcCalcGridSize(impl.bmin, impl.bmax, settings.cellSize, &gridWidth, &gridHeight);
    while (gridWidth > kMaxMeshCells || gridHeight > kMaxMeshCells)
    {
        logError(
            "NavMesh: %d x %d cells is more than %d a side; the cell size is doubled",
            gridWidth, gridHeight, kMaxMeshCells);
        settings.cellSize *= 2.f;
        rcCalcGridSize(impl.bmin, impl.bmax, settings.cellSize, &gridWidth, &gridHeight);
    }
    impl.settings = settings;

    // Tiles few enough for the bits their number has in a reference.
    impl.tileCells = kTileCells;
    impl.tilesX = (gridWidth + impl.tileCells - 1) / impl.tileCells;
    impl.tilesZ = (gridHeight + impl.tileCells - 1) / impl.tileCells;
    while (impl.tilesX * impl.tilesZ > (1 << kMaxTileBits))
    {
        impl.tileCells *= 2;
        impl.tilesX = (gridWidth + impl.tileCells - 1) / impl.tileCells;
        impl.tilesZ = (gridHeight + impl.tileCells - 1) / impl.tileCells;
    }
    int tileBits = 1;
    while ((1 << tileBits) < impl.tilesX * impl.tilesZ)
    {
        ++tileBits;
    }
    impl.polyBits = kRefBits - tileBits;

    impl.links = links;
    impl.areas = areas;
    for (const NavMeshArea& area : areas)
    {
        // An id for each cost that is not plain floor's; past 60 of them the rest are plain.
        if (area.cost > 0.f && area.cost != 1.f && impl.costs.size() < 60u &&
            std::find(impl.costs.begin(), impl.costs.end(), area.cost) == impl.costs.end())
        {
            impl.costs.push_back(area.cost);
        }
    }

    impl.mesh = dtAllocNavMesh();
    if (!impl.mesh)
    {
        return false;
    }
    dtNavMeshParams meshParams;
    std::memset(&meshParams, 0, sizeof(meshParams));
    rcVcopy(meshParams.orig, impl.bmin);
    meshParams.tileWidth = impl.tileSide();
    meshParams.tileHeight = impl.tileSide();
    meshParams.maxTiles = 1 << tileBits;
    meshParams.maxPolys = 1 << impl.polyBits;
    if (dtStatusFailed(impl.mesh->init(&meshParams)))
    {
        clear();
        return false;
    }
    impl.buildTiles(triangles, 0, 0, impl.tilesX - 1, impl.tilesZ - 1);
    if (impl.count(true) == 0)
    {
        clear();
        return false;
    }
    impl.query = dtAllocNavMeshQuery();
    if (!impl.query || dtStatusFailed(impl.query->init(impl.mesh, 4096)))
    {
        clear();
        return false;
    }
    impl.filter.setIncludeFlags(kWalkFlag);
    impl.filter.setExcludeFlags(0);
    for (std::size_t i = 0; i < impl.costs.size(); ++i)
    {
        impl.filter.setAreaCost(static_cast<int>(i) + 1, impl.costs[i]);
    }
    return true;
}

bool NavMesh::rebuild(const std::vector<vector3>& triangles, const vector3& boxMin, const vector3& boxMax)
{
    Impl& impl = *m_impl;
    if (!impl.mesh || !impl.query)
    {
        return false;
    }
    // Every tile whose floor the box can change: those it touches, grown by what a wall
    // wears the floor back.
    const float side = impl.tileSide();
    const float reach = rebuildMargin();
    impl.buildTiles(
        triangles,
        static_cast<int>(std::floor((std::min(boxMin.x, boxMax.x) - reach - impl.bmin[0]) / side)),
        static_cast<int>(std::floor((std::min(boxMin.z, boxMax.z) - reach - impl.bmin[2]) / side)),
        static_cast<int>(std::floor((std::max(boxMin.x, boxMax.x) + reach - impl.bmin[0]) / side)),
        static_cast<int>(std::floor((std::max(boxMin.z, boxMax.z) + reach - impl.bmin[2]) / side)));
    return true;
}

bool NavMesh::nearest(const vector3& at, vector3& out, float reach, float reachUp) const
{
    if (empty())
    {
        return false;
    }
    float on[3] = {at.x, at.y, at.z};
    if (m_impl->locate(at, reach, reachUp, on) == 0)
    {
        return false;
    }
    out = vector3{on[0], on[1], on[2]};
    return true;
}

bool NavMesh::floorAt(const vector3& at, float& y, float reachUp) const
{
    if (empty())
    {
        return false;
    }
    float on[3] = {at.x, at.y, at.z};
    bool over = false;
    if (m_impl->locate(at, 0.05f, reachUp, on, &over) == 0 || !over)
    {
        return false;
    }
    y = on[1];
    return true;
}

bool NavMesh::lineClear(const vector3& from, const vector3& to) const
{
    if (empty())
    {
        return false;
    }
    // Whoever asks may stand a little off the floor's edge, pushed there by a crowd.
    float start[3] = {from.x, from.y, from.z};
    const dtPolyRef ref = m_impl->locate(from, 0.5f, 1.5f, start);
    if (ref == 0)
    {
        return false;
    }
    const float end[3] = {to.x, start[1], to.z};
    float t = 0.f;
    float normal[3];
    dtPolyRef crossed[64];
    int count = 0;
    if (dtStatusFailed(m_impl->query->raycast(ref, start, end, &m_impl->filter, &t, normal, crossed, &count, 64)))
    {
        return false;
    }
    return t >= 1.f;
}

bool NavMesh::findPath(const vector3& from, const vector3& to, std::vector<vector3>& out, std::vector<std::uint8_t>* links) const
{
    out.clear();
    if (links)
    {
        links->clear();
    }
    if (empty())
    {
        return false;
    }
    const Impl& impl = *m_impl;
    float start[3];
    float end[3];
    const dtPolyRef startRef = impl.locate(from, 3.f, 2.f, start);
    const dtPolyRef endRef = impl.locate(to, 3.f, 2.f, end);
    if (startRef == 0 || endRef == 0)
    {
        return false;
    }
    impl.polys.resize(static_cast<std::size_t>(kMaxPathPolys));
    int polyCount = 0;
    const dtStatus status =
        impl.query->findPath(startRef, endRef, start, end, &impl.filter, impl.polys.data(), &polyCount, kMaxPathPolys);
    // A path that stops short of the goal's polygon is no way there.
    if (dtStatusFailed(status) || polyCount == 0 || impl.polys[static_cast<std::size_t>(polyCount) - 1u] != endRef)
    {
        return false;
    }
    float points[kMaxPathPoints * 3];
    unsigned char flags[kMaxPathPoints];
    int pointCount = 0;
    if (dtStatusFailed(impl.query->findStraightPath(
            start, end, impl.polys.data(), polyCount, points, flags, nullptr, &pointCount, kMaxPathPoints)) ||
        pointCount == 0)
    {
        return false;
    }
    // The first point is where it starts: the path is what comes after.
    for (int i = 1; i < pointCount; ++i)
    {
        out.push_back(vector3{points[i * 3], points[i * 3 + 1], points[i * 3 + 2]});
        if (links)
        {
            // Detour marks where a link starts: the point after it is its far end.
            links->push_back((flags[i - 1] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) != 0 ? 1 : 0);
        }
    }
    if (out.empty())
    {
        out.push_back(vector3{end[0], end[1], end[2]});
        if (links)
        {
            links->push_back(0);
        }
    }
    return true;
}

bool NavMesh::findPath(
    const vector3& from,
    const vector3& to,
    std::vector<vector3>& out,
    const std::vector<NavObstacle>& closed,
    float clearance) const
{
    out.clear();
    std::vector<vector3> straight;
    if (!findPath(from, to, straight))
    {
        return false;
    }
    const float room = std::max(0.f, clearance);
    // How near the middle of a circle the line from a to b passes, on the floor.
    const auto passes = [](const vector3& a, const vector3& b, const vector3& middle) {
        const float dx = b.x - a.x;
        const float dz = b.z - a.z;
        const float lengthSq = dx * dx + dz * dz;
        float t = lengthSq > 1e-8f ? ((middle.x - a.x) * dx + (middle.z - a.z) * dz) / lengthSq : 0.f;
        t = std::clamp(t, 0.f, 1.f);
        const float px = a.x + dx * t - middle.x;
        const float pz = a.z + dz * t - middle.z;
        return std::sqrt(px * px + pz * pz);
    };
    // The first thing the path runs into, if any. Whoever asks may touch one already: only
    // what is ahead of the first stretch counts as in the way then.
    const auto blocker = [&](const std::vector<vector3>& path, const vector3& first) -> const NavObstacle* {
        vector3 a = first;
        for (const vector3& b : path)
        {
            const NavObstacle* hit = nullptr;
            float best = FLT_MAX;
            for (const NavObstacle& obstacle : closed)
            {
                const float reach = std::max(0.f, obstacle.radius) + room;
                const float ax = obstacle.position.x - a.x;
                const float az = obstacle.position.z - a.z;
                const float along = ax * (b.x - a.x) + az * (b.z - a.z);
                if (std::fabs(obstacle.position.y - a.y) < 2.5f && along > 0.f && passes(a, b, obstacle.position) < reach &&
                    ax * ax + az * az < best)
                {
                    best = ax * ax + az * az;
                    hit = &obstacle;
                }
            }
            if (hit)
            {
                return hit;
            }
            a = b;
        }
        return nullptr;
    };
    const NavObstacle* inWay = blocker(straight, from);
    if (!inWay)
    {
        out = std::move(straight);
        return true;
    }
    // Round it: a point to either side, far enough out to pass, then on from there. The
    // shorter of the two that work.
    const float toX = inWay->position.x - from.x;
    const float toZ = inWay->position.z - from.z;
    const float apart = std::sqrt(toX * toX + toZ * toZ);
    if (apart < 1e-4f)
    {
        return false;
    }
    const float side = std::max(0.f, inWay->radius) + room + 0.3f;
    float bestLength = FLT_MAX;
    for (const float sign : {1.f, -1.f})
    {
        const vector3 aim{
            inWay->position.x - toZ / apart * side * sign,
            inWay->position.y,
            inWay->position.z + toX / apart * side * sign};
        vector3 beside;
        if (!nearest(aim, beside, 0.3f, 1.5f) || !lineClear(from, beside))
        {
            continue;
        }
        bool free = true;
        for (const NavObstacle& obstacle : closed)
        {
            const float dx = obstacle.position.x - beside.x;
            const float dz = obstacle.position.z - beside.z;
            const float reach = std::max(0.f, obstacle.radius) + room;
            free = free && (&obstacle == inWay || dx * dx + dz * dz >= reach * reach);
        }
        std::vector<vector3> rest;
        if (!free || !findPath(beside, to, rest) || blocker(rest, beside))
        {
            continue;
        }
        float length = (beside - from).length();
        vector3 previous = beside;
        for (const vector3& point : rest)
        {
            length += (point - previous).length();
            previous = point;
        }
        if (length < bestLength)
        {
            bestLength = length;
            out.clear();
            out.push_back(beside);
            out.insert(out.end(), rest.begin(), rest.end());
        }
    }
    return !out.empty();
}

void NavMesh::outline(std::vector<vector3>& out, std::vector<vector3>* border) const
{
    if (empty())
    {
        return;
    }
    const dtNavMesh& mesh = *m_impl->mesh;
    for (int t = 0; t < mesh.getMaxTiles(); ++t)
    {
        const dtMeshTile* tile = mesh.getTile(t);
        if (!tile || !tile->header)
        {
            continue;
        }
        for (int p = 0; p < tile->header->polyCount; ++p)
        {
            const dtPoly& poly = tile->polys[p];
            if (poly.getType() != DT_POLYTYPE_GROUND)
            {
                continue;
            }
            for (int v = 0; v < poly.vertCount; ++v)
            {
                const float* a = &tile->verts[poly.verts[v] * 3];
                const float* b = &tile->verts[poly.verts[(v + 1) % poly.vertCount] * 3];
                // A side no polygon is across, in this tile or the next.
                const bool edge = poly.neis[v] == 0;
                std::vector<vector3>& lines = edge && border ? *border : out;
                // Each shared side once: from the polygon with the lower number.
                if (!edge && (poly.neis[v] & DT_EXT_LINK) == 0 && static_cast<int>(poly.neis[v]) - 1 < p)
                {
                    continue;
                }
                lines.push_back(vector3{a[0], a[1], a[2]});
                lines.push_back(vector3{b[0], b[1], b[2]});
            }
        }
    }
}

} // namespace mh
