#include "MostlyHarmless/GpuBuffer.h"

namespace mh
{

GpuBuffer::GpuBuffer(GpuBufferUsage usage, GpuBufferAccess access)
    : m_usage(usage)
    , m_access(access)
{
}

GpuBuffer::~GpuBuffer() = default;

GpuBufferFactory::~GpuBufferFactory() = default;

} // namespace mh
