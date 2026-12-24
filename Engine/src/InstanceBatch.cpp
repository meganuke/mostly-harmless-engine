#include "InstanceBatch.h"

#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Jobs.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cstring>

namespace mh
{
namespace
{

// Below this the pool wakes later than the caller is done.
constexpr std::uint32_t kCopyGrain = 1024;
constexpr std::uint32_t kListGrain = 16;

std::uint64_t mix(std::uint64_t seed, std::uint64_t value)
{
    seed = (seed ^ value) * 0x9E3779B97F4A7C15ull;
    return seed ^ (seed >> 32);
}

std::uint64_t hashOf(const Mesh& mesh, const MeshInstancesPart* parts, int partCount, bool castShadows)
{
    std::uint64_t hash = mix(0x9E3779B97F4A7C15ull, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&mesh)));
    hash = mix(hash, castShadows ? 2u : 1u);
    for (int part = 0; part < partCount; ++part)
    {
        hash = mix(hash, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(parts[part].material)));
        hash = mix(hash, (static_cast<std::uint64_t>(parts[part].indexOffset) << 32) | parts[part].indexCount);
    }
    return hash;
}

// One list of a batch, as it was when its copies were placed.
struct Source
{
    const MeshInstances* list = nullptr;
    std::uint64_t revision = 0;
    std::size_t count = 0;
    Matrix4 world;
};

} // namespace

struct InstanceBatches::Batch
{
    const Mesh* mesh = nullptr;
    std::vector<MeshInstancesPart> parts;
    bool castShadows = true;
    std::uint64_t hash = 0;

    // The lists as they were placed, and the lists this frame names.
    std::vector<Source> placed;
    std::vector<Source> named;
    std::vector<std::size_t> first;
    // Where each copy is in the world, and what counts every time that changes.
    std::vector<Matrix4> worlds;
    std::uint64_t placement = 1;

    // The records on the GPU: record 0 is never a copy, copy i is record i + 1. The
    // placement whose copies the buffer holds, and the placement and the camera its clip
    // matrices are of.
    GpuCompute* compute = nullptr;
    std::uint32_t buffer = 0;
    std::size_t bufferCopies = 0;
    std::uint64_t uploadedPlacement = 0;
    std::uint64_t clipPlacement = 0;
    Matrix4 clipViewProj;
    bool clipStale = false;
    bool noMemoryLogged = false;
    // No list named it in the last submit, and whether it reached the renderer as a list.
    bool idle = false;
    bool drawn = false;

    ~Batch() { releaseGpu(); }

    void releaseGpu()
    {
        if (compute && buffer != 0)
        {
            compute->destroyBuffer(buffer);
        }
        compute = nullptr;
        buffer = 0;
        bufferCopies = 0;
        uploadedPlacement = 0;
        clipPlacement = 0;
    }

    void place(std::size_t source)
    {
        const Source& from = named[source];
        const std::vector<MeshInstance>& copies = from.list->instances();
        Matrix4* out = worlds.data() + first[source];
        for (std::size_t i = 0; i < from.count; ++i)
        {
            out[i] = from.world * meshInstanceMatrix(copies[i]);
        }
    }
};

InstanceBatches::InstanceBatches() = default;

InstanceBatches::~InstanceBatches()
{
    releaseGpu();
}

void InstanceBatches::releaseGpu()
{
    for (const auto& batch : m_batches)
    {
        batch->releaseGpu();
    }
}

void InstanceBatches::begin()
{
    for (const auto& batch : m_batches)
    {
        batch->named.clear();
    }
    m_lists = 0;
}

InstanceBatches::Batch* InstanceBatches::find(const Mesh& mesh, const MeshInstancesPart* parts, int partCount, bool castShadows)
{
    const std::uint64_t hash = hashOf(mesh, parts, partCount, castShadows);
    std::vector<Batch*>& sharing = m_byHash[hash];
    for (Batch* batch : sharing)
    {
        if (batch->mesh != &mesh || batch->castShadows != castShadows || static_cast<int>(batch->parts.size()) != partCount)
        {
            continue;
        }
        bool same = true;
        for (int part = 0; part < partCount && same; ++part)
        {
            const MeshInstancesPart& mine = batch->parts[static_cast<std::size_t>(part)];
            same = mine.material == parts[part].material && mine.indexOffset == parts[part].indexOffset && mine.indexCount == parts[part].indexCount;
        }
        if (same)
        {
            return batch;
        }
    }
    auto made = std::make_unique<Batch>();
    made->mesh = &mesh;
    made->parts.assign(parts, parts + partCount);
    made->castShadows = castShadows;
    made->hash = hash;
    Batch* batch = made.get();
    m_batches.push_back(std::move(made));
    sharing.push_back(batch);
    return batch;
}

void InstanceBatches::add(const Mesh& mesh, const MeshInstancesPart* parts, int partCount, const MeshInstances& list, const Matrix4& world)
{
    if (list.count() <= 0 || !parts || partCount <= 0 || mesh.indexCount() == 0)
    {
        return;
    }
    Batch* batch = find(mesh, parts, partCount, list.castShadows());
    Source source;
    source.list = &list;
    source.revision = list.revision();
    source.count = static_cast<std::size_t>(list.count());
    source.world = world;
    batch->named.push_back(source);
    ++m_lists;
}

void InstanceBatches::submit(RenderSystem& renderSystem)
{
    m_drawn = 0;
    bool idle = false;
    GpuCompute* compute = renderSystem.compute();
    // With it the GPU works out where each copy is in clip space, and the CPU writes a
    // record only when its copy moves. Without it the CPU writes them all whenever the
    // camera moves, as MeshInstances does.
    const std::uint32_t clipProgram = compute ? compute->program("instance_clip") : 0;
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    // What the CPU writes first, for every batch, and what the GPU works out after: a
    // renderer may do a write that comes after a dispatch in a slower way.
    for (const auto& owned : m_batches)
    {
        Batch& batch = *owned;
        batch.drawn = false;
        batch.idle = batch.named.empty();
        if (batch.idle)
        {
            idle = true;
            continue;
        }
        // The same lists in the same places: only those that changed are placed again.
        bool sameLayout = batch.named.size() == batch.placed.size();
        for (std::size_t i = 0; i < batch.named.size() && sameLayout; ++i)
        {
            sameLayout = batch.named[i].list == batch.placed[i].list && batch.named[i].count == batch.placed[i].count;
        }
        m_moved.clear();
        if (!sameLayout)
        {
            batch.first.resize(batch.named.size());
            std::size_t total = 0;
            for (std::size_t i = 0; i < batch.named.size(); ++i)
            {
                batch.first[i] = total;
                total += batch.named[i].count;
            }
            batch.worlds.resize(total);
            parallelFor(static_cast<std::uint32_t>(batch.named.size()), kListGrain, [&batch](std::uint32_t begin, std::uint32_t end, unsigned) {
                for (std::uint32_t i = begin; i < end; ++i)
                {
                    batch.place(i);
                }
            });
        }
        else
        {
            for (std::size_t i = 0; i < batch.named.size(); ++i)
            {
                if (batch.named[i].revision != batch.placed[i].revision ||
                    std::memcmp(batch.named[i].world.m, batch.placed[i].world.m, sizeof(batch.named[i].world.m)) != 0)
                {
                    batch.place(i);
                    m_moved.push_back(i);
                }
            }
        }
        batch.placed.swap(batch.named);
        batch.named.clear();
        if (!sameLayout || !m_moved.empty())
        {
            ++batch.placement;
        }
        const std::size_t copies = batch.worlds.size();
        if (copies == 0)
        {
            continue;
        }
        ++m_drawn;

        // The records of the copies, on a renderer that computes.
        if (compute && (batch.compute != compute || batch.bufferCopies < copies))
        {
            batch.releaseGpu();
            // Room to grow: pieces that come and go do not make a buffer each time.
            const std::size_t room = copies + copies / 2;
            batch.buffer = compute->createBuffer((room + 1) * sizeof(InstanceMatrices));
            if (batch.buffer != 0)
            {
                batch.compute = compute;
                batch.bufferCopies = room;
            }
            else if (!batch.noMemoryLogged)
            {
                batch.noMemoryLogged = true;
                logError("Destructibles: no GPU memory for %d pieces, so they are drawn one by one", static_cast<int>(copies));
            }
        }
        if (!compute || batch.buffer == 0)
        {
            if (batch.compute && batch.compute != compute)
            {
                batch.releaseGpu();
            }
            for (const MeshInstancesPart& part : batch.parts)
            {
                if (!part.material || part.indexCount == 0)
                {
                    continue;
                }
                for (const Matrix4& copy : batch.worlds)
                {
                    renderSystem.drawMesh(*batch.mesh, *part.material, copy, part.indexOffset, part.indexCount);
                }
            }
            continue;
        }
        batch.drawn = true;
        const bool cameraMoved = std::memcmp(viewProj.m, batch.clipViewProj.m, sizeof(viewProj.m)) != 0;
        if (clipProgram == 0)
        {
            // A record holds the copy in clip space too, so it is written again when the
            // camera moves as well as when a copy does.
            if (batch.uploadedPlacement != batch.placement || cameraMoved)
            {
                m_records.resize(copies);
                std::vector<InstanceMatrices>& records = m_records;
                parallelFor(static_cast<std::uint32_t>(copies), kCopyGrain, [&batch, &records, &viewProj](std::uint32_t begin, std::uint32_t end, unsigned) {
                    for (std::uint32_t i = begin; i < end; ++i)
                    {
                        const Matrix4 clip = viewProj * batch.worlds[i];
                        std::memcpy(records[i].world, batch.worlds[i].m, sizeof(records[i].world));
                        std::memcpy(records[i].clip, clip.m, sizeof(records[i].clip));
                    }
                });
                compute->writeBuffer(batch.buffer, sizeof(InstanceMatrices), m_records.data(), copies * sizeof(InstanceMatrices));
                batch.uploadedPlacement = batch.placement;
                batch.clipPlacement = batch.placement;
                batch.clipViewProj = viewProj;
            }
            batch.clipStale = false;
            continue;
        }
        // Where the copies are in the world: all of them when the lists are other lists or
        // the buffer is new, and otherwise those of the lists that changed.
        const auto write = [&](std::size_t firstCopy, std::size_t count) {
            if (count == 0)
            {
                return;
            }
            m_records.resize(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                std::memcpy(m_records[i].world, batch.worlds[firstCopy + i].m, sizeof(m_records[i].world));
                std::memset(m_records[i].clip, 0, sizeof(m_records[i].clip));
            }
            compute->writeBuffer(batch.buffer, (firstCopy + 1) * sizeof(InstanceMatrices), m_records.data(), count * sizeof(InstanceMatrices));
        };
        if (batch.uploadedPlacement == 0 || !sameLayout)
        {
            write(0, copies);
        }
        else
        {
            for (const std::size_t source : m_moved)
            {
                write(batch.first[source], batch.placed[source].count);
            }
        }
        batch.uploadedPlacement = batch.placement;
        batch.clipStale = batch.clipPlacement != batch.placement || cameraMoved;
    }
    for (const auto& owned : m_batches)
    {
        Batch& batch = *owned;
        if (!batch.drawn)
        {
            continue;
        }
        const std::size_t copies = batch.worlds.size();
        if (batch.clipStale)
        {
            struct Params
            {
                float viewProj[16];
                float range[4];
            } params{};
            std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
            params.range[0] = 1.f;
            params.range[1] = static_cast<float>(copies);
            ComputeDispatch run;
            run.program = clipProgram;
            run.buffers[0] = batch.buffer;
            run.params = &params;
            run.paramBytes = sizeof(params);
            run.groupsX = static_cast<std::uint32_t>((copies + 63) / 64);
            compute->dispatch(run);
            batch.clipPlacement = batch.placement;
            batch.clipViewProj = viewProj;
            batch.clipStale = false;
        }

        // What a shadow map that holds these copies may go by: it changes when they do.
        std::uint64_t still = mix(0x9E3779B97F4A7C15ull, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&batch)));
        still = mix(still, batch.placement);
        still = mix(still, batch.mesh->gpuId());
        for (std::size_t part = 0; part < batch.parts.size(); ++part)
        {
            if (!batch.parts[part].material || batch.parts[part].indexCount == 0)
            {
                continue;
            }
            InstancedMeshDraw run;
            run.instances = batch.buffer;
            run.firstRecord = 1;
            run.count = static_cast<std::uint32_t>(copies);
            run.indexOffset = batch.parts[part].indexOffset;
            run.indexCount = batch.parts[part].indexCount;
            run.castShadows = batch.castShadows;
            run.stillKey = mix(still, static_cast<std::uint64_t>(part) + 1) | 1u;
            renderSystem.drawMeshInstances(*batch.mesh, *batch.parts[part].material, run);
        }
    }
    if (idle)
    {
        // A batch no list named this frame is let go: its mesh or its materials may be gone.
        m_byHash.clear();
        m_batches.erase(
            std::remove_if(m_batches.begin(), m_batches.end(), [](const std::unique_ptr<Batch>& batch) { return batch->idle; }),
            m_batches.end());
        for (const auto& batch : m_batches)
        {
            m_byHash[batch->hash].push_back(batch.get());
        }
    }
}

} // namespace mh
