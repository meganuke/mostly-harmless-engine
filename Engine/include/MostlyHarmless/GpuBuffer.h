#pragma once

#include "MostlyHarmless/Api.h"

#include <cstddef>

namespace mh
{

enum class GpuBufferUsage
{
    Vertex,
    Index,
    Uniform
};

enum class GpuBufferAccess
{
    Immutable,
    Dynamic
};

class MH_API GpuBuffer
{
public:
    virtual ~GpuBuffer();

    GpuBufferUsage usage() const { return m_usage; }
    GpuBufferAccess access() const { return m_access; }
    std::size_t size() const { return m_size; }

    virtual bool allocate(std::size_t bytes, const void* data = nullptr) = 0;
    virtual void write(const void* data, std::size_t bytes, std::size_t offset = 0) = 0;
    virtual void* mapped() const { return nullptr; }
    virtual void destroy() = 0;

protected:
    GpuBuffer(GpuBufferUsage usage, GpuBufferAccess access);
    void setSize(std::size_t size) { m_size = size; }

private:
    GpuBufferUsage m_usage = GpuBufferUsage::Vertex;
    GpuBufferAccess m_access = GpuBufferAccess::Immutable;
    std::size_t m_size = 0;
};

class MH_API GpuBufferFactory
{
public:
    virtual ~GpuBufferFactory();
    virtual GpuBuffer* create(GpuBufferUsage usage, GpuBufferAccess access) = 0;
    virtual void destroy(GpuBuffer* buffer) = 0;
};

} // namespace mh
