#include "MostlyHarmless/Rubble.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mh
{
namespace
{

// The most pieces that begin in one frame: the rest wait for the next.
constexpr std::size_t kNewPerFrame = 4096;
// Metres of height a count of the heap is.
constexpr float kHeapUnit = 0.001f;
// Rubble lies looser than the solid it was: what a piece adds to its heap for what it holds.
constexpr float kHeapLoose = 1.6f;
// The most cells of the map of the ground along a side.
constexpr int kMapSide = 256;
// The heap as ground (Rubble::setHeapSolid). How far one ground stands over another before
// it is a wall to it and not a slope: the least step of rubble_step.
constexpr float kHeapStep = 0.6f;
// How far under the ground it lies on the foot of the heap ends: under it, so that the
// ground itself is what is stood on there.
constexpr float kHeapSkirt = 0.03f;
// Seconds from one reading of the heap to the next, and how many frames a reading is
// waited for before it is given up.
constexpr float kHeapReadSeconds = 0.2f;
constexpr int kHeapReadFrames = 240;
// The steepest the heap's ground is taken to stand, metres up for a metre along: rubble
// slides off what is steeper than 0.7, and a piece that came to rest adds its own height.
constexpr float kHeapSlope = 1.f;

std::uint64_t mix(std::uint64_t seed, std::uint64_t value)
{
    seed = (seed ^ value) * 0x9E3779B97F4A7C15ull;
    return seed ^ (seed >> 32);
}

} // namespace

Rubble::Rubble()
{
    setCapacity(m_capacity);
}

Rubble::~Rubble()
{
    releaseGpu();
    dropHeapSheets();
}

void Rubble::setCapacity(int pieces)
{
    const int wanted = std::clamp(pieces, 1024, 262144);
    // Rounded up, so that the runs are never more than kRuns: the list the GPU is sent each
    // frame has room for that many.
    m_runSize = std::max((wanted + kRuns - 1) / kRuns, 8);
    m_capacity = m_runSize * std::max(wanted / m_runSize, 1);
    releaseGpu();
    clear();
}

void Rubble::startRuns()
{
    const std::size_t runs = static_cast<std::size_t>(std::max(m_capacity / std::max(m_runSize, 1), 1));
    m_runs.assign(runs, Run{});
    m_runTimes.assign(runs, 0u);
    m_shapeRuns.clear();
    m_shapeOver.clear();
    m_nextTaken = 0;
    m_freeRuns = static_cast<int>(runs);
}

void Rubble::clear()
{
    startRuns();
    m_new.clear();
    m_newTimes.clear();
    m_newHead = 0;
    m_emptied.clear();
    m_clearGpu = m_pieces != 0;
    m_sinceSpawn = 1.0e9f;
    ++m_stillStamp;
    // No piece, no heap: its ground goes now, not when the GPU has been told.
    heapStartsAgain();
}

void Rubble::startOver()
{
    releaseGpu();
    clear();
    m_shapes.clear();
    m_shared.clear();
    m_shapeRuns.clear();
    m_shapeOver.clear();
    m_regionSet = false;
    m_mapStale = true;
    m_mapWidth = 0;
    m_mapDepth = 0;
    m_heights.clear();
    m_low = {};
    m_high = {};
    m_floor = 0.f;
    m_spawned = 0;
    m_pendingDt = 0.f;
    // The floors were of what stood in that scene.
    m_floorBoxes.clear();
    m_floorTops.clear();
}

void Rubble::releaseGpu()
{
    // The pieces are in those buffers: with them go the places they had and whatever was
    // waiting for one. Before there is any buffer nothing has a place there yet.
    const bool held = m_pieces != 0;
    if (m_compute)
    {
        for (std::uint32_t* buffer : {&m_pieces, &m_records, &m_newBuffer, &m_heightBuffer, &m_heapBuffer, &m_floorBuffer})
        {
            if (*buffer != 0)
            {
                m_compute->destroyBuffer(*buffer);
            }
            *buffer = 0;
        }
    }
    m_pieces = m_records = m_newBuffer = m_heightBuffer = m_heapBuffer = m_floorBuffer = 0;
    // The floors are written again with the buffer that holds them.
    m_floorCells = 0;
    m_floorsStale = true;
    m_compute = nullptr;
    m_mapCells = 0;
    m_clearGpu = false;
    // A reading that was on its way was that renderer's.
    m_heapTicket = 0;
    if (held)
    {
        startRuns();
        m_new.clear();
        m_newTimes.clear();
        m_newHead = 0;
        m_emptied.clear();
        heapStartsAgain();
    }
}

// ---- The heap as ground.

void Rubble::setHeapSolid(bool solid)
{
    if (m_heapSolid == solid)
    {
        return;
    }
    m_heapSolid = solid;
    if (!solid)
    {
        dropHeapSheets();
        m_heapRead.clear();
        m_heapPending = false;
        m_heapAll = false;
        return;
    }
    // Whatever lies there already is read at the next frame.
    m_heapChanged = true;
    m_heapSince = 1.0e9f;
}

void Rubble::setHeapLayer(std::uint32_t layer)
{
    if (layer == 0 || layer == m_heapLayer)
    {
        return;
    }
    m_heapLayer = layer;
    // A sheet keeps the layer it was made on: they are made again.
    if (heapSheets() > 0)
    {
        dropHeapSheets();
        m_heapAll = true;
        m_heapPending = !m_heapRead.empty();
    }
}

bool Rubble::isHeap(std::uint32_t compound) const
{
    if (compound == 0)
    {
        return false;
    }
    for (const HeapSheet& sheet : m_heapSheets)
    {
        if (sheet.compound == compound)
        {
            return true;
        }
    }
    return false;
}

int Rubble::heapSheets() const
{
    int count = 0;
    for (const HeapSheet& sheet : m_heapSheets)
    {
        count += sheet.compound != 0 ? 1 : 0;
    }
    return count;
}

void Rubble::dropHeapSheets(bool lowered)
{
    const bool world = m_world && !m_worldAlive.expired();
    for (HeapSheet& sheet : m_heapSheets)
    {
        if (sheet.compound != 0 && world && m_world->compoundAlive(sheet.compound))
        {
            m_world->destroyCompound(sheet.compound);
            // What rested on it has nothing under it now.
            heapWentDown(sheet.low, sheet.high, lowered);
        }
        sheet = HeapSheet{};
    }
    std::fill(m_heapMadeOf.begin(), m_heapMadeOf.end(), 0.f);
}

void Rubble::heapWentDown(const vector3& low, const vector3& high, bool keep)
{
    const vector3 margin{std::max(m_cell, 0.5f), 0.5f, std::max(m_cell, 0.5f)};
    const vector3 from = low - margin;
    const vector3 to = high + margin;
    if (m_world && !m_worldAlive.expired())
    {
        m_world->wakeBodiesInBox(from, to);
    }
    if (!keep)
    {
        return;
    }
    // Nobody may ever ask: past a few, one box round them all.
    if (m_heapLowered.size() >= 32)
    {
        std::pair<vector3, vector3> all = m_heapLowered.front();
        for (const auto& box : m_heapLowered)
        {
            all.first = {std::min(all.first.x, box.first.x), std::min(all.first.y, box.first.y), std::min(all.first.z, box.first.z)};
            all.second = {std::max(all.second.x, box.second.x), std::max(all.second.y, box.second.y), std::max(all.second.z, box.second.z)};
        }
        m_heapLowered.assign(1, all);
    }
    m_heapLowered.emplace_back(from, to);
}

bool Rubble::takeHeapLowered(std::vector<std::pair<vector3, vector3>>& boxes)
{
    boxes.clear();
    boxes.swap(m_heapLowered);
    return !boxes.empty();
}

void Rubble::leaveWorld()
{
    if (heapSheets() > 0)
    {
        // The heap is as high as it was and is ground again with the world: the chunks of
        // a destructible that lie on it stay as they lie, and no box is kept for them.
        dropHeapSheets(false);
        // Every sheet, from the heap as it was last read, when there is a world again.
        m_heapAll = true;
        m_heapPending = m_heapSolid && !m_heapRead.empty();
    }
}

bool Rubble::heapSlopes(int x, int z, int dx, int dz) const
{
    // Never on a map of cells so small that fifty degrees is under a step.
    const float steepest = 1.2f * m_cell;
    if (steepest <= kHeapStep)
    {
        return false;
    }
    const auto ground = [this](int cx, int cz) {
        cx = std::clamp(cx, 0, m_mapWidth - 1);
        cz = std::clamp(cz, 0, m_mapDepth - 1);
        return m_heights[static_cast<std::size_t>(cz) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(cx)];
    };
    const float here = ground(x, z);
    const float there = ground(x + dx, z + dz);
    if (std::fabs(there - here) > steepest * std::sqrt(static_cast<float>(dx * dx + dz * dz)))
    {
        return false;
    }
    // Going on the same way behind the first cell or beyond the second: a wall and an edge
    // do neither.
    const float behind = ground(x - dx, z - dz);
    const float beyond = ground(x + 2 * dx, z + 2 * dz);
    return std::min(std::fabs(there - 2.f * here + behind), std::fabs(beyond - 2.f * there + here)) <= kHeapStep;
}

void Rubble::heapStartsAgain()
{
    dropHeapSheets();
    m_heapSheets.clear();
    m_heapSheetsWide = 0;
    m_heapRead.clear();
    m_heapLevel.clear();
    m_heapMadeOf.clear();
    // A reading on its way is of the heap that was.
    ++m_heapEpoch;
    m_heapPending = false;
    m_heapAll = false;
    m_heapChanged = m_heapSolid;
}

void Rubble::takeHeap(GpuCompute* compute)
{
    if (m_heapTicket == 0 || !compute || compute != m_compute)
    {
        return;
    }
    if (m_heapArriving.empty() ||
        !compute->takeReadback(m_heapTicket, m_heapArriving.data(), m_heapArriving.size() * sizeof(std::uint32_t)))
    {
        // One that never comes (its buffer went first) is asked for again.
        if (m_heapArriving.empty() || ++m_heapTicketAge > kHeapReadFrames)
        {
            m_heapTicket = 0;
            m_heapChanged = m_heapSolid;
        }
        return;
    }
    m_heapTicket = 0;
    if (m_heapTicketEpoch == m_heapEpoch && m_heapSolid)
    {
        m_heapRead.swap(m_heapArriving);
        m_heapPending = true;
    }
}

// How deep the rubble of each cell lies, from what the GPU counted. The count of a cell is
// what came to rest in it, and pieces that came to rest in one frame all lie at the height
// the heap had then: the count stands over them, a spike that nothing is seen of (the pieces
// that come after slide off it). So a cell is taken no steeper over the cells round it than
// rubble lies, and no higher than all eight of them. Cells whose own ground is more than a
// step apart are not set against each other: that is a wall, not a slope of the heap.
void Rubble::levelHeap()
{
    const std::size_t cells = static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth);
    m_heapLevel.assign(cells, 0.f);
    // Where there is any rubble, and one cell round it.
    int fromX = m_mapWidth;
    int toX = -1;
    int fromZ = m_mapDepth;
    int toZ = -1;
    for (int z = 0; z < m_mapDepth; ++z)
    {
        for (int x = 0; x < m_mapWidth; ++x)
        {
            const std::size_t at = static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x);
            if (m_heapRead[at] != 0u)
            {
                m_heapLevel[at] = static_cast<float>(m_heapRead[at]) * kHeapUnit;
                fromX = std::min(fromX, x);
                toX = std::max(toX, x);
                fromZ = std::min(fromZ, z);
                toZ = std::max(toZ, z);
            }
        }
    }
    if (toX < 0)
    {
        return;
    }
    fromX = std::max(fromX - 1, 0);
    fromZ = std::max(fromZ - 1, 0);
    toX = std::min(toX + 1, m_mapWidth - 1);
    toZ = std::min(toZ + 1, m_mapDepth - 1);
    const auto index = [this](int x, int z) { return static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x); };
    // A cell against one beside it: no more than the slope over it.
    const auto against = [&](int x, int z, int dx, int dz) {
        const int nx = x + dx;
        const int nz = z + dz;
        if (nx < fromX || nz < fromZ || nx > toX || nz > toZ)
        {
            return;
        }
        const std::size_t own = index(x, z);
        const std::size_t there = index(nx, nz);
        if (m_heapLevel[own] <= 0.f || (std::fabs(m_heights[own] - m_heights[there]) > kHeapStep && !heapSlopes(x, z, dx, dz)))
        {
            return;
        }
        const float along = (dx != 0 && dz != 0 ? 1.41421356f : 1.f) * m_cell;
        const float most = m_heights[there] + m_heapLevel[there] + kHeapSlope * along - m_heights[own];
        if (m_heapLevel[own] > most)
        {
            m_heapLevel[own] = std::max(most, 0.f);
        }
    };
    // Down the map and back up it, twice: a limit that comes from far away gets there.
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int z = fromZ; z <= toZ; ++z)
        {
            for (int x = fromX; x <= toX; ++x)
            {
                against(x, z, -1, 0);
                against(x, z, -1, -1);
                against(x, z, 0, -1);
                against(x, z, 1, -1);
            }
        }
        for (int z = toZ; z >= fromZ; --z)
        {
            for (int x = toX; x >= fromX; --x)
            {
                against(x, z, 1, 0);
                against(x, z, 1, 1);
                against(x, z, 0, 1);
                against(x, z, -1, 1);
            }
        }
    }
    // No cell over all eight round it: each against the heap as it was before this pass.
    const std::vector<float> before = m_heapLevel;
    for (int z = fromZ; z <= toZ; ++z)
    {
        for (int x = fromX; x <= toX; ++x)
        {
            const std::size_t own = index(x, z);
            if (before[own] <= 0.f)
            {
                continue;
            }
            bool any = false;
            float highest = 0.f;
            for (int d = 0; d < 9; ++d)
            {
                const int nx = x + d % 3 - 1;
                const int nz = z + d / 3 - 1;
                if (d == 4 || nx < 0 || nz < 0 || nx >= m_mapWidth || nz >= m_mapDepth)
                {
                    continue;
                }
                const std::size_t there = index(nx, nz);
                if (std::fabs(m_heights[own] - m_heights[there]) > kHeapStep && !heapSlopes(x, z, nx - x, nz - z))
                {
                    continue;
                }
                const float top = m_heights[there] + before[there];
                highest = any ? std::max(highest, top) : top;
                any = true;
            }
            if (any && m_heights[own] + before[own] > highest)
            {
                m_heapLevel[own] = std::max(highest - m_heights[own], 0.f);
            }
        }
    }
}

// What a cell of the map is to the heap's ground: nothing, the heap itself (its top), the
// foot of a heap beside it (just under the ground the cell has), or a wall to a heap that
// lies more than a step under the cell's ground, into which that heap runs level. floor is
// the ground the heap lies on there: what is far under it is not in the heap.
Rubble::HeapKind Rubble::heapVertex(int x, int z, float& height, float& floor) const
{
    height = 0.f;
    floor = -1.0e30f;
    if (x < 0 || z < 0 || x >= m_mapWidth || z >= m_mapDepth)
    {
        return HeapKind::None;
    }
    const std::size_t own = static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x);
    const float base = m_heights[own];
    const float lies = m_heapLevel[own];
    floor = base;
    bool walled = false;
    bool beside = false;
    float level = 0.f;
    float lowest = base;
    for (int dz = -1; dz <= 1; ++dz)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int nx = x + dx;
            const int nz = z + dz;
            if ((dx == 0 && dz == 0) || nx < 0 || nz < 0 || nx >= m_mapWidth || nz >= m_mapDepth)
            {
                continue;
            }
            const std::size_t there = static_cast<std::size_t>(nz) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(nx);
            const float theirLies = m_heapLevel[there];
            if (theirLies < kHeapSolidHeight)
            {
                continue;
            }
            const float theirBase = m_heights[there];
            const float theirTop = theirBase + theirLies;
            // On a map of large cells a hillside rises more than a step from a cell to the
            // next, and is no wall: the heap on it has its foot up and down the hill.
            if (base - theirTop > kHeapStep && !heapSlopes(x, z, dx, dz))
            {
                level = walled ? std::max(level, theirTop) : theirTop;
                lowest = std::min(lowest, theirBase);
                walled = true;
            }
            else if (base >= theirBase - kHeapStep || heapSlopes(x, z, dx, dz))
            {
                beside = true;
            }
        }
    }
    if (walled)
    {
        height = level;
        floor = lowest;
        return HeapKind::Wall;
    }
    if (lies >= kHeapSolidHeight)
    {
        height = base + lies;
        return HeapKind::Ground;
    }
    if (beside)
    {
        height = base - kHeapSkirt;
        return HeapKind::Foot;
    }
    return HeapKind::None;
}

void Rubble::makeHeapSheet(std::size_t index)
{
    if (!m_world || m_heapSheetsWide <= 0 || index >= m_heapSheets.size())
    {
        return;
    }
    const int side = kHeapTile + 1;
    const int firstX = static_cast<int>(index % static_cast<std::size_t>(m_heapSheetsWide)) * kHeapTile;
    const int firstZ = static_cast<int>(index / static_cast<std::size_t>(m_heapSheetsWide)) * kHeapTile;
    std::vector<float> heights(static_cast<std::size_t>(side) * static_cast<std::size_t>(side), kNoHeight);
    std::vector<float> floors(heights.size(), -1.0e30f);
    for (int j = 0; j < side; ++j)
    {
        for (int i = 0; i < side; ++i)
        {
            const std::size_t at = static_cast<std::size_t>(j) * static_cast<std::size_t>(side) + static_cast<std::size_t>(i);
            float height = 0.f;
            HeapKind kind = heapVertex(firstX + i, firstZ + j, height, floors[at]);
            if (kind == HeapKind::Ground || kind == HeapKind::Foot)
            {
                // Up on something a lower heap runs level into, right beside where it does:
                // a sheet from the one height to the other would be a wall of nothing in the
                // way. It ends here instead.
                for (int d = 0; d < 9 && kind != HeapKind::None; ++d)
                {
                    float theirs = 0.f;
                    float theirFloor = 0.f;
                    if (d != 4 && heapVertex(firstX + i + d % 3 - 1, firstZ + j + d / 3 - 1, theirs, theirFloor) == HeapKind::Wall &&
                        height - theirs > kHeapStep)
                    {
                        kind = HeapKind::None;
                    }
                }
            }
            if (kind != HeapKind::None)
            {
                heights[at] = height;
            }
        }
    }
    // Ground is a triangle of three heights: a sheet with none is no sheet.
    bool any = false;
    const vector3 origin{m_low.x + (static_cast<float>(firstX) + 0.5f) * m_cell, 0.f, m_low.z + (static_cast<float>(firstZ) + 0.5f) * m_cell};
    // The box round the heights that are ground.
    vector3 low;
    vector3 high;
    bool anyHeight = false;
    for (int j = 0; j < side; ++j)
    {
        for (int i = 0; i < side; ++i)
        {
            const float here = heights[static_cast<std::size_t>(j) * static_cast<std::size_t>(side) + static_cast<std::size_t>(i)];
            if (here == kNoHeight)
            {
                continue;
            }
            const vector3 at{origin.x + static_cast<float>(i) * m_cell, here, origin.z + static_cast<float>(j) * m_cell};
            low = anyHeight ? vector3{std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)} : at;
            high = anyHeight ? vector3{std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)} : at;
            anyHeight = true;
            if (i + 1 < side && j + 1 < side &&
                heights[static_cast<std::size_t>(j + 1) * static_cast<std::size_t>(side) + static_cast<std::size_t>(i + 1)] != kNoHeight &&
                (heights[static_cast<std::size_t>(j) * static_cast<std::size_t>(side) + static_cast<std::size_t>(i + 1)] != kNoHeight ||
                 heights[static_cast<std::size_t>(j + 1) * static_cast<std::size_t>(side) + static_cast<std::size_t>(i)] != kNoHeight))
            {
                any = true;
            }
        }
    }
    HeapSheet& sheet = m_heapSheets[index];
    const bool had = sheet.compound != 0 && m_world->compoundAlive(sheet.compound);
    if (!any)
    {
        if (had)
        {
            m_world->destroyCompound(sheet.compound);
            heapWentDown(sheet.low, sheet.high);
        }
        sheet = HeapSheet{};
        return;
    }
    if (had && sheet.heights == heights)
    {
        return;
    }
    // Lower anywhere than it was: what rests there has to wake to come down with it. The
    // box round the heights that went down, from where they are now up to where they were.
    bool lower = false;
    vector3 downLow;
    vector3 downHigh;
    if (had && sheet.heights.size() == heights.size())
    {
        for (std::size_t k = 0; k < heights.size(); ++k)
        {
            const float was = sheet.heights[k];
            if (was == kNoHeight || (heights[k] != kNoHeight && heights[k] >= was - 1.0e-3f))
            {
                continue;
            }
            const float x = origin.x + static_cast<float>(k % static_cast<std::size_t>(side)) * m_cell;
            const float z = origin.z + static_cast<float>(k / static_cast<std::size_t>(side)) * m_cell;
            const float now = heights[k] != kNoHeight ? heights[k] : was;
            downLow = lower ? vector3{std::min(downLow.x, x), std::min(downLow.y, now), std::min(downLow.z, z)} : vector3{x, now, z};
            downHigh = lower ? vector3{std::max(downHigh.x, x), std::max(downHigh.y, was), std::max(downHigh.z, z)} : vector3{x, was, z};
            lower = true;
        }
    }
    if (!had || !m_world->setHeightSheet(sheet.compound, heights.data()))
    {
        if (had)
        {
            m_world->destroyCompound(sheet.compound);
        }
        HeightSheetDesc desc;
        desc.origin = origin;
        desc.spacing = m_cell;
        desc.heights = heights.data();
        desc.side = side;
        desc.layer = m_heapLayer;
        desc.owner = m_heapOwner;
        sheet.compound = m_world->createHeightSheet(desc);
        if (sheet.compound == 0)
        {
            sheet = HeapSheet{};
            return;
        }
    }
    ++m_heapMade;
    sheet.heights = std::move(heights);
    sheet.low = low;
    sheet.high = high;
    // Whoever the heap rose round stands on it now.
    m_world->liftOntoHeightSheet(sheet.compound, floors.data());
    if (lower)
    {
        heapWentDown(downLow, downHigh);
    }
}

void Rubble::settleHeap(PhysicsWorld* physics, Node* owner)
{
    if (!m_heapSolid || !physics)
    {
        // No world this time (the scene's physics is off): the sheets go, and are made
        // again when it is back.
        leaveWorld();
        return;
    }
    if (m_world != physics || m_worldAlive.expired() || m_heapOwner != owner)
    {
        // Another world, or another node to answer for the heap: the sheets are made there.
        dropHeapSheets();
        m_world = physics;
        m_worldAlive = physics->softBodyOwner();
        m_heapOwner = owner;
        m_heapAll = true;
        m_heapPending = m_heapPending || !m_heapRead.empty();
    }
    // A sheet the world let go of by itself (PhysicsWorld::reset) is made again.
    for (HeapSheet& sheet : m_heapSheets)
    {
        if (sheet.compound != 0 && !m_world->compoundAlive(sheet.compound))
        {
            sheet = HeapSheet{};
            m_heapAll = true;
            m_heapPending = m_heapPending || !m_heapRead.empty();
        }
    }
    if (!m_heapPending)
    {
        return;
    }
    m_heapPending = false;
    const std::size_t cells = static_cast<std::size_t>(std::max(m_mapWidth, 0)) * static_cast<std::size_t>(std::max(m_mapDepth, 0));
    if (m_mapWidth < 2 || m_mapDepth < 2 || m_heights.size() != cells * 2 || m_heapRead.size() != cells)
    {
        return;
    }
    levelHeap();
    if (m_heapMadeOf.size() != cells)
    {
        m_heapMadeOf.assign(cells, 0.f);
        m_heapAll = true;
    }
    const int wide = (m_mapWidth - 1 + kHeapTile - 1) / kHeapTile;
    const int deep = (m_mapDepth - 1 + kHeapTile - 1) / kHeapTile;
    if (m_heapSheets.size() != static_cast<std::size_t>(wide) * static_cast<std::size_t>(deep) || m_heapSheetsWide != wide)
    {
        dropHeapSheets();
        m_heapSheets.assign(static_cast<std::size_t>(wide) * static_cast<std::size_t>(deep), HeapSheet{});
        m_heapSheetsWide = wide;
        m_heapAll = true;
    }
    for (int tz = 0; tz < deep; ++tz)
    {
        for (int tx = 0; tx < wide; ++tx)
        {
            // A height of a sheet goes by the cells round it, and by the cells round those.
            bool changed = m_heapAll;
            const int fromX = std::max(tx * kHeapTile - 2, 0);
            const int toX = std::min(tx * kHeapTile + kHeapTile + 2, m_mapWidth - 1);
            const int fromZ = std::max(tz * kHeapTile - 2, 0);
            const int toZ = std::min(tz * kHeapTile + kHeapTile + 2, m_mapDepth - 1);
            for (int z = fromZ; z <= toZ && !changed; ++z)
            {
                const std::size_t row = static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth);
                changed = !std::equal(
                    m_heapLevel.begin() + static_cast<std::ptrdiff_t>(row + static_cast<std::size_t>(fromX)),
                    m_heapLevel.begin() + static_cast<std::ptrdiff_t>(row + static_cast<std::size_t>(toX) + 1),
                    m_heapMadeOf.begin() + static_cast<std::ptrdiff_t>(row + static_cast<std::size_t>(fromX)));
            }
            if (changed)
            {
                makeHeapSheet(static_cast<std::size_t>(tz) * static_cast<std::size_t>(wide) + static_cast<std::size_t>(tx));
            }
        }
    }
    m_heapMadeOf = m_heapLevel;
    m_heapAll = false;
}

int Rubble::placesTaken() const
{
    int taken = 0;
    for (const Run& run : m_runs)
    {
        taken += run.used;
    }
    return taken;
}

int Rubble::addShape(const RubbleShape& shape)
{
    if (!shape.mesh || shape.ranges.empty())
    {
        return -1;
    }
    for (std::size_t i = 0; i < m_shapes.size(); ++i)
    {
        if (m_shapes[i].mesh == shape.mesh && m_shapes[i].ranges[0].offset == shape.ranges[0].offset &&
            m_shapes[i].ranges.size() == shape.ranges.size())
        {
            return static_cast<int>(i);
        }
    }
    m_shapes.push_back(shape);
    return static_cast<int>(m_shapes.size()) - 1;
}

const RubbleShape* Rubble::shape(int index) const
{
    return index >= 0 && index < shapeCount() ? &m_shapes[static_cast<std::size_t>(index)] : nullptr;
}

const std::vector<int>* Rubble::sharedShapes(const std::string& name) const
{
    const auto found = m_shared.find(name);
    return found != m_shared.end() ? &found->second : nullptr;
}

void Rubble::shareShapes(const std::string& name, std::vector<int> shapes)
{
    m_shared[name] = std::move(shapes);
}

// A run nobody has for a shape that needs one more: the run after its last, when that keeps
// its runs in one row; else the first run of a row nobody has any of, where it can grow; else
// any. -1 when every run is taken.
int Rubble::freeRunFor(int shape) const
{
    const int runs = runCount();
    const std::vector<int>& mine = m_shapeRuns[static_cast<std::size_t>(shape)];
    if (!mine.empty())
    {
        const int after = mine.back() + 1;
        if (after < runs && after % kRunsInRow != 0 && m_runs[static_cast<std::size_t>(after)].shape < 0)
        {
            return after;
        }
    }
    int any = -1;
    for (int row = 0; row < runs; row += kRunsInRow)
    {
        bool whole = true;
        for (int i = row; i < std::min(row + kRunsInRow, runs); ++i)
        {
            if (m_runs[static_cast<std::size_t>(i)].shape < 0)
            {
                any = any < 0 ? i : any;
            }
            else
            {
                whole = false;
            }
        }
        if (whole)
        {
            return row;
        }
    }
    return any;
}

int Rubble::slotFor(int shape)
{
    // The shape's last run while it has room; or a run nobody has; or, with every run taken,
    // one of the shape's own, whose oldest piece gives its place; or, for a shape with no
    // run, the run that has been another shape's the longest.
    if (m_shapeRuns.size() < m_shapes.size())
    {
        m_shapeRuns.resize(m_shapes.size());
        m_shapeOver.resize(m_shapes.size(), 0);
    }
    std::vector<int>& mine = m_shapeRuns[static_cast<std::size_t>(shape)];
    if (!mine.empty())
    {
        Run& last = m_runs[static_cast<std::size_t>(mine.back())];
        if (last.used < m_runSize)
        {
            last.stamp = m_spawned;
            return mine.back() * m_runSize + last.used++;
        }
    }
    const int free = m_freeRuns > 0 ? freeRunFor(shape) : -1;
    if (free >= 0)
    {
        Run& run = m_runs[static_cast<std::size_t>(free)];
        run = Run{};
        run.shape = shape;
        run.used = 1;
        run.stamp = m_spawned;
        mine.push_back(free);
        --m_freeRuns;
        return free * m_runSize;
    }
    if (!mine.empty())
    {
        // Its runs are full: its pieces give way in the order they came, a run at a time.
        int& over = m_shapeOver[static_cast<std::size_t>(shape)];
        over = over % static_cast<int>(mine.size());
        const int index = mine[static_cast<std::size_t>(over)];
        Run& run = m_runs[static_cast<std::size_t>(index)];
        const int slot = index * m_runSize + run.next;
        run.next = (run.next + 1) % m_runSize;
        run.stamp = m_spawned;
        if (run.next == 0)
        {
            ++over;
        }
        return slot;
    }
    const int runs = runCount();
    if (runs <= 0)
    {
        return -1;
    }
    // Another shape's run: its pieces go, all of them, before this one comes. The GPU
    // empties the run in one go (submit), and those of its pieces that were still waiting
    // are known by the run's number of times and never sent. The runs are taken in turn, so
    // the one taken has been its shape's longer than any other has been anyone's.
    const int taken = m_nextTaken % runs;
    m_nextTaken = (taken + 1) % runs;
    Run& run = m_runs[static_cast<std::size_t>(taken)];
    if (run.shape >= 0 && static_cast<std::size_t>(run.shape) < m_shapeRuns.size())
    {
        std::vector<int>& theirs = m_shapeRuns[static_cast<std::size_t>(run.shape)];
        theirs.erase(std::remove(theirs.begin(), theirs.end(), taken), theirs.end());
        m_shapeOver[static_cast<std::size_t>(run.shape)] = 0;
    }
    run = Run{};
    run.shape = shape;
    run.used = 1;
    run.stamp = m_spawned;
    mine.push_back(taken);
    ++m_runTimes[static_cast<std::size_t>(taken)];
    if (std::find(m_emptied.begin(), m_emptied.end(), taken) == m_emptied.end())
    {
        m_emptied.push_back(taken);
    }
    return taken * m_runSize;
}

void Rubble::spawn(int shape, const Matrix4& world, const vector3& velocity, const vector3& spin)
{
    if (shape < 0 || shape >= shapeCount())
    {
        return;
    }
    const RubbleShape& form = m_shapes[static_cast<std::size_t>(shape)];
    const MeshInstance placed = meshInstanceFrom(world);
    const float scale = std::cbrt(std::max(std::fabs(placed.scale.x * placed.scale.y * placed.scale.z), 1.0e-12f));
    const vector3 half = form.halfExtents;
    const float thin = std::min(half.x, std::min(half.y, half.z));
    const float wide = std::max(half.x, std::max(half.y, half.z));
    ++m_spawned;
    const int slot = slotFor(shape);
    if (slot < 0)
    {
        return;
    }
    NewPiece made{};
    const float* m = world.m;
    const vector3 middle{
        m[0] * form.centre.x + m[4] * form.centre.y + m[8] * form.centre.z + m[12],
        m[1] * form.centre.x + m[5] * form.centre.y + m[9] * form.centre.z + m[13],
        m[2] * form.centre.x + m[6] * form.centre.y + m[10] * form.centre.z + m[14]};
    made.piece.position[0] = middle.x;
    made.piece.position[1] = middle.y;
    made.piece.position[2] = middle.z;
    made.piece.position[3] = 1.f;
    made.piece.rotation[0] = placed.rotation.x;
    made.piece.rotation[1] = placed.rotation.y;
    made.piece.rotation[2] = placed.rotation.z;
    made.piece.rotation[3] = placed.rotation.w;
    made.piece.velocity[0] = velocity.x;
    made.piece.velocity[1] = velocity.y;
    made.piece.velocity[2] = velocity.z;
    // It lies on its flat side more often than it stands on its edge.
    made.piece.velocity[3] = scale * std::max(thin, 0.3f * wide);
    made.piece.spin[0] = spin.x;
    made.piece.spin[1] = spin.y;
    made.piece.spin[2] = spin.z;
    made.piece.spin[3] = 0.f;
    made.piece.centre[0] = form.centre.x;
    made.piece.centre[1] = form.centre.y;
    made.piece.centre[2] = form.centre.z;
    made.piece.centre[3] = scale;
    const float holds = form.volume > 0.f ? form.volume : 4.f * half.x * half.y * half.z;
    made.piece.extra[0] = holds * scale * scale * scale * kHeapLoose;
    made.slot[0] = static_cast<std::uint32_t>(slot);
    m_new.push_back(made);
    const std::size_t run = static_cast<std::size_t>(slot / m_runSize);
    m_newTimes.push_back(run < m_runTimes.size() ? m_runTimes[run] : 0u);
    m_sinceSpawn = 0.f;
    ++m_stillStamp;
}

void Rubble::setRegion(const vector3& low, const vector3& high)
{
    // The map covers the box taken out to a grid of 16 m, and only ever grows: a destructible
    // that comes, goes or moves inside it leaves the map, and the heap on it, as they are.
    constexpr float kGrid = 16.f;
    vector3 from{std::floor(low.x / kGrid) * kGrid, std::floor(low.y / kGrid) * kGrid, std::floor(low.z / kGrid) * kGrid};
    vector3 to{std::ceil(high.x / kGrid) * kGrid, std::ceil(high.y / kGrid) * kGrid, std::ceil(high.z / kGrid) * kGrid};
    if (m_regionSet)
    {
        from = {std::min(from.x, m_low.x), std::min(from.y, m_low.y), std::min(from.z, m_low.z)};
        to = {std::max(to.x, m_high.x), std::max(to.y, m_high.y), std::max(to.z, m_high.z)};
        if (from.x == m_low.x && from.y == m_low.y && from.z == m_low.z && to.x == m_high.x && to.y == m_high.y && to.z == m_high.z)
        {
            return;
        }
    }
    m_low = from;
    m_high = to;
    m_regionSet = true;
    m_mapStale = true;
}

void Rubble::setFloor(float height)
{
    if (height == height)
    {
        m_floor = height;
    }
}

void Rubble::setFloors(std::vector<RubbleFloor> floors)
{
    m_floorBoxes = std::move(floors);
    m_floorsStale = true;
}

void Rubble::layFloors()
{
    // On the map: kFloors heights for each cell, far under the map where there is none. With
    // no map, or no floor, one cell of none.
    const bool mapped = !m_heights.empty() && !m_floorBoxes.empty() && m_mapWidth > 0 && m_mapDepth > 0;
    const std::size_t cells = mapped ? static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth) : 1;
    const float none = (m_heights.empty() ? m_floor : m_low.y) - 2000.f;
    m_floorTops.assign(cells * static_cast<std::size_t>(kFloors), none);
    if (!mapped)
    {
        return;
    }
    // Two tops closer than this are one floor: a wall's top under the slab that lies on it,
    // or two slabs side by side that meet inside a cell.
    constexpr float kSame = 0.3f;
    // Nine points of a cell, its middle and eight toward its sides: a floor holds a piece
    // anywhere in the cell only where it is under all of them. The eight are no further
    // from the middle than a small cell's are: in a place so large that its cells are
    // metres wide, a slab would otherwise hold nothing but where it covers such a cell whole.
    constexpr std::uint16_t kWhole = 0x1FF;
    constexpr float kToward = 0.4f;
    const float toward = std::min(kToward * m_cell, 0.2f);
    // Two floors side by side are one where they meet: a gap of a few centimetres between
    // two planks, with a point of a cell over it, is not a hole in the floor.
    constexpr float kGap = 0.03f;
    struct Part
    {
        std::uint32_t cell = 0;
        float top = 0.f;
        std::uint16_t covers = 0;
    };
    std::vector<Part> parts;
    for (const RubbleFloor& box : m_floorBoxes)
    {
        // Its two sides as the axes of the rectangle: a point is in it where it is no
        // further than one along each.
        const float across = box.ax * box.bz - box.az * box.bx;
        const float reachX = std::fabs(box.ax) + std::fabs(box.bx) + kGap;
        const float reachZ = std::fabs(box.az) + std::fabs(box.bz) + kGap;
        const float lengthA = std::sqrt(box.ax * box.ax + box.az * box.az);
        const float lengthB = std::sqrt(box.bx * box.bx + box.bz * box.bz);
        if (!std::isfinite(box.top) || !std::isfinite(box.x) || !std::isfinite(box.z) || !std::isfinite(across) || !std::isfinite(reachX) ||
            !std::isfinite(reachZ) || std::fabs(across) < 1.0e-8f || lengthA < 1.0e-6f || lengthB < 1.0e-6f)
        {
            continue;
        }
        // How far along each side a point may be and still be on the floor: to its end, and
        // the gap past it.
        const float limitA = 1.0001f + kGap / lengthA;
        const float limitB = 1.0001f + kGap / lengthB;
        const int x0 = std::max(static_cast<int>(std::floor((box.x - reachX - m_low.x) / m_cell)), 0);
        const int x1 = std::min(static_cast<int>(std::floor((box.x + reachX - m_low.x) / m_cell)), m_mapWidth - 1);
        const int z0 = std::max(static_cast<int>(std::floor((box.z - reachZ - m_low.z) / m_cell)), 0);
        const int z1 = std::min(static_cast<int>(std::floor((box.z + reachZ - m_low.z) / m_cell)), m_mapDepth - 1);
        for (int z = z0; z <= z1; ++z)
        {
            for (int x = x0; x <= x1; ++x)
            {
                std::uint16_t covers = 0;
                for (int point = 0; point < 9; ++point)
                {
                    const float px = m_low.x + (static_cast<float>(x) + 0.5f) * m_cell + static_cast<float>(point % 3 - 1) * toward - box.x;
                    const float pz = m_low.z + (static_cast<float>(z) + 0.5f) * m_cell + static_cast<float>(point / 3 - 1) * toward - box.z;
                    const float alongA = (px * box.bz - pz * box.bx) / across;
                    const float alongB = (box.ax * pz - box.az * px) / across;
                    if (std::fabs(alongA) <= limitA && std::fabs(alongB) <= limitB)
                    {
                        covers = static_cast<std::uint16_t>(covers | (1u << point));
                    }
                }
                if (covers != 0)
                {
                    Part part;
                    part.cell = static_cast<std::uint32_t>(z) * static_cast<std::uint32_t>(m_mapWidth) + static_cast<std::uint32_t>(x);
                    part.top = box.top;
                    part.covers = covers;
                    parts.push_back(part);
                }
            }
        }
    }
    // By cell, from the lowest top up: those of one height together make one floor.
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.cell != b.cell ? a.cell < b.cell : a.top < b.top; });
    for (std::size_t first = 0; first < parts.size();)
    {
        const std::uint32_t cell = parts[first].cell;
        // Less than a step over the ground it is no floor: the ground takes the piece
        // there, and its heap, as with nothing standing on it. The ground a floor is over is
        // the map's, or, where the map's is a roof with something under it and the floor is
        // under that roof, what is under it.
        const float ground = m_heights[cell];
        const float under = m_heights.size() >= cells * 2 ? m_heights[cells + cell] : none;
        float* tops = &m_floorTops[static_cast<std::size_t>(cell) * static_cast<std::size_t>(kFloors)];
        int kept = 0;
        std::size_t at = first;
        while (at < parts.size() && parts[at].cell == cell)
        {
            // Those within kSame of the lowest of them, and no more: tops that go up by
            // less than that each are not all one floor.
            const float lowest = parts[at].top;
            float top = lowest;
            std::uint16_t covers = 0;
            for (; at < parts.size() && parts[at].cell == cell && parts[at].top - lowest < kSame; ++at)
            {
                top = std::max(top, parts[at].top);
                covers = static_cast<std::uint16_t>(covers | parts[at].covers);
            }
            const float over = top >= ground ? ground : under;
            if (covers != kWhole || top < over + kFloorClear)
            {
                continue;
            }
            // They come from the lowest up: with no room left, the lowest kept gives way.
            if (kept == kFloors)
            {
                std::copy(tops + 1, tops + kFloors, tops);
                --kept;
            }
            tops[kept++] = top;
        }
        first = at;
    }
}

void Rubble::update(float dt)
{
    if (dt > 0.f)
    {
        m_pendingDt = std::min(m_pendingDt + dt, 0.1f);
        m_sinceSpawn += dt;
        m_heapSince += dt;
    }
}

void Rubble::bakeGround(PhysicsWorld& physics)
{
    const vector3 size = m_high - m_low;
    m_cell = std::max(0.5f, std::max(size.x, size.z) / static_cast<float>(kMapSide));
    m_mapWidth = std::clamp(static_cast<int>(std::ceil(size.x / m_cell)), 1, kMapSide);
    m_mapDepth = std::clamp(static_cast<int>(std::ceil(size.z / m_cell)), 1, kMapSide);
    // Two heights a cell, the cells' first and then their second: the ground as it is from
    // above, and what is under it where the first is a roof (far below when there is none).
    const std::size_t cells = static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth);
    m_heights.assign(cells * 2, m_low.y);
    std::fill(m_heights.begin() + static_cast<std::ptrdiff_t>(cells), m_heights.end(), m_low.y - 1000.f);
    const vector3 down{0.f, -1.f, 0.f};
    for (int z = 0; z < m_mapDepth; ++z)
    {
        for (int x = 0; x < m_mapWidth; ++x)
        {
            // From over the box down, through whatever a destructible stands or lies as
            // (compounds): rubble comes out of those, and lands on what is under them.
            const vector3 origin{m_low.x + (static_cast<float>(x) + 0.5f) * m_cell, m_high.y + 1.f, m_low.z + (static_cast<float>(z) + 0.5f) * m_cell};
            PhysicsHit hit;
            float below = -1.f;
            if (physics.raycastGround(origin, down, origin.y - m_low.y, hit, kLayerAll, &below) && hit.hit)
            {
                const std::size_t cell = static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x);
                m_heights[cell] = hit.point.y;
                if (below >= 0.f)
                {
                    m_heights[cells + cell] = origin.y - below;
                }
            }
        }
    }
    m_mapStale = false;
}

void Rubble::submit(RenderSystem& renderSystem, PhysicsWorld* physics, const std::function<const Material*(const std::string&)>& materialOf)
{
    // The map is baked as soon as the place is known, before anything breaks: a first
    // blast is not the frame to do it in.
    if (m_mapStale && m_regionSet && physics)
    {
        bakeGround(*physics);
        // The heap on the map that was is not this map's: its ground goes.
        heapStartsAgain();
        // The floors are laid out on the new map.
        m_floorsStale = true;
        // The buffers of the map are made again with it.
        if (m_compute)
        {
            for (std::uint32_t* buffer : {&m_heightBuffer, &m_heapBuffer})
            {
                if (*buffer != 0)
                {
                    m_compute->destroyBuffer(*buffer);
                }
                *buffer = 0;
            }
        }
    }
    bool any = waiting() > 0 || !m_emptied.empty();
    int highest = -1;
    for (int i = 0; i < runCount(); ++i)
    {
        if (m_runs[static_cast<std::size_t>(i)].used > 0)
        {
            highest = i;
            any = true;
        }
    }
    if (!any && !m_clearGpu)
    {
        takeHeap(renderSystem.compute());
        m_pendingDt = 0.f;
        return;
    }
    GpuCompute* compute = renderSystem.compute();
    if (!compute)
    {
        if (!m_noComputeSaid)
        {
            m_noComputeSaid = true;
            logInfo("Rubble: this renderer does not compute on the GPU, so what breaks leaves no rubble");
        }
        if (m_compute)
        {
            releaseGpu();
        }
        m_new.clear();
        m_newTimes.clear();
        m_newHead = 0;
        m_emptied.clear();
        m_pendingDt = 0.f;
        return;
    }
    if (m_compute != compute)
    {
        releaseGpu();
        m_compute = compute;
    }
    takeHeap(compute);
    if (m_pieces == 0 || m_records == 0 || m_newBuffer == 0)
    {
        m_pieces = compute->createBuffer(static_cast<std::size_t>(m_capacity) * sizeof(Piece));
        m_records = compute->createBuffer((static_cast<std::size_t>(m_capacity) + 1) * sizeof(InstanceMatrices));
        m_newBuffer = compute->createBuffer((kNewPerFrame + static_cast<std::size_t>(kRuns)) * sizeof(NewPiece));
        m_clearGpu = false;
        if (m_pieces == 0 || m_records == 0 || m_newBuffer == 0)
        {
            if (!m_noComputeSaid)
            {
                m_noComputeSaid = true;
                logError("Rubble: no GPU memory for %d pieces, so what breaks leaves no rubble", m_capacity);
            }
            releaseGpu();
            m_new.clear();
            m_newTimes.clear();
            m_newHead = 0;
            m_emptied.clear();
            return;
        }
    }
    // With no map the ground is level, at the floor the scene gave, and nothing is under it.
    const std::size_t cells = m_heights.empty() ? 1 : m_heights.size() / 2;
    const float level[2] = {m_floor, m_floor - 1000.f};
    if (m_heightBuffer == 0 || m_heapBuffer == 0 || m_mapCells != cells)
    {
        for (std::uint32_t* buffer : {&m_heightBuffer, &m_heapBuffer})
        {
            if (*buffer != 0)
            {
                compute->destroyBuffer(*buffer);
            }
        }
        m_heightBuffer = compute->createBuffer(cells * 2 * sizeof(float));
        m_heapBuffer = compute->createBuffer(cells * sizeof(std::uint32_t));
        m_mapCells = cells;
        // A heap with nothing in it yet.
        heapStartsAgain();
        if (m_heightBuffer == 0 || m_heapBuffer == 0)
        {
            releaseGpu();
            m_new.clear();
            m_newTimes.clear();
            m_newHead = 0;
            m_emptied.clear();
            return;
        }
        compute->writeBuffer(m_heightBuffer, 0, m_heights.empty() ? level : m_heights.data(), cells * 2 * sizeof(float));
        m_floorWritten = m_floor;
    }
    else if (m_heights.empty() && m_floorWritten != m_floor)
    {
        compute->writeBuffer(m_heightBuffer, 0, level, sizeof(level));
        m_floorWritten = m_floor;
    }
    // The floors of what still stands, laid out on the map and written when they change.
    {
        const std::size_t floorCells = !m_heights.empty() && !m_floorBoxes.empty() ? cells : 1;
        if (m_floorBuffer == 0 || m_floorCells != floorCells)
        {
            if (m_floorBuffer != 0)
            {
                compute->destroyBuffer(m_floorBuffer);
            }
            m_floorBuffer = compute->createBuffer(floorCells * static_cast<std::size_t>(kFloors) * sizeof(float));
            m_floorCells = floorCells;
            m_floorsStale = true;
            if (m_floorBuffer == 0)
            {
                releaseGpu();
                m_new.clear();
                m_newTimes.clear();
                m_newHead = 0;
                m_emptied.clear();
                return;
            }
        }
        if (m_floorsStale)
        {
            layFloors();
            compute->writeBuffer(m_floorBuffer, 0, m_floorTops.data(), m_floorTops.size() * sizeof(float));
            m_floorsStale = false;
            // The pieces that lie on a floor look, at the next step, whether it is still there.
            m_floorsChanged = true;
            // One whose floor is gone falls again: the rubble is not at rest, for the shadow
            // that keeps it as for the heap that is read back, as after new pieces.
            m_sinceSpawn = 0.f;
        }
    }
    const std::uint32_t spawnProgram = compute->program("rubble_spawn");
    const std::uint32_t stepProgram = compute->program("rubble_step");
    if (spawnProgram == 0 || stepProgram == 0)
    {
        m_new.clear();
        m_newTimes.clear();
        m_newHead = 0;
        m_emptied.clear();
        m_pendingDt = 0.f;
        return;
    }
    if (m_clearGpu)
    {
        // Every piece let go: nothing in any slot, and no heap.
        const std::vector<std::uint8_t> nothing(static_cast<std::size_t>(m_capacity) * sizeof(Piece), 0);
        compute->writeBuffer(m_pieces, 0, nothing.data(), nothing.size());
        const std::vector<std::uint32_t> level(cells, 0u);
        compute->writeBuffer(m_heapBuffer, 0, level.data(), level.size() * sizeof(std::uint32_t));
        m_clearGpu = false;
    }
    struct Params
    {
        float viewProj[16];
        float step[4];
        float counts[4];
        float mapLow[4];
        float mapSize[4];
        float floors[4];
    } params{};
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
    const float gravity = physics ? physics->gravity().y : -9.81f;
    params.step[0] = m_pendingDt;
    params.step[1] = gravity;
    params.step[2] = m_bounce;
    params.step[3] = m_friction;
    // What goes to the GPU this frame, in one write: first the runs that went to another
    // shape, a record each, then the pieces that begin, kNewPerFrame at most. A piece whose
    // run has gone to another shape since it was queued is left out.
    m_sending.clear();
    for (const int run : m_emptied)
    {
        NewPiece wipe{};
        wipe.slot[0] = static_cast<std::uint32_t>(run * m_runSize);
        wipe.slot[1] = static_cast<std::uint32_t>(m_runSize);
        m_sending.push_back(wipe);
    }
    m_emptied.clear();
    const std::size_t wipes = m_sending.size();
    std::size_t begun = 0;
    while (m_newHead < m_new.size() && begun < kNewPerFrame)
    {
        const NewPiece& waitingPiece = m_new[m_newHead];
        const std::size_t run = static_cast<std::size_t>(waitingPiece.slot[0]) / static_cast<std::size_t>(m_runSize);
        const std::uint32_t times = run < m_runTimes.size() ? m_runTimes[run] : 0u;
        if (m_newHead >= m_newTimes.size() || m_newTimes[m_newHead] == times)
        {
            m_sending.push_back(waitingPiece);
            ++begun;
        }
        ++m_newHead;
    }
    if (m_newHead >= m_new.size())
    {
        m_new.clear();
        m_newTimes.clear();
        m_newHead = 0;
    }
    highest = -1;
    for (int i = 0; i < runCount(); ++i)
    {
        highest = m_runs[static_cast<std::size_t>(i)].used > 0 ? i : highest;
    }
    const int slots = (highest + 1) * m_runSize;
    params.counts[0] = static_cast<float>(slots);
    params.counts[1] = static_cast<float>(begun);
    params.counts[2] = m_restSpeed;
    params.counts[3] = m_maxFlight;
    const bool mapped = !m_heights.empty();
    params.mapLow[0] = mapped ? m_low.x : -0.5f;
    params.mapLow[1] = mapped ? m_low.y : m_floor;
    params.mapLow[2] = mapped ? m_low.z : -0.5f;
    params.mapLow[3] = mapped ? m_cell : 1.f;
    params.mapSize[0] = static_cast<float>(mapped ? m_mapWidth : 1);
    params.mapSize[1] = static_cast<float>(mapped ? m_mapDepth : 1);
    params.mapSize[2] = kHeapUnit;
    params.floors[0] = mapped && !m_floorBoxes.empty() ? static_cast<float>(kFloors) : 0.f;
    params.floors[1] = m_floorsChanged ? 1.f : 0.f;
    if (!m_sending.empty())
    {
        compute->writeBuffer(m_newBuffer, 0, m_sending.data(), m_sending.size() * sizeof(NewPiece));
        // Two passes over the one list, so that a run is empty before a piece goes into it:
        // mapSize.w is where a pass begins in the list and counts.y how many it takes.
        const auto pass = [&](std::size_t first, std::size_t count) {
            if (count == 0)
            {
                return;
            }
            Params those = params;
            those.counts[1] = static_cast<float>(count);
            those.mapSize[3] = static_cast<float>(first);
            ComputeDispatch put;
            put.program = spawnProgram;
            put.buffers[0] = m_newBuffer;
            put.buffers[1] = m_pieces;
            put.buffers[2] = m_heapBuffer;
            put.params = &those;
            put.paramBytes = sizeof(those);
            put.groupsX = static_cast<std::uint32_t>((count + 63) / 64);
            compute->dispatch(put);
        };
        pass(0, wipes);
        pass(wipes, begun);
    }
    if (slots <= 0)
    {
        m_pendingDt = 0.f;
        return;
    }
    ComputeDispatch step;
    step.program = stepProgram;
    step.buffers[0] = m_pieces;
    step.buffers[1] = m_records;
    step.buffers[2] = m_heightBuffer;
    step.buffers[3] = m_heapBuffer;
    step.buffers[4] = m_floorBuffer;
    step.params = &params;
    step.paramBytes = sizeof(params);
    step.groupsX = static_cast<std::uint32_t>((slots + 63) / 64);
    compute->dispatch(step);
    m_pendingDt = 0.f;
    m_floorsChanged = false;

    // Each run is a list of one shape, and so are full runs of one shape in a row with the
    // run after them: a draw for each of the shape's materials. Once every piece has had the
    // time to come to rest a shadow map may keep them.
    const bool still = waiting() == 0 && m_sinceSpawn > m_maxFlight + 0.5f;

    // The heap as ground: while a piece may still come to rest or go, the heap is asked for
    // again, as it is after this frame's passes, one reading at a time.
    if (m_heapSolid && mapped && m_heapBuffer != 0)
    {
        m_heapChanged = m_heapChanged || !still || !m_sending.empty();
        if (m_heapTicket == 0 && m_heapChanged && m_heapSince >= kHeapReadSeconds)
        {
            m_heapArriving.assign(cells, 0u);
            m_heapTicket = compute->requestReadback(m_heapBuffer, 0, cells * sizeof(std::uint32_t));
            m_heapTicketEpoch = m_heapEpoch;
            m_heapTicketAge = 0;
            if (m_heapTicket != 0)
            {
                m_heapChanged = false;
                m_heapSince = 0.f;
            }
        }
    }
    for (int i = 0; i <= highest; ++i)
    {
        const Run& run = m_runs[static_cast<std::size_t>(i)];
        if (run.used <= 0 || run.shape < 0 || run.shape >= shapeCount())
        {
            continue;
        }
        const int first = i;
        int pieces = run.used;
        while (i < highest && m_runs[static_cast<std::size_t>(i)].used == m_runSize && m_runs[static_cast<std::size_t>(i) + 1].shape == run.shape &&
               m_runs[static_cast<std::size_t>(i) + 1].used > 0)
        {
            ++i;
            pieces += m_runs[static_cast<std::size_t>(i)].used;
        }
        const RubbleShape& form = m_shapes[static_cast<std::size_t>(run.shape)];
        if (!form.mesh)
        {
            continue;
        }
        for (std::size_t part = 0; part < form.ranges.size(); ++part)
        {
            if (form.ranges[part].count == 0)
            {
                continue;
            }
            const std::string none;
            const Material* material = materialOf(part < form.materialIds.size() ? form.materialIds[part] : none);
            if (!material)
            {
                continue;
            }
            InstancedMeshDraw draw;
            draw.instances = m_records;
            draw.firstRecord = static_cast<std::uint32_t>(1 + first * m_runSize);
            draw.count = static_cast<std::uint32_t>(pieces);
            draw.indexOffset = form.ranges[part].offset;
            draw.indexCount = form.ranges[part].count;
            draw.castShadows = m_castShadows;
            draw.stillKey = still ? (mix(mix(m_stillStamp, static_cast<std::uint64_t>(first) + 1), static_cast<std::uint64_t>(part) + 1) | 1u) : 0u;
            renderSystem.drawMeshInstances(*form.mesh, *material, draw);
        }
    }
}

} // namespace mh
