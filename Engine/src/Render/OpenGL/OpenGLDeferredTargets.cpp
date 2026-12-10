#include "Render/OpenGL/OpenGLDeferredTargets.h"

#include "Render/ShadowAtlas.h"

#include "MostlyHarmless/HalfRes.h"
#include "MostlyHarmless/Log.h"
#include "Render/ShadowMaps.h"

#include <algorithm>

namespace mh
{

GLuint OpenGLDeferredTargets::idOf(const GpuTexture* texture)
{
    return texture ? static_cast<const OpenGLGpuTexture*>(texture)->id() : 0;
}

GLuint OpenGLDeferredTargets::albedoId() const
{
    return idOf(m_albedo.get());
}

GLuint OpenGLDeferredTargets::normalId() const
{
    return idOf(m_normal.get());
}

GLuint OpenGLDeferredTargets::depthId() const
{
    return idOf(m_depth.get());
}

GLuint OpenGLDeferredTargets::depthSampleId() const
{
    return idOf(m_depthSample.get());
}

GLuint OpenGLDeferredTargets::normalSampleId() const
{
    return idOf(m_normalSample.get());
}

GLuint OpenGLDeferredTargets::hdrId() const
{
    return idOf(m_hdr.get());
}

GLuint OpenGLDeferredTargets::halfSceneId() const
{
    return idOf(m_halfScene.get());
}

GLuint OpenGLDeferredTargets::halfMinMaxId() const
{
    return idOf(m_halfMinMax.get());
}

GLuint OpenGLDeferredTargets::halfColorId() const
{
    return idOf(m_halfColor.get());
}

GLuint OpenGLDeferredTargets::ldrId() const
{
    return idOf(m_ldr.get());
}

GLuint OpenGLDeferredTargets::aaId() const
{
    return idOf(m_aa.get());
}

bool OpenGLDeferredTargets::temporalReady() const
{
    return m_temporalFbo[0] != 0 && m_temporalFbo[1] != 0 && idOf(m_temporal[0].get()) != 0 &&
           idOf(m_temporal[1].get()) != 0;
}

GLuint OpenGLDeferredTargets::temporalFbo(int slot) const
{
    if (slot < 0 || slot > 1 || !temporalReady())
    {
        return 0;
    }
    return m_temporalFbo[static_cast<std::size_t>(slot)];
}

GLuint OpenGLDeferredTargets::temporalId(int slot) const
{
    if (slot < 0 || slot > 1)
    {
        return 0;
    }
    return idOf(m_temporal[static_cast<std::size_t>(slot)].get());
}

GLuint OpenGLDeferredTargets::shadowMaskId() const
{
    return idOf(m_shadowMask.get());
}

GLuint OpenGLDeferredTargets::occlusionId() const
{
    return idOf(m_occlusion.get());
}

GLuint OpenGLDeferredTargets::bentId() const
{
    return idOf(m_bentNormal.get());
}

GLuint OpenGLDeferredTargets::contactMaskId() const
{
    return idOf(m_contactMask.get());
}

int OpenGLDeferredTargets::bloomWidth(int level) const
{
    if (level < 0 || level >= bloom::kLevels)
    {
        return 0;
    }
    return m_bloomW[static_cast<std::size_t>(level)];
}

int OpenGLDeferredTargets::bloomHeight(int level) const
{
    if (level < 0 || level >= bloom::kLevels)
    {
        return 0;
    }
    return m_bloomH[static_cast<std::size_t>(level)];
}

GLuint OpenGLDeferredTargets::bloomId(int level) const
{
    if (level < 0 || level >= bloom::kLevels)
    {
        return 0;
    }
    return idOf(m_bloom[static_cast<std::size_t>(level)].get());
}

GLuint OpenGLDeferredTargets::bloomFbo(int level) const
{
    if (level < 0 || level >= bloom::kLevels)
    {
        return 0;
    }
    return m_bloomFbo[static_cast<std::size_t>(level)];
}

bool OpenGLDeferredTargets::createTargets(
    GpuTextureFactory& textures,
    int width,
    int height,
    int outputWidth,
    int outputHeight)
{
    if (width <= 0 || height <= 0 || outputWidth <= 0 || outputHeight <= 0)
    {
        return false;
    }

    auto alloc = [&](std::unique_ptr<GpuTexture>& texture, GpuTextureUsage usage, GpuTextureFormat format) {
        if (!texture)
        {
            texture.reset(textures.create(usage, GpuTextureAccess::Dynamic));
        }
        return texture && texture->allocate(width, height, format);
    };

    if (!alloc(m_albedo, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA8Srgb) ||
        !alloc(m_normal, GpuTextureUsage::ColorTarget, GpuTextureFormat::R11G11B10Float) ||
        !alloc(m_depth, GpuTextureUsage::DepthTarget, GpuTextureFormat::D32FloatS8) ||
        !alloc(m_depthSample, GpuTextureUsage::DepthTarget, GpuTextureFormat::D32FloatS8) ||
        !alloc(m_normalSample, GpuTextureUsage::ColorTarget, GpuTextureFormat::R11G11B10Float) ||
        !alloc(m_hdr, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA16F) ||
        !alloc(m_shadowMask, GpuTextureUsage::ColorTarget, GpuTextureFormat::R8Unorm) ||
        !alloc(m_occlusion, GpuTextureUsage::ColorTarget, GpuTextureFormat::R8Unorm) ||
        !alloc(m_bentNormal, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA8Unorm) ||
        !alloc(m_contactMask, GpuTextureUsage::ColorTarget, GpuTextureFormat::R8Unorm))
    {
        return false;
    }
    // The picture, not the scene: it is what the editor shows and what a capture reads.
    if (!m_ldr)
    {
        m_ldr.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    }
    if (!m_ldr || !m_ldr->allocate(outputWidth, outputHeight, GpuTextureFormat::RGBA8Srgb))
    {
        return false;
    }

    if (!m_geometryFbo)
    {
        glGenFramebuffers(1, &m_geometryFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_geometryFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, albedoId(), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, normalId(), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthId(), 0);
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("G-buffer FBO incomplete (0x%x)", status);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return false;
    }

    if (!m_hdrFbo)
    {
        glGenFramebuffers(1, &m_hdrFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_hdrFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum hdrStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (hdrStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("HDR FBO incomplete (0x%x)", hdrStatus);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return false;
    }

    if (!m_ldrFbo)
    {
        glGenFramebuffers(1, &m_ldrFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_ldrFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ldrId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum ldrStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (ldrStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("LDR FBO incomplete (0x%x)", ldrStatus);
        return false;
    }

    if (!m_shadowMaskFbo)
    {
        glGenFramebuffers(1, &m_shadowMaskFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowMaskFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, shadowMaskId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum maskStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (maskStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Shadow mask FBO incomplete (0x%x)", maskStatus);
        return false;
    }

    if (!m_occlusionFbo)
    {
        glGenFramebuffers(1, &m_occlusionFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_occlusionFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, occlusionId(), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, bentId(), 0);
    const GLenum occlusionBuffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, occlusionBuffers);
    const GLenum occlusionStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (occlusionStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Screen occlusion FBO incomplete (0x%x)", occlusionStatus);
        return false;
    }

    if (!m_contactMaskFbo)
    {
        glGenFramebuffers(1, &m_contactMaskFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_contactMaskFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, contactMaskId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum contactStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (contactStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Contact shadow FBO incomplete (0x%x)", contactStatus);
        return false;
    }

    if (!m_depthSampleFbo)
    {
        glGenFramebuffers(1, &m_depthSampleFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_depthSampleFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthSampleId(), 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const GLenum depthCopyStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (depthCopyStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Depth copy FBO incomplete (0x%x)", depthCopyStatus);
        return false;
    }

    if (!m_normalSampleFbo)
    {
        glGenFramebuffers(1, &m_normalSampleFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_normalSampleFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, normalSampleId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum normalCopyStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (normalCopyStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Normal copy FBO incomplete (0x%x)", normalCopyStatus);
        return false;
    }
    if (!createBloom(textures, width, height))
    {
        return false;
    }
    if (!createHalf(textures, width, height))
    {
        logError("Half-res targets are missing; the frame is unchanged");
    }
    if (!createExposure(textures))
    {
        logError("Exposure target is missing; exposure stays 1");
    }

    // Separate from the editor composite. sRGB so a pixel that is not an edge round-trips.
    auto dropAa = [&]() {
        m_aa.reset();
        if (m_aaFbo)
        {
            glDeleteFramebuffers(1, &m_aaFbo);
            m_aaFbo = 0;
        }
    };
    if (!alloc(m_aa, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA8Srgb))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("SMAA color target is missing; edges stay aliased");
        }
        dropAa();
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D, aaId());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
        if (!m_aaFbo)
        {
            glGenFramebuffers(1, &m_aaFbo);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, m_aaFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, aaId(), 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum aaStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (aaStatus != GL_FRAMEBUFFER_COMPLETE)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("SMAA color target is missing; edges stay aliased");
            }
            dropAa();
        }
    }
    if (!createTemporal(textures, width, height))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Temporal resolve is missing; the frame stays spatial");
        }
    }
    if (!createMotion(textures, width, height))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
    }
    if (!createOutline(textures, width, height))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
    }
    if (!createDof(textures, width, height))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Depth of field is missing; the picture stays sharp");
        }
    }
    if (!createBlur(textures, width, height))
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion blur is missing; moving meshes stay sharp");
        }
    }
    if (m_overdrawLive && !createOverdraw(textures, width, height))
    {
        m_overdrawLive = false;
    }
    return createShadows();
}

bool OpenGLDeferredTargets::create(
    GpuTextureFactory& textures,
    int width,
    int height,
    int outputWidth,
    int outputHeight)
{
    return createTargets(textures, width, height, outputWidth, outputHeight);
}

bool OpenGLDeferredTargets::resize(
    GpuTextureFactory& textures,
    int width,
    int height,
    int outputWidth,
    int outputHeight)
{
    return createTargets(textures, width, height, outputWidth, outputHeight);
}

bool OpenGLDeferredTargets::createBloom(GpuTextureFactory& textures, int width, int height)
{
    destroyBloom();
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    int w = width;
    int h = height;
    for (int i = 0; i < bloom::kLevels; ++i)
    {
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
        m_bloomW[static_cast<std::size_t>(i)] = w;
        m_bloomH[static_cast<std::size_t>(i)] = h;

        auto& tex = m_bloom[static_cast<std::size_t>(i)];
        tex.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        if (!tex || !tex->allocate(w, h, GpuTextureFormat::RGBA16F))
        {
            destroyBloom();
            return false;
        }
        const GLuint id = idOf(tex.get());
        // ColorTarget defaults to NEAREST; bloom filters need LINEAR.
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);

        GLuint& fbo = m_bloomFbo[static_cast<std::size_t>(i)];
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            logError("Bloom FBO %d incomplete (0x%x)", i, status);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            destroyBloom();
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    m_bloomReady = true;
    return true;
}

bool OpenGLDeferredTargets::createHalf(GpuTextureFactory& textures, int width, int height)
{
    destroyHalf();
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    m_halfW = halfExtent(width);
    m_halfH = halfExtent(height);
    auto alloc = [&](std::unique_ptr<GpuTexture>& texture) {
        texture.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        return texture && texture->allocate(m_halfW, m_halfH, GpuTextureFormat::RGBA16F);
    };
    if (!alloc(m_halfScene) || !alloc(m_halfMinMax))
    {
        destroyHalf();
        return false;
    }

    auto make = [&](GLuint& fbo, const GpuTexture* texture, const char* name) {
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, idOf(texture), 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            logError("%s FBO incomplete (0x%x)", name, status);
            return false;
        }
        return true;
    };
    const bool ok = make(m_halfSceneFbo, m_halfScene.get(), "Half scene") &&
                    make(m_halfMinMaxFbo, m_halfMinMax.get(), "Half min-max");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (ok)
    {
        // Distortion samples the scene average with texture(). Min/max stays nearest.
        glBindTexture(GL_TEXTURE_2D, halfSceneId());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    if (!ok)
    {
        destroyHalf();
        return false;
    }

    // The color target is only the particle composite. A failure here must leave
    // the confirmed scene and min/max targets in place.
    m_halfColor.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!m_halfColor || !m_halfColor->allocate(m_halfW, m_halfH, GpuTextureFormat::RGBA16F) ||
        !make(m_halfColorFbo, m_halfColor.get(), "Half color"))
    {
        if (m_halfColorFbo)
        {
            glDeleteFramebuffers(1, &m_halfColorFbo);
            m_halfColorFbo = 0;
        }
        m_halfColor.reset();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        logError("Half-res color target is missing; large particles stay full resolution");
        return true;
    }
    glBindTexture(GL_TEXTURE_2D, halfColorId());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

GLuint OpenGLDeferredTargets::exposureReadId() const
{
    return idOf(m_exposure[static_cast<std::size_t>(m_exposureRead)].get());
}

GLuint OpenGLDeferredTargets::exposureWriteFbo() const
{
    return m_exposureFbo[static_cast<std::size_t>(1 - m_exposureRead)];
}

bool OpenGLDeferredTargets::createTemporal(GpuTextureFactory& textures, int width, int height)
{
    destroyTemporal();
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    for (int i = 0; i < 2; ++i)
    {
        std::unique_ptr<GpuTexture>& texture = m_temporal[static_cast<std::size_t>(i)];
        texture.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        if (!texture || !texture->allocate(width, height, GpuTextureFormat::RGBA8Srgb))
        {
            destroyTemporal();
            return false;
        }
        const GLuint id = idOf(texture.get());
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &m_temporalFbo[static_cast<std::size_t>(i)]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_temporalFbo[static_cast<std::size_t>(i)]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            destroyTemporal();
            return false;
        }
    }
    return true;
}

bool OpenGLDeferredTargets::ensureTaaHistory(GpuTextureFactory& textures, int width, int height)
{
    if (width <= 0 || height <= 0)
    {
        return false;
    }
    if (m_taaHistoryW == width && m_taaHistoryH == height && m_taaHistoryFbo[0] != 0 && m_taaHistoryFbo[1] != 0)
    {
        return true;
    }
    destroyTaaHistory();
    for (int i = 0; i < 2; ++i)
    {
        std::unique_ptr<GpuTexture>& texture = m_taaHistory[static_cast<std::size_t>(i)];
        texture.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        // Sixteen bits: the resolve moves a tenth of the way to the new frame, and in eight
        // bits a small difference rounds to no change at all.
        if (!texture || !texture->allocate(width, height, GpuTextureFormat::RGBA16F))
        {
            destroyTaaHistory();
            return false;
        }
        const GLuint id = idOf(texture.get());
        glBindTexture(GL_TEXTURE_2D, id);
        // Linear: the resolve reads it between texels wherever the picture moved.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &m_taaHistoryFbo[static_cast<std::size_t>(i)]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_taaHistoryFbo[static_cast<std::size_t>(i)]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            destroyTaaHistory();
            return false;
        }
    }
    m_taaHistoryW = width;
    m_taaHistoryH = height;
    return true;
}

void OpenGLDeferredTargets::destroyTaaHistory()
{
    for (int i = 0; i < 2; ++i)
    {
        if (m_taaHistoryFbo[static_cast<std::size_t>(i)])
        {
            glDeleteFramebuffers(1, &m_taaHistoryFbo[static_cast<std::size_t>(i)]);
            m_taaHistoryFbo[static_cast<std::size_t>(i)] = 0;
        }
        m_taaHistory[static_cast<std::size_t>(i)].reset();
    }
    m_taaHistoryW = 0;
    m_taaHistoryH = 0;
}

GLuint OpenGLDeferredTargets::taaHistoryFbo(int slot) const
{
    return slot == 0 || slot == 1 ? m_taaHistoryFbo[static_cast<std::size_t>(slot)] : 0;
}

GLuint OpenGLDeferredTargets::taaHistoryId(int slot) const
{
    return slot == 0 || slot == 1 ? idOf(m_taaHistory[static_cast<std::size_t>(slot)].get()) : 0;
}

bool OpenGLDeferredTargets::motionReady() const
{
    return m_motionFbo != 0 && idOf(m_motion.get()) != 0;
}

GLuint OpenGLDeferredTargets::motionId() const
{
    return idOf(m_motion.get());
}

bool OpenGLDeferredTargets::createMotion(GpuTextureFactory& textures, int width, int height)
{
    destroyMotion();
    if (width <= 0 || height <= 0 || depthId() == 0)
    {
        return false;
    }

    m_motion.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!m_motion || !m_motion->allocate(width, height, GpuTextureFormat::RGBA16F))
    {
        destroyMotion();
        return false;
    }
    const GLuint id = idOf(m_motion.get());
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &m_motionFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_motionFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        destroyMotion();
        return false;
    }
    return true;
}

void OpenGLDeferredTargets::destroyMotion()
{
    if (m_motionFbo)
    {
        glDeleteFramebuffers(1, &m_motionFbo);
        m_motionFbo = 0;
    }
    m_motion.reset();
}

bool OpenGLDeferredTargets::outlineReady() const
{
    return m_outlineFbo != 0 && idOf(m_outline.get()) != 0;
}

GLuint OpenGLDeferredTargets::outlineId() const
{
    return idOf(m_outline.get());
}

bool OpenGLDeferredTargets::createOutline(GpuTextureFactory& textures, int width, int height)
{
    destroyOutline();
    if (width <= 0 || height <= 0 || depthId() == 0)
    {
        return false;
    }

    m_outline.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!m_outline || !m_outline->allocate(width, height, GpuTextureFormat::RGBA8Unorm))
    {
        destroyOutline();
        return false;
    }
    const GLuint id = idOf(m_outline.get());
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &m_outlineFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_outlineFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depthId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        destroyOutline();
        return false;
    }
    return true;
}

void OpenGLDeferredTargets::destroyOutline()
{
    if (m_outlineFbo)
    {
        glDeleteFramebuffers(1, &m_outlineFbo);
        m_outlineFbo = 0;
    }
    m_outline.reset();
}

bool OpenGLDeferredTargets::blurReady() const
{
    return m_blurFbo != 0 && idOf(m_blur.get()) != 0;
}

GLuint OpenGLDeferredTargets::blurId() const
{
    return idOf(m_blur.get());
}

bool OpenGLDeferredTargets::createBlur(GpuTextureFactory& textures, int width, int height)
{
    destroyBlur();
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    m_blur.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!m_blur || !m_blur->allocate(width, height, GpuTextureFormat::RGBA16F))
    {
        destroyBlur();
        return false;
    }
    const GLuint id = idOf(m_blur.get());
    glGenFramebuffers(1, &m_blurFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_blurFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        destroyBlur();
        return false;
    }
    return true;
}

void OpenGLDeferredTargets::destroyBlur()
{
    if (m_blurFbo)
    {
        glDeleteFramebuffers(1, &m_blurFbo);
        m_blurFbo = 0;
    }
    m_blur.reset();
}

bool OpenGLDeferredTargets::dofReady() const
{
    return m_dofFbo != 0 && idOf(m_dof.get()) != 0;
}

GLuint OpenGLDeferredTargets::dofId() const
{
    return idOf(m_dof.get());
}

bool OpenGLDeferredTargets::createDof(GpuTextureFactory& textures, int width, int height)
{
    destroyDof();
    if (width <= 0 || height <= 0)
    {
        return false;
    }
    m_dof.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    if (!m_dof || !m_dof->allocate(width, height, GpuTextureFormat::RGBA16F))
    {
        destroyDof();
        return false;
    }
    const GLuint id = idOf(m_dof.get());
    glGenFramebuffers(1, &m_dofFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_dofFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, id, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        destroyDof();
        return false;
    }
    return true;
}

void OpenGLDeferredTargets::destroyDof()
{
    if (m_dofFbo)
    {
        glDeleteFramebuffers(1, &m_dofFbo);
        m_dofFbo = 0;
    }
    m_dof.reset();
}

bool OpenGLDeferredTargets::overdrawReady() const
{
    return m_overdrawFbo != 0 && idOf(m_overdrawColor.get()) != 0 && idOf(m_overdrawDepth.get()) != 0;
}

GLuint OpenGLDeferredTargets::overdrawColorId() const
{
    return idOf(m_overdrawColor.get());
}

bool OpenGLDeferredTargets::ensureOverdraw(GpuTextureFactory& textures, int width, int height)
{
    if (overdrawReady() && m_overdrawW == width && m_overdrawH == height)
    {
        return true;
    }
    m_overdrawLive = true;
    return createOverdraw(textures, width, height);
}

bool OpenGLDeferredTargets::createOverdraw(GpuTextureFactory& textures, int width, int height)
{
    destroyOverdraw();
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    m_overdrawColor.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
    m_overdrawDepth.reset(textures.create(GpuTextureUsage::DepthTarget, GpuTextureAccess::Dynamic));
    if (!m_overdrawColor || !m_overdrawDepth ||
        !m_overdrawColor->allocate(width, height, GpuTextureFormat::RGBA16F) ||
        !m_overdrawDepth->allocate(width, height, GpuTextureFormat::D32Float))
    {
        destroyOverdraw();
        return false;
    }

    const GLuint colorId = idOf(m_overdrawColor.get());
    const GLuint depthId = idOf(m_overdrawDepth.get());
    glBindTexture(GL_TEXTURE_2D, colorId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, depthId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &m_overdrawFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_overdrawFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorId, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthId, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        destroyOverdraw();
        return false;
    }
    m_overdrawW = width;
    m_overdrawH = height;
    return true;
}

void OpenGLDeferredTargets::destroyOverdraw()
{
    if (m_overdrawFbo)
    {
        glDeleteFramebuffers(1, &m_overdrawFbo);
        m_overdrawFbo = 0;
    }
    m_overdrawColor.reset();
    m_overdrawDepth.reset();
    m_overdrawW = 0;
    m_overdrawH = 0;
}

void OpenGLDeferredTargets::destroyTemporal()
{
    for (int i = 0; i < 2; ++i)
    {
        if (m_temporalFbo[static_cast<std::size_t>(i)])
        {
            glDeleteFramebuffers(1, &m_temporalFbo[static_cast<std::size_t>(i)]);
            m_temporalFbo[static_cast<std::size_t>(i)] = 0;
        }
        m_temporal[static_cast<std::size_t>(i)].reset();
    }
}

GLuint OpenGLDeferredTargets::flipExposure()
{
    const int write = 1 - m_exposureRead;
    const GLuint id = idOf(m_exposure[static_cast<std::size_t>(write)].get());
    m_exposureRead = write;
    return id;
}

bool OpenGLDeferredTargets::createExposure(GpuTextureFactory& textures)
{
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLfloat clearColor[4] = {0.f, 0.f, 0.f, 1.f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    glClearColor(1.f, 0.f, 0.f, 1.f);

    bool ok = true;
    for (int i = 0; i < 2; ++i)
    {
        std::unique_ptr<GpuTexture>& texture = m_exposure[static_cast<std::size_t>(i)];
        if (!texture)
        {
            texture.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        }
        if (!texture || !texture->allocate(3, 1, GpuTextureFormat::RGBA16F))
        {
            ok = false;
            break;
        }
        if (m_exposureFbo[static_cast<std::size_t>(i)] == 0)
        {
            glGenFramebuffers(1, &m_exposureFbo[static_cast<std::size_t>(i)]);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, m_exposureFbo[static_cast<std::size_t>(i)]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, idOf(texture.get()), 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            ok = false;
            break;
        }
        glClear(GL_COLOR_BUFFER_BIT);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    m_exposureRead = 0;
    if (!ok)
    {
        destroyExposure();
    }
    return ok;
}

void OpenGLDeferredTargets::destroyExposure()
{
    if (m_exposureFbo[0] != 0 || m_exposureFbo[1] != 0)
    {
        glDeleteFramebuffers(2, m_exposureFbo.data());
        m_exposureFbo = {};
    }
    m_exposure[0].reset();
    m_exposure[1].reset();
    m_exposureRead = 0;
}

void OpenGLDeferredTargets::destroyHalf()
{
    if (m_halfSceneFbo)
    {
        glDeleteFramebuffers(1, &m_halfSceneFbo);
        m_halfSceneFbo = 0;
    }
    if (m_halfMinMaxFbo)
    {
        glDeleteFramebuffers(1, &m_halfMinMaxFbo);
        m_halfMinMaxFbo = 0;
    }
    if (m_halfColorFbo)
    {
        glDeleteFramebuffers(1, &m_halfColorFbo);
        m_halfColorFbo = 0;
    }
    m_halfScene.reset();
    m_halfMinMax.reset();
    m_halfColor.reset();
    m_halfW = 1;
    m_halfH = 1;
}

void OpenGLDeferredTargets::destroyBloom()
{
    for (GLuint& fbo : m_bloomFbo)
    {
        if (fbo)
        {
            glDeleteFramebuffers(1, &fbo);
            fbo = 0;
        }
    }
    for (auto& tex : m_bloom)
    {
        tex.reset();
    }
    m_bloomW = {};
    m_bloomH = {};
    m_bloomReady = false;
}

bool OpenGLDeferredTargets::setShadowAtlasSize(int width, int height)
{
    if (width == m_shadowAtlasWidth && height == m_shadowAtlasHeight && m_shadowFbo)
    {
        return true;
    }
    m_shadowAtlasWidth = width;
    m_shadowAtlasHeight = height;
    return createShadows();
}

bool OpenGLDeferredTargets::createShadows()
{
    if (m_shadowAtlasWidth <= 0 || m_shadowAtlasHeight <= 0)
    {
        m_shadowAtlasWidth = kShadowAtlasWidth;
        m_shadowAtlasHeight = kShadowAtlasHeight;
    }
    if (!m_shadowAtlas)
    {
        glGenTextures(1, &m_shadowAtlas);
    }
    glBindTexture(GL_TEXTURE_2D, m_shadowAtlas);
    // The targets are made again whenever the window or the render scale changes, and the
    // atlas follows neither: it keeps its image, and what its tiles hold, unless its own
    // size changed.
    if (m_shadowAtlasMadeWidth != m_shadowAtlasWidth || m_shadowAtlasMadeHeight != m_shadowAtlasHeight)
    {
        glTexImage2D(
            GL_TEXTURE_2D,
            0,
            GL_DEPTH_COMPONENT32F,
            m_shadowAtlasWidth,
            m_shadowAtlasHeight,
            0,
            GL_DEPTH_COMPONENT,
            GL_FLOAT,
            nullptr);
        m_shadowAtlasMadeWidth = m_shadowAtlasWidth;
        m_shadowAtlasMadeHeight = m_shadowAtlasHeight;
        ++m_shadowAtlasGeneration;
    }
    // Hardware PCF: the sampler compares the four texels around a tap and returns their
    // weighted lit amount. The shaders read it through sampler2DShadow.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Lit when the receiver depth is at or in front of the stored depth.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D, 0);

    // The same image as plain depth. A sampler object overrides the texture's compare
    // on the unit it is bound to.
    if (!m_shadowDepthSampler)
    {
        glGenSamplers(1, &m_shadowDepthSampler);
    }
    glSamplerParameteri(m_shadowDepthSampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(m_shadowDepthSampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(m_shadowDepthSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(m_shadowDepthSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(m_shadowDepthSampler, GL_TEXTURE_COMPARE_MODE, GL_NONE);

    if (!m_shadowFbo)
    {
        glGenFramebuffers(1, &m_shadowFbo);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_shadowAtlas, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Shadow atlas FBO incomplete (0x%x)", status);
        return false;
    }
    return true;
}

void OpenGLDeferredTargets::destroyShadows()
{
    if (m_shadowFbo)
    {
        glDeleteFramebuffers(1, &m_shadowFbo);
        m_shadowFbo = 0;
    }
    if (m_shadowDepthSampler)
    {
        glDeleteSamplers(1, &m_shadowDepthSampler);
        m_shadowDepthSampler = 0;
    }
    if (m_shadowAtlas)
    {
        glDeleteTextures(1, &m_shadowAtlas);
        m_shadowAtlas = 0;
    }
    m_shadowAtlasMadeWidth = 0;
    m_shadowAtlasMadeHeight = 0;
}

void OpenGLDeferredTargets::destroy()
{
    if (m_geometryFbo)
    {
        glDeleteFramebuffers(1, &m_geometryFbo);
        m_geometryFbo = 0;
    }
    if (m_depthSampleFbo)
    {
        glDeleteFramebuffers(1, &m_depthSampleFbo);
        m_depthSampleFbo = 0;
    }
    if (m_normalSampleFbo)
    {
        glDeleteFramebuffers(1, &m_normalSampleFbo);
        m_normalSampleFbo = 0;
    }
    if (m_hdrFbo)
    {
        glDeleteFramebuffers(1, &m_hdrFbo);
        m_hdrFbo = 0;
    }
    if (m_ldrFbo)
    {
        glDeleteFramebuffers(1, &m_ldrFbo);
        m_ldrFbo = 0;
    }
    if (m_aaFbo)
    {
        glDeleteFramebuffers(1, &m_aaFbo);
        m_aaFbo = 0;
    }
    destroyTemporal();
    destroyTaaHistory();
    destroyMotion();
    destroyOutline();
    destroyBlur();
    destroyDof();
    destroyOverdraw();
    m_overdrawLive = false;
    m_albedo.reset();
    m_normal.reset();
    m_depth.reset();
    m_depthSample.reset();
    m_normalSample.reset();
    m_hdr.reset();
    m_ldr.reset();
    m_aa.reset();
    m_shadowMask.reset();
    if (m_shadowMaskFbo)
    {
        glDeleteFramebuffers(1, &m_shadowMaskFbo);
        m_shadowMaskFbo = 0;
    }
    m_occlusion.reset();
    m_bentNormal.reset();
    m_contactMask.reset();
    if (m_occlusionFbo)
    {
        glDeleteFramebuffers(1, &m_occlusionFbo);
        m_occlusionFbo = 0;
    }
    if (m_contactMaskFbo)
    {
        glDeleteFramebuffers(1, &m_contactMaskFbo);
        m_contactMaskFbo = 0;
    }
    destroyBloom();
    destroyHalf();
    destroyExposure();
    destroyShadows();
}

} // namespace mh
