#include "Render/OpenGL/OpenGLGpuBuffer.h"

#include "MostlyHarmless/Log.h"

namespace mh
{

OpenGLGpuBuffer::OpenGLGpuBuffer(GpuBufferUsage usage, GpuBufferAccess access)
    : GpuBuffer(usage, access)
{
}

OpenGLGpuBuffer::~OpenGLGpuBuffer()
{
    destroy();
}

GLenum OpenGLGpuBuffer::target() const
{
    switch (usage())
    {
    case GpuBufferUsage::Vertex:
        return GL_ARRAY_BUFFER;
    case GpuBufferUsage::Index:
        return GL_ELEMENT_ARRAY_BUFFER;
    case GpuBufferUsage::Uniform:
        return GL_UNIFORM_BUFFER;
    }
    return GL_ARRAY_BUFFER;
}

bool OpenGLGpuBuffer::allocate(std::size_t bytes, const void* data)
{
    destroy();
    if (bytes == 0)
    {
        logError("GpuBuffer allocate with size 0");
        return false;
    }

    glGenBuffers(1, &m_id);
    glBindBuffer(target(), m_id);
    const GLenum hint = (access() == GpuBufferAccess::Immutable) ? GL_STATIC_DRAW : GL_DYNAMIC_DRAW;
    glBufferData(target(), static_cast<GLsizeiptr>(bytes), data, hint);
    setSize(bytes);
    return true;
}

void OpenGLGpuBuffer::write(const void* data, std::size_t bytes, std::size_t offset)
{
    if (!m_id || !data)
    {
        return;
    }
    glBindBuffer(target(), m_id);
    glBufferSubData(target(), static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes), data);
}

bool OpenGLGpuBuffer::stream(const void* data, std::size_t bytes)
{
    if (bytes == 0 || !data)
    {
        return false;
    }
    if (!m_id)
    {
        glGenBuffers(1, &m_id);
        setSize(0);
    }
    std::size_t capacity = size();
    if (bytes > capacity)
    {
        capacity = capacity == 0 ? bytes : capacity;
        while (capacity < bytes)
        {
            capacity *= 2;
        }
    }
    glBindBuffer(target(), m_id);
    glBufferData(target(), static_cast<GLsizeiptr>(capacity), nullptr, GL_STREAM_DRAW);
    glBufferSubData(target(), 0, static_cast<GLsizeiptr>(bytes), data);
    setSize(capacity);
    return true;
}

void OpenGLGpuBuffer::destroy()
{
    if (m_id)
    {
        glDeleteBuffers(1, &m_id);
        m_id = 0;
    }
    setSize(0);
}

GpuBuffer* OpenGLGpuBufferFactory::create(GpuBufferUsage usage, GpuBufferAccess access)
{
    return new OpenGLGpuBuffer(usage, access);
}

void OpenGLGpuBufferFactory::destroy(GpuBuffer* buffer)
{
    delete buffer;
}

} // namespace mh
