#pragma once

#include "MostlyHarmless/GpuTexture.h"

#include <glad/gl.h>

namespace mh
{

class OpenGLGpuTexture final : public GpuTexture
{
public:
    OpenGLGpuTexture(GpuTextureUsage usage, GpuTextureAccess access);
    ~OpenGLGpuTexture() override;

    bool allocate(
        int width,
        int height,
        GpuTextureFormat format,
        const void* pixels = nullptr,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) override;
    bool allocateCompressed(const CompressedImage& image, GpuSamplerMode sampler) override;
    bool allocateCube(int size, int levels, const void* pixels) override;
    // BC7 (BPTC) is core in OpenGL 4.2 and an extension before it.
    static bool compressedSupported();
    void destroy() override;

    GLuint id() const { return m_id; }

private:
    GLuint m_id = 0;
};

class OpenGLGpuTextureFactory final : public GpuTextureFactory
{
public:
    GpuTexture* create(GpuTextureUsage usage, GpuTextureAccess access) override;
    void destroy(GpuTexture* texture) override;
};

} // namespace mh
