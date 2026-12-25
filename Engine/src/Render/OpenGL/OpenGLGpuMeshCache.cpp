#include "Render/OpenGL/OpenGLGpuMeshCache.h"

#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/Types.h"
#include "Render/GpuVertex.h"
#include "Render/OpenGL/OpenGLGpuBuffer.h"

#include <cstddef>
#include <vector>

namespace mh
{

OpenGLGpuMeshCache::OpenGLGpuMeshCache(GpuBufferFactory& buffers)
    : m_buffers(&buffers)
{
}

OpenGLGpuMeshCache::~OpenGLGpuMeshCache()
{
    clear();
}

void OpenGLGpuMeshCache::destroyGpu(OpenGLGpuMesh& gpu)
{
    gpu.vertex.reset();
    gpu.skin.reset();
    gpu.index.reset();
    if (gpu.vao)
    {
        glDeleteVertexArrays(1, &gpu.vao);
        gpu.vao = 0;
    }
    gpu.indexCount = 0;
}

namespace
{

// Buffer uploads bind GL_ELEMENT_ARRAY_BUFFER, which writes into whatever VAO is bound.
// A draw loop that calls get() between two draws would have the previous draw's VAO
// repointed at this mesh's indices. Unbind for the upload, restore afterwards.
class VaoUnbound
{
public:
    VaoUnbound()
    {
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_previous);
        if (m_previous != 0)
        {
            glBindVertexArray(0);
        }
    }
    ~VaoUnbound()
    {
        if (m_previous != 0)
        {
            glBindVertexArray(static_cast<GLuint>(m_previous));
        }
    }
    VaoUnbound(const VaoUnbound&) = delete;
    VaoUnbound& operator=(const VaoUnbound&) = delete;

private:
    GLint m_previous = 0;
};

} // namespace

bool OpenGLGpuMeshCache::refill(OpenGLGpuMesh& gpu, const Mesh& mesh)
{
    std::vector<std::uint32_t> gpuIndices;
    const std::uint32_t* indexData = mesh.indices();
    std::uint32_t uploadIndices = mesh.indexCount();
    if (mesh.coarseIndexCount() > 0)
    {
        mesh.copyGpuIndices(gpuIndices);
        indexData = gpuIndices.data();
        uploadIndices = static_cast<std::uint32_t>(gpuIndices.size());
    }
    const std::uint32_t vertexCount = mesh.vertexCount();
    if (vertexCount == 0 || uploadIndices == 0 || !indexData || !gpu.vertex || !gpu.index)
    {
        // Nothing to draw this time. Keep the buffers for the next fill.
        gpu.indexCount = 0;
        gpu.contentVersion = mesh.contentVersion();
        return true;
    }

    VaoUnbound unbound;
    auto& vertex = static_cast<OpenGLGpuBuffer&>(*gpu.vertex);
    auto& index = static_cast<OpenGLGpuBuffer&>(*gpu.index);
    m_packed.resize(vertexCount);
    gpuvertex::packAll(mesh.vertices(), vertexCount, m_packed.data());
    if (!vertex.stream(m_packed.data(), static_cast<std::size_t>(vertexCount) * sizeof(GpuVertex)) ||
        !index.stream(indexData, static_cast<std::size_t>(uploadIndices) * sizeof(std::uint32_t)))
    {
        return false;
    }
    if (gpu.skin)
    {
        std::vector<SkinInfluence> influences(vertexCount);
        packSkinInfluences(mesh, influences.data(), vertexCount);
        if (!static_cast<OpenGLGpuBuffer&>(*gpu.skin).stream(
                influences.data(), influences.size() * sizeof(SkinInfluence)))
        {
            return false;
        }
    }
    gpu.indexCount = static_cast<GLsizei>(mesh.indexCount());
    gpu.contentVersion = mesh.contentVersion();
    return true;
}

bool OpenGLGpuMeshCache::upload(OpenGLGpuMesh& gpu, const Mesh& mesh)
{
    destroyGpu(gpu);
    VaoUnbound unbound;

    m_packed.resize(mesh.vertexCount());
    gpuvertex::packAll(mesh.vertices(), mesh.vertexCount(), m_packed.data());
    // The ink line's normals, closed over hard edges (computeHullNormals). Only here, at the
    // first upload: a mesh refilled every frame keeps zero and the line its own normals.
    computeHullNormals(mesh, m_hull);
    gpuvertex::packHullNormals(m_hull.data(), std::min(m_hull.size(), m_packed.size()), m_packed.data());
    // Only a skinned mesh carries the joints and weights stream. An unskinned draw always
    // binds the empty palette (uSkinCount 0), so the shader never reads attributes 6 and 7.
    const bool skinned = mesh.hasSkin();
    std::vector<SkinInfluence> influences;
    if (skinned)
    {
        influences.resize(mesh.vertexCount());
        packSkinInfluences(mesh, influences.data(), mesh.vertexCount());
    }

    gpu.vertex.reset(m_buffers->create(GpuBufferUsage::Vertex, GpuBufferAccess::Immutable));
    if (skinned)
    {
        gpu.skin.reset(m_buffers->create(GpuBufferUsage::Vertex, GpuBufferAccess::Immutable));
    }
    gpu.index.reset(m_buffers->create(GpuBufferUsage::Index, GpuBufferAccess::Immutable));
    std::vector<std::uint32_t> gpuIndices;
    const std::uint32_t* indexData = mesh.indices();
    std::uint32_t uploadIndices = mesh.indexCount();
    if (mesh.coarseIndexCount() > 0)
    {
        mesh.copyGpuIndices(gpuIndices);
        indexData = gpuIndices.data();
        uploadIndices = static_cast<std::uint32_t>(gpuIndices.size());
    }
    if (!gpu.vertex || !gpu.index || (skinned && !gpu.skin) ||
        !gpu.vertex->allocate(m_packed.size() * sizeof(GpuVertex), m_packed.data()) ||
        (skinned && !gpu.skin->allocate(influences.size() * sizeof(SkinInfluence), influences.data())) ||
        !gpu.index->allocate(static_cast<std::size_t>(uploadIndices) * sizeof(std::uint32_t), indexData))
    {
        destroyGpu(gpu);
        return false;
    }

    glGenVertexArrays(1, &gpu.vao);
    glBindVertexArray(gpu.vao);
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<OpenGLGpuBuffer&>(*gpu.vertex).id());
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<OpenGLGpuBuffer&>(*gpu.index).id());

    // GpuVertex: shaders still read float vectors; the packed fields are normalized on fetch.
    const GLsizei stride = static_cast<GLsizei>(sizeof(GpuVertex));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, texCoord)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(
        2, 4, GL_INT_2_10_10_10_REV, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, normal)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(
        3, 4, GL_INT_2_10_10_10_REV, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, tangent)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(
        4, 1, GL_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, bitangentSign)));
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_HALF_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, color)));
    // The ink line's normal: the four bytes from bitangentSign, of which yzw is the normal
    // (packHullNormals). Only outline_hull reads it.
    glEnableVertexAttribArray(8);
    glVertexAttribPointer(
        8, 4, GL_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(GpuVertex, bitangentSign)));

    if (skinned)
    {
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<OpenGLGpuBuffer&>(*gpu.skin).id());
        glEnableVertexAttribArray(6);
        glVertexAttribIPointer(6, 4, GL_UNSIGNED_SHORT, sizeof(SkinInfluence), reinterpret_cast<void*>(offsetof(SkinInfluence, joints)));
        glEnableVertexAttribArray(7);
        glVertexAttribPointer(
            7,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(SkinInfluence),
            reinterpret_cast<void*>(offsetof(SkinInfluence, weights)));
    }

    glBindVertexArray(0);
    gpu.indexCount = static_cast<GLsizei>(mesh.indexCount());
    gpu.contentVersion = mesh.contentVersion();
    return true;
}

void OpenGLGpuMeshCache::beginFrame()
{
    ++m_frame;
    constexpr std::uint64_t kSweepFrames = 1024;
    if (m_frame % kSweepFrames != 0)
    {
        return;
    }
    for (auto it = m_meshes.begin(); it != m_meshes.end();)
    {
        if (it->second.lastUsed + 2 * kSweepFrames < m_frame)
        {
            destroyGpu(it->second);
            it = m_meshes.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

const OpenGLGpuMesh* OpenGLGpuMeshCache::get(const Mesh& mesh)
{
    OpenGLGpuMesh& gpu = m_meshes[mesh.gpuId()];
    gpu.lastUsed = m_frame;
    if (gpu.valid() && gpu.contentVersion == mesh.contentVersion())
    {
        return &gpu;
    }
    if (gpu.valid())
    {
        // Changed after the first upload: refill in place instead of recreating the VAO.
        // Gaining or losing a skin changes the VAO layout: that one rebuilds.
        if (mesh.hasSkin() == static_cast<bool>(gpu.skin))
        {
            return refill(gpu, mesh) ? &gpu : nullptr;
        }
    }
    if (!upload(gpu, mesh))
    {
        return nullptr;
    }
    return &gpu;
}

void OpenGLGpuMeshCache::forget(std::uint64_t id)
{
    const auto found = m_meshes.find(id);
    if (found != m_meshes.end())
    {
        destroyGpu(found->second);
        m_meshes.erase(found);
    }
}

void OpenGLGpuMeshCache::clear()
{
    for (auto& [_, gpu] : m_meshes)
    {
        destroyGpu(gpu);
    }
    m_meshes.clear();
}

} // namespace mh
