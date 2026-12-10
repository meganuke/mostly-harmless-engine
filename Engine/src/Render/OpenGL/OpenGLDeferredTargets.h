#pragma once

#include "MostlyHarmless/GpuTexture.h"
#include "Render/BloomDefaults.h"
#include "Render/OpenGL/OpenGLGpuTexture.h"

#include <glad/gl.h>

#include <array>
#include <memory>

namespace mh
{

class OpenGLDeferredTargets
{
public:
    // width and height are the size the scene is drawn at. The composite texture (ldr) is
    // the picture, which under a render scale is larger: outputWidth by outputHeight.
    bool create(GpuTextureFactory& textures, int width, int height, int outputWidth, int outputHeight);
    bool resize(GpuTextureFactory& textures, int width, int height, int outputWidth, int outputHeight);
    void destroy();

    GLuint geometryFbo() const { return m_geometryFbo; }
    GLuint hdrFbo() const { return m_hdrFbo; }
    GLuint ldrFbo() const { return m_ldrFbo; }

    GpuTexture* albedo() const { return m_albedo.get(); }
    GpuTexture* normal() const { return m_normal.get(); }
    GpuTexture* depth() const { return m_depth.get(); }
    GpuTexture* hdr() const { return m_hdr.get(); }
    GpuTexture* ldr() const { return m_ldr.get(); }

    GLuint albedoId() const;
    GLuint normalId() const;
    GLuint depthId() const;
    GLuint depthSampleId() const;
    GLuint depthSampleFbo() const { return m_depthSampleFbo; }
    GLuint normalSampleId() const;
    GLuint normalSampleFbo() const { return m_normalSampleFbo; }
    GLuint hdrId() const;
    GLuint ldrId() const;
    // Full-res sRGB image the tonemap writes when SMAA is active. Not the editor composite.
    GLuint aaFbo() const { return m_aaFbo; }
    GLuint aaId() const;
    // Two sRGB images. SMAA writes one; the resolve reads that image and the previous one.
    bool temporalReady() const;
    GLuint temporalFbo(int slot) const;
    GLuint temporalId(int slot) const;
    // Two RGBA16F images for temporal anti-aliasing: the resolve reads the last result and
    // writes the other. They are the size of the picture that is shown. Made on the first
    // frame that asks, and made again when that size changes. Not part of resize.
    bool ensureTaaHistory(GpuTextureFactory& textures, int width, int height);
    void destroyTaaHistory();
    GLuint taaHistoryFbo(int slot) const;
    GLuint taaHistoryId(int slot) const;
    // RGBA16F previous uv. Alpha 0 keeps the camera reprojection.
    bool motionReady() const;
    GLuint motionFbo() const { return m_motionFbo; }
    GLuint motionId() const;
    // RGBA8 silhouette. The camera depth is attached and not cleared.
    bool outlineReady() const;
    GLuint outlineFbo() const { return m_outlineFbo; }
    GLuint outlineId() const;
    // RGBA16F copy of the composited HDR. Moving pixels are streaked. Static pixels are copied.
    bool blurReady() const;
    GLuint blurFbo() const { return m_blurFbo; }
    GLuint blurId() const;
    // The depth of field's own picture: what the pass writes and the tonemap then reads.
    bool dofReady() const;
    GLuint dofFbo() const { return m_dofFbo; }
    GLuint dofId() const;
    // RGBA16F shade count plus a private reverse-Z depth. Created on the first F2.
    bool overdrawReady() const;
    GLuint overdrawFbo() const { return m_overdrawFbo; }
    GLuint overdrawColorId() const;
    bool ensureOverdraw(GpuTextureFactory& textures, int width, int height);
    GLuint shadowMaskId() const;
    GLuint shadowMaskFbo() const { return m_shadowMaskFbo; }
    // AO factor (R8), GTAO bent normal (RGBA8), and the contact-multiplied sun mask (R8).
    GLuint occlusionId() const;
    GLuint occlusionFbo() const { return m_occlusionFbo; }
    GLuint bentId() const;
    GLuint contactMaskId() const;
    GLuint contactMaskFbo() const { return m_contactMaskFbo; }
    // The shadow atlas (Render/ShadowAtlas.h): one depth image for every shadow map,
    // read through a sampler2DShadow, and the framebuffer that draws into it.
    GLuint shadowAtlasId() const { return m_shadowAtlas; }
    GLuint shadowFbo() const { return m_shadowFbo; }
    // The size the atlas is made at (the global shadow quality, ShadowAtlasLayout). The
    // image is made again only when it changes.
    bool setShadowAtlasSize(int width, int height);
    // Goes up each time the atlas image is made: what was drawn in it is gone.
    unsigned shadowAtlasGeneration() const { return m_shadowAtlasGeneration; }
    // A sampler that reads the atlas as plain depth, with no compare, for the blocker
    // search of the sun's penumbra. Bind it on the unit that holds the atlas a second time.
    GLuint shadowDepthSamplerId() const { return m_shadowDepthSampler; }

    int bloomLevels() const { return bloom::kLevels; }
    int bloomWidth(int level) const;
    int bloomHeight(int level) const;
    GLuint bloomId(int level) const;
    GLuint bloomFbo(int level) const;
    bool bloomReady() const { return m_bloomReady; }

    // Half-res color average, depth min/max, and the color target large particles draw into.
    GLuint halfSceneFbo() const { return m_halfSceneFbo; }
    GLuint halfMinMaxFbo() const { return m_halfMinMaxFbo; }
    GLuint halfSceneId() const;
    GLuint halfMinMaxId() const;
    GLuint halfColorFbo() const { return m_halfColorFbo; }
    GLuint halfColorId() const;
    int halfWidth() const { return m_halfW; }
    int halfHeight() const { return m_halfH; }

    // 3x1 exposure history. Alpha 0.25 is exposure, 0.5 is gains, 0.75 is the color baseline.
    bool exposureReady() const { return m_exposureFbo[0] != 0 && m_exposureFbo[1] != 0; }
    GLuint exposureReadId() const;
    GLuint exposureWriteFbo() const;
    // Returns the texture the meter just wrote and makes it the next read.
    GLuint flipExposure();

private:
    static GLuint idOf(const GpuTexture* texture);
    bool createTargets(GpuTextureFactory& textures, int width, int height, int outputWidth, int outputHeight);
    bool createBloom(GpuTextureFactory& textures, int width, int height);
    void destroyBloom();
    bool createHalf(GpuTextureFactory& textures, int width, int height);
    void destroyHalf();
    bool createExposure(GpuTextureFactory& textures);
    void destroyExposure();
    bool createTemporal(GpuTextureFactory& textures, int width, int height);
    void destroyTemporal();
    bool createMotion(GpuTextureFactory& textures, int width, int height);
    void destroyMotion();
    bool createOutline(GpuTextureFactory& textures, int width, int height);
    void destroyOutline();
    bool createBlur(GpuTextureFactory& textures, int width, int height);
    void destroyBlur();
    bool createDof(GpuTextureFactory& textures, int width, int height);
    void destroyDof();
    bool createOverdraw(GpuTextureFactory& textures, int width, int height);
    void destroyOverdraw();
    bool createShadows();
    void destroyShadows();

    GLuint m_geometryFbo = 0;
    GLuint m_depthSampleFbo = 0;
    GLuint m_normalSampleFbo = 0;
    GLuint m_hdrFbo = 0;
    GLuint m_ldrFbo = 0;
    GLuint m_aaFbo = 0;
    GLuint m_shadowMaskFbo = 0;
    GLuint m_occlusionFbo = 0;
    GLuint m_contactMaskFbo = 0;
    GLuint m_shadowFbo = 0;
    GLuint m_shadowAtlas = 0;
    GLuint m_shadowDepthSampler = 0;
    int m_shadowAtlasWidth = 0;
    int m_shadowAtlasHeight = 0;
    int m_shadowAtlasMadeWidth = 0;
    int m_shadowAtlasMadeHeight = 0;
    unsigned m_shadowAtlasGeneration = 0;
    std::unique_ptr<GpuTexture> m_albedo;
    std::unique_ptr<GpuTexture> m_normal;
    std::unique_ptr<GpuTexture> m_depth;
    std::unique_ptr<GpuTexture> m_depthSample;
    std::unique_ptr<GpuTexture> m_normalSample;
    std::unique_ptr<GpuTexture> m_hdr;
    std::unique_ptr<GpuTexture> m_ldr;
    std::unique_ptr<GpuTexture> m_aa;
    std::array<std::unique_ptr<GpuTexture>, 2> m_temporal;
    std::array<GLuint, 2> m_temporalFbo{};
    std::array<std::unique_ptr<GpuTexture>, 2> m_taaHistory;
    std::array<GLuint, 2> m_taaHistoryFbo{};
    int m_taaHistoryW = 0;
    int m_taaHistoryH = 0;
    std::unique_ptr<GpuTexture> m_motion;
    GLuint m_motionFbo = 0;
    std::unique_ptr<GpuTexture> m_outline;
    GLuint m_outlineFbo = 0;
    std::unique_ptr<GpuTexture> m_blur;
    GLuint m_blurFbo = 0;
    std::unique_ptr<GpuTexture> m_dof;
    GLuint m_dofFbo = 0;
    bool m_overdrawLive = false;
    int m_overdrawW = 0;
    int m_overdrawH = 0;
    GLuint m_overdrawFbo = 0;
    std::unique_ptr<GpuTexture> m_overdrawColor;
    std::unique_ptr<GpuTexture> m_overdrawDepth;
    std::unique_ptr<GpuTexture> m_shadowMask;
    std::unique_ptr<GpuTexture> m_occlusion;
    std::unique_ptr<GpuTexture> m_bentNormal;
    std::unique_ptr<GpuTexture> m_contactMask;

    std::array<std::unique_ptr<GpuTexture>, bloom::kLevels> m_bloom;
    std::array<GLuint, bloom::kLevels> m_bloomFbo{};
    std::array<int, bloom::kLevels> m_bloomW{};
    std::array<int, bloom::kLevels> m_bloomH{};
    bool m_bloomReady = false;

    GLuint m_halfSceneFbo = 0;
    GLuint m_halfMinMaxFbo = 0;
    GLuint m_halfColorFbo = 0;
    int m_halfW = 1;
    int m_halfH = 1;
    std::unique_ptr<GpuTexture> m_halfScene;
    std::unique_ptr<GpuTexture> m_halfMinMax;
    std::unique_ptr<GpuTexture> m_halfColor;

    std::array<std::unique_ptr<GpuTexture>, 2> m_exposure;
    std::array<GLuint, 2> m_exposureFbo{};
    int m_exposureRead = 0;
};

} // namespace mh
