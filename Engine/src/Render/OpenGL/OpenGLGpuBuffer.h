#pragma once

#include "MostlyHarmless/GpuBuffer.h"

#include <glad/gl.h>

namespace mh
{

class OpenGLGpuBuffer final : public GpuBuffer
{
public:
    OpenGLGpuBuffer(GpuBufferUsage usage, GpuBufferAccess access);
    ~OpenGLGpuBuffer() override;

    bool allocate(std::size_t bytes, const void* data) override;
    void write(const void* data, std::size_t bytes, std::size_t offset) override;
    void destroy() override;

    GLuint id() const { return m_id; }

    // Refills the buffer with new contents, keeping the same GL name so a VAO that
    // references it stays valid. Orphans the old storage (no stall on an in-flight draw)
    // and grows by doubling. size() is the capacity afterwards.
    // Binds the buffer: unbind any VAO first or its index binding changes.
    bool stream(const void* data, std::size_t bytes);

private:
    GLenum target() const;

    GLuint m_id = 0;
};

class OpenGLGpuBufferFactory final : public GpuBufferFactory
{
public:
    GpuBuffer* create(GpuBufferUsage usage, GpuBufferAccess access) override;
    void destroy(GpuBuffer* buffer) override;
};

} // namespace mh
