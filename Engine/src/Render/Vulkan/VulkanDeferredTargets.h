#pragma once

#include "MostlyHarmless/GpuTexture.h"
#include "Render/BloomDefaults.h"
#include "Render/Vulkan/VulkanDevice.h"
#include "Render/Vulkan/VulkanGpuTexture.h"

#include "Render/ShadowMaps.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace mh
{

class VulkanDeferredTargets
{
public:
    static constexpr uint32_t kMaxFrames = 2;

    bool createPasses(VkDevice device);
    bool createTargets(VulkanDevice& device, GpuTextureFactory& textures, uint32_t width, uint32_t height);
    bool createExposurePasses(VkDevice device);
    // The shadow atlas (Render/ShadowAtlas.h): one depth image for every shadow map, at
    // the size of the global shadow quality (ShadowAtlasLayout). Made again when it changes.
    bool createShadows(VulkanDevice& device, int width, int height);
    void destroyTargets(VkDevice device);
    void destroyTaaHistory(VkDevice device);
    void destroyShadows(VkDevice device);
    void destroy(VkDevice device);

    VkRenderPass geometryPass() const { return m_geometryPass; }
    // The G-buffer again, over what geometryPass left in it: the second part of a frame
    // that stops after its meshes to hand their depths to the virtual geometry. The same
    // framebuffer serves both.
    VkRenderPass geometryLoadPass() const { return m_geometryLoadPass; }
    VkRenderPass lightingPass() const { return m_lightingPass; }
    VkRenderPass skinPass() const { return m_skinPass; }
    VkRenderPass depthResolvePass() const { return m_depthResolvePass; }
    VkRenderPass decalPass() const { return m_decalPass; }
    VkRenderPass decalNormalPass() const { return m_decalNormalPass; }
    VkRenderPass transparentPass() const { return m_transparentPass; }
    VkRenderPass shadowPass() const { return m_shadowPass; }
    VkRenderPass shadowMaskPass() const { return m_shadowMaskPass; }
    // The whole atlas as a 2D image, for a sampler2DShadow or a plain sampler2D.
    VkImageView shadowAtlasView() const { return m_shadowAtlasView; }
    // The whole atlas. A map is drawn with the render area and the viewport of its tile:
    // the pass clears only inside the render area, so the other tiles keep what they hold.
    VkFramebuffer shadowFramebuffer() const { return m_shadowFramebuffer; }
    VkImage shadowImage() const { return m_shadowImage; }
    VkFramebuffer geometryFramebuffer(uint32_t frame) const { return m_frames[frame].geometryFramebuffer; }
    VkFramebuffer lightingFramebuffer(uint32_t frame) const { return m_frames[frame].lightingFramebuffer; }
    VkFramebuffer depthResolveFramebuffer(uint32_t frame) const { return m_frames[frame].depthResolveFramebuffer; }
    VkFramebuffer decalFramebuffer(uint32_t frame) const { return m_frames[frame].decalFramebuffer; }
    VkFramebuffer decalNormalFramebuffer(uint32_t frame) const
    {
        return m_frames[frame].decalNormalFramebuffer;
    }
    VkFramebuffer shadowMaskFramebuffer(uint32_t frame) const { return m_frames[frame].shadowMaskFramebuffer; }
    VkRenderPass screenOcclusionPass() const { return m_screenOcclusionPass; }
    VkFramebuffer occlusionFramebuffer(uint32_t frame) const { return m_frames[frame].occlusionFramebuffer; }
    VkFramebuffer contactMaskFramebuffer(uint32_t frame) const { return m_frames[frame].contactMaskFramebuffer; }
    VkFramebuffer transparentFramebuffer(uint32_t frame) const { return m_frames[frame].transparentFramebuffer; }

    GpuTexture* albedo(uint32_t frame) const { return m_frames[frame].albedo.get(); }
    GpuTexture* normal(uint32_t frame) const { return m_frames[frame].normal.get(); }
    GpuTexture* normalSample(uint32_t frame) const { return m_frames[frame].normalSample.get(); }
    GpuTexture* depth(uint32_t frame) const { return m_frames[frame].depth.get(); }
    GpuTexture* hdr(uint32_t frame) const { return m_frames[frame].hdr.get(); }

    VkImageView albedoView(uint32_t frame) const;
    VkImageView normalView(uint32_t frame) const;
    VkImageView normalSampleView(uint32_t frame) const;
    VkImageView depthView(uint32_t frame) const;
    // The camera depth's image, for a barrier around a pass that reads it again (the ink
    // line's depth into depthSample after the transparent pass).
    VkImage depthImage(uint32_t frame) const;
    // D32 copy that lighting samples. The camera image is depth+stencil.
    VkImageView depthSampleView(uint32_t frame) const;
    // Depth aspect of the camera image. The resolve pass reads this.
    VkImageView cameraDepthView(uint32_t frame) const;
    VkImageView hdrView(uint32_t frame) const;
    VkImageView shadowMaskView(uint32_t frame) const;
    VkImageView occlusionView(uint32_t frame) const;
    VkImageView bentNormalView(uint32_t frame) const;
    VkImageView contactMaskView(uint32_t frame) const;

    VkRenderPass bloomClearPass() const { return m_bloomClearPass; }
    VkRenderPass bloomLoadPass() const { return m_bloomLoadPass; }
    int bloomLevels() const { return bloom::kLevels; }
    uint32_t bloomWidth(uint32_t level) const;
    uint32_t bloomHeight(uint32_t level) const;
    GpuTexture* bloom(uint32_t frame, uint32_t level) const;
    VkImageView bloomView(uint32_t frame, uint32_t level) const;
    VkFramebuffer bloomClearFramebuffer(uint32_t frame, uint32_t level) const;
    VkFramebuffer bloomLoadFramebuffer(uint32_t frame, uint32_t level) const;
    VkFramebuffer bloomHdrLoadFramebuffer(uint32_t frame) const;
    bool bloomReady() const { return m_bloomReady; }

    // Half-res color average, depth min/max, and the color target large particles draw into.
    // The min/max and scene targets stay on bloomClearPass. Particle draws use halfPass.
    uint32_t halfWidth() const { return m_halfW; }
    uint32_t halfHeight() const { return m_halfH; }
    VkRenderPass halfPass() const { return m_halfPass; }
    // The same with two colours: the light shafts' march, which writes the fog's own picture
    // beside the light (light_shafts.glsl).
    VkRenderPass halfPairPass() const { return m_halfPairPass; }
    VkFramebuffer halfSceneFramebuffer(uint32_t frame) const;
    VkFramebuffer halfMinMaxFramebuffer(uint32_t frame) const;
    VkFramebuffer halfColorFramebuffer(uint32_t frame) const;
    VkImageView halfSceneView(uint32_t frame) const;
    VkImageView halfMinMaxView(uint32_t frame) const;
    VkImageView halfColorView(uint32_t frame) const;
    bool halfReady() const { return m_halfReady; }

    // Full-res sRGB image the tonemap writes. The present pass samples it. One per frame in flight.
    VkRenderPass aaPass() const { return m_aaPass; }
    VkFramebuffer aaFramebuffer(uint32_t frame) const;
    VkImageView aaView(uint32_t frame) const;
    bool aaReady() const { return m_aaReady; }
    // Two sRGB images per in-flight frame. SMAA writes one; the resolve reads it and the slot's other image.
    VkFramebuffer temporalFramebuffer(uint32_t frame, int slot) const;
    VkImageView temporalView(uint32_t frame, int slot) const;
    bool temporalReady() const { return m_temporalReady; }
    // The history of temporal anti-aliasing: two RGBA16F images, made the first time they
    // are asked for and again when the size changes. They are not per in-flight frame like
    // `temporal`: each frame reads the image the frame before it wrote, whichever slot that
    // was, and the queue runs the frames in order. They draw with bloomClearPass. Once made
    // they stay until the targets are destroyed, also if the project goes back to SMAA.
    bool ensureTaaHistory(VulkanDevice& device, GpuTextureFactory& textures, uint32_t width, uint32_t height);
    VkFramebuffer taaFramebuffer(int slot) const;
    VkImageView taaView(int slot) const;
    // One RGBA16F image per in-flight frame. Alpha 0 keeps the camera reprojection.
    VkRenderPass motionPass() const { return m_motionPass; }
    // The motion target again after the transparent pass, loaded and not cleared, over the
    // depth that pass left as an attachment: the ink line's motion. Compatible with
    // motionPass, so it uses the same framebuffer.
    VkRenderPass motionLoadPass() const { return m_motionLoadPass; }
    VkFramebuffer motionFramebuffer(uint32_t frame) const;
    VkImageView motionView(uint32_t frame) const;
    bool motionReady() const { return m_motionReady; }
    // RGBA8 silhouette. Depth is the camera image, loaded and not cleared.
    VkRenderPass outlinePass() const { return m_outlinePass; }
    VkFramebuffer outlineFramebuffer(uint32_t frame) const;
    VkImageView outlineView(uint32_t frame) const;
    bool outlineReady() const { return m_outlineReady; }
    // RGBA16F HDR copy. The tonemap samples it after object streaks are written.
    VkFramebuffer blurFramebuffer(uint32_t frame) const;
    VkImageView blurView(uint32_t frame) const;
    bool blurReady() const { return m_blurReady; }
    // The depth of field's own picture: what the pass writes and the tonemap then reads.
    VkFramebuffer dofFramebuffer(uint32_t frame) const;
    VkImageView dofView(uint32_t frame) const;
    bool dofReady() const { return m_dofReady; }
    // Shade count. The pass exists at startup. Images are created on the first F2.
    VkRenderPass overdrawPass() const { return m_overdrawPass; }
    bool overdrawReady() const { return m_overdrawReady; }
    VkFramebuffer overdrawFramebuffer(uint32_t frame) const;
    VkImageView overdrawColorView(uint32_t frame) const;
    bool ensureOverdraw(VulkanDevice& device, GpuTextureFactory& textures, uint32_t width, uint32_t height);

    // 3x1 ping-pong. Alpha 0.25 is exposure, 0.5 is gains, 0.75 is the color baseline.
    VkRenderPass exposurePass() const { return m_exposurePass; }
    VkRenderPass exposureClearPass() const { return m_exposureClearPass; }
    VkFramebuffer exposureFramebuffer(uint32_t frame, int slot) const;
    VkFramebuffer exposureClearFramebuffer(uint32_t frame, int slot) const;
    VkImageView exposureView(uint32_t frame, int slot) const;
    VkImage exposureImage(uint32_t frame, int slot) const;
    int exposureReadSlot(uint32_t frame) const;
    bool exposureReady(uint32_t frame, int slot) const;
    void setExposureReady(uint32_t frame, int slot, bool ready);
    void advanceExposure(uint32_t frame);

private:
    struct Frame
    {
        std::unique_ptr<GpuTexture> albedo;
        std::unique_ptr<GpuTexture> normal;
        std::unique_ptr<GpuTexture> normalSample;
        std::unique_ptr<GpuTexture> depth;
        std::unique_ptr<GpuTexture> depthSample;
        std::unique_ptr<GpuTexture> hdr;
        std::unique_ptr<GpuTexture> shadowMask;
        std::unique_ptr<GpuTexture> occlusion;
        std::unique_ptr<GpuTexture> bentNormal;
        std::unique_ptr<GpuTexture> contactMask;
        std::array<std::unique_ptr<GpuTexture>, bloom::kLevels> bloom;
        std::array<VkFramebuffer, bloom::kLevels> bloomClearFramebuffer{};
        std::array<VkFramebuffer, bloom::kLevels> bloomLoadFramebuffer{};
        VkFramebuffer bloomHdrLoadFramebuffer = VK_NULL_HANDLE;
        std::unique_ptr<GpuTexture> halfScene;
        std::unique_ptr<GpuTexture> halfMinMax;
        std::unique_ptr<GpuTexture> halfColor;
        VkFramebuffer halfSceneFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer halfMinMaxFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer halfColorFramebuffer = VK_NULL_HANDLE;
        std::unique_ptr<GpuTexture> aa;
        VkFramebuffer aaFramebuffer = VK_NULL_HANDLE;
        std::array<std::unique_ptr<GpuTexture>, 2> temporal;
        std::array<VkFramebuffer, 2> temporalFramebuffer{};
        std::unique_ptr<GpuTexture> motion;
        VkFramebuffer motionFramebuffer = VK_NULL_HANDLE;
        std::unique_ptr<GpuTexture> outline;
        VkFramebuffer outlineFramebuffer = VK_NULL_HANDLE;
        std::unique_ptr<GpuTexture> blur;
        VkFramebuffer blurFramebuffer = VK_NULL_HANDLE;
        std::unique_ptr<GpuTexture> dof;
        VkFramebuffer dofFramebuffer = VK_NULL_HANDLE;
        std::unique_ptr<GpuTexture> overdrawColor;
        std::unique_ptr<GpuTexture> overdrawDepth;
        VkFramebuffer overdrawFramebuffer = VK_NULL_HANDLE;
        std::array<std::unique_ptr<GpuTexture>, 2> exposure;
        std::array<VkFramebuffer, 2> exposureClearFramebuffer{};
        std::array<VkFramebuffer, 2> exposureFramebuffer{};
        std::array<bool, 2> exposureReady{};
        int exposureRead = 0;
        VkFramebuffer geometryFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer lightingFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer depthResolveFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer decalFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer decalNormalFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer shadowMaskFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer occlusionFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer contactMaskFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer transparentFramebuffer = VK_NULL_HANDLE;
    };

    static VulkanGpuTexture* asVk(GpuTexture* texture);
    bool createOverdrawImages(VulkanDevice& device, GpuTextureFactory& textures, uint32_t width, uint32_t height);
    void destroyOverdrawImages(VkDevice device);

    VkRenderPass m_geometryPass = VK_NULL_HANDLE;
    VkRenderPass m_geometryLoadPass = VK_NULL_HANDLE;
    VkRenderPass m_lightingPass = VK_NULL_HANDLE;
    VkRenderPass m_skinPass = VK_NULL_HANDLE;
    VkRenderPass m_depthResolvePass = VK_NULL_HANDLE;
    VkRenderPass m_decalPass = VK_NULL_HANDLE;
    VkRenderPass m_decalNormalPass = VK_NULL_HANDLE;
    VkRenderPass m_transparentPass = VK_NULL_HANDLE;
    VkRenderPass m_shadowPass = VK_NULL_HANDLE;
    VkRenderPass m_shadowMaskPass = VK_NULL_HANDLE;
    VkRenderPass m_screenOcclusionPass = VK_NULL_HANDLE;
    VkRenderPass m_bloomClearPass = VK_NULL_HANDLE;
    VkRenderPass m_bloomLoadPass = VK_NULL_HANDLE;
    VkRenderPass m_halfPass = VK_NULL_HANDLE;
    VkRenderPass m_halfPairPass = VK_NULL_HANDLE;
    VkRenderPass m_aaPass = VK_NULL_HANDLE;
    VkRenderPass m_motionPass = VK_NULL_HANDLE;
    VkRenderPass m_motionLoadPass = VK_NULL_HANDLE;
    VkRenderPass m_outlinePass = VK_NULL_HANDLE;
    bool m_outlineReady = false;
    VkRenderPass m_exposurePass = VK_NULL_HANDLE;
    VkRenderPass m_exposureClearPass = VK_NULL_HANDLE;
    std::array<uint32_t, bloom::kLevels> m_bloomW{};
    std::array<uint32_t, bloom::kLevels> m_bloomH{};
    bool m_bloomReady = false;
    uint32_t m_halfW = 1;
    uint32_t m_halfH = 1;
    bool m_halfReady = false;
    bool m_aaReady = false;
    bool m_temporalReady = false;
    std::array<std::unique_ptr<GpuTexture>, 2> m_taaHistory;
    std::array<VkFramebuffer, 2> m_taaFramebuffer{};
    uint32_t m_taaWidth = 0;
    uint32_t m_taaHeight = 0;
    bool m_motionReady = false;
    bool m_blurReady = false;
    bool m_dofReady = false;
    VkRenderPass m_overdrawPass = VK_NULL_HANDLE;
    bool m_overdrawReady = false;
    bool m_overdrawLive = false;
    uint32_t m_overdrawW = 0;
    uint32_t m_overdrawH = 0;
    VkImage m_shadowImage = VK_NULL_HANDLE;
    VmaAllocation m_shadowAlloc = VK_NULL_HANDLE;
    VmaAllocator m_shadowAllocator = VK_NULL_HANDLE;
    VkImageView m_shadowAtlasView = VK_NULL_HANDLE;
    VkFramebuffer m_shadowFramebuffer = VK_NULL_HANDLE;
    std::array<Frame, kMaxFrames> m_frames{};
};

} // namespace mh
