#pragma once

#include "MostlyHarmless/GpuBuffer.h"
#include "Render/GpuVertex.h"

#include <glad/gl.h>

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace mh
{

class Mesh;

struct OpenGLGpuMesh
{
    GLuint vao = 0;
    std::unique_ptr<GpuBuffer> vertex;
    // Null for an unskinned mesh: its VAO has no joints/weights attributes.
    std::unique_ptr<GpuBuffer> skin;
    std::unique_ptr<GpuBuffer> index;
    GLsizei indexCount = 0;
    std::uint32_t contentVersion = 0;
    // The last frame a draw asked for it (the cache's frame counter).
    std::uint64_t lastUsed = 0;

    bool valid() const { return vao != 0; }
};

class OpenGLGpuMeshCache
{
public:
    explicit OpenGLGpuMeshCache(GpuBufferFactory& buffers);
    ~OpenGLGpuMeshCache();

    OpenGLGpuMeshCache(const OpenGLGpuMeshCache&) = delete;
    OpenGLGpuMeshCache& operator=(const OpenGLGpuMeshCache&) = delete;

    // Once per frame, before any get: now and then frees the meshes no draw has asked for in
    // a long while. A Mesh that was destroyed (a scene unloaded, an asset imported again)
    // never tells the cache, so without this its buffers would stay until shutdown. One that is
    // still alive and drawn again is uploaded again. Pointers from get are for the frame only.
    void beginFrame();
    const OpenGLGpuMesh* get(const Mesh& mesh);
    // The buffers of the mesh of this id, now: its owner is letting it go.
    void forget(std::uint64_t id);
    void clear();

private:
    void destroyGpu(OpenGLGpuMesh& gpu);
    bool upload(OpenGLGpuMesh& gpu, const Mesh& mesh);
    // Content changed after the first upload (particle batches, lines, sculpting): refill the
    // same buffers in place. The VAO and buffer names survive, nothing is recreated.
    bool refill(OpenGLGpuMesh& gpu, const Mesh& mesh);

    GpuBufferFactory* m_buffers = nullptr;
    std::unordered_map<std::uint64_t, OpenGLGpuMesh> m_meshes;
    std::uint64_t m_frame = 0;
    // Reused packing buffer (GpuVertex). Render thread only.
    std::vector<GpuVertex> m_packed;
    // Reused ink line normals (computeHullNormals).
    std::vector<vector3> m_hull;
};

} // namespace mh
