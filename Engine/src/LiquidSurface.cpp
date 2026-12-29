#include "MostlyHarmless/LiquidSurface.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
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

constexpr float kStepSeconds = 1.f / 60.f;
constexpr int kMaxStepsPerFrame = 3;
constexpr int kMaxSide = 512;
constexpr int kMaxReportSide = 64;
// The ground is looked for from this far over the level, down to this far under it.
constexpr float kBakeOver = 2.f;
constexpr float kBakeUnder = 200.f;

// SurfaceParams of surface_common.glsl.
struct Params
{
    std::int32_t grid[4];
    float origin[4];
    float wave[4];
    float push[4];
};
static_assert(sizeof(Params) == 64, "the surface's parameter block");

std::uint32_t groupsFor(std::uint32_t count)
{
    return (count + 63u) / 64u;
}

} // namespace

LiquidSurface::LiquidSurface() : NodeObject(NodeObjectKind::LiquidSurface) {}

LiquidSurface::~LiquidSurface()
{
    releaseGpu();
}

void LiquidSurface::onDetached()
{
    releaseGpu();
    restart();
}

void LiquidSurface::setExtents(float halfX, float halfZ)
{
    m_halfX = std::max(0.5f, halfX);
    m_halfZ = std::max(0.5f, halfZ);
    restart();
}

void LiquidSurface::setCellSize(float size)
{
    m_cellSize = std::clamp(size, 0.02f, 10.f);
    restart();
}

void LiquidSurface::restart()
{
    releaseGpu();
    m_started = false;
    m_bakeNeeded = true;
    m_shapes.clear();
    m_splashes.clear();
    m_moverSeen.clear();
    m_report.clear();
    m_time = 0.f;
    m_floating = 0;
}

void LiquidSurface::layout()
{
    const float longest = 2.f * std::max(m_halfX, m_halfZ);
    m_gridCell = std::max(m_cellSize, longest / static_cast<float>(kMaxSide));
    m_grid[0] = std::clamp(static_cast<int>(std::ceil(2.f * m_halfX / m_gridCell)), 4, kMaxSide);
    m_grid[1] = std::clamp(static_cast<int>(std::ceil(2.f * m_halfZ / m_gridCell)), 4, kMaxSide);
    const int side = std::max(m_grid[0], m_grid[1]);
    m_reportSide = std::max(1, (side + kMaxReportSide - 1) / kMaxReportSide);
    m_reportGrid[0] = (m_grid[0] + m_reportSide - 1) / m_reportSide;
    m_reportGrid[1] = (m_grid[1] + m_reportSide - 1) / m_reportSide;
}

void LiquidSurface::gridSize(int& x, int& z) const
{
    x = m_grid[0];
    z = m_grid[1];
}

bool LiquidSurface::cellAt(float x, float z, int& cx, int& cz) const
{
    if (m_grid[0] <= 0 || m_grid[1] <= 0)
    {
        return false;
    }
    cx = static_cast<int>(std::floor((x - (m_center.x - m_halfX)) / m_gridCell));
    cz = static_cast<int>(std::floor((z - (m_center.z - m_halfZ)) / m_gridCell));
    return cx >= 0 && cz >= 0 && cx < m_grid[0] && cz < m_grid[1];
}

float LiquidSurface::depthAt(float x, float z) const
{
    int cx = 0;
    int cz = 0;
    if (!cellAt(x, z, cx, cz) || m_heights.empty())
    {
        return 0.f;
    }
    return std::max(0.f, m_center.y - m_heights[static_cast<std::size_t>(cz) * m_grid[0] + cx]);
}

bool LiquidSurface::surfaceHeight(float x, float z, float& height) const
{
    int cx = 0;
    int cz = 0;
    if (!cellAt(x, z, cx, cz))
    {
        return false;
    }
    if (!m_heights.empty() && m_heights[static_cast<std::size_t>(cz) * m_grid[0] + cx] > m_center.y)
    {
        return false;
    }
    height = m_center.y;
    if (m_report.empty())
    {
        return true;
    }
    // The four blocks round the point, each by how much of it is water.
    const float block = m_gridCell * static_cast<float>(m_reportSide);
    const float qx = (x - (m_center.x - m_halfX)) / block - 0.5f;
    const float qz = (z - (m_center.z - m_halfZ)) / block - 0.5f;
    const int bx = static_cast<int>(std::floor(qx));
    const int bz = static_cast<int>(std::floor(qz));
    const float fx = qx - static_cast<float>(bx);
    const float fz = qz - static_cast<float>(bz);
    float sum = 0.f;
    float weight = 0.f;
    for (int corner = 0; corner < 4; ++corner)
    {
        const int ix = bx + (corner & 1);
        const int iz = bz + (corner >> 1);
        if (ix < 0 || iz < 0 || ix >= m_reportGrid[0] || iz >= m_reportGrid[1])
        {
            continue;
        }
        const float* value = &m_report[(static_cast<std::size_t>(iz) * m_reportGrid[0] + ix) * 4];
        const float w = ((corner & 1) ? fx : 1.f - fx) * ((corner >> 1) ? fz : 1.f - fz) * value[3];
        sum += value[0] * w;
        weight += w;
    }
    if (weight > 1.0e-5f)
    {
        height += sum / weight;
    }
    return true;
}

void LiquidSurface::splash(const vector3& point, float radius, float strength)
{
    if (static_cast<int>(m_splashes.size()) >= kMaxSplashes || radius <= 0.f)
    {
        return;
    }
    Shape shape{};
    shape.a[0] = point.x;
    shape.a[1] = point.y;
    shape.a[2] = point.z;
    shape.a[3] = radius;
    shape.b[3] = 1.f;
    shape.velocity[3] = strength;
    m_splashes.push_back(shape);
}

void LiquidSurface::gatherMovers(PhysicsWorld& physics, float dt)
{
    m_shapes.clear();
    m_floating = 0;
    std::vector<Node*> nodes;
    // The bounds of what moves: the ground under the sheet is not looked at.
    physics.overlapMovers(m_center, std::sqrt(m_halfX * m_halfX + m_halfZ * m_halfZ) + 2.f, nodes);
    std::unordered_map<const Node*, vector3> seen;
    for (Node* node : nodes)
    {
        if (!node)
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
        vector3 velocity;
        const auto before = m_moverSeen.find(node);
        if (before != m_moverSeen.end() && dt > 1.0e-5f)
        {
            velocity = (center - before->second) * (1.f / dt);
        }
        seen[node] = center;
        // Only what reaches the water.
        if (center.y - halfHeight > m_center.y + m_maxWave || center.y + halfHeight < m_center.y - m_maxWave)
        {
            continue;
        }
        if (m_buoyancy)
        {
            for (const auto& object : node->objects())
            {
                Collider* collider = object ? object->asCollider() : nullptr;
                if (collider && !collider->isTrigger() && collider->motionType() == MotionType::Dynamic)
                {
                    BuoyancyLiquid liquid;
                    liquid.density = m_density;
                    liquid.drag = m_drag;
                    liquid.gravity = physics.gravity();
                    liquid.level = [this](float x, float z, float& level) { return surfaceHeight(x, z, level); };
                    m_floating += floatBody(physics, *collider, center, radius, halfHeight, dt, liquid) ? 1 : 0;
                    break;
                }
            }
        }
        if (static_cast<int>(m_shapes.size()) >= kMaxShapes)
        {
            continue;
        }
        const float half = std::max(0.f, halfHeight - radius);
        Shape shape{};
        shape.a[0] = center.x;
        shape.a[1] = center.y - half;
        shape.a[2] = center.z;
        shape.a[3] = radius;
        shape.b[0] = center.x;
        shape.b[1] = center.y + half;
        shape.b[2] = center.z;
        shape.velocity[0] = velocity.x;
        shape.velocity[1] = velocity.y;
        shape.velocity[2] = velocity.z;
        m_shapes.push_back(shape);
    }
    m_moverSeen.swap(seen);
}

void LiquidSurface::takeReport()
{
    if (!m_compute || m_reportTicket == 0)
    {
        return;
    }
    std::vector<float> arrived(static_cast<std::size_t>(m_reportGrid[0]) * static_cast<std::size_t>(m_reportGrid[1]) * 4);
    if (!m_compute->takeReadback(m_reportTicket, arrived.data(), arrived.size() * sizeof(float)))
    {
        return;
    }
    m_reportTicket = 0;
    m_report.swap(arrived);
}

void LiquidSurface::update(float dt, const Matrix4& world, PhysicsWorld* physics)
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
        layout();
        const vector3 low{m_center.x - m_halfX, m_center.y - kBakeUnder, m_center.z - m_halfZ};
        const vector3 high{m_center.x + m_halfX, m_center.y + kBakeOver, m_center.z + m_halfZ};
        m_heights.assign(static_cast<std::size_t>(m_grid[0]) * static_cast<std::size_t>(m_grid[1]), low.y);
        if (physics)
        {
            // The colliders reach the physics world at its first step, which may come after
            // this: a bake that finds nothing is tried again for a while before it is believed.
            const int hits = bakeGroundHeights(*physics, low, high, m_gridCell, m_grid[0], m_grid[1], m_heights);
            if (hits == 0 && m_emptyBakes < 20)
            {
                ++m_emptyBakes;
                return;
            }
        }
        m_emptyBakes = 0;
        m_bakeNeeded = false;
        m_groundDirty = true;
    }
    m_started = true;
    takeReport();
    if (physics)
    {
        gatherMovers(*physics, dt);
    }
    else
    {
        m_shapes.clear();
        m_floating = 0;
    }
    m_time = std::min(m_time + std::max(0.f, dt), kStepSeconds * static_cast<float>(kMaxStepsPerFrame));
}

bool LiquidSurface::ensureGpu(RenderSystem& renderSystem)
{
    GpuCompute* compute = renderSystem.compute();
    if (!compute)
    {
        if (!m_unsupportedLogged)
        {
            m_unsupportedLogged = true;
            logError("LiquidSurface: this renderer does not compute on the GPU, so the water is not drawn");
        }
        return false;
    }
    const int cells = m_grid[0] * m_grid[1];
    if (m_compute == compute && m_gpuCells == cells)
    {
        return true;
    }
    releaseGpu();
    const char* names[2] = {"surface_step", "surface_report"};
    for (int i = 0; i < 2; ++i)
    {
        m_programs[i] = compute->program(names[i]);
        if (m_programs[i] == 0)
        {
            if (!m_unsupportedLogged)
            {
                m_unsupportedLogged = true;
                logError("LiquidSurface: the program %s is missing, so the water is not drawn", names[i]);
            }
            return false;
        }
    }
    m_compute = compute;
    const std::size_t count = static_cast<std::size_t>(cells);
    m_field[0] = compute->createBuffer(count * 16);
    m_field[1] = compute->createBuffer(count * 16);
    m_ground = compute->createBuffer(count * 4);
    m_shapeBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxShapes + kMaxSplashes) * sizeof(Shape));
    m_reportBuffer =
        compute->createBuffer(static_cast<std::size_t>(m_reportGrid[0]) * static_cast<std::size_t>(m_reportGrid[1]) * 16);
    if (!m_field[0] || !m_field[1] || !m_ground || !m_shapeBuffer || !m_reportBuffer)
    {
        logError("LiquidSurface: no GPU memory for %d cells", cells);
        releaseGpu();
        return false;
    }
    m_gpuCells = cells;
    m_current = 0;
    m_groundDirty = true;
    return true;
}

void LiquidSurface::releaseGpu()
{
    if (m_compute)
    {
        const std::uint32_t buffers[] = {m_field[0], m_field[1], m_ground, m_shapeBuffer, m_reportBuffer};
        for (std::uint32_t buffer : buffers)
        {
            if (buffer != 0)
            {
                m_compute->destroyBuffer(buffer);
            }
        }
    }
    m_compute = nullptr;
    m_field[0] = m_field[1] = m_ground = m_shapeBuffer = m_reportBuffer = 0;
    m_gpuCells = 0;
    m_reportTicket = 0;
    m_readTicket = 0;
}

bool LiquidSurface::requestHeights()
{
    if (!m_compute || m_readTicket != 0)
    {
        return false;
    }
    m_readTicket = m_compute->requestReadback(m_field[m_current], 0, static_cast<std::size_t>(m_gpuCells) * 16);
    return m_readTicket != 0;
}

bool LiquidSurface::takeHeights(std::vector<float>& out)
{
    if (!m_compute || m_readTicket == 0)
    {
        return false;
    }
    std::vector<float> raw(static_cast<std::size_t>(m_gpuCells) * 4);
    if (!m_compute->takeReadback(m_readTicket, raw.data(), raw.size() * sizeof(float)))
    {
        return false;
    }
    m_readTicket = 0;
    out.resize(static_cast<std::size_t>(m_gpuCells));
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        // A dry cell has no water: what the GPU keeps there is for the picture alone.
        const bool dry = i < m_heights.size() && m_heights[i] > m_center.y;
        out[i] = dry ? 0.f : raw[i * 4 + 3];
    }
    return true;
}

void LiquidSurface::submit(RenderSystem& renderSystem)
{
    // Nothing before the first update: the editor shows no water.
    if (!m_started || m_grid[0] <= 0 || !ensureGpu(renderSystem))
    {
        return;
    }
    GpuCompute& compute = *m_compute;
    if (m_groundDirty)
    {
        // The ground over the level: above 0 the cell is the shore.
        std::vector<float> over(m_heights.size());
        for (std::size_t i = 0; i < m_heights.size(); ++i)
        {
            over[i] = m_heights[i] - m_center.y;
        }
        compute.writeBuffer(m_ground, 0, over.data(), over.size() * sizeof(float));
        m_groundDirty = false;
    }
    std::vector<Shape> shapes = m_shapes;
    shapes.insert(shapes.end(), m_splashes.begin(), m_splashes.end());
    const bool splashed = !m_splashes.empty();
    m_splashes.clear();
    if (!shapes.empty())
    {
        compute.writeBuffer(m_shapeBuffer, 0, shapes.data(), shapes.size() * sizeof(Shape));
    }

    Params params{};
    params.grid[0] = m_grid[0];
    params.grid[1] = m_grid[1];
    params.grid[2] = m_reportSide;
    params.grid[3] = static_cast<std::int32_t>(shapes.size());
    params.origin[0] = m_center.x - m_halfX;
    params.origin[1] = m_center.y;
    params.origin[2] = m_center.z - m_halfZ;
    params.origin[3] = m_gridCell;
    params.wave[0] = kStepSeconds;
    // Faster than this and a step would carry a wave past a cell: the field blows up.
    params.wave[1] = std::min(m_waveSpeed, 0.6f * m_gridCell / kStepSeconds);
    params.wave[2] = m_damping;
    params.wave[3] = m_maxWave;
    params.push[0] = m_push;

    const std::uint32_t cellGroups = groupsFor(static_cast<std::uint32_t>(m_gpuCells));
    int steps = 0;
    while (m_time >= kStepSeconds && steps < kMaxStepsPerFrame)
    {
        m_time -= kStepSeconds;
        ++steps;
        // A splash is thrown once, by the first step of the frame.
        if (steps == 2 && splashed)
        {
            params.grid[3] = static_cast<std::int32_t>(m_shapes.size());
        }
        ComputeDispatch step;
        step.program = m_programs[0];
        step.buffers[0] = m_field[m_current];
        step.buffers[1] = m_field[1 - m_current];
        step.buffers[2] = m_ground;
        step.buffers[3] = m_shapeBuffer;
        step.params = &params;
        step.paramBytes = sizeof(params);
        step.groupsX = cellGroups;
        compute.dispatch(step);
        m_current = 1 - m_current;
    }
    if (steps == 0 && splashed)
    {
        // No step this frame: the splash waits for the next one.
        for (const Shape& shape : shapes)
        {
            if (shape.b[3] > 0.5f && static_cast<int>(m_splashes.size()) < kMaxSplashes)
            {
                m_splashes.push_back(shape);
            }
        }
    }
    if (m_reportTicket == 0 && steps > 0)
    {
        const std::uint32_t blocks = static_cast<std::uint32_t>(m_reportGrid[0] * m_reportGrid[1]);
        ComputeDispatch report;
        report.program = m_programs[1];
        report.buffers[0] = m_field[m_current];
        report.buffers[1] = m_ground;
        report.buffers[2] = m_reportBuffer;
        report.params = &params;
        report.paramBytes = sizeof(params);
        report.groupsX = groupsFor(blocks);
        compute.dispatch(report);
        m_reportTicket = compute.requestReadback(m_reportBuffer, 0, static_cast<std::size_t>(blocks) * 16);
    }

    LiquidSurfaceDraw surface;
    surface.kind = 1;
    surface.cells = m_field[m_current];
    surface.boxMin[0] = m_center.x - m_halfX;
    surface.boxMin[1] = m_center.y;
    surface.boxMin[2] = m_center.z - m_halfZ;
    surface.cell = m_gridCell;
    surface.grid[0] = m_grid[0];
    surface.grid[1] = 1;
    surface.grid[2] = m_grid[1];
    surface.waveReach = m_maxWave;
    surface.color[0] = m_color.x;
    surface.color[1] = m_color.y;
    surface.color[2] = m_color.z;
    surface.opacity = m_opacity;
    surface.refraction = m_refraction;
    surface.waveRefraction = m_waveRefraction;
    surface.reflection = m_reflection;
    surface.localLights = m_localLights;
    renderSystem.drawLiquidSurface(surface);
}

} // namespace mh
