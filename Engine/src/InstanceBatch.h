#pragma once

#include "MostlyHarmless/MeshInstances.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace mh
{

// Lists of copies of one mesh with the same materials, drawn as one list. The scene draws
// the pieces of its destructibles through it: two hundred buildings put together from the
// same three pieces reach the renderer as three lists and not as six hundred, each of which
// would be written to the GPU again whenever the camera moves and drawn once more for every
// shadow map.
//
// The lists of a frame are named again every frame, between begin and submit. A list keeps
// its place in the batch while the same lists come in the same order with the same number of
// copies, and then only the lists that changed (MeshInstances::revision, or the matrix they
// are placed with) are worked out and written to the GPU again.
//
// Where each copy is in clip space is worked out by the GPU (the compute program
// instance_clip), once a frame the camera moves or a copy does: a camera that moves makes
// the CPU write nothing. On a renderer with no such program the CPU writes every record
// then, as MeshInstances does, and on one that does not compute the copies are drawn one by
// one.
class InstanceBatches
{
public:
    InstanceBatches();
    ~InstanceBatches();
    InstanceBatches(const InstanceBatches&) = delete;
    InstanceBatches& operator=(const InstanceBatches&) = delete;

    void begin();
    // world is the matrix the list's copies stand under (its node's). The parts are what
    // MeshInstances::submit takes; lists are drawn together when they have the same mesh,
    // the same parts and both cast shadows or both do not.
    void add(const Mesh& mesh, const MeshInstancesPart* parts, int partCount, const MeshInstances& list, const Matrix4& world);
    void submit(RenderSystem& renderSystem);
    // Gives the renderer its buffers back; the next submit makes them again.
    void releaseGpu();

    // Of the last submit: the lists given, and the batches they were drawn as.
    int listCount() const { return m_lists; }
    int batchCount() const { return m_drawn; }

private:
    struct Batch;
    Batch* find(const Mesh& mesh, const MeshInstancesPart* parts, int partCount, bool castShadows);

    std::vector<std::unique_ptr<Batch>> m_batches;
    // The batches by a hash of what they draw.
    std::unordered_map<std::uint64_t, std::vector<Batch*>> m_byHash;
    // Room that submit works in: the lists of a batch that changed, and records to write.
    std::vector<std::size_t> m_moved;
    std::vector<InstanceMatrices> m_records;
    int m_lists = 0;
    int m_drawn = 0;
};

} // namespace mh
