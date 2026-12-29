#include "Render/OpenGL/OpenGLGpuTexture.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/TextureCodec.h"

#include <cstdint>
#include <cstring>

namespace mh
{
namespace
{

struct GlFormat
{
    GLint internal = GL_RGBA8;
    GLenum format = GL_RGBA;
    GLenum type = GL_UNSIGNED_BYTE;
    int bytesPerPixel = 4;
};

GlFormat glFormat(GpuTextureFormat format)
{
    switch (format)
    {
    case GpuTextureFormat::RGBA8Srgb:
        return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4};
    case GpuTextureFormat::RGBA16F:
        return {GL_RGBA16F, GL_RGBA, GL_FLOAT, 8};
    case GpuTextureFormat::R8Unorm:
        return {GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1};
    case GpuTextureFormat::R11G11B10Float:
        return {GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV, 4};
    case GpuTextureFormat::D32Float:
        return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4};
    case GpuTextureFormat::D32FloatS8:
        // Sampling returns depth. The 4.3 DEPTH_STENCIL_TEXTURE_MODE setter is
        // not used; the initial mode is already the depth component.
        return {GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, 4};
    case GpuTextureFormat::RGBA8Unorm:
    default:
        return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4};
    }
}

// Same cap as the Vulkan material sampler. 1 means the extension is absent.
float glAnisotropyLevel()
{
    static float cached = -1.f;
    if (cached >= 0.f)
    {
        return cached;
    }
    cached = 1.f;
    if (!glGetStringi || !glGetIntegerv)
    {
        return cached;
    }
    bool supported = false;
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint i = 0; i < count; ++i)
    {
        const char* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (name && (std::strcmp(name, "GL_EXT_texture_filter_anisotropic") == 0 ||
                     std::strcmp(name, "GL_ARB_texture_filter_anisotropic") == 0))
        {
            supported = true;
            break;
        }
    }
    if (!supported)
    {
        GLint major = 0;
        GLint minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        supported = major > 4 || (major == 4 && minor >= 6);
    }
    if (!supported)
    {
        return cached;
    }
    float limit = 1.f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &limit);
    constexpr float kMaxAnisotropy = 16.f;
    if (limit > kMaxAnisotropy)
    {
        limit = kMaxAnisotropy;
    }
    if (limit < 1.f)
    {
        limit = 1.f;
    }
    cached = limit;
    return cached;
}

} // namespace

OpenGLGpuTexture::OpenGLGpuTexture(GpuTextureUsage usage, GpuTextureAccess access)
    : GpuTexture(usage, access)
{
}

OpenGLGpuTexture::~OpenGLGpuTexture()
{
    destroy();
}

bool OpenGLGpuTexture::allocate(
    int width,
    int height,
    GpuTextureFormat format,
    const void* pixels,
    GpuSamplerMode sampler)
{
    if (width <= 0 || height <= 0)
    {
        destroy();
        logError("GpuTexture allocate with invalid size %dx%d", width, height);
        return false;
    }

    const GlFormat gl = glFormat(format);
    const bool sampled = (usage() == GpuTextureUsage::Sampled);
    const bool uiAtlas = sampled && sampler == GpuSamplerMode::ClampLinear;
    const bool crisp = sampled && sampler == GpuSamplerMode::ClampNearest;
    const bool samePage = m_id != 0 && uiAtlas && pixels && width == this->width() && height == this->height() &&
                          format == this->format();

    if (m_id == 0)
    {
        glGenTextures(1, &m_id);
    }
    glBindTexture(GL_TEXTURE_2D, m_id);
    if (uiAtlas)
    {
        // UI atlases: clamp + no mips (Maker alpha=0 padding must not wash opaque sprites).
        // Same page size keeps the texture name. A new glyph must not replace the name mid-frame.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        if (samePage)
        {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, gl.format, gl.type, pixels);
        }
        else
        {
            glTexImage2D(GL_TEXTURE_2D, 0, gl.internal, width, height, 0, gl.format, gl.type, pixels);
        }
    }
    else if (crisp)
    {
        // Crisp sprites and tilemaps. Nearest, clamp, one level. Not the UI atlas path.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, gl.internal, width, height, 0, gl.format, gl.type, pixels);
    }
    else
    {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, sampled ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, sampled ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, sampled ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, sampled ? GL_LINEAR : GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, gl.internal, width, height, 0, gl.format, gl.type, pixels);
        if (sampled && pixels)
        {
            glGenerateMipmap(GL_TEXTURE_2D);
            const float anisotropy = glAnisotropyLevel();
            if (anisotropy > 1.f)
            {
                glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, anisotropy);
            }
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    setSamplerMode(sampler);
    setExtent(width, height, format);
    return true;
}

bool OpenGLGpuTexture::compressedSupported()
{
    static int cached = -1;
    if (cached >= 0)
    {
        return cached == 1;
    }
    GLint major = 0;
    GLint minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    bool supported = major > 4 || (major == 4 && minor >= 2);
    if (!supported)
    {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; i < count && !supported; ++i)
        {
            const char* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            supported = name && std::strcmp(name, "GL_ARB_texture_compression_bptc") == 0;
        }
    }
    cached = supported ? 1 : 0;
    return supported;
}

bool OpenGLGpuTexture::allocateCompressed(const CompressedImage& image, GpuSamplerMode sampler)
{
    if (image.empty() || usage() != GpuTextureUsage::Sampled || !compressedSupported())
    {
        return false;
    }
    // GL_COMPRESSED_RGBA_BPTC_UNORM and GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM. The glad header
    // here was generated for 3.3 and does not name them.
    constexpr GLenum kBptcUnorm = 0x8E8C;
    constexpr GLenum kBptcSrgb = 0x8E8D;
    // GL_COMPRESSED_RG_RGTC2: BC5, in OpenGL since 3.0. A sampler reads its blue as 0.
    constexpr GLenum kRgtc2 = 0x8DBD;
    const GLenum internal = image.twoChannel ? kRgtc2 : (image.srgb ? kBptcSrgb : kBptcUnorm);
    if (m_id == 0)
    {
        glGenTextures(1, &m_id);
    }
    glBindTexture(GL_TEXTURE_2D, m_id);
    const GLint wrap = sampler == GpuSamplerMode::ClampLinear ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(image.levels.size()) - 1);
    // The mips are in the file: a compressed texture cannot generate its own.
    for (std::size_t mip = 0; mip < image.levels.size(); ++mip)
    {
        const CompressedImage::Level& level = image.levels[mip];
        glCompressedTexImage2D(
            GL_TEXTURE_2D,
            static_cast<GLint>(mip),
            internal,
            level.width,
            level.height,
            0,
            static_cast<GLsizei>(level.size),
            image.data.data() + level.offset);
    }
    const float anisotropy = glAnisotropyLevel();
    if (anisotropy > 1.f)
    {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, anisotropy);
    }
    const bool ok = glGetError() == GL_NO_ERROR;
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!ok)
    {
        destroy();
        return false;
    }
    setSamplerMode(sampler);
    setExtent(
        image.width, image.height,
        image.twoChannel ? GpuTextureFormat::BC5Unorm : (image.srgb ? GpuTextureFormat::BC7Srgb : GpuTextureFormat::BC7Unorm));
    return true;
}

bool OpenGLGpuTexture::allocateCube(int size, int levels, const void* pixels)
{
    if (size <= 0 || levels <= 0 || !pixels || usage() != GpuTextureUsage::Sampled)
    {
        return false;
    }
    if (m_id != 0)
    {
        destroy();
    }
    // Errors left by earlier calls would read as this upload failing.
    while (glGetError() != GL_NO_ERROR)
    {
    }
    glGenTextures(1, &m_id);
    glBindTexture(GL_TEXTURE_CUBE_MAP, m_id);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
    // An RGBA8 row is whole words, so the default unpack alignment fits every level.
    const auto* bytes = static_cast<const std::uint8_t*>(pixels);
    std::size_t offset = 0;
    for (int level = 0; level < levels; ++level)
    {
        const int edge = size >> level > 0 ? size >> level : 1;
        const std::size_t faceBytes = static_cast<std::size_t>(edge) * static_cast<std::size_t>(edge) * 4u;
        for (int face = 0; face < 6; ++face)
        {
            glTexImage2D(
                static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face),
                level,
                GL_SRGB8_ALPHA8,
                edge,
                edge,
                0,
                GL_RGBA,
                GL_UNSIGNED_BYTE,
                bytes + offset);
            offset += faceBytes;
        }
    }
    const bool ok = glGetError() == GL_NO_ERROR;
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    if (!ok)
    {
        destroy();
        return false;
    }
    setSamplerMode(GpuSamplerMode::ClampLinear);
    setExtent(size, size, GpuTextureFormat::RGBA8Srgb);
    setCube(true);
    return true;
}

void OpenGLGpuTexture::destroy()
{
    if (m_id)
    {
        glDeleteTextures(1, &m_id);
        m_id = 0;
    }
    setExtent(0, 0, GpuTextureFormat::RGBA8Unorm);
    setCube(false);
}

GpuTexture* OpenGLGpuTextureFactory::create(GpuTextureUsage usage, GpuTextureAccess access)
{
    return new OpenGLGpuTexture(usage, access);
}

void OpenGLGpuTextureFactory::destroy(GpuTexture* texture)
{
    delete texture;
}

} // namespace mh
