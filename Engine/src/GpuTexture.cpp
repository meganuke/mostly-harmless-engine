#include "MostlyHarmless/GpuTexture.h"

namespace mh
{

GpuTexture::GpuTexture(GpuTextureUsage usage, GpuTextureAccess access)
    : m_usage(usage)
    , m_access(access)
{
}

GpuTexture::~GpuTexture() = default;

bool GpuTexture::allocateCompressed(const CompressedImage& image, GpuSamplerMode sampler)
{
    (void)image;
    (void)sampler;
    return false;
}

bool GpuTexture::allocateCube(int size, int levels, const void* pixels)
{
    (void)size;
    (void)levels;
    (void)pixels;
    return false;
}

void GpuTexture::setExtent(int width, int height, GpuTextureFormat format)
{
    m_width = width;
    m_height = height;
    m_format = format;
}

GpuTextureFactory::~GpuTextureFactory() = default;

} // namespace mh
