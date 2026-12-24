#include "MostlyHarmless/Rubble.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/MeshInstances.h"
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
}

void Rubble::setCapacity(int pieces)
{
    const int wanted = std::clamp(pieces, 1024, 262144);
    m_runSize = std::max(wanted / kRuns, 1);
    m_capacity = m_runSize * kRuns;
    releaseGpu();
    clear();
}

void Rubble::clear()
{
    m_runs.assign(static_cast<std::size_t>(kRuns), Run{});
    m_new.clear();
    m_clearGpu = m_pieces != 0;
    m_sinceSpawn = 1.0e9f;
    ++m_stillStamp;
}

void Rubble::releaseGpu()
{
    // The pieces are in those buffers: with them go the places they had and whatever was
    // waiting for one. Before there is any buffer nothing has a place there yet.
    const bool held = m_pieces != 0;
    if (m_compute)
    {
        for (std::uint32_t* buffer : {&m_pieces, &m_records, &m_newBuffer, &m_heightBuffer, &m_heapBuffer})
        {
            if (*buffer != 0)
            {
                m_compute->destroyBuffer(*buffer);
            }
            *buffer = 0;
        }
    }
    m_pieces = m_records = m_newBuffer = m_heightBuffer = m_heapBuffer = 0;
    m_compute = nullptr;
    m_mapCells = 0;
    m_clearGpu = false;
    if (held)
    {
        m_runs.assign(static_cast<std::size_t>(kRuns), Run{});
        m_new.clear();
    }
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

int Rubble::slotFor(int shape)
{
    // A run of the shape with room; or a run nobody has; or the shape's own oldest run,
    // whose oldest piece gives its place; or, for a shape with no run, the oldest of all.
    int free = -1;
    int own = -1;
    int oldest = -1;
    for (int i = 0; i < kRuns; ++i)
    {
        Run& run = m_runs[static_cast<std::size_t>(i)];
        if (run.shape == shape && run.used < m_runSize)
        {
            run.stamp = m_spawned;
            return i * m_runSize + run.used++;
        }
        if (run.shape < 0)
        {
            free = free < 0 ? i : free;
            continue;
        }
        if (run.shape == shape && (own < 0 || run.stamp < m_runs[static_cast<std::size_t>(own)].stamp))
        {
            own = i;
        }
        if (oldest < 0 || run.stamp < m_runs[static_cast<std::size_t>(oldest)].stamp)
        {
            oldest = i;
        }
    }
    if (free >= 0)
    {
        Run& run = m_runs[static_cast<std::size_t>(free)];
        run = Run{};
        run.shape = shape;
        run.used = 1;
        run.stamp = m_spawned;
        return free * m_runSize;
    }
    if (own >= 0)
    {
        Run& run = m_runs[static_cast<std::size_t>(own)];
        const int slot = own * m_runSize + run.next;
        run.next = (run.next + 1) % m_runSize;
        run.stamp = m_spawned;
        return slot;
    }
    if (oldest < 0)
    {
        return -1;
    }
    // Another shape's run: its pieces go, all of them, before this one comes.
    Run& run = m_runs[static_cast<std::size_t>(oldest)];
    run = Run{};
    run.shape = shape;
    run.used = 1;
    run.stamp = m_spawned;
    NewPiece gone{};
    for (int i = 1; i < m_runSize; ++i)
    {
        gone.slot[0] = static_cast<std::uint32_t>(oldest * m_runSize + i);
        m_new.push_back(gone);
    }
    return oldest * m_runSize;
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
    m_sinceSpawn = 0.f;
    ++m_stillStamp;
}

void Rubble::setRegion(const vector3& low, const vector3& high)
{
    if (m_regionSet && (low - m_low).length() < 1.f && (high - m_high).length() < 1.f)
    {
        return;
    }
    m_low = low;
    m_high = high;
    m_regionSet = true;
    m_mapStale = true;
}

void Rubble::update(float dt)
{
    if (dt > 0.f)
    {
        m_pendingDt = std::min(m_pendingDt + dt, 0.1f);
        m_sinceSpawn += dt;
    }
}

void Rubble::bakeGround(PhysicsWorld& physics)
{
    const vector3 size = m_high - m_low;
    m_cell = std::max(0.5f, std::max(size.x, size.z) / static_cast<float>(kMapSide));
    m_mapWidth = std::clamp(static_cast<int>(std::ceil(size.x / m_cell)), 1, kMapSide);
    m_mapDepth = std::clamp(static_cast<int>(std::ceil(size.z / m_cell)), 1, kMapSide);
    m_heights.assign(static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth), m_low.y);
    const vector3 down{0.f, -1.f, 0.f};
    for (int z = 0; z < m_mapDepth; ++z)
    {
        for (int x = 0; x < m_mapWidth; ++x)
        {
            // From over the box down, through whatever a destructible stands or lies as
            // (compounds): rubble comes out of those, and lands on what is under them.
            vector3 origin{m_low.x + (static_cast<float>(x) + 0.5f) * m_cell, m_high.y + 1.f, m_low.z + (static_cast<float>(z) + 0.5f) * m_cell};
            for (int pass = 0; pass < 48; ++pass)
            {
                const float reach = origin.y - m_low.y;
                PhysicsHit hit;
                if (reach <= 0.f || !physics.raycastStatic(origin, down, reach, hit) || !hit.hit)
                {
                    break;
                }
                if (hit.compound == 0)
                {
                    m_heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x)] = hit.point.y;
                    break;
                }
                origin.y = hit.point.y - 0.02f;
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
    bool any = !m_new.empty();
    int highest = -1;
    for (int i = 0; i < kRuns; ++i)
    {
        if (m_runs[static_cast<std::size_t>(i)].used > 0)
        {
            highest = i;
            any = true;
        }
    }
    if (!any && !m_clearGpu)
    {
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
        m_pendingDt = 0.f;
        return;
    }
    if (m_compute != compute)
    {
        releaseGpu();
        m_compute = compute;
    }
    if (m_pieces == 0 || m_records == 0 || m_newBuffer == 0)
    {
        m_pieces = compute->createBuffer(static_cast<std::size_t>(m_capacity) * sizeof(Piece));
        m_records = compute->createBuffer((static_cast<std::size_t>(m_capacity) + 1) * sizeof(InstanceMatrices));
        m_newBuffer = compute->createBuffer(kNewPerFrame * sizeof(NewPiece));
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
            return;
        }
    }
    // With no place set the ground is level, at 0.
    const std::size_t cells = m_heights.empty() ? 1 : m_heights.size();
    if (m_heightBuffer == 0 || m_heapBuffer == 0 || m_mapCells != cells)
    {
        for (std::uint32_t* buffer : {&m_heightBuffer, &m_heapBuffer})
        {
            if (*buffer != 0)
            {
                compute->destroyBuffer(*buffer);
            }
        }
        m_heightBuffer = compute->createBuffer(cells * sizeof(float));
        m_heapBuffer = compute->createBuffer(cells * sizeof(std::uint32_t));
        m_mapCells = cells;
        if (m_heightBuffer == 0 || m_heapBuffer == 0)
        {
            releaseGpu();
            m_new.clear();
            return;
        }
        const float level = 0.f;
        compute->writeBuffer(m_heightBuffer, 0, m_heights.empty() ? &level : m_heights.data(), cells * sizeof(float));
    }
    const std::uint32_t spawnProgram = compute->program("rubble_spawn");
    const std::uint32_t stepProgram = compute->program("rubble_step");
    if (spawnProgram == 0 || stepProgram == 0)
    {
        m_new.clear();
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
    } params{};
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
    const float gravity = physics ? physics->gravity().y : -9.81f;
    params.step[0] = m_pendingDt;
    params.step[1] = gravity;
    params.step[2] = m_bounce;
    params.step[3] = m_friction;
    const std::size_t begun = std::min(m_new.size(), kNewPerFrame);
    highest = -1;
    for (int i = 0; i < kRuns; ++i)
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
    params.mapLow[1] = mapped ? m_low.y : 0.f;
    params.mapLow[2] = mapped ? m_low.z : -0.5f;
    params.mapLow[3] = mapped ? m_cell : 1.f;
    params.mapSize[0] = static_cast<float>(mapped ? m_mapWidth : 1);
    params.mapSize[1] = static_cast<float>(mapped ? m_mapDepth : 1);
    params.mapSize[2] = kHeapUnit;
    if (begun > 0)
    {
        compute->writeBuffer(m_newBuffer, 0, m_new.data(), begun * sizeof(NewPiece));
        ComputeDispatch put;
        put.program = spawnProgram;
        put.buffers[0] = m_newBuffer;
        put.buffers[1] = m_pieces;
        put.params = &params;
        put.paramBytes = sizeof(params);
        put.groupsX = static_cast<std::uint32_t>((begun + 63) / 64);
        compute->dispatch(put);
        m_new.erase(m_new.begin(), m_new.begin() + static_cast<std::ptrdiff_t>(begun));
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
    step.params = &params;
    step.paramBytes = sizeof(params);
    step.groupsX = static_cast<std::uint32_t>((slots + 63) / 64);
    compute->dispatch(step);
    m_pendingDt = 0.f;

    // Each run is a list of one shape, a draw for each of its materials. Once every piece
    // has had the time to come to rest a shadow map may keep them.
    const bool still = m_new.empty() && m_sinceSpawn > m_maxFlight + 0.5f;
    for (int i = 0; i <= highest; ++i)
    {
        const Run& run = m_runs[static_cast<std::size_t>(i)];
        if (run.used <= 0 || run.shape < 0 || run.shape >= shapeCount())
        {
            continue;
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
            draw.firstRecord = static_cast<std::uint32_t>(1 + i * m_runSize);
            draw.count = static_cast<std::uint32_t>(run.used);
            draw.indexOffset = form.ranges[part].offset;
            draw.indexCount = form.ranges[part].count;
            draw.castShadows = true;
            draw.stillKey = still ? (mix(mix(m_stillStamp, static_cast<std::uint64_t>(i) + 1), static_cast<std::uint64_t>(part) + 1) | 1u) : 0u;
            renderSystem.drawMeshInstances(*form.mesh, *material, draw);
        }
    }
}

} // namespace mh
