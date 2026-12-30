#include "MostlyHarmless/Navigation.h"

#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Quaternion.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <thread>
#include <chrono>
#include <cstdlib>
#include <string>
#include <cmath>
#include <functional>
#include <queue>

namespace mh
{
namespace
{

constexpr float kDiagonal = 1.41421356f;
// A grid larger than this a side is refused: a mistyped size would take all the memory.
constexpr int kMaxCells = 2048;

// How far ahead, in seconds, an agent minds running into something.
constexpr float kHorizon = 1.5f;
// What a collision that far ahead weighs next to turning away from where it wants to go.
constexpr float kCollisionWeight = 0.6f;
// Seconds between two looks for what moves near an agent.
constexpr float kLookEvery = 0.1f;
// Something slower than this, in metres a second, stands still: a path can go round it.
constexpr float kStill = 0.3f;
// Something this much higher or lower is on another floor.
constexpr float kOtherFloor = 2.5f;
// Seconds an agent that cannot get on waits before it stops giving way to other agents.
constexpr float kGiveWayFor = 2.f;

float held(float value, float low, float high, float fallback)
{
    // A NaN fails every comparison and takes the fallback.
    if (!(value >= low))
    {
        return value < low ? low : fallback;
    }
    return value > high ? high : value;
}

// True for what the floor is made of: a body that stands still and is not a trigger.
bool standsStill(const Node* node)
{
    if (!node)
    {
        return false;
    }
    bool collider = false;
    for (const auto& object : node->objects())
    {
        if (!object)
        {
            continue;
        }
        if (object->asCharacterController())
        {
            return false;
        }
        if (const Collider* body = object->asCollider())
        {
            if (body->isTrigger() || body->motionType() != MotionType::Static)
            {
                return false;
            }
            collider = true;
        }
    }
    return collider;
}

} // namespace

void NavGrid::reset(const vector3& origin, float cellSize, int cols, int rows)
{
    m_origin = origin;
    m_cellSize = cellSize > 1e-3f ? cellSize : 0.5f;
    m_cols = std::clamp(cols, 0, kMaxCells);
    m_rows = std::clamp(rows, 0, kMaxCells);
    const std::size_t count = static_cast<std::size_t>(m_cols) * static_cast<std::size_t>(m_rows);
    m_walkable.assign(count, 0);
    m_floor.assign(count, origin.y);
    m_cost.clear();
    m_cameFrom.clear();
    m_stamp.clear();
    m_closed.clear();
    m_shut.clear();
    m_search = 0;
    ++m_revision;
}

void NavGrid::clear()
{
    reset(vector3{}, m_cellSize, 0, 0);
}

void NavGrid::setStepHeight(float step)
{
    m_step = held(step, 0.f, 100.f, 0.4f);
    ++m_revision;
}

bool NavGrid::walkable(int x, int z) const
{
    return inside(x, z) && m_walkable[static_cast<std::size_t>(index(x, z))] != 0;
}

void NavGrid::setCell(int x, int z, bool walkable, float floorY)
{
    if (!inside(x, z))
    {
        return;
    }
    const std::size_t at = static_cast<std::size_t>(index(x, z));
    m_walkable[at] = walkable ? 1 : 0;
    m_floor[at] = floorY;
    ++m_revision;
}

float NavGrid::floorY(int x, int z) const
{
    return inside(x, z) ? m_floor[static_cast<std::size_t>(index(x, z))] : m_origin.y;
}

int NavGrid::walkableCount() const
{
    int count = 0;
    for (const std::uint8_t cell : m_walkable)
    {
        count += cell ? 1 : 0;
    }
    return count;
}

bool NavGrid::cellAt(const vector3& world, int& x, int& z) const
{
    if (empty())
    {
        return false;
    }
    x = static_cast<int>(std::floor((world.x - m_origin.x) / m_cellSize));
    z = static_cast<int>(std::floor((world.z - m_origin.z) / m_cellSize));
    return inside(x, z);
}

vector3 NavGrid::cellCenter(int x, int z) const
{
    return vector3{
        m_origin.x + (static_cast<float>(x) + 0.5f) * m_cellSize,
        floorY(x, z),
        m_origin.z + (static_cast<float>(z) + 0.5f) * m_cellSize};
}

bool NavGrid::nearestWalkable(const vector3& world, int& x, int& z, int maxRing) const
{
    if (empty())
    {
        return false;
    }
    int cx = static_cast<int>(std::floor((world.x - m_origin.x) / m_cellSize));
    int cz = static_cast<int>(std::floor((world.z - m_origin.z) / m_cellSize));
    cx = std::clamp(cx, 0, m_cols - 1);
    cz = std::clamp(cz, 0, m_rows - 1);
    if (walkable(cx, cz))
    {
        x = cx;
        z = cz;
        return true;
    }
    for (int ring = 1; ring <= maxRing; ++ring)
    {
        float best = -1.f;
        for (int dz = -ring; dz <= ring; ++dz)
        {
            for (int dx = -ring; dx <= ring; ++dx)
            {
                // The border of the square only: the inside was an earlier ring.
                if (std::max(std::abs(dx), std::abs(dz)) != ring || !walkable(cx + dx, cz + dz))
                {
                    continue;
                }
                const vector3 centre = cellCenter(cx + dx, cz + dz);
                const float ddx = centre.x - world.x;
                const float ddz = centre.z - world.z;
                const float distance = ddx * ddx + ddz * ddz;
                if (best < 0.f || distance < best)
                {
                    best = distance;
                    x = cx + dx;
                    z = cz + dz;
                }
            }
        }
        if (best >= 0.f)
        {
            return true;
        }
    }
    return false;
}

bool NavGrid::canStep(int fromIndex, int toIndex) const
{
    return m_walkable[static_cast<std::size_t>(toIndex)] != 0 &&
           std::fabs(m_floor[static_cast<std::size_t>(toIndex)] - m_floor[static_cast<std::size_t>(fromIndex)]) <= m_step + 1e-4f;
}

bool NavGrid::canMove(int x, int z, int dx, int dz) const
{
    if (!inside(x + dx, z + dz))
    {
        return false;
    }
    const int from = index(x, z);
    if (!canStep(from, index(x + dx, z + dz)))
    {
        return false;
    }
    // Across a corner only when both cells beside it are open: an agent has a width.
    if (dx != 0 && dz != 0)
    {
        return canStep(from, index(x + dx, z)) && canStep(from, index(x, z + dz));
    }
    return true;
}

bool NavGrid::lineClear(const vector3& from, const vector3& to) const
{
    return lineOpen(from, to, false);
}

bool NavGrid::lineOpen(const vector3& from, const vector3& to, bool closures) const
{
    const auto shut = [&](int cx, int cz) {
        return closures && m_shut[static_cast<std::size_t>(index(cx, cz))] == m_search;
    };
    int x = 0;
    int z = 0;
    if (!cellAt(from, x, z) || !walkable(x, z))
    {
        return false;
    }
    const float dx = to.x - from.x;
    const float dz = to.z - from.z;
    const float length = std::sqrt(dx * dx + dz * dz);
    // A quarter of a cell a sample: a line cannot jump a cell, and a corner it grazes is
    // caught by the move test between two samples.
    const int steps = std::max(1, static_cast<int>(std::ceil(length / (m_cellSize * 0.25f))));
    for (int i = 1; i <= steps; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        int nx = 0;
        int nz = 0;
        if (!cellAt(vector3{from.x + dx * t, 0.f, from.z + dz * t}, nx, nz))
        {
            return false;
        }
        if (nx == x && nz == z)
        {
            continue;
        }
        if (std::abs(nx - x) > 1 || std::abs(nz - z) > 1 || !canMove(x, z, nx - x, nz - z))
        {
            return false;
        }
        if (shut(nx, nz) || (nx != x && nz != z && (shut(nx, z) || shut(x, nz))))
        {
            return false;
        }
        x = nx;
        z = nz;
    }
    return true;
}

bool NavGrid::findPath(const vector3& from, const vector3& to, std::vector<vector3>& out) const
{
    return search(from, to, out, false);
}

bool NavGrid::findPath(
    const vector3& from,
    const vector3& to,
    std::vector<vector3>& out,
    const std::vector<NavObstacle>& closed,
    float clearance) const
{
    if (empty())
    {
        out.clear();
        return false;
    }
    // The cells are marked with the number the search is about to take.
    const std::size_t count = m_walkable.size();
    if (m_shut.size() != count)
    {
        m_shut.assign(count, 0u);
    }
    std::uint32_t mark = m_search + 1;
    if (mark == 0)
    {
        std::fill(m_shut.begin(), m_shut.end(), 0u);
        mark = 1;
    }
    for (const NavObstacle& obstacle : closed)
    {
        // Half a cell more: a cell is closed by its middle, and the path may cross its edge.
        // And no farther than whoever asks stands from it: touching it, they must still be
        // able to leave.
        const float fromX = obstacle.position.x - from.x;
        const float fromZ = obstacle.position.z - from.z;
        const float reach = std::min(
            std::max(0.f, obstacle.radius) + std::max(0.f, clearance) + m_cellSize * 0.5f,
            std::sqrt(fromX * fromX + fromZ * fromZ) - m_cellSize * 0.5f);
        if (reach <= 0.f)
        {
            continue;
        }
        const int x0 = std::max(0, static_cast<int>(std::floor((obstacle.position.x - reach - m_origin.x) / m_cellSize)));
        const int z0 = std::max(0, static_cast<int>(std::floor((obstacle.position.z - reach - m_origin.z) / m_cellSize)));
        const int x1 = std::min(m_cols - 1, static_cast<int>(std::floor((obstacle.position.x + reach - m_origin.x) / m_cellSize)));
        const int z1 = std::min(m_rows - 1, static_cast<int>(std::floor((obstacle.position.z + reach - m_origin.z) / m_cellSize)));
        for (int z = z0; z <= z1; ++z)
        {
            for (int x = x0; x <= x1; ++x)
            {
                const float dx = m_origin.x + (static_cast<float>(x) + 0.5f) * m_cellSize - obstacle.position.x;
                const float dz = m_origin.z + (static_cast<float>(z) + 0.5f) * m_cellSize - obstacle.position.z;
                if (dx * dx + dz * dz <= reach * reach)
                {
                    m_shut[static_cast<std::size_t>(index(x, z))] = mark;
                }
            }
        }
    }
    return search(from, to, out, true);
}

bool NavGrid::search(const vector3& from, const vector3& to, std::vector<vector3>& out, bool closures) const
{
    out.clear();
    int sx = 0;
    int sz = 0;
    int gx = 0;
    int gz = 0;
    if (!nearestWalkable(from, sx, sz) || !nearestWalkable(to, gx, gz))
    {
        return false;
    }
    const std::size_t count = m_walkable.size();
    if (m_stamp.size() != count)
    {
        m_cost.assign(count, 0.f);
        m_cameFrom.assign(count, -1);
        m_stamp.assign(count, 0);
        m_closed.assign(count, 0);
    }
    if (++m_search == 0)
    {
        std::fill(m_stamp.begin(), m_stamp.end(), 0u);
        m_search = 1;
    }
    const int start = index(sx, sz);
    const int goal = index(gx, gz);
    const auto shut = [&](int cx, int cz) {
        return closures && m_shut[static_cast<std::size_t>(index(cx, cz))] == m_search;
    };
    if (closures)
    {
        // Whoever asks stands on the first cell, however near an obstacle.
        m_shut[static_cast<std::size_t>(start)] = 0u;
    }

    // Straight and diagonal steps: the least any path between two cells can cost.
    const auto estimate = [&](int cell) {
        const int ax = std::abs(cell % m_cols - gx);
        const int az = std::abs(cell / m_cols - gz);
        return static_cast<float>(std::max(ax, az)) + (kDiagonal - 1.f) * static_cast<float>(std::min(ax, az));
    };
    struct Open
    {
        float score;
        int cell;
        bool operator<(const Open& other) const { return score > other.score; }
    };
    std::priority_queue<Open> open;
    const auto visit = [&](int cell, float cost, int parent) {
        const std::size_t at = static_cast<std::size_t>(cell);
        if (m_stamp[at] == m_search && m_cost[at] <= cost)
        {
            return;
        }
        m_stamp[at] = m_search;
        m_closed[at] = 0;
        m_cost[at] = cost;
        m_cameFrom[at] = parent;
        open.push({cost + estimate(cell), cell});
    };
    visit(start, 0.f, -1);
    bool found = false;
    while (!open.empty())
    {
        const int cell = open.top().cell;
        open.pop();
        const std::size_t at = static_cast<std::size_t>(cell);
        if (m_closed[at])
        {
            continue;
        }
        m_closed[at] = 1;
        if (cell == goal)
        {
            found = true;
            break;
        }
        const int x = cell % m_cols;
        const int z = cell / m_cols;
        for (int dz = -1; dz <= 1; ++dz)
        {
            for (int dx = -1; dx <= 1; ++dx)
            {
                if ((dx == 0 && dz == 0) || !canMove(x, z, dx, dz))
                {
                    continue;
                }
                if (shut(x + dx, z + dz) || (dx != 0 && dz != 0 && (shut(x + dx, z) || shut(x, z + dz))))
                {
                    continue;
                }
                visit(index(x + dx, z + dz), m_cost[at] + (dx != 0 && dz != 0 ? kDiagonal : 1.f), cell);
            }
        }
    }
    if (!found)
    {
        return false;
    }

    // The cells from the goal back to the start, then the other way round.
    std::vector<vector3> cells;
    for (int cell = goal; cell != -1; cell = m_cameFrom[static_cast<std::size_t>(cell)])
    {
        cells.push_back(cellCenter(cell % m_cols, cell / m_cols));
    }
    std::reverse(cells.begin(), cells.end());
    // The ends are where they were asked for when those places are on their cells.
    int cx = 0;
    int cz = 0;
    if (cellAt(from, cx, cz) && cx == sx && cz == sz)
    {
        cells.front().x = from.x;
        cells.front().z = from.z;
    }
    if (cellAt(to, cx, cz) && cx == gx && cz == gz)
    {
        cells.back().x = to.x;
        cells.back().z = to.z;
    }

    // Pulled straight: from each point kept, the farthest one that is in a clear line.
    std::size_t anchor = 0;
    while (anchor + 1 < cells.size())
    {
        std::size_t next = anchor + 1;
        for (std::size_t probe = cells.size() - 1; probe > anchor + 1; --probe)
        {
            if (lineOpen(cells[anchor], cells[probe], closures))
            {
                next = probe;
                break;
            }
        }
        out.push_back(cells[next]);
        anchor = next;
    }
    if (out.empty())
    {
        out.push_back(cells.back());
    }
    return true;
}

// Everything a mesh is built from, taken from the scene on the thread that owns it.
struct Navigation::MeshInput
{
    std::vector<vector3> triangles;
    vector3 low;
    vector3 high;
    NavMeshSettings settings;
    std::vector<NavMeshLink> links;
    std::vector<NavMeshArea> areas;
};

// A mesh being built on another thread.
struct Navigation::Job
{
    MeshInput input;
    NavMesh mesh;
    std::thread thread;
    std::atomic<bool> done{false};
    bool built = false;
    std::uint32_t requests = 0;
    std::chrono::steady_clock::time_point began;
};

Navigation::Navigation() : NodeObject(NodeObjectKind::Navigation)
{
    static std::atomic<std::uint64_t> made{0};
    m_serial = ++made;
}

Navigation::~Navigation()
{
    if (m_job && m_job->thread.joinable())
    {
        m_job->thread.join();
    }
}

bool Navigation::finishBackground(bool wait)
{
    if (!m_job)
    {
        return false;
    }
    if (!wait && !m_job->done.load())
    {
        return false;
    }
    if (m_job->thread.joinable())
    {
        m_job->thread.join();
    }
    m_grid.clear();
    m_mesh.swap(m_job->mesh);
    ++m_meshRevision;
    m_baked = true;
    // Asked again while it was being built: what it was built from is out of date.
    m_bakePending = m_job->requests != m_requests;
    m_bakeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - m_job->began).count();
    logInfo(
        "Navigation: a mesh of %d polygons in %d tiles, baked aside in %.1f ms",
        m_mesh.polygonCount(), m_mesh.tileCount(), m_bakeMs);
    m_job.reset();
    return true;
}

void Navigation::setSize(const vector2& size)
{
    m_size.x = held(size.x, 0.1f, 100000.f, 40.f);
    m_size.y = held(size.y, 0.1f, 100000.f, 40.f);
}

void Navigation::setCellSize(float metres)
{
    m_cellSize = held(metres, 0.05f, 100.f, 0.5f);
}

void Navigation::setAgentRadius(float metres)
{
    m_agentRadius = held(metres, 0.01f, 100.f, 0.4f);
}

void Navigation::setAgentHeight(float metres)
{
    m_agentHeight = held(metres, 0.05f, 100.f, 1.8f);
}

void Navigation::setStepHeight(float metres)
{
    m_stepHeight = held(metres, 0.f, 100.f, 0.4f);
}

void Navigation::setProbeUp(float metres)
{
    m_probeUp = held(metres, 0.05f, 10000.f, 1.f);
}

void Navigation::setProbeDown(float metres)
{
    m_probeDown = held(metres, 0.05f, 10000.f, 1.f);
}

void Navigation::bake(PhysicsWorld& physics, const Matrix4& world)
{
    const auto began = std::chrono::steady_clock::now();
    m_partPending = false;
    // As the grid has it: on XY the node's z is the height of the grid's floor.
    const vector3 centre = toGrid(vector3{world.m[12], world.m[13], world.m[14]});
    if (usesMesh())
    {
        bakeMesh(physics, centre);
        m_baked = true;
        m_bakePending = false;
        m_bakeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count();
        logInfo(
            "Navigation: a mesh of %d polygons in %d tiles, baked in %.1f ms",
            m_mesh.polygonCount(), m_mesh.tileCount(), m_bakeMs);
        return;
    }
    m_mesh.clear();
    int cols = static_cast<int>(std::ceil(m_size.x / m_cellSize));
    int rows = static_cast<int>(std::ceil(m_size.y / m_cellSize));
    if (cols > kMaxCells || rows > kMaxCells)
    {
        logError(
            "Navigation: %d x %d cells is more than %d a side; the cell size is too small for the area",
            cols, rows, kMaxCells);
        cols = std::min(cols, kMaxCells);
        rows = std::min(rows, kMaxCells);
    }
    const vector3 origin{
        centre.x - static_cast<float>(cols) * m_cellSize * 0.5f,
        centre.y,
        centre.z - static_cast<float>(rows) * m_cellSize * 0.5f};
    m_grid.reset(origin, m_cellSize, cols, rows);
    m_grid.setStepHeight(m_stepHeight);

    const vector3 down{0.f, -1.f, 0.f};
    const float reach = m_probeUp + m_probeDown;
    // Two spheres stand for the agent: one at its feet, clear of the floor by the step it
    // can climb, and one at its head. They are wider than the agent by half a cell's
    // diagonal: a path may cross a cell anywhere, not only through its middle, and an agent
    // that follows it along a wall must still have its own radius of room.
    const float radius = m_agentRadius + m_cellSize * 0.70710678f;
    const float low = m_stepHeight + radius + 0.02f;
    const float high = std::max(low, m_agentHeight - radius);
    std::vector<Node*> touched;
    const auto blocked = [&](const vector3& at) {
        physics.overlapSphere(at, radius, touched, m_layerMask);
        for (const Node* node : touched)
        {
            if (standsStill(node))
            {
                return true;
            }
        }
        return false;
    };
    for (int z = 0; z < rows && m_plane == NavPlane::XY; ++z)
    {
        for (int x = 0; x < cols; ++x)
        {
            // No floor to find: open wherever the agent's circle touches nothing.
            const vector3 at{
                origin.x + (static_cast<float>(x) + 0.5f) * m_cellSize,
                centre.y,
                origin.z + (static_cast<float>(z) + 0.5f) * m_cellSize};
            m_grid.setCell(x, z, !blocked(toWorld(at)), centre.y);
        }
    }
    for (int z = 0; z < rows && m_plane == NavPlane::XZ; ++z)
    {
        for (int x = 0; x < cols; ++x)
        {
            const vector3 top{
                origin.x + (static_cast<float>(x) + 0.5f) * m_cellSize,
                centre.y + m_probeUp,
                origin.z + (static_cast<float>(z) + 0.5f) * m_cellSize};
            // The first thing under the ray that stands still: a crate or a character in
            // the way is looked through, one at a time.
            PhysicsHit hit;
            const Node* skip = nullptr;
            bool floor = false;
            for (int tries = 0; tries < 4; ++tries)
            {
                if (!physics.raycast(top, down, reach, hit, m_layerMask, skip, true) || !hit.hit)
                {
                    break;
                }
                // The heap of a scene's rubble, when it is ground, is a height sheet of the
                // world that answers with the scene's root: floor like any ground that stands
                // still. Passed over as something that moves, the root would take every
                // other body out of the ray with it.
                if (standsStill(hit.node) || physics.isHeightSheet(hit.compound))
                {
                    floor = true;
                    break;
                }
                skip = hit.node;
            }
            if (!floor)
            {
                continue;
            }
            const float y = hit.point.y;
            const bool open = !blocked(vector3{top.x, y + low, top.z}) &&
                              (high <= low + 1e-3f || !blocked(vector3{top.x, y + high, top.z}));
            m_grid.setCell(x, z, open, y);
        }
    }
    m_baked = true;
    m_bakePending = false;
    m_bakeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count();
    logInfo("Navigation: %d x %d cells, %d walkable, baked in %.1f ms", cols, rows, m_grid.walkableCount(), m_bakeMs);
}

namespace
{

bool startsWith(const std::string& text, const char* head)
{
    const std::size_t length = std::char_traits<char>::length(head);
    return text.size() >= length && text.compare(0, length, head) == 0;
}

vector3 worldPoint(const Matrix4& world, const vector3& local)
{
    return vector3{
        world.m[0] * local.x + world.m[4] * local.y + world.m[8] * local.z + world.m[12],
        world.m[1] * local.x + world.m[5] * local.y + world.m[9] * local.z + world.m[13],
        world.m[2] * local.x + world.m[6] * local.y + world.m[10] * local.z + world.m[14]};
}

// The links and the areas the nodes of a scene ask for by their names (Navigation.h).
void namedNodes(const Node& node, float linkRadius, std::vector<NavMeshLink>& links, std::vector<NavMeshArea>& areas)
{
    if (!node.activeInHierarchy())
    {
        return;
    }
    const std::string& name = node.name();
    if (startsWith(name, "NavLink") && !node.children().empty() && node.children().front())
    {
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const Matrix4& from = node.worldMatrix();
        const Matrix4& to = node.children().front()->worldMatrix();
        NavMeshLink link;
        link.from = vector3{from.m[12], from.m[13], from.m[14]};
        link.to = vector3{to.m[12], to.m[13], to.m[14]};
        link.bothWays = lower.find("one way") == std::string::npos && lower.find("oneway") == std::string::npos;
        link.radius = linkRadius;
        links.push_back(link);
    }
    else if (startsWith(name, "NavArea"))
    {
        const Collider* box = nullptr;
        for (const auto& object : node.objects())
        {
            const Collider* collider = object ? object->asCollider() : nullptr;
            box = box ? box : (collider && collider->shape() == ColliderShape::Box ? collider : nullptr);
        }
        char* end = nullptr;
        const char* text = name.c_str() + 7;
        const float cost = std::strtof(text, &end);
        if (box && end != text)
        {
            const Matrix4& world = node.worldMatrix();
            const vector3& half = box->halfExtents();
            const vector3& middle = box->center();
            NavMeshArea area;
            area.cost = cost;
            area.low = 1e30f;
            area.high = -1e30f;
            const float sides[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
            for (int i = 0; i < 4; ++i)
            {
                for (const float up : {-1.f, 1.f})
                {
                    const vector3 corner = worldPoint(
                        world, vector3{middle.x + half.x * sides[i][0], middle.y + half.y * up, middle.z + half.z * sides[i][1]});
                    area.low = std::min(area.low, corner.y);
                    area.high = std::max(area.high, corner.y);
                    if (up < 0.f)
                    {
                        area.corners[i] = corner;
                    }
                }
            }
            areas.push_back(area);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            namedNodes(*child, linkRadius, links, areas);
        }
    }
}

} // namespace

void navigationNodes(const Node& root, float linkRadius, std::vector<NavMeshLink>& links, std::vector<NavMeshArea>& areas)
{
    namedNodes(root, linkRadius, links, areas);
}

void Navigation::meshBox(const vector3& centre, vector3& low, vector3& high) const
{
    // From as far below the node as the probe reaches to as far above, and room for an
    // agent to stand on the highest floor.
    low = vector3{centre.x - m_size.x * 0.5f, centre.y - m_probeDown, centre.z - m_size.y * 0.5f};
    high = vector3{centre.x + m_size.x * 0.5f, centre.y + m_probeUp + m_agentHeight, centre.z + m_size.y * 0.5f};
}

void Navigation::requestBake(const vector3& boxMin, const vector3& boxMax)
{
    const vector3 low{std::min(boxMin.x, boxMax.x), std::min(boxMin.y, boxMax.y), std::min(boxMin.z, boxMax.z)};
    const vector3 high{std::max(boxMin.x, boxMax.x), std::max(boxMin.y, boxMax.y), std::max(boxMin.z, boxMax.z)};
    if (m_bakePending && !m_partPending)
    {
        // The whole is to be baked already.
        return;
    }
    if (m_partPending)
    {
        m_partMin = vector3{std::min(m_partMin.x, low.x), std::min(m_partMin.y, low.y), std::min(m_partMin.z, low.z)};
        m_partMax = vector3{std::max(m_partMax.x, high.x), std::max(m_partMax.y, high.y), std::max(m_partMax.z, high.z)};
    }
    else
    {
        m_partMin = low;
        m_partMax = high;
    }
    m_partPending = true;
    m_bakePending = true;
    m_wait = 1;
}

bool Navigation::bakeBox(PhysicsWorld& physics, const Matrix4& world, const vector3& boxMin, const vector3& boxMax)
{
    if (!usesMesh() || !m_baked || m_mesh.rebuildMargin() <= 0.f)
    {
        bake(physics, world);
        return false;
    }
    const auto began = std::chrono::steady_clock::now();
    vector3 low;
    vector3 high;
    meshBox(vector3{world.m[12], world.m[13], world.m[14]}, low, high);
    // Whole tiles are built again: everything in them, and a border round them.
    const float margin = m_mesh.rebuildMargin() * 2.f + 64.f * std::max(0.05f, std::min(m_cellSize, m_agentRadius * 0.5f)) * 4.f;
    const vector3 from{std::max(low.x, std::min(boxMin.x, boxMax.x) - margin), low.y, std::max(low.z, std::min(boxMin.z, boxMax.z) - margin)};
    const vector3 to{std::min(high.x, std::max(boxMin.x, boxMax.x) + margin), high.y, std::min(high.z, std::max(boxMin.z, boxMax.z) + margin)};
    std::vector<vector3> triangles;
    if (to.x > from.x && to.z > from.z)
    {
        physics.staticTriangles(from, to, triangles, m_layerMask);
        m_mesh.rebuild(triangles, boxMin, boxMax);
        ++m_meshRevision;
    }
    m_bakePending = false;
    m_partPending = false;
    m_bakeMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count();
    logInfo("Navigation: a part of the mesh baked again in %.1f ms (%d polygons now)", m_bakeMs, m_mesh.polygonCount());
    return true;
}

void Navigation::gatherMesh(PhysicsWorld& physics, const vector3& centre, MeshInput& out) const
{
    meshBox(centre, out.low, out.high);
    physics.staticTriangles(out.low, out.high, out.triangles, m_layerMask);
    // Fine enough to wear the floor back from the walls by the agent's radius, whatever the
    // cell size asks: a cell wider than half the radius would round it up to a whole cell.
    out.settings.cellSize = std::max(0.05f, std::min(m_cellSize, m_agentRadius * 0.5f));
    out.settings.cellHeight = std::clamp(out.settings.cellSize * 0.5f, 0.05f, 0.2f);
    out.settings.agentRadius = m_agentRadius;
    out.settings.agentHeight = m_agentHeight;
    out.settings.stepHeight = m_stepHeight;
    const Node* top = node();
    while (top && top->parent())
    {
        top = top->parent();
    }
    if (top)
    {
        namedNodes(*top, std::max(0.5f, m_agentRadius * 1.5f), out.links, out.areas);
    }
}

void Navigation::bakeMesh(PhysicsWorld& physics, const vector3& centre)
{
    // One built aside is finished first: this one takes its place.
    finishBackground(true);
    m_grid.clear();
    ++m_meshRevision;
    MeshInput input;
    gatherMesh(physics, centre, input);
    if (!m_mesh.build(input.triangles, input.low, input.high, input.settings, input.links, input.areas))
    {
        logInfo("Navigation: no floor to walk on was found in the area (%d triangles)", static_cast<int>(input.triangles.size() / 3u));
    }
}

bool Navigation::floorAt(const vector3& at, float& y) const
{
    if (usesMesh())
    {
        return m_mesh.floorAt(at, y);
    }
    int x = 0;
    int z = 0;
    if (!m_grid.cellAt(at, x, z) || !m_grid.walkable(x, z))
    {
        return false;
    }
    y = m_grid.floorY(x, z);
    return true;
}

void Navigation::update(PhysicsWorld& physics, const Matrix4& world)
{
    if (!m_started)
    {
        m_started = true;
        if (m_bakeOnStart)
        {
            m_bakePending = true;
        }
        // The colliders of a scene that has just started enter the world at its first step.
        m_wait = 1;
    }
    if (m_job)
    {
        // A mesh is being built aside: it takes its place when ready, and what was asked
        // for meanwhile waits for that.
        if (!finishBackground(false))
        {
            return;
        }
    }
    if (!m_bakePending)
    {
        return;
    }
    if (m_wait > 0)
    {
        --m_wait;
        return;
    }
    if (m_partPending && m_baked)
    {
        m_partPending = false;
        bakeBox(physics, world, m_partMin, m_partMax);
        return;
    }
#if !defined(__EMSCRIPTEN__)
    if (m_background && usesMesh())
    {
        m_partPending = false;
        m_job = std::make_unique<Job>();
        m_job->requests = m_requests;
        m_job->began = std::chrono::steady_clock::now();
        gatherMesh(physics, vector3{world.m[12], world.m[13], world.m[14]}, m_job->input);
        Job* job = m_job.get();
        job->thread = std::thread([job]() {
            job->built = job->mesh.build(
                job->input.triangles, job->input.low, job->input.high, job->input.settings, job->input.links, job->input.areas);
            job->done.store(true);
        });
        return;
    }
#endif
    bake(physics, world);
}

NavAgent::NavAgent() : NodeObject(NodeObjectKind::NavAgent)
{
    // Not every agent of a scene looks for movers in the same update.
    m_sinceLook = kLookEvery * static_cast<float>((reinterpret_cast<std::uintptr_t>(this) >> 4) % 8u) / 8.f;
}

void NavAgent::setSpeed(float speed)
{
    m_speed = held(speed, 0.f, 1000.f, 3.5f);
}

void NavAgent::setStoppingDistance(float metres)
{
    m_stoppingDistance = held(metres, 0.f, 1000.f, 0.1f);
}

void NavAgent::setTurnSpeed(float degreesPerSecond)
{
    m_turnSpeed = held(degreesPerSecond, 0.f, 100000.f, 540.f);
}

void NavAgent::setRadius(float metres)
{
    m_radius = held(metres, 0.01f, 100.f, 0.4f);
}

void NavAgent::setDestination(const vector3& world)
{
    m_destination = world;
    m_hasDestination = true;
    m_pathDirty = true;
    m_state = NavAgentState::Moving;
}

void NavAgent::stop()
{
    m_hasDestination = false;
    m_pathDirty = false;
    m_path.clear();
    m_pathLinks.clear();
    m_onLink = false;
    m_pathIndex = 0;
    m_state = NavAgentState::Idle;
    m_velocity = vector3{};
    m_steered = vector3{};
    m_blocked = false;
}

void NavAgent::lookForMovers(const PhysicsWorld& physics, const vector3& position, float reach, float elapsed, bool flat)
{
    const Node* self = node();
    std::vector<Node*> found;
    physics.overlapMovers(position, reach, found, m_avoidLayers);
    for (Mover& mover : m_movers)
    {
        mover.seen = false;
    }
    for (Node* other : found)
    {
        if (!other || other == self)
        {
            continue;
        }
        const Collider* body = nullptr;
        const CharacterController* character = nullptr;
        bool agent = false;
        for (const auto& object : other->objects())
        {
            if (!object)
            {
                continue;
            }
            agent = agent || object->asNavAgent() != nullptr;
            body = body ? body : object->asCollider();
            character = character ? character : object->asCharacterController();
        }
        // The other agents come with the scene's list, each with the radius it was given.
        if (agent)
        {
            continue;
        }
        const Matrix4& world = other->worldMatrix();
        NavObstacle circle;
        circle.owner = other;
        bool moving = false;
        if (character)
        {
            circle.radius = character->radius();
            circle.position = vector3{world.m[12], world.m[13], world.m[14]};
            circle.velocity = character->velocity();
            moving = true;
        }
        else if (body && !body->isTrigger() && body->motionType() != MotionType::Static)
        {
            const float scaleX = std::sqrt(world.m[0] * world.m[0] + world.m[1] * world.m[1] + world.m[2] * world.m[2]);
            // The other side of its footprint: along z on a floor, along y in a 2D world.
            const int side = flat ? 4 : 8;
            const float scaleZ = std::sqrt(
                world.m[side] * world.m[side] + world.m[side + 1] * world.m[side + 1] + world.m[side + 2] * world.m[side + 2]);
            if (body->shape() == ColliderShape::Box)
            {
                circle.radius = std::max(
                    body->halfExtents().x * scaleX, (flat ? body->halfExtents().y : body->halfExtents().z) * scaleZ);
            }
            else if (body->shape() == ColliderShape::Sphere || body->shape() == ColliderShape::Capsule)
            {
                circle.radius = body->radius() * std::max(scaleX, scaleZ);
            }
            else
            {
                continue;
            }
            const vector3& centre = body->center();
            circle.position = vector3{
                world.m[0] * centre.x + world.m[4] * centre.y + world.m[8] * centre.z + world.m[12],
                world.m[1] * centre.x + world.m[5] * centre.y + world.m[9] * centre.z + world.m[13],
                world.m[2] * centre.x + world.m[6] * centre.y + world.m[10] * centre.z + world.m[14]};
            vector3 angular;
            moving = physics.tryGetBodyVelocity(*body, circle.velocity, angular);
        }
        else
        {
            continue;
        }
        Mover* known = nullptr;
        for (Mover& mover : m_movers)
        {
            known = mover.circle.owner == other ? &mover : known;
        }
        if (!known)
        {
            m_movers.emplace_back();
            known = &m_movers.back();
        }
        else if (!moving && elapsed > 1e-4f)
        {
            // A body something else moves (kinematic): how far it went since the last look.
            circle.velocity = (circle.position - known->seenAt) / elapsed;
        }
        known->circle = circle;
        known->seenAt = circle.position;
        known->seen = true;
    }
    m_movers.erase(
        std::remove_if(m_movers.begin(), m_movers.end(), [](const Mover& mover) { return !mover.seen; }),
        m_movers.end());
}

vector3 NavAgent::steer(const vector3& position, const vector3& wanted, const Navigation& navigation, float ahead, bool through) const
{
    const float speed = std::sqrt(wanted.x * wanted.x + wanted.z * wanted.z);
    if (speed < 1e-4f)
    {
        return wanted;
    }
    const bool kept = m_steered.x * m_steered.x + m_steered.z * m_steered.z > 1e-6f;
    // An agent that has stopped giving way no longer minds the agents that come after it in
    // an order all of them agree on (their nodes' addresses): of two that block each other,
    // one pushes on and the other still makes room.
    const Node* self = node();
    const auto cost = [&](float vx, float vz, float fraction) {
        float score = std::sqrt((vx - wanted.x) * (vx - wanted.x) + (vz - wanted.z) * (vz - wanted.z)) / speed;
        if (kept)
        {
            // A little for changing its mind, so it does not waver between two ways.
            score += 0.15f * std::sqrt((vx - m_steered.x) * (vx - m_steered.x) + (vz - m_steered.z) * (vz - m_steered.z)) / speed;
        }
        for (std::size_t i = 0; i < m_near.size(); ++i)
        {
            const NavObstacle& other = m_near[i];
            if (through && i < m_nearAgents && std::less<const Node*>()(other.owner, self))
            {
                continue;
            }
            const float px = other.position.x - position.x;
            const float pz = other.position.z - position.z;
            const float rx = vx - other.velocity.x;
            const float rz = vz - other.velocity.z;
            const float reach = m_radius + other.radius + 0.05f;
            const float apart = px * px + pz * pz;
            const float closing = px * rx + pz * rz;
            if (apart < reach * reach)
            {
                // Touching already: any way but apart costs, the more the faster it closes.
                if (closing > 0.f)
                {
                    score += 2.f + 4.f * closing / ((std::sqrt(apart) + 1e-4f) * speed);
                }
                continue;
            }
            const float pace = rx * rx + rz * rz;
            if (closing <= 0.f || pace < 1e-8f)
            {
                continue;
            }
            const float inside = closing * closing - pace * (apart - reach * reach);
            if (inside < 0.f)
            {
                continue;
            }
            const float when = (closing - std::sqrt(inside)) / pace;
            if (when < kHorizon)
            {
                score += kCollisionWeight * (1.f / std::max(when, 0.05f) - 1.f / kHorizon);
            }
        }
        if (fraction > 0.f)
        {
            // Not off the walkable floor.
            const float scale = ahead / speed;
            if (!navigation.lineClear(position, vector3{position.x + vx * scale, position.y, position.z + vz * scale}))
            {
                score += 8.f;
            }
        }
        return score;
    };

    // Turning one way costs a hair less than the other: two agents face to face then pass
    // on the same side instead of mirroring each other.
    static const float kAngles[] = {0.f, -15.f, 15.f, -30.f, 30.f, -50.f, 50.f, -75.f, 75.f, -105.f, 105.f, -140.f, 140.f, 180.f};
    static const float kFractions[] = {1.f, 0.6f, 0.25f};
    vector3 best{};
    float bestScore = cost(0.f, 0.f, 0.f);
    for (const float degrees : kAngles)
    {
        const float angle = degrees * 0.0174532925f;
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        const float dirX = wanted.x * c + wanted.z * s;
        const float dirZ = -wanted.x * s + wanted.z * c;
        for (const float fraction : kFractions)
        {
            const float score = cost(dirX * fraction, dirZ * fraction, fraction) + (degrees > 0.f ? 0.03f : 0.f);
            if (score < bestScore)
            {
                bestScore = score;
                best = vector3{dirX * fraction, 0.f, dirZ * fraction};
            }
        }
    }
    return best;
}

void NavAgent::update(
    float dt,
    const Navigation* navigation,
    CharacterController* character,
    const std::vector<NavObstacle>* agents,
    const PhysicsWorld* physics)
{
    Node* self = node();
    const auto rest = [&](NavAgentState state) {
        m_state = state;
        m_velocity = vector3{};
        m_steered = vector3{};
        m_blocked = false;
        if (character)
        {
            character->setDesiredVelocity(vector3{});
        }
    };
    if (!self || !m_hasDestination)
    {
        if (m_state == NavAgentState::Moving)
        {
            rest(NavAgentState::Idle);
        }
        return;
    }
    if (!navigation || !navigation->baked())
    {
        // A scene that has just started bakes at its second update: it waits for that.
        if (!navigation || !navigation->bakePending())
        {
            rest(NavAgentState::NoPath);
        }
        return;
    }
    // Everything below is worked out as the grid has it: on a floor that is the world; on
    // the XY plane the world's y and z change places, on the way in and on the way out.
    const bool flat = navigation->plane() == NavPlane::XY;
    const auto turned = [flat](const vector3& v) { return flat ? vector3{v.x, v.z, v.y} : v; };
    const Matrix4& world = self->worldMatrix();
    const vector3 worldPosition{world.m[12], world.m[13], world.m[14]};
    const vector3 position = turned(worldPosition);
    if (m_pathDirty || m_pathRevision != navigation->revision())
    {
        m_pathDirty = false;
        m_pathRevision = navigation->revision();
        m_pathIndex = 0;
        m_progressFrom = position;
        m_progressTime = 0.f;
        m_stuckTime = 0.f;
        m_blocked = false;
        m_onLink = false;
        if (!navigation->findPath(worldPosition, m_destination, m_path, &m_pathLinks))
        {
            rest(NavAgentState::NoPath);
            return;
        }
        m_state = NavAgentState::Moving;
    }
    if (m_state != NavAgentState::Moving || dt <= 0.f)
    {
        return;
    }

    // What is near enough to mind: the other agents first, then what else moves.
    m_near.clear();
    m_nearAgents = 0;
    if (m_avoidance)
    {
        if (physics)
        {
            m_sinceLook += dt;
            if (m_sinceLook >= kLookEvery)
            {
                lookForMovers(*physics, worldPosition, m_radius + m_speed * kHorizon + 1.f, m_sinceLook, flat);
                m_sinceLook = 0.f;
            }
            else
            {
                for (Mover& mover : m_movers)
                {
                    mover.circle.position = mover.circle.position + mover.circle.velocity * dt;
                }
            }
        }
        else
        {
            m_movers.clear();
        }
        const auto mind = [&](const NavObstacle& seen) {
            NavObstacle other = seen;
            other.position = turned(seen.position);
            other.velocity = turned(seen.velocity);
            if (other.owner == self || std::fabs(other.position.y - position.y) > kOtherFloor)
            {
                return;
            }
            const float dx = other.position.x - position.x;
            const float dz = other.position.z - position.z;
            const float pace = m_speed + std::sqrt(other.velocity.x * other.velocity.x + other.velocity.z * other.velocity.z);
            const float range = m_radius + other.radius + pace * kHorizon;
            if (dx * dx + dz * dz <= range * range)
            {
                m_near.push_back(other);
            }
        };
        if (agents)
        {
            for (const NavObstacle& other : *agents)
            {
                mind(other);
            }
        }
        m_nearAgents = m_near.size();
        for (const Mover& mover : m_movers)
        {
            mind(mover.circle);
        }
    }
    const bool crowded = !m_near.empty();

    // How far it got in the last second. Not far, with something in the way that stands
    // still: another way is looked for, round it.
    m_progressTime += dt;
    if (m_progressTime >= 1.f)
    {
        const float dx = position.x - m_progressFrom.x;
        const float dz = position.z - m_progressFrom.z;
        if (m_speed > 1e-3f && std::sqrt(dx * dx + dz * dz) < 0.25f * m_speed * m_progressTime)
        {
            m_stuckTime += m_progressTime;
        }
        else
        {
            m_stuckTime = 0.f;
            m_blocked = false;
        }
        m_progressFrom = position;
        m_progressTime = 0.f;
        if (m_stuckTime > 0.f && crowded)
        {
            std::vector<NavObstacle> still;
            for (const NavObstacle& other : m_near)
            {
                if (other.velocity.x * other.velocity.x + other.velocity.z * other.velocity.z < kStill * kStill)
                {
                    still.push_back(other);
                }
            }
            if (!still.empty())
            {
                std::vector<vector3> round;
                if (navigation->findPathRound(position, turned(m_destination), round, still, m_radius))
                {
                    for (vector3& point : round)
                    {
                        point = turned(point);
                    }
                    m_path = std::move(round);
                    m_pathLinks.clear();
                    m_pathIndex = 0;
                    m_blocked = false;
                }
                else
                {
                    m_blocked = true;
                }
            }
        }
    }

    // A link of the mesh (a drop, a jump, a ladder): straight to its far end, up and down
    // too, with no steering and no floor under it. A character is only sent that way along
    // the ground: its own gravity and steps do the rest, so its links are drops and steps.
    m_onLink = m_pathIndex < static_cast<int>(m_pathLinks.size()) && m_pathLinks[static_cast<std::size_t>(m_pathIndex)] != 0;
    if (m_onLink)
    {
        const vector3 target = m_path[static_cast<std::size_t>(m_pathIndex)];
        vector3 toward3 = target - worldPosition;
        if (character)
        {
            toward3.y = 0.f;
        }
        const float left = toward3.length();
        const float stride = m_speed * (character ? std::max(dt, 1.f / 30.f) : dt);
        m_steered = vector3{};
        if (left <= std::max(stride, 0.02f))
        {
            ++m_pathIndex;
            m_onLink = false;
            if (!character)
            {
                vector3 next = target;
                if (const Node* parent = self->parent())
                {
                    const Matrix4 toLocal = parent->worldMatrix().inverse();
                    next = vector3{
                        toLocal.m[0] * next.x + toLocal.m[4] * next.y + toLocal.m[8] * next.z + toLocal.m[12],
                        toLocal.m[1] * next.x + toLocal.m[5] * next.y + toLocal.m[9] * next.z + toLocal.m[13],
                        toLocal.m[2] * next.x + toLocal.m[6] * next.y + toLocal.m[10] * next.z + toLocal.m[14]};
                }
                self->setPosition(next);
            }
            if (m_pathIndex >= static_cast<int>(m_path.size()))
            {
                rest(NavAgentState::Arrived);
            }
            return;
        }
        m_velocity = toward3 / left * m_speed;
        if (character)
        {
            character->setDesiredVelocity(m_velocity);
        }
        else
        {
            vector3 next = worldPosition + m_velocity * dt;
            if (const Node* parent = self->parent())
            {
                const Matrix4 toLocal = parent->worldMatrix().inverse();
                next = vector3{
                    toLocal.m[0] * next.x + toLocal.m[4] * next.y + toLocal.m[8] * next.z + toLocal.m[12],
                    toLocal.m[1] * next.x + toLocal.m[5] * next.y + toLocal.m[9] * next.z + toLocal.m[13],
                    toLocal.m[2] * next.x + toLocal.m[6] * next.y + toLocal.m[10] * next.z + toLocal.m[14]};
            }
            self->setPosition(next);
        }
        return;
    }

    // Past every point it is already at; the last one counts as reached from the stopping
    // distance.
    // A character moves at the physics step, which is not this update's: it may cover as
    // much as a thirtieth of a second at once, and a point nearer than that would be
    // stepped over and turned back to for ever.
    const float step = character ? std::max(dt, 1.f / 30.f) : dt;
    const float pace = m_speed * step;
    vector3 toward;
    float distance = 0.f;
    bool last = false;
    for (;;)
    {
        if (m_pathIndex >= static_cast<int>(m_path.size()))
        {
            rest(NavAgentState::Arrived);
            return;
        }
        const vector3 target = turned(m_path[static_cast<std::size_t>(m_pathIndex)]);
        toward = vector3{target.x - position.x, 0.f, target.z - position.z};
        distance = toward.length();
        last = m_pathIndex + 1 == static_cast<int>(m_path.size());
        float reached = last ? std::max(m_stoppingDistance, 1e-3f) : std::max(pace, 0.02f);
        if (!last && crowded)
        {
            // Turned off its line by the others, it does not go back for the exact point.
            reached = std::max(reached, navigation->slack());
        }
        if (distance > reached)
        {
            // Nor when the point after this one is in plain sight already.
            if (!last && crowded && navigation->lineClear(position, turned(m_path[static_cast<std::size_t>(m_pathIndex) + 1])))
            {
                ++m_pathIndex;
                continue;
            }
            break;
        }
        ++m_pathIndex;
    }
    if (last && crowded)
    {
        // Something stands where it is going: beside it is as near as it gets.
        const vector3 target = turned(m_path.back());
        for (const NavObstacle& other : m_near)
        {
            const float dx = other.position.x - target.x;
            const float dz = other.position.z - target.z;
            const float room = other.radius + m_radius;
            if (other.velocity.x * other.velocity.x + other.velocity.z * other.velocity.z < kStill * kStill &&
                dx * dx + dz * dz < room * room && distance < room + m_radius + m_stoppingDistance + 0.1f)
            {
                rest(NavAgentState::Arrived);
                return;
            }
        }
    }
    vector3 direction = toward / distance;
    // No farther in one update than the point it walks to.
    float speed = std::min(m_speed, distance / step);
    vector3 velocity = direction * speed;
    if (crowded)
    {
        velocity = steer(position, velocity, *navigation, std::min(distance, m_speed * 0.3f), m_stuckTime >= kGiveWayFor);
        m_steered = velocity;
        speed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        if (speed > 1e-3f)
        {
            direction = velocity / speed;
        }
    }
    else
    {
        m_steered = vector3{};
    }
    m_velocity = turned(velocity);

    if (character)
    {
        character->setDesiredVelocity(m_velocity);
    }
    else
    {
        vector3 next = worldPosition + m_velocity * dt;
        float floor = 0.f;
        if (!flat && navigation->floorAt(next, floor))
        {
            // Onto the floor, a part of the way a frame so a step is not a jump.
            const float blend = std::min(1.f, dt * 12.f);
            next.y = position.y + (floor - position.y) * blend;
        }
        const Node* parent = self->parent();
        if (parent)
        {
            const Matrix4 toLocal = parent->worldMatrix().inverse();
            next = vector3{
                toLocal.m[0] * next.x + toLocal.m[4] * next.y + toLocal.m[8] * next.z + toLocal.m[12],
                toLocal.m[1] * next.x + toLocal.m[5] * next.y + toLocal.m[9] * next.z + toLocal.m[13],
                toLocal.m[2] * next.x + toLocal.m[6] * next.y + toLocal.m[10] * next.z + toLocal.m[14]};
        }
        self->setPosition(next);
    }

    if (m_turnSpeed > 0.f && speed > 1e-3f && !flat)
    {
        // +Z is forward: a yaw of 0 looks along it.
        const float wanted = std::atan2(direction.x, direction.z) * 57.2957795f;
        const vector3 euler = self->eulerDegrees();
        float delta = std::fmod(wanted - euler.y, 360.f);
        if (delta > 180.f)
        {
            delta -= 360.f;
        }
        else if (delta < -180.f)
        {
            delta += 360.f;
        }
        const float turn = m_turnSpeed * dt;
        self->setEulerDegrees(vector3{euler.x, euler.y + std::clamp(delta, -turn, turn), euler.z});
    }
}

} // namespace mh
