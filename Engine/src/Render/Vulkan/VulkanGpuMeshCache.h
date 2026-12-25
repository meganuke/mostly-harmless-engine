#pragma once

#include "MostlyHarmless/GpuBuffer.h"
#include "Render/GpuVertex.h"
#include "Render/Vulkan/VulkanDeferredTargets.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace mh
{

class Mesh;

// A mesh starts static: one device-local buffer set, uploaded once. A mesh whose content
// changes after that first upload (particle batches, lines, sculpted terrain) turns dynamic
// for good and streams through per-frame host-visible slots, so an in-flight frame never
// sees its buffers rewritten.
struct VulkanGpuMesh
{
    static constexpr uint32_t kSlots = VulkanDeferredTargets::kMaxFrames;

    bool dynamic = false;

    std::unique_ptr<GpuBuffer> staticVertex;
    // Null for an unskinned static mesh: it binds the cache's shared zero stream instead.
    std::unique_ptr<GpuBuffer> staticSkin;
    VkBuffer sharedSkin = VK_NULL_HANDLE;
    std::unique_ptr<GpuBuffer> staticIndex;
    uint32_t staticIndexCount = 0;
    std::uint32_t staticVersion = 0;

    std::array<std::unique_ptr<GpuBuffer>, kSlots> vertex{};
    std::array<std::unique_ptr<GpuBuffer>, kSlots> skin{};
    std::array<std::unique_ptr<GpuBuffer>, kSlots> index{};
    std::array<uint32_t, kSlots> indexCounts{};
    std::array<std::uint32_t, kSlots> contentVersions{};
    uint32_t active = 0;
    uint32_t indexCount = 0;
    // The last frame a draw asked for it (the cache's frame counter).
    std::uint64_t lastUsed = 0;

    VkBuffer vertexBuffer() const;
    VkBuffer skinBuffer() const;
    VkBuffer indexBuffer() const;
    bool valid() const;
};

class VulkanGpuMeshCache
{
public:
    explicit VulkanGpuMeshCache(GpuBufferFactory& buffers);
    ~VulkanGpuMeshCache();

    VulkanGpuMeshCache(const VulkanGpuMeshCache&) = delete;
    VulkanGpuMeshCache& operator=(const VulkanGpuMeshCache&) = delete;

    // Call after the frame slot's fence wait: frees static buffers retired kSlots frames ago.
    // Now and then it also frees the meshes no draw has asked for in a long while: a Mesh
    // that was destroyed (a scene unloaded, an asset imported again) never tells the cache.
    // One that is still alive and drawn again is uploaded again. Pointers from get are for the frame only.
    // The device reads GpuVertex (40 bytes) when true, mh::Vertex otherwise. Set once,
    // before the first upload, to match the pipelines' vertex input.
    void setPackedVertices(bool packed) { m_packedVertices = packed; }

    void beginFrame(uint32_t frame);
    const VulkanGpuMesh* get(const Mesh& mesh);
    bool holds(std::uint64_t id) const { return m_meshes.find(id) != m_meshes.end(); }
    // The buffers of the mesh of this id, now: its owner is letting it go. With no frame in
    // flight that reads them.
    void forget(std::uint64_t id) { m_meshes.erase(id); }
    void clear();

private:
    bool uploadStatic(VulkanGpuMesh& gpu, const Mesh& mesh);
    bool upload(VulkanGpuMesh& gpu, const Mesh& mesh, uint32_t slot);
    // The bytes to upload for the mesh vertices, packed into m_packed when enabled, with
    // the ink line's normals (computeHullNormals) when hullNormals: static meshes only.
    const void* vertexPayload(const Mesh& mesh, std::size_t& bytes, bool hullNormals);
    void retireStatic(VulkanGpuMesh& gpu);
    // A zeroed joints/weights stream covering at least vertexCount vertices, shared by every
    // unskinned static mesh (the pipelines always bind a skin stream; the shader skips it
    // when the palette is empty). Grows by doubling; the old one is retired, not freed.
    VkBuffer sharedZeroSkin(std::uint32_t vertexCount);

    struct Retired
    {
        std::unique_ptr<GpuBuffer> vertex;
        std::unique_ptr<GpuBuffer> skin;
        std::unique_ptr<GpuBuffer> index;
        std::uint64_t freeAt = 0;
    };

    GpuBufferFactory* m_buffers = nullptr;
    uint32_t m_frame = 0;
    std::uint64_t m_frameCounter = 0;
    std::unordered_map<std::uint64_t, VulkanGpuMesh> m_meshes;
    std::vector<Retired> m_retired;
    bool m_packedVertices = false;
    std::unique_ptr<GpuBuffer> m_zeroSkin;
    std::uint32_t m_zeroSkinVertices = 0;
    std::vector<GpuVertex> m_packed;
    // Reused ink line normals (computeHullNormals).
    std::vector<vector3> m_hull;
};

} // namespace mh
