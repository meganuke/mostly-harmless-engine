#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/GpuTexture.h"
#include "MostlyHarmless/Image.h"

#include <memory>

namespace mh
{

class MH_API Texture
{
public:
    Texture() = default;
    Texture(std::unique_ptr<GpuTexture> gpu, PixelFormat format);
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    GpuTexture* gpu() { return m_gpu.get(); }
    const GpuTexture* gpu() const { return m_gpu.get(); }

    int width() const { return m_gpu ? m_gpu->width() : 0; }
    int height() const { return m_gpu ? m_gpu->height() : 0; }
    PixelFormat format() const { return m_format; }

private:
    std::unique_ptr<GpuTexture> m_gpu;
    PixelFormat m_format = PixelFormat::RGBA8Unorm;
};

// Allocates Texture in the engine DLL so the caller can delete it.
MH_API Texture* mhAdoptGpuTexture(GpuTexture* gpu, PixelFormat format);
// Frees a Texture on the engine heap. A backend built with another CRT that keeps
// a texture of its own must release it here, not with delete.
MH_API void mhDestroyTexture(Texture* texture);

} // namespace mh
