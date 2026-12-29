#include "MostlyHarmless/LiquidVolume.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/RenderSystem.h"
#include "Physics/Buoyancy.h"
#include "Physics/GroundBake.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mh
{

namespace
{

// The simulation runs at a fixed rate, whatever the frame rate: a step is this long in the
// world and kSimDt long in the simulation's own time (liquid_common.glsl), the pair the
// method is stable at.
constexpr float kStepSeconds = 1.f / 120.f;
constexpr float kSimDt = 0.2f;
constexpr int kMaxStepsPerFrame = 4;
constexpr float kGravity = -9.81f;
// A particle goes four fifths of a cell a step at most.
constexpr float kMaxSpeed = 4.f;
constexpr std::size_t kMaxCells = 2097152;
constexpr int kMaxSide = 256;
// The report has this many blocks a side at most.
constexpr int kMaxReportSide = 32;
// A granular material: its stiffness against a change of shape, as so many times the one
// against being squeezed, and what it holds together under no pressure, as the weight of
// so many cells of it (the skin every heap has, and what a cohesion of 1 adds).
constexpr float kShearStiffness = 3.f;
constexpr float kSkinCohesion = 0.1f;
constexpr float kCohesionCells = 3.f;

// LiquidParticle of liquid_common.glsl.
struct GpuParticle
{
    float position[4];
    float velocity[4];
    float c0[4];
    float c1[4];
    float c2[4];
    float shear[4];
};
static_assert(sizeof(GpuParticle) == 96, "a particle is six vec4 on the GPU");

// LiquidParams of liquid_common.glsl.
struct Params
{
    float viewProj[16];
    float boxMin[4];
    std::int32_t grid[4];
    float step[4];
    float fluid[4];
    std::int32_t emit[4];
    float draw[4];
    float grain[4];
};
static_assert(sizeof(Params) == 176, "the liquid's parameter block");
static_assert(sizeof(Params) <= ComputeDispatch::kMaxParamBytes, "a parameter block is small");

std::uint32_t groupsFor(std::uint32_t count)
{
    return (count + 63u) / 64u;
}

} // namespace

LiquidVolume::LiquidVolume() : NodeObject(NodeObjectKind::LiquidVolume) {}

LiquidVolume::~LiquidVolume()
{
    releaseGpu();
}

void LiquidVolume::onDetached()
{
    releaseGpu();
    restart();
}

void LiquidVolume::setExtents(const vector3& extents)
{
    m_extents = {std::max(0.5f, extents.x), std::max(0.5f, extents.y), std::max(0.5f, extents.z)};
    restart();
}

void LiquidVolume::setCellSize(float size)
{
    m_cellSize = std::clamp(size, 0.01f, 5.f);
    restart();
}

void LiquidVolume::setCapacity(int capacity)
{
    m_capacity = std::clamp(capacity, 1024, 1048576);
    restart();
}

void LiquidVolume::setRestDensity(float density)
{
    m_restDensity = std::clamp(density, 1.f, 16.f);
}

vector3 LiquidVolume::boxMin() const
{
    return {m_center.x - m_extents.x, m_center.y - m_extents.y, m_center.z - m_extents.z};
}

vector3 LiquidVolume::boxMax() const
{
    return {m_center.x + m_extents.x, m_center.y + m_extents.y, m_center.z + m_extents.z};
}

vector3 LiquidVolume::toCells(const vector3& world) const
{
    const vector3 low = boxMin();
    return {(world.x - low.x) / m_gridCell, (world.y - low.y) / m_gridCell, (world.z - low.z) / m_gridCell};
}

float LiquidVolume::speedToCells() const
{
    return kStepSeconds / (m_gridCell * kSimDt);
}

void LiquidVolume::gridSize(int& x, int& y, int& z) const
{
    x = m_grid[0];
    y = m_grid[1];
    z = m_grid[2];
}

void LiquidVolume::layout()
{
    // The cell asked for, unless the box would take more cells than the limit.
    float cell = m_cellSize;
    for (int attempt = 0; attempt < 16; ++attempt)
    {
        const float sides[3] = {2.f * m_extents.x / cell, 2.f * m_extents.y / cell, 2.f * m_extents.z / cell};
        const float most = std::max(sides[0], std::max(sides[1], sides[2]));
        const double cells = static_cast<double>(std::ceil(sides[0])) * std::ceil(sides[1]) * std::ceil(sides[2]);
        if (most <= static_cast<float>(kMaxSide) && cells <= static_cast<double>(kMaxCells))
        {
            break;
        }
        const float bySide = most / static_cast<float>(kMaxSide);
        const float byCount = static_cast<float>(std::cbrt(cells / static_cast<double>(kMaxCells)));
        cell *= std::max(1.02f, std::max(bySide, byCount));
    }
    m_gridCell = cell;
    m_grid[0] = std::clamp(static_cast<int>(std::ceil(2.f * m_extents.x / cell)), 8, kMaxSide);
    m_grid[1] = std::clamp(static_cast<int>(std::ceil(2.f * m_extents.y / cell)), 8, kMaxSide);
    m_grid[2] = std::clamp(static_cast<int>(std::ceil(2.f * m_extents.z / cell)), 8, kMaxSide);
    const int longest = std::max(m_grid[0], std::max(m_grid[1], m_grid[2]));
    m_reportSide = std::max(2, (longest + kMaxReportSide - 1) / kMaxReportSide);
    for (int axis = 0; axis < 3; ++axis)
    {
        m_reportGrid[axis] = (m_grid[axis] + m_reportSide - 1) / m_reportSide;
    }
}

void LiquidVolume::restart()
{
    releaseGpu();
    m_started = false;
    m_bakeNeeded = true;
    m_emits.clear();
    m_drains.clear();
    m_shapes.clear();
    m_moverSeen.clear();
    m_boxSeen.clear();
    m_time = 0.f;
    m_clearNeeded = false;
    m_report.clear();
    m_reportVolume = 0.f;
    m_floating = 0;
}

void LiquidVolume::clear()
{
    m_emits.clear();
    m_clearNeeded = true;
}

float LiquidVolume::groundHeight(float x, float z) const
{
    const vector3 low = boxMin();
    if (m_heights.empty() || m_grid[0] <= 0 || m_grid[2] <= 0)
    {
        return low.y;
    }
    const int cx = static_cast<int>(std::floor((x - low.x) / m_gridCell));
    const int cz = static_cast<int>(std::floor((z - low.z) / m_gridCell));
    if (cx < 0 || cz < 0 || cx >= m_grid[0] || cz >= m_grid[2])
    {
        return low.y;
    }
    return m_heights[static_cast<std::size_t>(cz) * static_cast<std::size_t>(m_grid[0]) + static_cast<std::size_t>(cx)];
}

void LiquidVolume::fill(const LiquidFill& block)
{
    if (static_cast<int>(m_emits.size()) >= kMaxEmits || m_grid[0] <= 0)
    {
        return;
    }
    // Rows a rest spacing apart: as many particles as the block holds at rest.
    const float spacing = std::pow(m_restDensity, -1.f / 3.f);
    const vector3 half{
        std::max(0.f, block.halfSize.x) / m_gridCell, std::max(0.f, block.halfSize.y) / m_gridCell,
        std::max(0.f, block.halfSize.z) / m_gridCell};
    const int across = std::max(1, static_cast<int>(std::floor(2.f * half.x / spacing)));
    const int up = std::max(1, static_cast<int>(std::floor(2.f * half.y / spacing)));
    const int along = std::max(1, static_cast<int>(std::floor(2.f * half.z / spacing)));
    const vector3 centre = toCells(block.center);
    Emit command{};
    command.centre[0] = centre.x;
    command.centre[1] = centre.y;
    command.centre[2] = centre.z;
    command.centre[3] = 0.f;
    command.halfSize[0] = half.x;
    command.halfSize[1] = half.y;
    command.halfSize[2] = half.z;
    command.velocity[3] = static_cast<float>(
        std::min<long long>(static_cast<long long>(across) * up * along, static_cast<long long>(m_capacity)));
    m_emits.push_back(command);
}

void LiquidVolume::emit(const vector3& center, const vector3& halfSize, const vector3& velocity, int count)
{
    if (count <= 0 || static_cast<int>(m_emits.size()) >= kMaxEmits || m_grid[0] <= 0)
    {
        return;
    }
    const vector3 centre = toCells(center);
    const float speed = speedToCells();
    Emit command{};
    command.centre[0] = centre.x;
    command.centre[1] = centre.y;
    command.centre[2] = centre.z;
    command.centre[3] = 1.f;
    command.halfSize[0] = std::max(0.f, halfSize.x) / m_gridCell;
    command.halfSize[1] = std::max(0.f, halfSize.y) / m_gridCell;
    command.halfSize[2] = std::max(0.f, halfSize.z) / m_gridCell;
    command.velocity[0] = velocity.x * speed;
    command.velocity[1] = velocity.y * speed;
    command.velocity[2] = velocity.z * speed;
    command.velocity[3] = static_cast<float>(std::min(count, m_capacity));
    m_emits.push_back(command);
}

void LiquidVolume::drain(const vector3& center, float radius)
{
    if (static_cast<int>(m_drains.size()) >= kMaxShapes || m_grid[0] <= 0)
    {
        return;
    }
    const vector3 centre = toCells(center);
    Shape shape{};
    shape.a[0] = shape.b[0] = centre.x;
    shape.a[1] = shape.b[1] = centre.y;
    shape.a[2] = shape.b[2] = centre.z;
    shape.a[3] = std::max(0.f, radius) / m_gridCell;
    shape.b[3] = 1.f;
    m_drains.push_back(shape);
}

int LiquidVolume::bake(PhysicsWorld* physics)
{
    layout();
    m_groundDirty = true;
    const vector3 low = boxMin();
    if (!physics)
    {
        m_heights.assign(static_cast<std::size_t>(m_grid[0]) * static_cast<std::size_t>(m_grid[2]), low.y);
        return 0;
    }
    return bakeGroundHeights(*physics, low, boxMax(), m_gridCell, m_grid[0], m_grid[2], m_heights);
}

void LiquidVolume::rebake(const vector3& boxMin, const vector3& boxMax)
{
    const float box[4] = {std::min(boxMin.x, boxMax.x), std::min(boxMin.z, boxMax.z),
                          std::max(boxMin.x, boxMax.x), std::max(boxMin.z, boxMax.z)};
    if (!m_patchNeeded)
    {
        m_patchNeeded = true;
        std::copy(box, box + 4, m_patch);
        return;
    }
    m_patch[0] = std::min(m_patch[0], box[0]);
    m_patch[1] = std::min(m_patch[1], box[1]);
    m_patch[2] = std::max(m_patch[2], box[2]);
    m_patch[3] = std::max(m_patch[3], box[3]);
}

void LiquidVolume::bakePatch(PhysicsWorld& physics)
{
    const std::size_t columns = static_cast<std::size_t>(m_grid[0]) * static_cast<std::size_t>(m_grid[2]);
    if (columns == 0 || m_heights.size() != columns)
    {
        return;
    }
    const vector3 low = boxMin();
    // A column more each side: the rays of a column beside the box may have found what stood in it.
    const int x0 = std::max(0, static_cast<int>(std::floor((m_patch[0] - low.x) / m_gridCell)) - 1);
    const int z0 = std::max(0, static_cast<int>(std::floor((m_patch[1] - low.z) / m_gridCell)) - 1);
    const int x1 = std::min(m_grid[0] - 1, static_cast<int>(std::floor((m_patch[2] - low.x) / m_gridCell)) + 1);
    const int z1 = std::min(m_grid[2] - 1, static_cast<int>(std::floor((m_patch[3] - low.z) / m_gridCell)) + 1);
    if (x0 > x1 || z0 > z1)
    {
        return;
    }
    bakeGroundHeightsRegion(physics, low, boxMax(), m_gridCell, m_grid[0], m_grid[2], x0, z0, x1, z1, m_heights);
    m_groundDirty = true;
}

void LiquidVolume::gatherMovers(PhysicsWorld& physics, float dt)
{
    m_shapes.clear();
    m_moversLeftOut = 0;
    m_floating = 0;
    const vector3 boxLow = boxMin();
    const vector3 boxHigh = boxMax();
    std::vector<Node*> nodes;
    // The bounds of what moves: the ground in the box is not looked at.
    physics.overlapMovers(m_center, m_extents.length() + 1.f, nodes);
    std::unordered_map<const Node*, vector3> seen;
    std::unordered_map<const Collider*, Seen> boxes;
    const float speed = speedToCells();
    for (Node* node : nodes)
    {
        if (!node)
        {
            continue;
        }
        if (m_granular && gatherBoxes(*node, dt, boxes))
        {
            continue;
        }
        float radius = 0.f;
        float halfHeight = 0.f;
        vector3 offset;
        if (!moverCapsule(*node, radius, halfHeight, offset))
        {
            continue;
        }
        const Matrix4& world = node->worldMatrix();
        const vector3 center{
            world.m[0] * offset.x + world.m[4] * offset.y + world.m[8] * offset.z + world.m[12],
            world.m[1] * offset.x + world.m[5] * offset.y + world.m[9] * offset.z + world.m[13],
            world.m[2] * offset.x + world.m[6] * offset.y + world.m[10] * offset.z + world.m[14]};
        // The sphere asked for reaches past the box: what does not touch the box meets no liquid.
        const float tall = std::max(halfHeight, radius);
        if (center.x + radius < boxLow.x || center.x - radius > boxHigh.x || center.y + tall < boxLow.y ||
            center.y - tall > boxHigh.y || center.z + radius < boxLow.z || center.z - radius > boxHigh.z)
        {
            continue;
        }
        // How it moved since the last update is how the liquid in it moves.
        vector3 velocity;
        const auto before = m_moverSeen.find(node);
        if (before != m_moverSeen.end() && dt > 1.0e-5f)
        {
            velocity = (center - before->second) * (1.f / dt);
        }
        seen[node] = center;
        if (m_buoyancy && !m_granular && !m_report.empty())
        {
            for (const auto& object : node->objects())
            {
                Collider* collider = object ? object->asCollider() : nullptr;
                if (collider && !collider->isTrigger() && collider->motionType() == MotionType::Dynamic)
                {
                    // The level is read a block and a half from the body's side: the
                    // liquid is pushed out of where the body is.
                    BuoyancyLiquid liquid;
                    liquid.density = m_density;
                    liquid.drag = m_drag;
                    liquid.gravity = physics.gravity() * m_gravityScale;
                    liquid.margin = 1.5f * m_gridCell * static_cast<float>(m_reportSide);
                    liquid.level = [this](float x, float z, float& level) { return surfaceHeight(x, z, level); };
                    liquid.stream = [this](const vector3& point) { return velocityAt(point); };
                    m_floating += floatBody(physics, *collider, center, radius, halfHeight, dt, liquid) ? 1 : 0;
                    break;
                }
            }
        }
        // A body past the list's end still floats, and does not move the liquid.
        if (static_cast<int>(m_shapes.size()) >= kMaxShapes)
        {
            ++m_moversLeftOut;
            continue;
        }
        const float half = std::max(0.f, halfHeight - radius);
        const vector3 low = toCells({center.x, center.y - half, center.z});
        const vector3 high = toCells({center.x, center.y + half, center.z});
        Shape shape{};
        shape.a[0] = low.x;
        shape.a[1] = low.y;
        shape.a[2] = low.z;
        shape.a[3] = radius / m_gridCell;
        shape.b[0] = high.x;
        shape.b[1] = high.y;
        shape.b[2] = high.z;
        shape.velocity[0] = velocity.x * speed;
        shape.velocity[1] = velocity.y * speed;
        shape.velocity[2] = velocity.z * speed;
        m_shapes.push_back(shape);
    }
    m_moverSeen.swap(seen);
    m_boxSeen.swap(boxes);
}

bool LiquidVolume::gatherBoxes(const Node& node, float dt, std::unordered_map<const Collider*, Seen>& seen)
{
    bool any = false;
    const float speed = speedToCells();
    // A turn in radians a second, as one a unit of the simulation's time.
    const float turning = kStepSeconds / kSimDt;
    for (const auto& object : node.objects())
    {
        const Collider* collider = object ? object->asCollider() : nullptr;
        if (!collider || collider->isTrigger() || collider->motionType() == MotionType::Static ||
            collider->shape() != ColliderShape::Box)
        {
            continue;
        }
        any = true;
        const Matrix4& world = node.worldMatrix();
        {
            // What does not touch the box meets no sand.
            const vector3 middle = collider->center();
            const vector3 at{world.m[0] * middle.x + world.m[4] * middle.y + world.m[8] * middle.z + world.m[12],
                             world.m[1] * middle.x + world.m[5] * middle.y + world.m[9] * middle.z + world.m[13],
                             world.m[2] * middle.x + world.m[6] * middle.y + world.m[10] * middle.z + world.m[14]};
            const float reach = collider->halfExtents().length();
            const vector3 boxLow = boxMin();
            const vector3 boxHigh = boxMax();
            if (at.x + reach < boxLow.x || at.x - reach > boxHigh.x || at.y + reach < boxLow.y ||
                at.y - reach > boxHigh.y || at.z + reach < boxLow.z || at.z - reach > boxHigh.z)
            {
                continue;
            }
        }
        if (static_cast<int>(m_shapes.size()) >= kMaxShapes)
        {
            ++m_moversLeftOut;
            break;
        }
        // The node's axes without its scale: a box collider's size is not scaled.
        Matrix4 rotation = Matrix4::identity();
        for (int axis = 0; axis < 3; ++axis)
        {
            const float* column = &world.m[axis * 4];
            const float length = std::sqrt(column[0] * column[0] + column[1] * column[1] + column[2] * column[2]);
            const float inverse = length > 1.0e-6f ? 1.f / length : 0.f;
            rotation.m[axis * 4 + 0] = column[0] * inverse;
            rotation.m[axis * 4 + 1] = column[1] * inverse;
            rotation.m[axis * 4 + 2] = column[2] * inverse;
        }
        const quaternion turn = quaternion::fromMatrix(rotation).normalized();
        const vector3 offset = collider->center();
        const vector3 center{
            world.m[0] * offset.x + world.m[4] * offset.y + world.m[8] * offset.z + world.m[12],
            world.m[1] * offset.x + world.m[5] * offset.y + world.m[9] * offset.z + world.m[13],
            world.m[2] * offset.x + world.m[6] * offset.y + world.m[10] * offset.z + world.m[14]};
        vector3 velocity;
        vector3 spin;
        const auto before = m_boxSeen.find(collider);
        if (before != m_boxSeen.end() && dt > 1.0e-5f)
        {
            velocity = (center - before->second.center) * (1.f / dt);
            // The turn since the last update: twice the vector part of now times the
            // inverse of before, for the small turns of a frame.
            const quaternion was{before->second.turn[0], before->second.turn[1], before->second.turn[2], before->second.turn[3]};
            const quaternion change = turn * was.conjugated();
            const float sign = change.w < 0.f ? -1.f : 1.f;
            spin = vector3{change.x, change.y, change.z} * (2.f * sign / dt);
        }
        Seen now;
        now.center = center;
        now.turn[0] = turn.x;
        now.turn[1] = turn.y;
        now.turn[2] = turn.z;
        now.turn[3] = turn.w;
        seen[collider] = now;

        // A plate thinner than the grid sees would let the sand through.
        const float least = 0.75f * m_gridCell;
        const vector3 half = collider->halfExtents();
        const vector3 at = toCells(center);
        Shape shape{};
        shape.a[0] = at.x;
        shape.a[1] = at.y;
        shape.a[2] = at.z;
        shape.b[0] = std::max(half.x, least) / m_gridCell;
        shape.b[1] = std::max(half.y, least) / m_gridCell;
        shape.b[2] = std::max(half.z, least) / m_gridCell;
        shape.b[3] = 2.f;
        shape.velocity[0] = velocity.x * speed;
        shape.velocity[1] = velocity.y * speed;
        shape.velocity[2] = velocity.z * speed;
        shape.turn[0] = turn.x;
        shape.turn[1] = turn.y;
        shape.turn[2] = turn.z;
        shape.turn[3] = turn.w;
        shape.spin[0] = spin.x * turning;
        shape.spin[1] = spin.y * turning;
        shape.spin[2] = spin.z * turning;
        m_shapes.push_back(shape);
    }
    return any;
}

void LiquidVolume::sampleReport(const vector3& point, float out[4]) const
{
    out[0] = out[1] = out[2] = out[3] = 0.f;
    if (m_report.empty())
    {
        return;
    }
    const vector3 low = boxMin();
    const float block = m_gridCell * static_cast<float>(m_reportSide);
    // A block's value is at its middle.
    const float q[3] = {(point.x - low.x) / block - 0.5f, (point.y - low.y) / block - 0.5f, (point.z - low.z) / block - 0.5f};
    int base[3];
    float part[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        const float floor = std::floor(q[axis]);
        base[axis] = static_cast<int>(floor);
        part[axis] = q[axis] - floor;
    }
    for (int corner = 0; corner < 8; ++corner)
    {
        const int x = base[0] + (corner & 1);
        const int y = base[1] + ((corner >> 1) & 1);
        const int z = base[2] + (corner >> 2);
        if (x < 0 || y < 0 || z < 0 || x >= m_reportGrid[0] || y >= m_reportGrid[1] || z >= m_reportGrid[2])
        {
            continue;
        }
        const float weight = ((corner & 1) ? part[0] : 1.f - part[0]) * (((corner >> 1) & 1) ? part[1] : 1.f - part[1]) *
                             ((corner >> 2) ? part[2] : 1.f - part[2]);
        const float* value =
            &m_report[(static_cast<std::size_t>(z) * m_reportGrid[1] + y) * m_reportGrid[0] * 4 + static_cast<std::size_t>(x) * 4];
        // The velocity counts by how much liquid carries it.
        out[0] += value[0] * value[3] * weight;
        out[1] += value[1] * value[3] * weight;
        out[2] += value[2] * value[3] * weight;
        out[3] += value[3] * weight;
    }
    if (out[3] > 1.0e-5f)
    {
        out[0] /= out[3];
        out[1] /= out[3];
        out[2] /= out[3];
    }
}

float LiquidVolume::fillAt(const vector3& point) const
{
    float value[4];
    sampleReport(point, value);
    return value[3];
}

vector3 LiquidVolume::velocityAt(const vector3& point) const
{
    float value[4];
    sampleReport(point, value);
    if (value[3] < 0.05f)
    {
        return {};
    }
    const float speed = 1.f / speedToCells();
    return {value[0] * speed, value[1] * speed, value[2] * speed};
}

bool LiquidVolume::surfaceHeight(float x, float z, float& height) const
{
    if (m_report.empty())
    {
        return false;
    }
    const vector3 low = boxMin();
    const float block = m_gridCell * static_cast<float>(m_reportSide);
    // From the top down: the first block that is half full. The liquid in it and what
    // there is in the one above, stacked from its bottom, end at the surface.
    float above = 0.f;
    for (int y = m_reportGrid[1] - 1; y >= 0; --y)
    {
        const float middle = low.y + (static_cast<float>(y) + 0.5f) * block;
        const float full = fillAt({x, middle, z});
        if (full >= 0.5f)
        {
            height = middle - 0.5f * block + block * (std::min(full, 1.f) + std::min(above, 1.f));
            return true;
        }
        above = full;
    }
    return false;
}

float LiquidVolume::fillIn(const vector3& center, const vector3& halfSize) const
{
    if (m_report.empty())
    {
        return 0.f;
    }
    // A sample a block apart, at least two an axis.
    const float block = m_gridCell * static_cast<float>(m_reportSide);
    const float half[3] = {std::max(halfSize.x, 0.f), std::max(halfSize.y, 0.f), std::max(halfSize.z, 0.f)};
    int count[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        count[axis] = std::clamp(static_cast<int>(std::ceil(2.f * half[axis] / block)), 2, 64);
    }
    double sum = 0.0;
    for (int z = 0; z < count[2]; ++z)
    {
        for (int y = 0; y < count[1]; ++y)
        {
            for (int x = 0; x < count[0]; ++x)
            {
                const vector3 at{
                    center.x - half[0] + 2.f * half[0] * (static_cast<float>(x) + 0.5f) / static_cast<float>(count[0]),
                    center.y - half[1] + 2.f * half[1] * (static_cast<float>(y) + 0.5f) / static_cast<float>(count[1]),
                    center.z - half[2] + 2.f * half[2] * (static_cast<float>(z) + 0.5f) / static_cast<float>(count[2])};
                sum += std::min(fillAt(at), 1.f);
            }
        }
    }
    return static_cast<float>(sum / (static_cast<double>(count[0]) * count[1] * count[2]));
}

void LiquidVolume::takeReport()
{
    if (!m_compute || m_reportTicket == 0)
    {
        return;
    }
    const std::size_t blocks =
        static_cast<std::size_t>(m_reportGrid[0]) * static_cast<std::size_t>(m_reportGrid[1]) * static_cast<std::size_t>(m_reportGrid[2]);
    std::vector<float> arrived(blocks * 4);
    if (!m_compute->takeReadback(m_reportTicket, arrived.data(), arrived.size() * sizeof(float)))
    {
        return;
    }
    m_reportTicket = 0;
    m_report.swap(arrived);
    // All of it: each block's fill is of the cells of it above the ground, which the CPU
    // has too.
    const vector3 low = boxMin();
    double cells = 0.0;
    for (int z = 0; z < m_reportGrid[2]; ++z)
    {
        for (int x = 0; x < m_reportGrid[0]; ++x)
        {
            for (int y = 0; y < m_reportGrid[1]; ++y)
            {
                const float full =
                    m_report[(static_cast<std::size_t>(z) * m_reportGrid[1] + y) * m_reportGrid[0] * 4 + static_cast<std::size_t>(x) * 4 + 3];
                if (full <= 0.f)
                {
                    continue;
                }
                int open = 0;
                for (int fz = z * m_reportSide; fz < std::min((z + 1) * m_reportSide, m_grid[2]); ++fz)
                {
                    for (int fx = x * m_reportSide; fx < std::min((x + 1) * m_reportSide, m_grid[0]); ++fx)
                    {
                        const float ground =
                            (m_heights[static_cast<std::size_t>(fz) * m_grid[0] + fx] - low.y) / m_gridCell;
                        for (int fy = y * m_reportSide; fy < std::min((y + 1) * m_reportSide, m_grid[1]); ++fy)
                        {
                            open += static_cast<float>(fy) + 0.5f < ground ? 0 : 1;
                        }
                    }
                }
                cells += static_cast<double>(full) * open;
            }
        }
    }
    m_reportVolume = static_cast<float>(cells * m_gridCell * m_gridCell * m_gridCell);
}

void LiquidVolume::update(float dt, const Matrix4& world, PhysicsWorld* physics)
{
    const vector3 center{world.m[12], world.m[13], world.m[14]};
    if (!m_centerKnown || center.x != m_center.x || center.y != m_center.y || center.z != m_center.z)
    {
        m_center = center;
        m_centerKnown = true;
        m_bakeNeeded = true;
    }
    if (m_bakeNeeded)
    {
        const int hits = bake(physics);
        if (physics)
        {
            // The colliders reach the physics world at its first step, which may come after
            // this: a bake that finds nothing is tried again for a while before it is believed.
            if (hits == 0 && m_emptyBakes < 20)
            {
                ++m_emptyBakes;
                return;
            }
        }
        m_emptyBakes = 0;
        m_bakeNeeded = false;
        m_patchNeeded = false;
        m_groundDirty = true;
    }
    else if (m_patchNeeded)
    {
        m_patchNeeded = false;
        if (physics)
        {
            bakePatch(*physics);
        }
    }
    if (!m_started)
    {
        m_started = true;
        for (const LiquidFill& block : m_initialFills)
        {
            fill(block);
        }
    }
    takeReport();
    if (physics)
    {
        gatherMovers(*physics, dt);
    }
    else
    {
        m_shapes.clear();
    }
    m_time = std::min(m_time + std::max(0.f, dt), kStepSeconds * static_cast<float>(kMaxStepsPerFrame));
}

void LiquidVolume::rebuildMesh()
{
    // An octahedron of radius 1: eight faces are enough for a drop this small.
    const vector3 corners[6] = {{1.f, 0.f, 0.f}, {-1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, -1.f, 0.f}, {0.f, 0.f, 1.f}, {0.f, 0.f, -1.f}};
    std::vector<Vertex> vertices;
    for (const vector3& corner : corners)
    {
        Vertex vertex;
        vertex.position = corner;
        vertex.normal = corner;
        vertex.tangent = {corner.y, corner.z, corner.x};
        vertices.push_back(vertex);
    }
    // Counter-clockwise from outside.
    std::vector<std::uint32_t> indices = {0, 2, 4, 4, 2, 1, 1, 2, 5, 5, 2, 0, 4, 3, 0, 1, 3, 4, 5, 3, 1, 0, 3, 5};
    m_mesh.setVertices(std::move(vertices));
    m_mesh.setIndices(std::move(indices));
    m_mesh.addSubMesh({"", 0, m_mesh.indexCount()});
    m_meshMade = true;
}

bool LiquidVolume::ensureGpu(RenderSystem& renderSystem)
{
    GpuCompute* compute = renderSystem.compute();
    if (!compute)
    {
        if (!m_unsupportedLogged)
        {
            m_unsupportedLogged = true;
            logError("LiquidVolume: this renderer does not compute on the GPU, so the liquid is not simulated");
        }
        return false;
    }
    const int cells = m_grid[0] * m_grid[1] * m_grid[2];
    const int columns = m_grid[0] * m_grid[2];
    if (m_compute == compute && m_gpuCapacity == m_capacity && m_gpuCells == cells && m_gpuColumns == columns)
    {
        return true;
    }
    releaseGpu();
    const char* names[9] = {"liquid_clear", "liquid_p2g", "liquid_force", "liquid_grid", "liquid_g2p", "liquid_emit", "liquid_present", "liquid_report", "liquid_column"};
    for (int i = 0; i < 9; ++i)
    {
        m_programs[i] = compute->program(names[i]);
        if (m_programs[i] == 0)
        {
            if (!m_unsupportedLogged)
            {
                m_unsupportedLogged = true;
                logError("LiquidVolume: the program %s is missing, so the liquid is not simulated", names[i]);
            }
            return false;
        }
    }
    const std::size_t capacity = static_cast<std::size_t>(m_capacity);
    m_compute = compute;
    m_particles = compute->createBuffer(capacity * sizeof(GpuParticle));
    m_cells = compute->createBuffer(static_cast<std::size_t>(cells) * 16);
    m_moved = compute->createBuffer(static_cast<std::size_t>(cells) * 16);
    m_ground = compute->createBuffer(static_cast<std::size_t>(columns) * 4);
    m_shapeBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxShapes) * sizeof(Shape));
    m_emitBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxEmits) * sizeof(Emit));
    m_tickets = compute->createBuffer(16);
    m_instances = compute->createBuffer((capacity + 1) * sizeof(InstanceMatrices));
    m_columns = compute->createBuffer(static_cast<std::size_t>(columns) * 4);
    m_reportBuffer = compute->createBuffer(
        static_cast<std::size_t>(m_reportGrid[0]) * static_cast<std::size_t>(m_reportGrid[1]) * static_cast<std::size_t>(m_reportGrid[2]) * 16);
    if (!m_particles || !m_cells || !m_moved || !m_ground || !m_shapeBuffer || !m_emitBuffer || !m_tickets || !m_instances || !m_columns ||
        !m_reportBuffer)
    {
        logError("LiquidVolume: no GPU memory for %d particles in %d cells", m_capacity, cells);
        releaseGpu();
        return false;
    }
    m_gpuCapacity = m_capacity;
    m_gpuCells = cells;
    m_gpuColumns = columns;
    m_groundDirty = true;
    return true;
}

void LiquidVolume::releaseGpu()
{
    if (m_compute)
    {
        const std::uint32_t buffers[] = {m_particles, m_cells,    m_moved,     m_ground,  m_shapeBuffer,
                                         m_emitBuffer, m_tickets, m_instances, m_columns, m_reportBuffer};
        for (std::uint32_t buffer : buffers)
        {
            if (buffer != 0)
            {
                m_compute->destroyBuffer(buffer);
            }
        }
    }
    m_compute = nullptr;
    m_particles = m_cells = m_moved = m_ground = m_shapeBuffer = m_emitBuffer = m_tickets = m_instances = m_columns = 0;
    m_reportBuffer = 0;
    m_reportTicket = 0;
    m_gpuCapacity = 0;
    m_gpuCells = 0;
    m_gpuColumns = 0;
    m_readTicket = 0;
}

bool LiquidVolume::requestParticles()
{
    if (!m_compute || m_readTicket != 0)
    {
        return false;
    }
    m_readTicket = m_compute->requestReadback(m_particles, 0, static_cast<std::size_t>(m_gpuCapacity) * sizeof(GpuParticle));
    return m_readTicket != 0;
}

bool LiquidVolume::takeParticles(std::vector<LiquidParticle>& out)
{
    if (!m_compute || m_readTicket == 0)
    {
        return false;
    }
    std::vector<GpuParticle> raw(static_cast<std::size_t>(m_gpuCapacity));
    if (!m_compute->takeReadback(m_readTicket, raw.data(), raw.size() * sizeof(GpuParticle)))
    {
        return false;
    }
    m_readTicket = 0;
    out.clear();
    const vector3 low = boxMin();
    const float speed = 1.f / speedToCells();
    for (const GpuParticle& particle : raw)
    {
        if (particle.position[3] < 0.5f)
        {
            continue;
        }
        LiquidParticle made;
        made.position = {low.x + particle.position[0] * m_gridCell, low.y + particle.position[1] * m_gridCell,
                         low.z + particle.position[2] * m_gridCell};
        made.velocity = {particle.velocity[0] * speed, particle.velocity[1] * speed, particle.velocity[2] * speed};
        out.push_back(made);
    }
    return true;
}

void LiquidVolume::submit(RenderSystem& renderSystem, const Material& material)
{
    // Nothing before the first update: the editor shows no liquid.
    if (!m_started || m_grid[0] <= 0 || !ensureGpu(renderSystem))
    {
        return;
    }
    GpuCompute& compute = *m_compute;
    ++m_frame;
    if (m_groundDirty)
    {
        // The ground in cells above the bottom of the box, as the programs count.
        const vector3 low = boxMin();
        std::vector<float> ground(m_heights.size());
        for (std::size_t i = 0; i < m_heights.size(); ++i)
        {
            ground[i] = (m_heights[i] - low.y) / m_gridCell;
        }
        compute.writeBuffer(m_ground, 0, ground.data(), ground.size() * sizeof(float));
        m_groundDirty = false;
    }
    if (m_clearNeeded)
    {
        const std::vector<GpuParticle> none(static_cast<std::size_t>(m_gpuCapacity));
        compute.writeBuffer(m_particles, 0, none.data(), none.size() * sizeof(GpuParticle));
        m_clearNeeded = false;
    }
    if (!m_meshMade)
    {
        rebuildMesh();
    }

    // What the liquid meets this frame: the drains, then the movers there is room for.
    std::vector<Shape> shapes = m_drains;
    int leftOut = m_moversLeftOut;
    for (const Shape& mover : m_shapes)
    {
        if (static_cast<int>(shapes.size()) < kMaxShapes)
        {
            shapes.push_back(mover);
        }
        else
        {
            ++leftOut;
        }
    }
    m_drains.clear();
    if (leftOut > 0 && !m_shapesLogged)
    {
        m_shapesLogged = true;
        logWarn("LiquidVolume: %d moving bodies do not move the liquid: it meets %d drains and bodies at most", leftOut,
                kMaxShapes);
    }
    if (!shapes.empty())
    {
        compute.writeBuffer(m_shapeBuffer, 0, shapes.data(), shapes.size() * sizeof(Shape));
    }

    const vector3 low = boxMin();
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    const float spacing = std::pow(m_restDensity, -1.f / 3.f);
    Params params{};
    std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
    params.boxMin[0] = low.x;
    params.boxMin[1] = low.y;
    params.boxMin[2] = low.z;
    params.boxMin[3] = m_gridCell;
    params.grid[0] = m_grid[0];
    params.grid[1] = m_grid[1];
    params.grid[2] = m_grid[2];
    params.grid[3] = m_gpuCapacity;
    params.step[0] = kSimDt;
    // Metres a second squared into cells a unit of simulation time squared.
    params.step[1] = kGravity * m_gravityScale * kStepSeconds * kStepSeconds / (m_gridCell * kSimDt * kSimDt);
    params.step[2] = m_stiffness;
    params.step[3] = m_restDensity;
    params.fluid[0] = m_viscosity;
    params.fluid[1] = kMaxSpeed;
    params.fluid[2] = static_cast<float>(shapes.size());
    params.fluid[3] = spacing;
    params.draw[0] = spacing * m_gridCell * 0.6f;
    params.draw[1] = static_cast<float>(m_reportSide);
    // A heap of sand has to stand: only a liquid's thin layers run.
    params.draw[2] = m_granular ? 0.f : m_spread;
    if (m_granular)
    {
        // What the heap holds for each unit of pressure, from the angle it rests at (the
        // cone that meets the angle when the material is squeezed along one axis).
        const float sine = std::sin(m_frictionAngle * 3.14159265f / 180.f);
        const float weight = m_restDensity * std::abs(params.step[1]);
        params.grain[0] = kShearStiffness * m_stiffness;
        params.grain[1] = std::sqrt(2.f / 3.f) * 6.f * sine / (3.f - sine);
        // The skin of a heap is under no pressure and would run off it like water: it
        // holds the weight of a part of a cell without it.
        params.grain[2] = (kSkinCohesion + m_cohesion * kCohesionCells) * weight;
        params.grain[3] = std::tan(m_frictionAngle * 3.14159265f / 180.f);
    }

    const std::uint32_t particleGroups = groupsFor(static_cast<std::uint32_t>(m_gpuCapacity));
    const std::uint32_t cellGroups = groupsFor(static_cast<std::uint32_t>(m_gpuCells));
    if (!m_emits.empty())
    {
        // Each command takes the tickets after the one before it.
        std::uint32_t tickets = 0;
        for (Emit& command : m_emits)
        {
            command.halfSize[3] = static_cast<float>(tickets);
            tickets += static_cast<std::uint32_t>(command.velocity[3]);
        }
        const std::uint32_t none[4] = {0, 0, 0, 0};
        compute.writeBuffer(m_tickets, 0, none, sizeof(none));
        compute.writeBuffer(m_emitBuffer, 0, m_emits.data(), m_emits.size() * sizeof(Emit));
        params.emit[0] = static_cast<std::int32_t>(m_emits.size());
        params.emit[1] = static_cast<std::int32_t>(std::min<std::uint32_t>(tickets, 0x7FFFFFFFu));
        params.emit[2] = static_cast<std::int32_t>(m_frame & 0xFFFFu);
        ComputeDispatch put;
        put.program = m_programs[5];
        put.buffers[0] = m_particles;
        put.buffers[1] = m_tickets;
        put.buffers[2] = m_emitBuffer;
        put.params = &params;
        put.paramBytes = sizeof(params);
        put.groupsX = particleGroups;
        compute.dispatch(put);
        m_emits.clear();
    }

    int steps = 0;
    while (m_time >= kStepSeconds && steps < kMaxStepsPerFrame)
    {
        m_time -= kStepSeconds;
        ++steps;
        ComputeDispatch clear;
        clear.program = m_programs[0];
        clear.buffers[0] = m_cells;
        clear.params = &params;
        clear.paramBytes = sizeof(params);
        clear.groupsX = cellGroups;
        compute.dispatch(clear);

        ComputeDispatch scatter;
        scatter.program = m_programs[1];
        scatter.buffers[0] = m_particles;
        scatter.buffers[1] = m_cells;
        scatter.params = &params;
        scatter.paramBytes = sizeof(params);
        scatter.groupsX = particleGroups;
        compute.dispatch(scatter);

        ComputeDispatch force = scatter;
        force.program = m_programs[2];
        compute.dispatch(force);

        if (params.draw[2] > 0.f)
        {
            // How deep the layer on the ground is, for the grid's pass to move the thin ones by.
            ComputeDispatch column;
            column.program = m_programs[8];
            column.buffers[0] = m_cells;
            column.buffers[1] = m_ground;
            column.buffers[2] = m_columns;
            column.params = &params;
            column.paramBytes = sizeof(params);
            column.groupsX = groupsFor(static_cast<std::uint32_t>(m_gpuColumns));
            compute.dispatch(column);
        }

        ComputeDispatch grid;
        grid.program = m_programs[3];
        grid.buffers[0] = m_cells;
        grid.buffers[1] = m_moved;
        grid.buffers[2] = m_ground;
        grid.buffers[3] = m_shapeBuffer;
        grid.buffers[4] = m_columns;
        grid.params = &params;
        grid.paramBytes = sizeof(params);
        grid.groupsX = cellGroups;
        compute.dispatch(grid);

        ComputeDispatch gather;
        gather.program = m_programs[4];
        gather.buffers[0] = m_particles;
        gather.buffers[1] = m_moved;
        gather.buffers[2] = m_ground;
        gather.buffers[3] = m_shapeBuffer;
        gather.params = &params;
        gather.paramBytes = sizeof(params);
        gather.groupsX = particleGroups;
        compute.dispatch(gather);
    }

    // The report, asked for again as soon as the last one has arrived.
    if (m_reportTicket == 0 && steps > 0)
    {
        const std::uint32_t blocks = static_cast<std::uint32_t>(m_reportGrid[0] * m_reportGrid[1] * m_reportGrid[2]);
        ComputeDispatch report;
        report.program = m_programs[7];
        report.buffers[0] = m_moved;
        report.buffers[1] = m_ground;
        report.buffers[2] = m_reportBuffer;
        report.params = &params;
        report.paramBytes = sizeof(params);
        report.groupsX = groupsFor(blocks);
        compute.dispatch(report);
        m_reportTicket = compute.requestReadback(m_reportBuffer, 0, static_cast<std::size_t>(blocks) * 16);
    }
    if (m_drawParticles)
    {
        ComputeDispatch present;
        present.program = m_programs[6];
        present.buffers[0] = m_particles;
        present.buffers[1] = m_instances;
        present.params = &params;
        present.paramBytes = sizeof(params);
        present.groupsX = particleGroups;
        compute.dispatch(present);

        InstancedMeshDraw run;
        run.instances = m_instances;
        run.count = static_cast<std::uint32_t>(m_gpuCapacity);
        renderSystem.drawMeshInstances(m_mesh, material, run);
        return;
    }
    // The surface, from the grid as the last step left it.
    LiquidSurfaceDraw surface;
    surface.cells = m_moved;
    surface.boxMin[0] = low.x;
    surface.boxMin[1] = low.y;
    surface.boxMin[2] = low.z;
    surface.cell = m_gridCell;
    surface.grid[0] = m_grid[0];
    surface.grid[1] = m_grid[1];
    surface.grid[2] = m_grid[2];
    surface.restDensity = m_restDensity;
    surface.surfaceLevel = m_surfaceLevel;
    surface.color[0] = m_color.x;
    surface.color[1] = m_color.y;
    surface.color[2] = m_color.z;
    surface.opacity = m_opacity;
    surface.refraction = m_refraction;
    surface.waveRefraction = m_waveRefraction;
    surface.reflection = m_reflection;
    surface.localLights = m_localLights;
    surface.solid = m_granular;
    surface.castShadows = m_granular && m_castShadows;
    renderSystem.drawLiquidSurface(surface);
}

LiquidEmitter::LiquidEmitter() : NodeObject(NodeObjectKind::LiquidEmitter) {}

void LiquidEmitter::setHalfSize(const vector3& halfSize)
{
    m_halfSize = {std::max(0.f, halfSize.x), std::max(0.f, halfSize.y), std::max(0.f, halfSize.z)};
}

void LiquidEmitter::update(float dt, const Matrix4& world, LiquidVolume& volume)
{
    if (!m_active || !volume.started())
    {
        return;
    }
    const vector3 at{world.m[12], world.m[13], world.m[14]};
    if (m_drain)
    {
        volume.drain(at, m_radius);
        return;
    }
    if (m_rate <= 0.f)
    {
        return;
    }
    // What a frame did not fit is not owed for ever: a second's worth at most.
    m_owed = std::min(m_owed + m_rate * std::max(0.f, dt), std::max(1.f, m_rate));
    const int count = static_cast<int>(m_owed);
    if (count <= 0)
    {
        return;
    }
    m_owed -= static_cast<float>(count);
    // The stream goes where the node points.
    const vector3 velocity{
        world.m[0] * m_velocity.x + world.m[4] * m_velocity.y + world.m[8] * m_velocity.z,
        world.m[1] * m_velocity.x + world.m[5] * m_velocity.y + world.m[9] * m_velocity.z,
        world.m[2] * m_velocity.x + world.m[6] * m_velocity.y + world.m[10] * m_velocity.z};
    volume.emit(at, m_halfSize, velocity, count);
}

} // namespace mh
