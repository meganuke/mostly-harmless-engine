#include "MostlyHarmless/MeshInstances.h"

#include "MostlyHarmless/Jobs.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/RenderSystem.h"

#include <atomic>
#include <cstring>

namespace mh
{
namespace
{

// Below this the pool wakes later than the caller is done.
constexpr std::uint32_t kCopyGrain = 1024;

// The last revision given to a list: one count for all of them, so no two share a number.
std::atomic<std::uint64_t> g_revision{0};

Matrix4 copyMatrix(const MeshInstance& copy)
{
    return meshInstanceMatrix(copy);
}

std::uint64_t mix(std::uint64_t seed, std::uint64_t value)
{
    seed = (seed ^ value) * 0x9E3779B97F4A7C15ull;
    return seed ^ (seed >> 32);
}

} // namespace

Matrix4 meshInstanceMatrix(const MeshInstance& copy)
{
    Matrix4 local = copy.rotation.toMatrix();
    for (int row = 0; row < 3; ++row)
    {
        local.m[row] *= copy.scale.x;
        local.m[4 + row] *= copy.scale.y;
        local.m[8 + row] *= copy.scale.z;
    }
    local.m[12] = copy.position.x;
    local.m[13] = copy.position.y;
    local.m[14] = copy.position.z;
    return local;
}

MeshInstance meshInstanceFrom(const Matrix4& matrix)
{
    MeshInstance copy;
    copy.position = vector3{matrix.m[12], matrix.m[13], matrix.m[14]};
    const vector3 x{matrix.m[0], matrix.m[1], matrix.m[2]};
    const vector3 y{matrix.m[4], matrix.m[5], matrix.m[6]};
    const vector3 z{matrix.m[8], matrix.m[9], matrix.m[10]};
    copy.scale = vector3{x.length(), y.length(), z.length()};
    if (copy.scale.x > 1e-8f && copy.scale.y > 1e-8f && copy.scale.z > 1e-8f)
    {
        Matrix4 turn = Matrix4::identity();
        turn.m[0] = x.x / copy.scale.x;
        turn.m[1] = x.y / copy.scale.x;
        turn.m[2] = x.z / copy.scale.x;
        turn.m[4] = y.x / copy.scale.y;
        turn.m[5] = y.y / copy.scale.y;
        turn.m[6] = y.z / copy.scale.y;
        turn.m[8] = z.x / copy.scale.z;
        turn.m[9] = z.y / copy.scale.z;
        turn.m[10] = z.z / copy.scale.z;
        copy.rotation = quaternion::fromMatrix(turn);
    }
    return copy;
}

MeshInstances::MeshInstances() : NodeObject(NodeObjectKind::MeshInstances)
{
    changed();
}

void MeshInstances::changed()
{
    m_placed = false;
    m_revision = ++g_revision;
}

MeshInstances::~MeshInstances()
{
    releaseGpu();
}

void MeshInstances::onDetached()
{
    releaseGpu();
}

void MeshInstances::releaseGpu()
{
    if (m_compute && m_buffer != 0)
    {
        m_compute->destroyBuffer(m_buffer);
    }
    m_compute = nullptr;
    m_buffer = 0;
    m_bufferCopies = 0;
    m_uploadedPlacement = 0;
}

void MeshInstances::setInstances(std::vector<MeshInstance> instances)
{
    m_instances = std::move(instances);
    changed();
}

int MeshInstances::add(const MeshInstance& instance)
{
    m_instances.push_back(instance);
    changed();
    return static_cast<int>(m_instances.size()) - 1;
}

void MeshInstances::set(int index, const MeshInstance& instance)
{
    if (index < 0 || index >= count())
    {
        return;
    }
    m_instances[static_cast<std::size_t>(index)] = instance;
    changed();
}

MeshInstance MeshInstances::instance(int index) const
{
    return index >= 0 && index < count() ? m_instances[static_cast<std::size_t>(index)] : MeshInstance{};
}

void MeshInstances::remove(int index)
{
    if (index < 0 || index >= count())
    {
        return;
    }
    m_instances.erase(m_instances.begin() + index);
    changed();
}

void MeshInstances::clear()
{
    m_instances.clear();
    changed();
}

void MeshInstances::placeCopies(const Matrix4& world)
{
    m_worlds.resize(m_instances.size());
    parallelFor(
        static_cast<std::uint32_t>(m_instances.size()),
        kCopyGrain,
        [&](std::uint32_t begin, std::uint32_t end, unsigned) {
            for (std::uint32_t i = begin; i < end; ++i)
            {
                m_worlds[i] = world * copyMatrix(m_instances[i]);
            }
        });
}

void MeshInstances::submit(
    RenderSystem& renderSystem,
    const Mesh& mesh,
    const MeshInstancesPart* parts,
    int partCount,
    const Matrix4& world,
    std::uint64_t worldRevision)
{
    if (m_instances.empty() || !parts || partCount <= 0 || mesh.indexCount() == 0)
    {
        return;
    }
    if (!m_placed || m_placedRevision != worldRevision)
    {
        placeCopies(world);
        m_placed = true;
        m_placedRevision = worldRevision;
        ++m_placement;
    }
    const std::size_t copies = m_instances.size();

    // The records of the copies, on a renderer that computes.
    GpuCompute* compute = renderSystem.compute();
    if (compute && (m_compute != compute || m_bufferCopies < copies))
    {
        releaseGpu();
        // Room to grow: a script that adds copies one by one does not make a buffer each.
        const std::size_t room = copies + copies / 2;
        m_buffer = compute->createBuffer((room + 1) * sizeof(InstanceMatrices));
        if (m_buffer != 0)
        {
            m_compute = compute;
            m_bufferCopies = room;
        }
        else if (!m_noMemoryLogged)
        {
            m_noMemoryLogged = true;
            logError("MeshInstances: no GPU memory for %d copies, so they are drawn one by one", count());
        }
    }
    if (!compute || m_buffer == 0)
    {
        if (m_compute && m_compute != compute)
        {
            releaseGpu();
        }
        for (int part = 0; part < partCount; ++part)
        {
            if (!parts[part].material || parts[part].indexCount == 0)
            {
                continue;
            }
            for (const Matrix4& copy : m_worlds)
            {
                renderSystem.drawMesh(mesh, *parts[part].material, copy, parts[part].indexOffset, parts[part].indexCount);
            }
        }
        return;
    }

    // A record holds the copy in clip space too, so it is written again when the camera
    // moves as well as when a copy does.
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    if (m_uploadedPlacement != m_placement || std::memcmp(viewProj.m, m_uploadedViewProj.m, sizeof(viewProj.m)) != 0)
    {
        m_records.resize(copies);
        parallelFor(
            static_cast<std::uint32_t>(copies),
            kCopyGrain,
            [&](std::uint32_t begin, std::uint32_t end, unsigned) {
                for (std::uint32_t i = begin; i < end; ++i)
                {
                    const Matrix4 clip = viewProj * m_worlds[i];
                    std::memcpy(m_records[i].world, m_worlds[i].m, sizeof(m_records[i].world));
                    std::memcpy(m_records[i].clip, clip.m, sizeof(m_records[i].clip));
                }
            });
        compute->writeBuffer(m_buffer, sizeof(InstanceMatrices), m_records.data(), copies * sizeof(InstanceMatrices));
        m_uploadedPlacement = m_placement;
        m_uploadedViewProj = viewProj;
    }

    // What a shadow map that holds these copies may go by: it changes when they do.
    std::uint64_t still = mix(0x9E3779B97F4A7C15ull, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(this)));
    still = mix(still, m_placement);
    still = mix(still, mesh.gpuId());
    for (int part = 0; part < partCount; ++part)
    {
        if (!parts[part].material || parts[part].indexCount == 0)
        {
            continue;
        }
        InstancedMeshDraw run;
        run.instances = m_buffer;
        run.firstRecord = 1;
        run.count = static_cast<std::uint32_t>(copies);
        run.indexOffset = parts[part].indexOffset;
        run.indexCount = parts[part].indexCount;
        run.castShadows = m_castShadows;
        run.stillKey = mix(still, static_cast<std::uint64_t>(part) + 1) | 1u;
        renderSystem.drawMeshInstances(mesh, *parts[part].material, run);
    }
}

} // namespace mh
