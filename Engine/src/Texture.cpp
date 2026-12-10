#include "MostlyHarmless/Texture.h"

namespace mh
{

Texture::Texture(std::unique_ptr<GpuTexture> gpu, PixelFormat format)
    : m_gpu(std::move(gpu))
    , m_format(format)
{
}

Texture::~Texture() = default;

const std::uint8_t* mhImageBytes(const Image* image, std::uint32_t* byteCount)
{
    if (!byteCount)
    {
        return nullptr;
    }
    *byteCount = 0;
    if (!image || image->pixels.empty())
    {
        return nullptr;
    }
    *byteCount = static_cast<std::uint32_t>(image->pixels.size());
    return image->pixels.data();
}

Texture* mhAdoptGpuTexture(GpuTexture* gpu, PixelFormat format)
{
    if (!gpu)
    {
        return nullptr;
    }
    return new Texture(std::unique_ptr<GpuTexture>(gpu), format);
}

void mhDestroyTexture(Texture* texture)
{
    delete texture;
}

} // namespace mh
