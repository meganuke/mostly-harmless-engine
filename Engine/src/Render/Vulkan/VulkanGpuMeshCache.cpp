#include "Render/Vulkan/VulkanGpuMeshCache.h"

#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/Types.h"
#include "Render/GpuVertex.h"
#include "Render/Vulkan/VulkanGpuBuffer.h"

#include <algorithm>
#include <vector>

namespace mh
{

namespace
{

VkBuffer handleOf(const GpuBuffer* buffer)
{
    return buffer ? static_cast<const VulkanGpuBuffer&>(*buffer).buffer() : VK_NULL_HANDLE;
}

// The index data a mesh uploads: its own indices, or the full plus coarse LOD list.
const std::uint32_t* gpuIndexData(const Mesh& mesh, std::vector<std::uint32_t>& scratch, std::uint32_t& count)
{
    count = mesh.indexCount();
    if (mesh.coarseIndexCount() > 0)
    {
        mesh.copyGpuIndices(scratch);
        count = static_cast<std::uint32_t>(scratch.size());
        return scratch.data();
    }
    return mesh.indices();
}

} // namespace

VkBuffer VulkanGpuMesh::vertexBuffer() const
{
    return handleOf(dynamic ? vertex[active].get() : staticVertex.get());
}

VkBuffer VulkanGpuMesh::skinBuffer() const
{
    if (dynamic)
    {
        return handleOf(skin[active].get());
    }
    return staticSkin ? handleOf(staticSkin.get()) : sharedSkin;
}

VkBuffer VulkanGpuMesh::indexBuffer() const
{
    return handleOf(dynamic ? index[active].get() : staticIndex.get());
}

bool VulkanGpuMesh::valid() const
{
    if (!dynamic)
    {
        return staticVertex && staticIndex && (staticSkin || sharedSkin != VK_NULL_HANDLE) && indexCount > 0;
    }
    return vertex[active] && skin[active] && index[active] && indexCount > 0;
}

VulkanGpuMeshCache::VulkanGpuMeshCache(GpuBufferFactory& buffers)
    : m_buffers(&buffers)
{
}

VulkanGpuMeshCache::~VulkanGpuMeshCache()
{
    clear();
}

void VulkanGpuMeshCache::beginFrame(uint32_t frame)
{
    m_frame = frame % VulkanGpuMesh::kSlots;
    ++m_frameCounter;
    // The caller waited this slot's fence. Every frame that could still read a buffer retired
    // kSlots frames ago has finished.
    m_retired.erase(
        std::remove_if(
            m_retired.begin(),
            m_retired.end(),
            [this](const Retired& retired) { return retired.freeAt <= m_frameCounter; }),
        m_retired.end());
    // Unused for thousands of frames: no frame in flight reads these buffers.
    constexpr std::uint64_t kSweepFrames = 1024;
    if (m_frameCounter % kSweepFrames == 0)
    {
        for (auto it = m_meshes.begin(); it != m_meshes.end();)
        {
            it = it->second.lastUsed + 2 * kSweepFrames < m_frameCounter ? m_meshes.erase(it) : std::next(it);
        }
    }
}

const void* VulkanGpuMeshCache::vertexPayload(const Mesh& mesh, std::size_t& bytes, bool hullNormals)
{
    const std::size_t count = mesh.vertexCount();
    if (!m_packedVertices)
    {
        // mh::Vertex has no room for the ink line's normals: the line keeps the vertex's own.
        bytes = count * sizeof(Vertex);
        return mesh.vertices();
    }
    m_packed.resize(count);
    gpuvertex::packAll(mesh.vertices(), count, m_packed.data());
    if (hullNormals)
    {
        computeHullNormals(mesh, m_hull);
        gpuvertex::packHullNormals(m_hull.data(), std::min(m_hull.size(), count), m_packed.data());
    }
    bytes = count * sizeof(GpuVertex);
    return m_packed.data();
}

bool VulkanGpuMeshCache::uploadStatic(VulkanGpuMesh& gpu, const Mesh& mesh)
{
    std::vector<std::uint32_t> scratch;
    std::uint32_t uploadIndices = 0;
    const std::uint32_t* indexData = gpuIndexData(mesh, scratch, uploadIndices);
    std::size_t vertexBytes = 0;
    // A static mesh: the ink line's normals, closed over hard edges, go up with it.
    const void* vertexData = vertexPayload(mesh, vertexBytes, true);
    const std::size_t indexBytes = static_cast<std::size_t>(uploadIndices) * sizeof(std::uint32_t);
    if (vertexBytes == 0 || indexBytes == 0 || !indexData)
    {
        return false;
    }

    // Only a skinned mesh owns a joints/weights stream; the rest share sharedZeroSkin().
    const bool skinned = mesh.hasSkin();
    std::vector<SkinInfluence> influences;
    if (skinned)
    {
        influences.resize(mesh.vertexCount());
        packSkinInfluences(mesh, influences.data(), mesh.vertexCount());
    }

    auto make = [this](GpuBufferUsage usage, std::size_t bytes, const void* data) {
        std::unique_ptr<GpuBuffer> buffer(m_buffers->create(usage, GpuBufferAccess::Immutable));
        if (!buffer || !buffer->allocate(bytes, data))
        {
            buffer.reset();
        }
        return buffer;
    };
    std::unique_ptr<GpuBuffer> vertex = make(GpuBufferUsage::Vertex, vertexBytes, vertexData);
    std::unique_ptr<GpuBuffer> skin;
    if (skinned)
    {
        skin = make(GpuBufferUsage::Vertex, influences.size() * sizeof(SkinInfluence), influences.data());
    }
    std::unique_ptr<GpuBuffer> index = make(GpuBufferUsage::Index, indexBytes, indexData);
    if (!vertex || (skinned && !skin) || !index)
    {
        return false;
    }

    gpu.staticVertex = std::move(vertex);
    gpu.staticSkin = std::move(skin);
    gpu.staticIndex = std::move(index);
    gpu.staticIndexCount = mesh.indexCount();
    gpu.staticVersion = mesh.contentVersion();
    gpu.indexCount = gpu.staticIndexCount;
    return true;
}

VkBuffer VulkanGpuMeshCache::sharedZeroSkin(std::uint32_t vertexCount)
{
    if (m_zeroSkin && vertexCount <= m_zeroSkinVertices)
    {
        return handleOf(m_zeroSkin.get());
    }
    std::uint32_t capacity = std::max<std::uint32_t>(m_zeroSkinVertices * 2u, 4096u);
    capacity = std::max(capacity, vertexCount);
    const std::vector<SkinInfluence> zeros(capacity);
    std::unique_ptr<GpuBuffer> grown(m_buffers->create(GpuBufferUsage::Vertex, GpuBufferAccess::Immutable));
    if (!grown || !grown->allocate(zeros.size() * sizeof(SkinInfluence), zeros.data()))
    {
        return VK_NULL_HANDLE;
    }
    if (m_zeroSkin)
    {
        // Draws in flight may still read the smaller stream.
        Retired retired;
        retired.skin = std::move(m_zeroSkin);
        retired.freeAt = m_frameCounter + VulkanGpuMesh::kSlots;
        m_retired.push_back(std::move(retired));
    }
    m_zeroSkin = std::move(grown);
    m_zeroSkinVertices = capacity;
    return handleOf(m_zeroSkin.get());
}

void VulkanGpuMeshCache::retireStatic(VulkanGpuMesh& gpu)
{
    // This frame or the one still in flight may have recorded draws with these buffers.
    Retired retired;
    retired.vertex = std::move(gpu.staticVertex);
    retired.skin = std::move(gpu.staticSkin);
    retired.index = std::move(gpu.staticIndex);
    retired.freeAt = m_frameCounter + VulkanGpuMesh::kSlots;
    if (retired.vertex || retired.skin || retired.index)
    {
        m_retired.push_back(std::move(retired));
    }
    gpu.staticIndexCount = 0;
}

bool VulkanGpuMeshCache::upload(VulkanGpuMesh& gpu, const Mesh& mesh, uint32_t slot)
{
    std::vector<std::uint32_t> scratch;
    std::uint32_t uploadIndices = 0;
    const std::uint32_t* indexData = gpuIndexData(mesh, scratch, uploadIndices);
    std::size_t vertexBytes = 0;
    const void* vertexData = vertexPayload(mesh, vertexBytes, false);
    const std::size_t indexBytes = static_cast<std::size_t>(uploadIndices) * sizeof(std::uint32_t);
    if (vertexBytes == 0 || indexBytes == 0)
    {
        gpu.indexCounts[slot] = 0;
        gpu.contentVersions[slot] = mesh.contentVersion();
        gpu.active = slot;
        gpu.indexCount = 0;
        return false;
    }

    auto ensure = [this](std::unique_ptr<GpuBuffer>& buffer, GpuBufferUsage usage, std::size_t bytes, const void* data) {
        if (!buffer || buffer->size() < bytes)
        {
            buffer.reset(m_buffers->create(usage, GpuBufferAccess::Dynamic));
            return buffer && buffer->allocate(bytes, data);
        }
        buffer->write(data, bytes);
        return true;
    };

    std::vector<SkinInfluence> influences(mesh.vertexCount());
    packSkinInfluences(mesh, influences.data(), mesh.vertexCount());
    const std::size_t skinBytes = influences.size() * sizeof(SkinInfluence);
    if (!ensure(gpu.vertex[slot], GpuBufferUsage::Vertex, vertexBytes, vertexData) ||
        !ensure(gpu.skin[slot], GpuBufferUsage::Vertex, skinBytes, influences.data()) ||
        !ensure(gpu.index[slot], GpuBufferUsage::Index, indexBytes, indexData))
    {
        gpu.vertex[slot].reset();
        gpu.skin[slot].reset();
        gpu.index[slot].reset();
        gpu.indexCounts[slot] = 0;
        return false;
    }

    gpu.indexCounts[slot] = mesh.indexCount();
    gpu.contentVersions[slot] = mesh.contentVersion();
    gpu.active = slot;
    gpu.indexCount = mesh.indexCount();
    return true;
}

const VulkanGpuMesh* VulkanGpuMeshCache::get(const Mesh& mesh)
{
    VulkanGpuMesh& gpu = m_meshes[mesh.gpuId()];
    gpu.lastUsed = m_frameCounter;
    if (!gpu.dynamic)
    {
        // An unskinned static mesh points at the shared zero stream, refreshed on every call
        // because a larger mesh may have grown (and retired) it since the last draw.
        const auto withSkin = [&]() -> const VulkanGpuMesh* {
            if (!gpu.staticSkin)
            {
                gpu.sharedSkin = sharedZeroSkin(mesh.vertexCount());
                if (gpu.sharedSkin == VK_NULL_HANDLE)
                {
                    return nullptr;
                }
            }
            return &gpu;
        };
        if (gpu.staticVertex && gpu.staticVersion == mesh.contentVersion())
        {
            gpu.indexCount = gpu.staticIndexCount;
            return withSkin();
        }
        if (!gpu.staticVertex)
        {
            // First sight (or an empty mesh that may fill later): one device-local upload.
            return uploadStatic(gpu, mesh) ? withSkin() : nullptr;
        }
        // Content changed after the first upload: stream it from now on.
        retireStatic(gpu);
        gpu.dynamic = true;
    }

    // Own only the current frame slot. Reusing another in-flight slot's buffers, then
    // later uploading into that slot, can destroy GPU memory still referenced by draw.
    const uint32_t slot = m_frame;
    if (gpu.vertex[slot] && gpu.skin[slot] && gpu.index[slot] && gpu.contentVersions[slot] == mesh.contentVersion())
    {
        gpu.active = slot;
        gpu.indexCount = gpu.indexCounts[slot];
        return &gpu;
    }
    if (!upload(gpu, mesh, slot))
    {
        return nullptr;
    }
    return &gpu;
}

void VulkanGpuMeshCache::clear()
{
    m_meshes.clear();
    m_retired.clear();
    m_zeroSkin.reset();
    m_zeroSkinVertices = 0;
}

} // namespace mh
