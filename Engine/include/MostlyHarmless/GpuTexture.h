#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Image.h"

namespace mh
{

struct CompressedImage;

enum class GpuTextureUsage
{
    Sampled,
    ColorTarget,
    DepthTarget
};

enum class GpuTextureAccess
{
    Immutable,
    Dynamic
};

enum class GpuTextureFormat
{
    RGBA8Unorm,
    RGBA8Srgb,
    R8Unorm,
    R11G11B10Float,
    RGBA16F,
    D32Float,
    // Camera depth. OpenGL 3.3 has no separate stencil buffer that stays
    // framebuffer-complete next to a different depth texture.
    D32FloatS8,
    // Block compressed, 16 bytes per 4x4 texels. Only allocateCompressed makes
    // these: they come with their mip chain and cannot be rendered to.
    BC7Unorm,
    BC7Srgb,
    // Appended. Block compressed in two channels, red and green (a normal map's x and y):
    // 16 bytes per 4x4 texels as well, and only from allocateCompressed.
    BC5Unorm
};

// Sampled-texture filter/wrap. World materials keep RepeatMipLinear.
// UI atlases use ClampLinear (clamp-to-edge, linear, no mipmaps) so sheets
// with transparent padding do not wash opaque sprites via mip filtering.
// ClampNearest is clamp-to-edge, nearest, one level, for a crisp sprite or tilemap.
enum class GpuSamplerMode
{
    RepeatMipLinear,
    ClampLinear,
    ClampNearest
};

inline GpuTextureFormat gpuTextureFormatFromPixel(PixelFormat format)
{
    return (format == PixelFormat::RGBA8Srgb) ? GpuTextureFormat::RGBA8Srgb : GpuTextureFormat::RGBA8Unorm;
}

class MH_API GpuTexture
{
public:
    virtual ~GpuTexture();

    GpuTextureUsage usage() const { return m_usage; }
    GpuTextureAccess access() const { return m_access; }
    GpuTextureFormat format() const { return m_format; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    GpuSamplerMode sampler() const { return m_sampler; }

    virtual bool allocate(
        int width,
        int height,
        GpuTextureFormat format,
        const void* pixels = nullptr,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) = 0;
    virtual void destroy() = 0;
    // A BC7 texture with every mip level (TextureCodec.h). False when the backend
    // or the device cannot sample BC7: the caller then uploads the uncompressed image.
    virtual bool allocateCompressed(const CompressedImage& image, GpuSamplerMode sampler);
    // A cube of six square RGBA8 sRGB faces with every level given (the sky's
    // picture, SkyImage.h). pixels holds the levels in order, each the six faces in cube
    // order (+X, -X, +Y, -Y, +Z, -Z) of (size >> level) texels square. Sampled linearly
    // between texels and levels. False when the backend has no cube textures.
    virtual bool allocateCube(int size, int levels, const void* pixels);
    // Whether allocateCube made this texture.
    bool isCube() const { return m_cube; }

protected:
    GpuTexture(GpuTextureUsage usage, GpuTextureAccess access);
    void setExtent(int width, int height, GpuTextureFormat format);
    void setSamplerMode(GpuSamplerMode sampler) { m_sampler = sampler; }
    void setCube(bool cube) { m_cube = cube; }

private:
    GpuTextureUsage m_usage = GpuTextureUsage::Sampled;
    GpuTextureAccess m_access = GpuTextureAccess::Immutable;
    GpuTextureFormat m_format = GpuTextureFormat::RGBA8Unorm;
    GpuSamplerMode m_sampler = GpuSamplerMode::RepeatMipLinear;
    int m_width = 0;
    int m_height = 0;
    bool m_cube = false;
};

class MH_API GpuTextureFactory
{
public:
    virtual ~GpuTextureFactory();
    virtual GpuTexture* create(GpuTextureUsage usage, GpuTextureAccess access) = 0;
    virtual void destroy(GpuTexture* texture) = 0;
};

} // namespace mh
