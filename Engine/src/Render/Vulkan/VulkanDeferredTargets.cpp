#include "Render/Vulkan/VulkanDeferredTargets.h"

#include "Render/ShadowAtlas.h"

#include "MostlyHarmless/HalfRes.h"
#include "MostlyHarmless/Log.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>

namespace mh
{

VulkanGpuTexture* VulkanDeferredTargets::asVk(GpuTexture* texture)
{
    return static_cast<VulkanGpuTexture*>(texture);
}

VkImageView VulkanDeferredTargets::albedoView(uint32_t frame) const
{
    return asVk(m_frames[frame].albedo.get())->view();
}

VkImageView VulkanDeferredTargets::normalView(uint32_t frame) const
{
    return asVk(m_frames[frame].normal.get())->view();
}

VkImageView VulkanDeferredTargets::normalSampleView(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].normalSample.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::depthView(uint32_t frame) const
{
    return asVk(m_frames[frame].depth.get())->view();
}

VkImage VulkanDeferredTargets::depthImage(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].depth.get());
    return texture ? texture->image() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::depthSampleView(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].depthSample.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::cameraDepthView(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].depth.get());
    return texture ? texture->sampleView() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::hdrView(uint32_t frame) const
{
    return asVk(m_frames[frame].hdr.get())->view();
}

VkImageView VulkanDeferredTargets::shadowMaskView(uint32_t frame) const
{
    GpuTexture* texture = m_frames[frame].shadowMask.get();
    return texture ? asVk(texture)->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::occlusionView(uint32_t frame) const
{
    GpuTexture* texture = m_frames[frame].occlusion.get();
    return texture ? asVk(texture)->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::bentNormalView(uint32_t frame) const
{
    GpuTexture* texture = m_frames[frame].bentNormal.get();
    return texture ? asVk(texture)->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::contactMaskView(uint32_t frame) const
{
    GpuTexture* texture = m_frames[frame].contactMask.get();
    return texture ? asVk(texture)->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::exposureFramebuffer(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].exposureFramebuffer[static_cast<std::size_t>(slot)];
}

VkFramebuffer VulkanDeferredTargets::exposureClearFramebuffer(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].exposureClearFramebuffer[static_cast<std::size_t>(slot)];
}

VkImageView VulkanDeferredTargets::exposureView(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].exposure[static_cast<std::size_t>(slot)].get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkImage VulkanDeferredTargets::exposureImage(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].exposure[static_cast<std::size_t>(slot)].get());
    return texture ? texture->image() : VK_NULL_HANDLE;
}

int VulkanDeferredTargets::exposureReadSlot(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return 0;
    }
    return m_frames[frame].exposureRead;
}

bool VulkanDeferredTargets::exposureReady(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1)
    {
        return false;
    }
    return m_frames[frame].exposureReady[static_cast<std::size_t>(slot)];
}

void VulkanDeferredTargets::setExposureReady(uint32_t frame, int slot, bool ready)
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1)
    {
        return;
    }
    m_frames[frame].exposureReady[static_cast<std::size_t>(slot)] = ready;
}

void VulkanDeferredTargets::advanceExposure(uint32_t frame)
{
    if (frame >= kMaxFrames)
    {
        return;
    }
    m_frames[frame].exposureRead = 1 - m_frames[frame].exposureRead;
}

uint32_t VulkanDeferredTargets::bloomWidth(uint32_t level) const
{
    return level < static_cast<uint32_t>(bloom::kLevels) ? m_bloomW[level] : 0;
}

uint32_t VulkanDeferredTargets::bloomHeight(uint32_t level) const
{
    return level < static_cast<uint32_t>(bloom::kLevels) ? m_bloomH[level] : 0;
}

VkFramebuffer VulkanDeferredTargets::halfSceneFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].halfSceneFramebuffer;
}

VkFramebuffer VulkanDeferredTargets::halfMinMaxFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].halfMinMaxFramebuffer;
}

VkFramebuffer VulkanDeferredTargets::halfColorFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].halfColorFramebuffer;
}

VkImageView VulkanDeferredTargets::halfSceneView(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].halfScene.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::halfMinMaxView(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].halfMinMax.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkImageView VulkanDeferredTargets::halfColorView(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].halfColor.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::aaFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_aaReady)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].aaFramebuffer;
}

VkImageView VulkanDeferredTargets::aaView(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_aaReady)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].aa.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::temporalFramebuffer(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1 || !m_temporalReady)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].temporalFramebuffer[static_cast<std::size_t>(slot)];
}

VkImageView VulkanDeferredTargets::temporalView(uint32_t frame, int slot) const
{
    if (frame >= kMaxFrames || slot < 0 || slot > 1 || !m_temporalReady)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].temporal[static_cast<std::size_t>(slot)].get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::motionFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_motionReady)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].motionFramebuffer;
}

VkImageView VulkanDeferredTargets::motionView(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_motionReady)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].motion.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::outlineFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_outlineReady)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].outlineFramebuffer;
}

VkImageView VulkanDeferredTargets::outlineView(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_outlineReady)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].outline.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

bool VulkanDeferredTargets::ensureTaaHistory(
    VulkanDevice& device,
    GpuTextureFactory& textures,
    uint32_t width,
    uint32_t height)
{
    if (!m_bloomClearPass || width == 0 || height == 0)
    {
        return false;
    }
    if (m_taaHistory[0] && m_taaHistory[1] && m_taaFramebuffer[0] && m_taaFramebuffer[1] && m_taaWidth == width &&
        m_taaHeight == height)
    {
        return true;
    }
    // A frame in flight may still read the old pair. The textures free themselves a few
    // frames late (VulkanDevice); a framebuffer has no such queue, and this runs only on
    // the first frame of temporal anti-aliasing or after a resize, which already waited.
    vkWaitDevice(device.device(), "vkDeviceWaitIdle(taa history)");
    destroyTaaHistory(device.device());
    bool ok = true;
    for (int slot = 0; slot < 2 && ok; ++slot)
    {
        std::unique_ptr<GpuTexture>& image = m_taaHistory[static_cast<std::size_t>(slot)];
        image.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        if (!image ||
            !image->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA16F))
        {
            ok = false;
            break;
        }
        VulkanGpuTexture* gpu = asVk(image.get());
        if (!gpu || !gpu->view())
        {
            ok = false;
            break;
        }
        VkImageView view = gpu->view();
        VkFramebufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        info.renderPass = m_bloomClearPass;
        info.attachmentCount = 1;
        info.pAttachments = &view;
        info.width = width;
        info.height = height;
        info.layers = 1;
        VkFramebuffer& framebuffer = m_taaFramebuffer[static_cast<std::size_t>(slot)];
        framebuffer = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateFramebuffer(device.device(), &info, nullptr, &framebuffer), "vkCreateFramebuffer(taa)"))
        {
            framebuffer = VK_NULL_HANDLE;
            ok = false;
        }
    }
    if (!ok)
    {
        destroyTaaHistory(device.device());
        return false;
    }
    m_taaWidth = width;
    m_taaHeight = height;
    return true;
}

void VulkanDeferredTargets::destroyTaaHistory(VkDevice device)
{
    for (int slot = 0; slot < 2; ++slot)
    {
        VkFramebuffer& framebuffer = m_taaFramebuffer[static_cast<std::size_t>(slot)];
        if (framebuffer)
        {
            vkDestroyFramebuffer(device, framebuffer, nullptr);
            framebuffer = VK_NULL_HANDLE;
        }
        m_taaHistory[static_cast<std::size_t>(slot)].reset();
    }
    m_taaWidth = 0;
    m_taaHeight = 0;
}

VkFramebuffer VulkanDeferredTargets::taaFramebuffer(int slot) const
{
    if (slot < 0 || slot > 1)
    {
        return VK_NULL_HANDLE;
    }
    return m_taaFramebuffer[static_cast<std::size_t>(slot)];
}

VkImageView VulkanDeferredTargets::taaView(int slot) const
{
    if (slot < 0 || slot > 1)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_taaHistory[static_cast<std::size_t>(slot)].get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::dofFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_dofReady)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].dofFramebuffer;
}

VkImageView VulkanDeferredTargets::dofView(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_dofReady)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].dof.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::blurFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_blurReady)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].blurFramebuffer;
}

VkImageView VulkanDeferredTargets::blurView(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_blurReady)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* texture = asVk(m_frames[frame].blur.get());
    return texture ? texture->view() : VK_NULL_HANDLE;
}

GpuTexture* VulkanDeferredTargets::bloom(uint32_t frame, uint32_t level) const
{
    if (frame >= kMaxFrames || level >= static_cast<uint32_t>(bloom::kLevels))
    {
        return nullptr;
    }
    return m_frames[frame].bloom[level].get();
}

VkImageView VulkanDeferredTargets::bloomView(uint32_t frame, uint32_t level) const
{
    GpuTexture* tex = bloom(frame, level);
    return tex ? asVk(tex)->view() : VK_NULL_HANDLE;
}

VkFramebuffer VulkanDeferredTargets::bloomClearFramebuffer(uint32_t frame, uint32_t level) const
{
    if (frame >= kMaxFrames || level >= static_cast<uint32_t>(bloom::kLevels))
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].bloomClearFramebuffer[level];
}

VkFramebuffer VulkanDeferredTargets::bloomLoadFramebuffer(uint32_t frame, uint32_t level) const
{
    if (frame >= kMaxFrames || level >= static_cast<uint32_t>(bloom::kLevels))
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].bloomLoadFramebuffer[level];
}

VkFramebuffer VulkanDeferredTargets::bloomHdrLoadFramebuffer(uint32_t frame) const
{
    return frame < kMaxFrames ? m_frames[frame].bloomHdrLoadFramebuffer : VK_NULL_HANDLE;
}

bool VulkanDeferredTargets::createPasses(VkDevice device)
{
    VkAttachmentDescription albedo{};
    albedo.format = VK_FORMAT_R8G8B8A8_SRGB;
    albedo.samples = VK_SAMPLE_COUNT_1_BIT;
    albedo.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    albedo.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    albedo.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    albedo.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    albedo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    albedo.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentDescription normal = albedo;
    normal.format = VK_FORMAT_B10G11R11_UFLOAT_PACK32;

    VkAttachmentDescription depth{};
    depth.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorRefs[2]{};
    colorRefs[0].attachment = 0;
    colorRefs[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorRefs[1].attachment = 1;
    colorRefs[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthRef{};
    depthRef.attachment = 2;
    depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 2;
    subpass.pColorAttachments = colorRefs;
    subpass.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    const VkAttachmentDescription attachments[] = {albedo, normal, depth};
    VkRenderPassCreateInfo passInfo{};
    passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    passInfo.attachmentCount = 3;
    passInfo.pAttachments = attachments;
    passInfo.subpassCount = 1;
    passInfo.pSubpasses = &subpass;
    passInfo.dependencyCount = 1;
    passInfo.pDependencies = &dependency;
    if (!vkCheck(vkCreateRenderPass(device, &passInfo, nullptr, &m_geometryPass), "vkCreateRenderPass(gbuffer)"))
    {
        return false;
    }
    {
        // The same three, kept as the first pass left them (its final layout).
        VkAttachmentDescription kept[] = {albedo, normal, depth};
        for (VkAttachmentDescription& attachment : kept)
        {
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            attachment.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        kept[2].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        // Nothing else differs, the dependency least of all: a pass is only compatible with
        // the framebuffer and the pipelines made for the first when the two are the same but
        // for what is loaded and the layouts. Whoever begins this one puts the barrier before it.
        VkRenderPassCreateInfo loadInfo = passInfo;
        loadInfo.pAttachments = kept;
        if (!vkCheck(vkCreateRenderPass(device, &loadInfo, nullptr, &m_geometryLoadPass), "vkCreateRenderPass(gbuffer load)"))
        {
            return false;
        }
    }

    // Albedo only. Depth and the scene normal stay sampled images, so this pass
    // does not attach them and does not copy them.
    VkAttachmentDescription decalAlbedo = albedo;
    decalAlbedo.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    decalAlbedo.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    decalAlbedo.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    decalAlbedo.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference decalColorRef{};
    decalColorRef.attachment = 0;
    decalColorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription decalSubpass{};
    decalSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    decalSubpass.colorAttachmentCount = 1;
    decalSubpass.pColorAttachments = &decalColorRef;
    VkSubpassDependency decalDeps[2]{};
    decalDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    decalDeps[0].dstSubpass = 0;
    decalDeps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    decalDeps[0].dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    decalDeps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    decalDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_SHADER_READ_BIT;
    decalDeps[1].srcSubpass = 0;
    decalDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    decalDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    decalDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    decalDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    decalDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo decalInfo{};
    decalInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    decalInfo.attachmentCount = 1;
    decalInfo.pAttachments = &decalAlbedo;
    decalInfo.subpassCount = 1;
    decalInfo.pSubpasses = &decalSubpass;
    decalInfo.dependencyCount = 2;
    decalInfo.pDependencies = decalDeps;
    if (!vkCheck(vkCreateRenderPass(device, &decalInfo, nullptr, &m_decalPass), "vkCreateRenderPass(decal)"))
    {
        return false;
    }

    // The live normal is the only attachment. The shader reads a same-format copy.
    VkAttachmentDescription decalNormal = normal;
    decalNormal.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    decalNormal.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    decalNormal.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    decalNormal.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference decalNormalRef{};
    decalNormalRef.attachment = 0;
    decalNormalRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription decalNormalSubpass{};
    decalNormalSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    decalNormalSubpass.colorAttachmentCount = 1;
    decalNormalSubpass.pColorAttachments = &decalNormalRef;
    VkSubpassDependency decalNormalDeps[2]{};
    decalNormalDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    decalNormalDeps[0].dstSubpass = 0;
    decalNormalDeps[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    decalNormalDeps[0].dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    decalNormalDeps[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                       VK_ACCESS_SHADER_READ_BIT;
    decalNormalDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                       VK_ACCESS_SHADER_READ_BIT;
    decalNormalDeps[1].srcSubpass = 0;
    decalNormalDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    decalNormalDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    decalNormalDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    decalNormalDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    decalNormalDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo decalNormalInfo{};
    decalNormalInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    decalNormalInfo.attachmentCount = 1;
    decalNormalInfo.pAttachments = &decalNormal;
    decalNormalInfo.subpassCount = 1;
    decalNormalInfo.pSubpasses = &decalNormalSubpass;
    decalNormalInfo.dependencyCount = 2;
    decalNormalInfo.pDependencies = decalNormalDeps;
    if (!vkCheck(
            vkCreateRenderPass(device, &decalNormalInfo, nullptr, &m_decalNormalPass),
            "vkCreateRenderPass(decalNormal)"))
    {
        return false;
    }

    VkAttachmentDescription color{};
    color.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    // Stencil lives on the camera image. Lighting samples a separate D32 copy.
    VkAttachmentDescription lightDepth{};
    lightDepth.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    lightDepth.samples = VK_SAMPLE_COUNT_1_BIT;
    lightDepth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    lightDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    lightDepth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    lightDepth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
    lightDepth.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    lightDepth.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorRef{};
    colorRef.attachment = 0;
    colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference lightDepthRef{};
    lightDepthRef.attachment = 1;
    lightDepthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription lightSubpass{};
    lightSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    lightSubpass.colorAttachmentCount = 1;
    lightSubpass.pColorAttachments = &colorRef;
    lightSubpass.pDepthStencilAttachment = &lightDepthRef;

    VkSubpassDependency lightDeps[2]{};
    lightDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    lightDeps[0].dstSubpass = 0;
    lightDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    lightDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    lightDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    lightDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    lightDeps[1].srcSubpass = 0;
    lightDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    lightDeps[1].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    lightDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    lightDeps[1].srcAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    lightDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;

    const VkAttachmentDescription lightAttachments[] = {color, lightDepth};
    VkRenderPassCreateInfo lightPassInfo{};
    lightPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    lightPassInfo.attachmentCount = 2;
    lightPassInfo.pAttachments = lightAttachments;
    lightPassInfo.subpassCount = 1;
    lightPassInfo.pSubpasses = &lightSubpass;
    lightPassInfo.dependencyCount = 2;
    lightPassInfo.pDependencies = lightDeps;
    if (!vkCheck(vkCreateRenderPass(device, &lightPassInfo, nullptr, &m_lightingPass), "vkCreateRenderPass(hdr)"))
    {
        return false;
    }

    // Loads the HDR color the lighting pass just stored and the camera stencil.
    // The lighting pass itself cannot be reused: its color load is DONT_CARE.
    VkAttachmentDescription skinColor = color;
    skinColor.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    skinColor.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    skinColor.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkSubpassDependency skinDeps[2]{};
    skinDeps[0] = lightDeps[0];
    skinDeps[0].srcStageMask |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    skinDeps[0].srcAccessMask |= VK_ACCESS_TRANSFER_READ_BIT;
    skinDeps[1] = lightDeps[1];
    const VkAttachmentDescription skinAttachments[] = {skinColor, lightDepth};
    VkRenderPassCreateInfo skinPassInfo = lightPassInfo;
    skinPassInfo.pAttachments = skinAttachments;
    skinPassInfo.pDependencies = skinDeps;
    if (!vkCheck(vkCreateRenderPass(device, &skinPassInfo, nullptr, &m_skinPass), "vkCreateRenderPass(skin)"))
    {
        logError("Skin scatter pass failed; skin stays sharp");
        m_skinPass = VK_NULL_HANDLE;
    }

    VkAttachmentDescription resolveDepth{};
    resolveDepth.format = VK_FORMAT_D32_SFLOAT;
    resolveDepth.samples = VK_SAMPLE_COUNT_1_BIT;
    resolveDepth.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    resolveDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    resolveDepth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    resolveDepth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    resolveDepth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    resolveDepth.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference resolveRef{};
    resolveRef.attachment = 0;
    resolveRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkSubpassDescription resolveSubpass{};
    resolveSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    resolveSubpass.pDepthStencilAttachment = &resolveRef;
    VkSubpassDependency resolveDeps[2]{};
    resolveDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    resolveDeps[0].dstSubpass = 0;
    resolveDeps[0].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    resolveDeps[0].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    resolveDeps[0].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    resolveDeps[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    resolveDeps[1].srcSubpass = 0;
    resolveDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    resolveDeps[1].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    resolveDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    resolveDeps[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    resolveDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkRenderPassCreateInfo resolveInfo{};
    resolveInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    resolveInfo.attachmentCount = 1;
    resolveInfo.pAttachments = &resolveDepth;
    resolveInfo.subpassCount = 1;
    resolveInfo.pSubpasses = &resolveSubpass;
    resolveInfo.dependencyCount = 2;
    resolveInfo.pDependencies = resolveDeps;
    if (!vkCheck(
            vkCreateRenderPass(device, &resolveInfo, nullptr, &m_depthResolvePass),
            "vkCreateRenderPass(depthResolve)"))
    {
        return false;
    }

    VkAttachmentDescription transparentColor{};
    transparentColor.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    transparentColor.samples = VK_SAMPLE_COUNT_1_BIT;
    transparentColor.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    transparentColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    transparentColor.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    transparentColor.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    transparentColor.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    transparentColor.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentDescription transparentDepth{};
    transparentDepth.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    transparentDepth.samples = VK_SAMPLE_COUNT_1_BIT;
    transparentDepth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    transparentDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    transparentDepth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    transparentDepth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
    transparentDepth.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    transparentDepth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference transparentColorRef{};
    transparentColorRef.attachment = 0;
    transparentColorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference transparentDepthRef{};
    transparentDepthRef.attachment = 1;
    transparentDepthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription transparentSubpass{};
    transparentSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    transparentSubpass.colorAttachmentCount = 1;
    transparentSubpass.pColorAttachments = &transparentColorRef;
    transparentSubpass.pDepthStencilAttachment = &transparentDepthRef;

    VkSubpassDependency transparentDep{};
    transparentDep.srcSubpass = VK_SUBPASS_EXTERNAL;
    transparentDep.dstSubpass = 0;
    transparentDep.srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    transparentDep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                  VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                  VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    transparentDep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    transparentDep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    const VkAttachmentDescription transparentAttachments[] = {transparentColor, transparentDepth};
    VkRenderPassCreateInfo transparentPassInfo{};
    transparentPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    transparentPassInfo.attachmentCount = 2;
    transparentPassInfo.pAttachments = transparentAttachments;
    transparentPassInfo.subpassCount = 1;
    transparentPassInfo.pSubpasses = &transparentSubpass;
    transparentPassInfo.dependencyCount = 1;
    transparentPassInfo.pDependencies = &transparentDep;
    if (!vkCheck(
            vkCreateRenderPass(device, &transparentPassInfo, nullptr, &m_transparentPass),
            "vkCreateRenderPass(transparent)"))
    {
        return false;
    }


    // Bloom pyramid / HDR combine: full overwrite (no clear) and LOAD+blend write, RGBA16F.
    {
        VkAttachmentDescription bloomAtt{};
        bloomAtt.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        bloomAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        bloomAtt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        bloomAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        bloomAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        bloomAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        bloomAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        bloomAtt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference bloomRef{};
        bloomRef.attachment = 0;
        bloomRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription bloomSub{};
        bloomSub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        bloomSub.colorAttachmentCount = 1;
        bloomSub.pColorAttachments = &bloomRef;

        // Clear→clear (write mip N, then sample it writing N+1) needs W→R as well as
        // R→W: wait on prior COLOR_ATTACHMENT_WRITE|SHADER_READ before this pass's
        // COLOR_ATTACHMENT_WRITE and FRAGMENT_SHADER sample.
        VkSubpassDependency bloomDep{};
        bloomDep.srcSubpass = VK_SUBPASS_EXTERNAL;
        bloomDep.dstSubpass = 0;
        bloomDep.srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        bloomDep.dstStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        bloomDep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        bloomDep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo bloomInfo{};
        bloomInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        bloomInfo.attachmentCount = 1;
        bloomInfo.pAttachments = &bloomAtt;
        bloomInfo.subpassCount = 1;
        bloomInfo.pSubpasses = &bloomSub;
        bloomInfo.dependencyCount = 1;
        bloomInfo.pDependencies = &bloomDep;
        if (!vkCheck(
                vkCreateRenderPass(device, &bloomInfo, nullptr, &m_bloomClearPass),
                "vkCreateRenderPass(bloomClear)"))
        {
            return false;
        }

        bloomAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        bloomAtt.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        // Load+blend also reads the color attachment.
        bloomDep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        if (!vkCheck(
                vkCreateRenderPass(device, &bloomInfo, nullptr, &m_bloomLoadPass),
                "vkCreateRenderPass(bloomLoad)"))
        {
            return false;
        }
    }

    // Half-res particles. One color, no depth. Cleared, then sampled by the composite.
    // Failure leaves the confirmed downsample on bloomClearPass.
    {
        VkAttachmentDescription halfAtt{};
        halfAtt.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        halfAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        halfAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        halfAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        halfAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        halfAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        halfAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        halfAtt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference halfRef{};
        halfRef.attachment = 0;
        halfRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription halfSub{};
        halfSub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        halfSub.colorAttachmentCount = 1;
        halfSub.pColorAttachments = &halfRef;
        VkSubpassDependency halfDeps[2]{};
        halfDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        halfDeps[0].dstSubpass = 0;
        halfDeps[0].srcStageMask =
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        halfDeps[0].dstStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        halfDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        halfDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        halfDeps[1].srcSubpass = 0;
        halfDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        halfDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        halfDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        halfDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        halfDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo halfInfo{};
        halfInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        halfInfo.attachmentCount = 1;
        halfInfo.pAttachments = &halfAtt;
        halfInfo.subpassCount = 1;
        halfInfo.pSubpasses = &halfSub;
        halfInfo.dependencyCount = 2;
        halfInfo.pDependencies = halfDeps;
        m_halfPass = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateRenderPass(device, &halfInfo, nullptr, &m_halfPass), "vkCreateRenderPass(half)"))
        {
            m_halfPass = VK_NULL_HANDLE;
            logError("Half-res color pass failed; large particles stay full resolution");
        }
        // The same with a second colour beside the first, both cleared and left readable.
        const VkAttachmentDescription pairAtt[2] = {halfAtt, halfAtt};
        VkAttachmentReference pairRefs[2]{};
        pairRefs[0].attachment = 0;
        pairRefs[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        pairRefs[1].attachment = 1;
        pairRefs[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription pairSub = halfSub;
        pairSub.colorAttachmentCount = 2;
        pairSub.pColorAttachments = pairRefs;
        VkRenderPassCreateInfo pairInfo = halfInfo;
        pairInfo.attachmentCount = 2;
        pairInfo.pAttachments = pairAtt;
        pairInfo.pSubpasses = &pairSub;
        m_halfPairPass = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateRenderPass(device, &pairInfo, nullptr, &m_halfPairPass), "vkCreateRenderPass(halfPair)"))
        {
            m_halfPairPass = VK_NULL_HANDLE;
            logError("The light shafts' pass failed; the scene draws without them");
        }
    }

    // Tonemap writes this, then the present pass samples it. sRGB matches the swapchain.
    {
        VkAttachmentDescription aaAtt{};
        aaAtt.format = VK_FORMAT_R8G8B8A8_SRGB;
        aaAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        aaAtt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        aaAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        aaAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        aaAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        aaAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        aaAtt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference aaRef{};
        aaRef.attachment = 0;
        aaRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription aaSub{};
        aaSub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        aaSub.colorAttachmentCount = 1;
        aaSub.pColorAttachments = &aaRef;
        VkSubpassDependency aaDeps[2]{};
        aaDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        aaDeps[0].dstSubpass = 0;
        aaDeps[0].srcStageMask =
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        aaDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        aaDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        aaDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        aaDeps[1].srcSubpass = 0;
        aaDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        aaDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        aaDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        aaDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        aaDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo aaInfo{};
        aaInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        aaInfo.attachmentCount = 1;
        aaInfo.pAttachments = &aaAtt;
        aaInfo.subpassCount = 1;
        aaInfo.pSubpasses = &aaSub;
        aaInfo.dependencyCount = 2;
        aaInfo.pDependencies = aaDeps;
        m_aaPass = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateRenderPass(device, &aaInfo, nullptr, &m_aaPass), "vkCreateRenderPass(aa)"))
        {
            m_aaPass = VK_NULL_HANDLE;
            logError("SMAA color pass failed; edges stay aliased");
        }
    }

    VkAttachmentDescription shadowDepth{};
    shadowDepth.format = VK_FORMAT_D32_SFLOAT;
    shadowDepth.samples = VK_SAMPLE_COUNT_1_BIT;
    shadowDepth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    shadowDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    shadowDepth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    shadowDepth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    shadowDepth.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    shadowDepth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference shadowDepthRef{};
    shadowDepthRef.attachment = 0;
    shadowDepthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription shadowSubpass{};
    shadowSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    shadowSubpass.pDepthStencilAttachment = &shadowDepthRef;

    VkSubpassDependency shadowDep{};
    shadowDep.srcSubpass = VK_SUBPASS_EXTERNAL;
    shadowDep.dstSubpass = 0;
    shadowDep.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    shadowDep.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    shadowDep.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    shadowDep.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo shadowPassInfo{};
    shadowPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    shadowPassInfo.attachmentCount = 1;
    shadowPassInfo.pAttachments = &shadowDepth;
    shadowPassInfo.subpassCount = 1;
    shadowPassInfo.pSubpasses = &shadowSubpass;
    shadowPassInfo.dependencyCount = 1;
    shadowPassInfo.pDependencies = &shadowDep;
    if (!vkCheck(vkCreateRenderPass(device, &shadowPassInfo, nullptr, &m_shadowPass), "vkCreateRenderPass(shadow)"))
    {
        return false;
    }

    VkAttachmentDescription mask{};
    mask.format = VK_FORMAT_R8_UNORM;
    mask.samples = VK_SAMPLE_COUNT_1_BIT;
    mask.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    mask.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    mask.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    mask.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    mask.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    mask.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference maskRef{};
    maskRef.attachment = 0;
    maskRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription maskSubpass{};
    maskSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    maskSubpass.colorAttachmentCount = 1;
    maskSubpass.pColorAttachments = &maskRef;
    VkSubpassDependency maskDeps[2]{};
    maskDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    maskDeps[0].dstSubpass = 0;
    maskDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    maskDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    maskDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    maskDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    maskDeps[1].srcSubpass = 0;
    maskDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    maskDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    maskDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    maskDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    maskDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo maskInfo{};
    maskInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    maskInfo.attachmentCount = 1;
    maskInfo.pAttachments = &mask;
    maskInfo.subpassCount = 1;
    maskInfo.pSubpasses = &maskSubpass;
    maskInfo.dependencyCount = 2;
    maskInfo.pDependencies = maskDeps;
    if (!vkCheck(vkCreateRenderPass(device, &maskInfo, nullptr, &m_shadowMaskPass), "vkCreateRenderPass(shadowMask)"))
    {
        return false;
    }

    VkAttachmentDescription occAttachments[2]{};
    occAttachments[0] = mask;
    occAttachments[1] = mask;
    occAttachments[1].format = VK_FORMAT_R8G8B8A8_UNORM;
    VkAttachmentReference occRefs[2]{};
    occRefs[0].attachment = 0;
    occRefs[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    occRefs[1].attachment = 1;
    occRefs[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription occSubpass{};
    occSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    occSubpass.colorAttachmentCount = 2;
    occSubpass.pColorAttachments = occRefs;
    VkRenderPassCreateInfo occInfo{};
    occInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    occInfo.attachmentCount = 2;
    occInfo.pAttachments = occAttachments;
    occInfo.subpassCount = 1;
    occInfo.pSubpasses = &occSubpass;
    occInfo.dependencyCount = 2;
    occInfo.pDependencies = maskDeps;
    if (!vkCheck(
            vkCreateRenderPass(device, &occInfo, nullptr, &m_screenOcclusionPass),
            "vkCreateRenderPass(screenOcclusion)"))
    {
        return false;
    }

    // Separate color target. Depth is the camera image, loaded and not cleared.
    {
        VkAttachmentDescription motionColor{};
        motionColor.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        motionColor.samples = VK_SAMPLE_COUNT_1_BIT;
        motionColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        motionColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        motionColor.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        motionColor.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        motionColor.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        motionColor.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentDescription motionDepth{};
        motionDepth.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
        motionDepth.samples = VK_SAMPLE_COUNT_1_BIT;
        motionDepth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        motionDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        motionDepth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        motionDepth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        motionDepth.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        motionDepth.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference motionColorRef{};
        motionColorRef.attachment = 0;
        motionColorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference motionDepthRef{};
        motionDepthRef.attachment = 1;
        motionDepthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription motionSubpass{};
        motionSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        motionSubpass.colorAttachmentCount = 1;
        motionSubpass.pColorAttachments = &motionColorRef;
        motionSubpass.pDepthStencilAttachment = &motionDepthRef;

        VkSubpassDependency motionDeps[2]{};
        motionDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        motionDeps[0].dstSubpass = 0;
        motionDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        motionDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        motionDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        motionDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        motionDeps[1].srcSubpass = 0;
        motionDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        motionDeps[1].srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        motionDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        motionDeps[1].srcAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        motionDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;

        const VkAttachmentDescription motionAttachments[] = {motionColor, motionDepth};
        VkRenderPassCreateInfo motionInfo{};
        motionInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        motionInfo.attachmentCount = 2;
        motionInfo.pAttachments = motionAttachments;
        motionInfo.subpassCount = 1;
        motionInfo.pSubpasses = &motionSubpass;
        motionInfo.dependencyCount = 2;
        motionInfo.pDependencies = motionDeps;
        m_motionPass = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateRenderPass(device, &motionInfo, nullptr, &m_motionPass), "vkCreateRenderPass(motion)"))
        {
            m_motionPass = VK_NULL_HANDLE;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }

        // The ink line's motion, after the transparent pass: the motion target as the pass
        // above left it, loaded, and the depth as the transparent pass left it, an
        // attachment with the line's depth in it. The same formats, so the motion
        // framebuffer serves both.
        VkAttachmentDescription loadColor = motionColor;
        loadColor.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        loadColor.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentDescription loadDepth = motionDepth;
        loadDepth.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        loadDepth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        const VkAttachmentDescription loadAttachments[] = {loadColor, loadDepth};
        // The dependencies stay the motion pass's: two render passes are compatible only
        // when those are the same. The load of the colour is made visible by a barrier
        // before the pass begins (VulkanRenderSystem::drawHullMotion).
        VkRenderPassCreateInfo loadInfo = motionInfo;
        loadInfo.pAttachments = loadAttachments;
        m_motionLoadPass = VK_NULL_HANDLE;
        if (m_motionPass &&
            !vkCheck(vkCreateRenderPass(device, &loadInfo, nullptr, &m_motionLoadPass), "vkCreateRenderPass(motionLoad)"))
        {
            m_motionLoadPass = VK_NULL_HANDLE;
            logError("Ink line motion is missing; a moving line stays on the current frame under TAA");
        }
    }

    // Silhouette color. Depth is the camera image, loaded and not cleared.
    {
        VkAttachmentDescription outlineColor{};
        outlineColor.format = VK_FORMAT_R8G8B8A8_UNORM;
        outlineColor.samples = VK_SAMPLE_COUNT_1_BIT;
        outlineColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        outlineColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        outlineColor.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        outlineColor.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        outlineColor.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        outlineColor.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentDescription outlineDepth{};
        outlineDepth.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
        outlineDepth.samples = VK_SAMPLE_COUNT_1_BIT;
        outlineDepth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        outlineDepth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        outlineDepth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        outlineDepth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        outlineDepth.initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        outlineDepth.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference outlineColorRef{};
        outlineColorRef.attachment = 0;
        outlineColorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference outlineDepthRef{};
        outlineDepthRef.attachment = 1;
        outlineDepthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription outlineSubpass{};
        outlineSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        outlineSubpass.colorAttachmentCount = 1;
        outlineSubpass.pColorAttachments = &outlineColorRef;
        outlineSubpass.pDepthStencilAttachment = &outlineDepthRef;

        VkSubpassDependency outlineDeps[2]{};
        outlineDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        outlineDeps[0].dstSubpass = 0;
        outlineDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                      VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        outlineDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                      VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                      VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        outlineDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        outlineDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        outlineDeps[1].srcSubpass = 0;
        outlineDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        outlineDeps[1].srcStageMask =
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        outlineDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        outlineDeps[1].srcAccessMask =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        outlineDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;

        const VkAttachmentDescription outlineAttachments[] = {outlineColor, outlineDepth};
        VkRenderPassCreateInfo outlineInfo{};
        outlineInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        outlineInfo.attachmentCount = 2;
        outlineInfo.pAttachments = outlineAttachments;
        outlineInfo.subpassCount = 1;
        outlineInfo.pSubpasses = &outlineSubpass;
        outlineInfo.dependencyCount = 2;
        outlineInfo.pDependencies = outlineDeps;
        m_outlinePass = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateRenderPass(device, &outlineInfo, nullptr, &m_outlinePass), "vkCreateRenderPass(outline)"))
        {
            m_outlinePass = VK_NULL_HANDLE;
            logError("Selection outline is missing");
        }
    }
    return createExposurePasses(device);
}

bool VulkanDeferredTargets::createExposurePasses(VkDevice device)
{
    VkAttachmentDescription clearAtt{};
    clearAtt.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    clearAtt.samples = VK_SAMPLE_COUNT_1_BIT;
    clearAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    clearAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    clearAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    clearAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    clearAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    clearAtt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference ref{};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &ref;

    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].srcAccessMask = 0;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = 1;
    info.pAttachments = &clearAtt;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 2;
    info.pDependencies = deps;
    if (!vkCheck(vkCreateRenderPass(device, &info, nullptr, &m_exposureClearPass), "vkCreateRenderPass(exposureClear)"))
    {
        return false;
    }

    VkAttachmentDescription drawAtt = clearAtt;
    drawAtt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    drawAtt.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    info.pAttachments = &drawAtt;
    if (!vkCheck(vkCreateRenderPass(device, &info, nullptr, &m_exposurePass), "vkCreateRenderPass(exposure)"))
    {
        return false;
    }

    // Shade count. One color and a private depth. Not a G-buffer attachment.
    {
        VkAttachmentDescription attachments[2]{};
        attachments[0].format = VK_FORMAT_R16G16B16A16_SFLOAT;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        attachments[1].format = VK_FORMAT_D32_SFLOAT;
        attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference depthRef{};
        depthRef.attachment = 1;
        depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colorRef;
        sub.pDepthStencilAttachment = &depthRef;

        VkSubpassDependency deps[2]{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                               VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo passInfo{};
        passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        passInfo.attachmentCount = 2;
        passInfo.pAttachments = attachments;
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &sub;
        passInfo.dependencyCount = 2;
        passInfo.pDependencies = deps;
        m_overdrawPass = VK_NULL_HANDLE;
        if (!vkCheck(vkCreateRenderPass(device, &passInfo, nullptr, &m_overdrawPass), "vkCreateRenderPass(overdraw)"))
        {
            m_overdrawPass = VK_NULL_HANDLE;
            logError("Quad overdraw view is missing");
        }
    }
    return true;
}

bool VulkanDeferredTargets::createTargets(
    VulkanDevice& device,
    GpuTextureFactory& textures,
    uint32_t width,
    uint32_t height)
{
    if (width == 0 || height == 0)
    {
        return false;
    }

    destroyTargets(device.device());

    auto alloc = [&](std::unique_ptr<GpuTexture>& texture, GpuTextureUsage usage, GpuTextureFormat format) {
        texture.reset(textures.create(usage, GpuTextureAccess::Dynamic));
        return texture && texture->allocate(static_cast<int>(width), static_cast<int>(height), format);
    };

    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        Frame& frame = m_frames[i];
        if (!alloc(frame.albedo, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA8Srgb) ||
            !alloc(frame.normal, GpuTextureUsage::ColorTarget, GpuTextureFormat::R11G11B10Float) ||
            !alloc(frame.normalSample, GpuTextureUsage::Sampled, GpuTextureFormat::R11G11B10Float) ||
            !alloc(frame.depth, GpuTextureUsage::DepthTarget, GpuTextureFormat::D32FloatS8) ||
            !alloc(frame.depthSample, GpuTextureUsage::DepthTarget, GpuTextureFormat::D32Float) ||
            !alloc(frame.hdr, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA16F) ||
            !alloc(frame.shadowMask, GpuTextureUsage::ColorTarget, GpuTextureFormat::R8Unorm) ||
            !alloc(frame.occlusion, GpuTextureUsage::ColorTarget, GpuTextureFormat::R8Unorm) ||
            !alloc(frame.bentNormal, GpuTextureUsage::ColorTarget, GpuTextureFormat::RGBA8Unorm) ||
            !alloc(frame.contactMask, GpuTextureUsage::ColorTarget, GpuTextureFormat::R8Unorm))
        {
            return false;
        }

        const VkImageView gViews[] = {albedoView(i), normalView(i), depthView(i)};
        VkFramebufferCreateInfo gFb{};
        gFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        gFb.renderPass = m_geometryPass;
        gFb.attachmentCount = 3;
        gFb.pAttachments = gViews;
        gFb.width = width;
        gFb.height = height;
        gFb.layers = 1;
        if (!vkCheck(vkCreateFramebuffer(device.device(), &gFb, nullptr, &frame.geometryFramebuffer), "vkCreateFramebuffer(gbuffer)"))
        {
            return false;
        }

        VkImageView decalView = albedoView(i);
        VkFramebufferCreateInfo decalFb{};
        decalFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        decalFb.renderPass = m_decalPass;
        decalFb.attachmentCount = 1;
        decalFb.pAttachments = &decalView;
        decalFb.width = width;
        decalFb.height = height;
        decalFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &decalFb, nullptr, &frame.decalFramebuffer),
                "vkCreateFramebuffer(decal)"))
        {
            return false;
        }

        VkImageView decalNormalView = normalView(i);
        VkFramebufferCreateInfo decalNormalFb{};
        decalNormalFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        decalNormalFb.renderPass = m_decalNormalPass;
        decalNormalFb.attachmentCount = 1;
        decalNormalFb.pAttachments = &decalNormalView;
        decalNormalFb.width = width;
        decalNormalFb.height = height;
        decalNormalFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &decalNormalFb, nullptr, &frame.decalNormalFramebuffer),
                "vkCreateFramebuffer(decalNormal)"))
        {
            return false;
        }

        const VkImageView lightViews[] = {hdrView(i), depthView(i)};
        VkFramebufferCreateInfo lFb{};
        lFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        lFb.renderPass = m_lightingPass;
        lFb.attachmentCount = 2;
        lFb.pAttachments = lightViews;
        lFb.width = width;
        lFb.height = height;
        lFb.layers = 1;
        if (!vkCheck(vkCreateFramebuffer(device.device(), &lFb, nullptr, &frame.lightingFramebuffer), "vkCreateFramebuffer(hdr)"))
        {
            return false;
        }

        VkImageView resolveView = depthSampleView(i);
        VkFramebufferCreateInfo resolveFb{};
        resolveFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        resolveFb.renderPass = m_depthResolvePass;
        resolveFb.attachmentCount = 1;
        resolveFb.pAttachments = &resolveView;
        resolveFb.width = width;
        resolveFb.height = height;
        resolveFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &resolveFb, nullptr, &frame.depthResolveFramebuffer),
                "vkCreateFramebuffer(depthResolve)"))
        {
            return false;
        }

        VkImageView maskView = shadowMaskView(i);
        VkFramebufferCreateInfo maskFb{};
        maskFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        maskFb.renderPass = m_shadowMaskPass;
        maskFb.attachmentCount = 1;
        maskFb.pAttachments = &maskView;
        maskFb.width = width;
        maskFb.height = height;
        maskFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &maskFb, nullptr, &frame.shadowMaskFramebuffer),
                "vkCreateFramebuffer(shadowMask)"))
        {
            return false;
        }

        const VkImageView occlusionViews[] = {occlusionView(i), bentNormalView(i)};
        VkFramebufferCreateInfo occlusionFb{};
        occlusionFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        occlusionFb.renderPass = m_screenOcclusionPass;
        occlusionFb.attachmentCount = 2;
        occlusionFb.pAttachments = occlusionViews;
        occlusionFb.width = width;
        occlusionFb.height = height;
        occlusionFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &occlusionFb, nullptr, &frame.occlusionFramebuffer),
                "vkCreateFramebuffer(screenOcclusion)"))
        {
            return false;
        }

        VkImageView contactView = contactMaskView(i);
        VkFramebufferCreateInfo contactFb{};
        contactFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        contactFb.renderPass = m_shadowMaskPass;
        contactFb.attachmentCount = 1;
        contactFb.pAttachments = &contactView;
        contactFb.width = width;
        contactFb.height = height;
        contactFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &contactFb, nullptr, &frame.contactMaskFramebuffer),
                "vkCreateFramebuffer(contactShadow)"))
        {
            return false;
        }

        const VkImageView transparentViews[] = {hdrView(i), depthView(i)};
        VkFramebufferCreateInfo tFb{};
        tFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        tFb.renderPass = m_transparentPass;
        tFb.attachmentCount = 2;
        tFb.pAttachments = transparentViews;
        tFb.width = width;
        tFb.height = height;
        tFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &tFb, nullptr, &frame.transparentFramebuffer),
                "vkCreateFramebuffer(transparent)"))
        {
            return false;
        }

        frame.exposureRead = 0;
        frame.exposureReady = {};
        for (int slot = 0; slot < 2; ++slot)
        {
            std::unique_ptr<GpuTexture>& exposure = frame.exposure[static_cast<std::size_t>(slot)];
            exposure.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!exposure || !exposure->allocate(3, 1, GpuTextureFormat::RGBA16F))
            {
                return false;
            }
            const VkImageView exposureView = asVk(exposure.get())->view();
            VkFramebufferCreateInfo exposureFb{};
            exposureFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            exposureFb.renderPass = m_exposureClearPass;
            exposureFb.attachmentCount = 1;
            exposureFb.pAttachments = &exposureView;
            exposureFb.width = 3;
            exposureFb.height = 1;
            exposureFb.layers = 1;
            if (!vkCheck(
                    vkCreateFramebuffer(
                        device.device(),
                        &exposureFb,
                        nullptr,
                        &frame.exposureClearFramebuffer[static_cast<std::size_t>(slot)]),
                    "vkCreateFramebuffer(exposureClear)"))
            {
                return false;
            }
            exposureFb.renderPass = m_exposurePass;
            if (!vkCheck(
                    vkCreateFramebuffer(
                        device.device(),
                        &exposureFb,
                        nullptr,
                        &frame.exposureFramebuffer[static_cast<std::size_t>(slot)]),
                    "vkCreateFramebuffer(exposure)"))
            {
                return false;
            }
        }

        uint32_t bw = width;
        uint32_t bh = height;
        for (uint32_t level = 0; level < static_cast<uint32_t>(bloom::kLevels); ++level)
        {
            bw = std::max(1u, bw / 2u);
            bh = std::max(1u, bh / 2u);
            if (i == 0)
            {
                m_bloomW[level] = bw;
                m_bloomH[level] = bh;
            }
            frame.bloom[level].reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.bloom[level] ||
                !frame.bloom[level]->allocate(
                    static_cast<int>(bw), static_cast<int>(bh), GpuTextureFormat::RGBA16F))
            {
                return false;
            }

            VkImageView view = bloomView(i, level);
            VkFramebufferCreateInfo clearFb{};
            clearFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            clearFb.renderPass = m_bloomClearPass;
            clearFb.attachmentCount = 1;
            clearFb.pAttachments = &view;
            clearFb.width = bw;
            clearFb.height = bh;
            clearFb.layers = 1;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &clearFb, nullptr, &frame.bloomClearFramebuffer[level]),
                    "vkCreateFramebuffer(bloomClear)"))
            {
                return false;
            }
            VkFramebufferCreateInfo loadFb = clearFb;
            loadFb.renderPass = m_bloomLoadPass;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &loadFb, nullptr, &frame.bloomLoadFramebuffer[level]),
                    "vkCreateFramebuffer(bloomLoad)"))
            {
                return false;
            }
        }

        VkImageView hdrLoadView = hdrView(i);
        VkFramebufferCreateInfo hdrLoadFb{};
        hdrLoadFb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        hdrLoadFb.renderPass = m_bloomLoadPass;
        hdrLoadFb.attachmentCount = 1;
        hdrLoadFb.pAttachments = &hdrLoadView;
        hdrLoadFb.width = width;
        hdrLoadFb.height = height;
        hdrLoadFb.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &hdrLoadFb, nullptr, &frame.bloomHdrLoadFramebuffer),
                "vkCreateFramebuffer(bloomHdr)"))
        {
            return false;
        }
    }
    m_bloomReady = m_bloomClearPass && m_bloomLoadPass;

    m_halfW = static_cast<uint32_t>(halfExtent(static_cast<int>(width)));
    m_halfH = static_cast<uint32_t>(halfExtent(static_cast<int>(height)));
    m_halfReady = m_bloomClearPass != VK_NULL_HANDLE;
    for (uint32_t i = 0; i < kMaxFrames && m_halfReady; ++i)
    {
        Frame& frame = m_frames[i];
        frame.halfScene.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        frame.halfMinMax.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        if (!frame.halfScene ||
            !frame.halfScene->allocate(static_cast<int>(m_halfW), static_cast<int>(m_halfH), GpuTextureFormat::RGBA16F) ||
            !frame.halfMinMax ||
            !frame.halfMinMax->allocate(static_cast<int>(m_halfW), static_cast<int>(m_halfH), GpuTextureFormat::RGBA16F))
        {
            m_halfReady = false;
            break;
        }

        auto makeFramebuffer = [&](VkFramebuffer& out, VkImageView view) {
            out = VK_NULL_HANDLE;
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_bloomClearPass;
            info.attachmentCount = 1;
            info.pAttachments = &view;
            info.width = m_halfW;
            info.height = m_halfH;
            info.layers = 1;
            return vkCheck(vkCreateFramebuffer(device.device(), &info, nullptr, &out), "vkCreateFramebuffer(half)");
        };
        if (!makeFramebuffer(frame.halfSceneFramebuffer, asVk(frame.halfScene.get())->view()) ||
            !makeFramebuffer(frame.halfMinMaxFramebuffer, asVk(frame.halfMinMax.get())->view()))
        {
            m_halfReady = false;
            break;
        }
    }
    if (!m_halfReady)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Half-res targets are missing; the frame is unchanged");
        }
        for (Frame& frame : m_frames)
        {
            if (frame.halfSceneFramebuffer)
            {
                vkDestroyFramebuffer(device.device(), frame.halfSceneFramebuffer, nullptr);
                frame.halfSceneFramebuffer = VK_NULL_HANDLE;
            }
            if (frame.halfMinMaxFramebuffer)
            {
                vkDestroyFramebuffer(device.device(), frame.halfMinMaxFramebuffer, nullptr);
                frame.halfMinMaxFramebuffer = VK_NULL_HANDLE;
            }
            frame.halfScene.reset();
            frame.halfMinMax.reset();
        }
    }
    if (m_halfReady && m_halfPass)
    {
        bool colorOk = true;
        for (uint32_t i = 0; i < kMaxFrames && colorOk; ++i)
        {
            Frame& frame = m_frames[i];
            frame.halfColor.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.halfColor ||
                !frame.halfColor->allocate(
                    static_cast<int>(m_halfW), static_cast<int>(m_halfH), GpuTextureFormat::RGBA16F))
            {
                colorOk = false;
                break;
            }
            VkImageView view = asVk(frame.halfColor.get())->view();
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_halfPass;
            info.attachmentCount = 1;
            info.pAttachments = &view;
            info.width = m_halfW;
            info.height = m_halfH;
            info.layers = 1;
            // A failed create leaves the handle undefined. Do not destroy it.
            frame.halfColorFramebuffer = VK_NULL_HANDLE;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &info, nullptr, &frame.halfColorFramebuffer),
                    "vkCreateFramebuffer(halfColor)"))
            {
                frame.halfColorFramebuffer = VK_NULL_HANDLE;
                colorOk = false;
            }
        }
        if (!colorOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Half-res color target is missing; large particles stay full resolution");
            }
            for (Frame& frame : m_frames)
            {
                if (frame.halfColorFramebuffer)
                {
                    vkDestroyFramebuffer(device.device(), frame.halfColorFramebuffer, nullptr);
                    frame.halfColorFramebuffer = VK_NULL_HANDLE;
                }
                frame.halfColor.reset();
            }
        }
    }

    m_aaReady = false;
    if (m_aaPass)
    {
        bool aaOk = true;
        for (uint32_t i = 0; i < kMaxFrames && aaOk; ++i)
        {
            Frame& frame = m_frames[i];
            frame.aa.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.aa ||
                !frame.aa->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA8Srgb))
            {
                aaOk = false;
                break;
            }
            VkImageView view = asVk(frame.aa.get())->view();
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_aaPass;
            info.attachmentCount = 1;
            info.pAttachments = &view;
            info.width = width;
            info.height = height;
            info.layers = 1;
            frame.aaFramebuffer = VK_NULL_HANDLE;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &info, nullptr, &frame.aaFramebuffer),
                    "vkCreateFramebuffer(aa)"))
            {
                frame.aaFramebuffer = VK_NULL_HANDLE;
                aaOk = false;
            }
        }
        if (!aaOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("SMAA color target is missing; edges stay aliased");
            }
            for (Frame& frame : m_frames)
            {
                if (frame.aaFramebuffer)
                {
                    vkDestroyFramebuffer(device.device(), frame.aaFramebuffer, nullptr);
                    frame.aaFramebuffer = VK_NULL_HANDLE;
                }
                frame.aa.reset();
            }
        }
        else
        {
            m_aaReady = true;
        }
    }

    m_temporalReady = false;
    if (m_aaPass)
    {
        bool temporalOk = true;
        for (uint32_t i = 0; i < kMaxFrames && temporalOk; ++i)
        {
            Frame& frame = m_frames[i];
            for (int slot = 0; slot < 2 && temporalOk; ++slot)
            {
                std::unique_ptr<GpuTexture>& image = frame.temporal[static_cast<std::size_t>(slot)];
                image.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
                if (!image ||
                    !image->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA8Srgb))
                {
                    temporalOk = false;
                    break;
                }
                VulkanGpuTexture* gpu = asVk(image.get());
                if (!gpu || !gpu->view())
                {
                    temporalOk = false;
                    break;
                }
                VkImageView view = gpu->view();
                VkFramebufferCreateInfo info{};
                info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
                info.renderPass = m_aaPass;
                info.attachmentCount = 1;
                info.pAttachments = &view;
                info.width = width;
                info.height = height;
                info.layers = 1;
                frame.temporalFramebuffer[static_cast<std::size_t>(slot)] = VK_NULL_HANDLE;
                if (!vkCheck(
                        vkCreateFramebuffer(device.device(), &info, nullptr, &frame.temporalFramebuffer[static_cast<std::size_t>(slot)]),
                        "vkCreateFramebuffer(temporal)"))
                {
                    frame.temporalFramebuffer[static_cast<std::size_t>(slot)] = VK_NULL_HANDLE;
                    temporalOk = false;
                }
            }
        }
        if (!temporalOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Temporal resolve is missing; the frame stays spatial");
            }
            for (Frame& frame : m_frames)
            {
                for (int slot = 0; slot < 2; ++slot)
                {
                    VkFramebuffer& framebuffer = frame.temporalFramebuffer[static_cast<std::size_t>(slot)];
                    if (framebuffer)
                    {
                        vkDestroyFramebuffer(device.device(), framebuffer, nullptr);
                        framebuffer = VK_NULL_HANDLE;
                    }
                    frame.temporal[static_cast<std::size_t>(slot)].reset();
                }
            }
        }
        else
        {
            m_temporalReady = true;
        }
    }

    m_motionReady = false;
    if (m_motionPass)
    {
        bool motionOk = true;
        for (uint32_t i = 0; i < kMaxFrames && motionOk; ++i)
        {
            Frame& frame = m_frames[i];
            frame.motion.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.motion ||
                !frame.motion->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA16F))
            {
                motionOk = false;
                break;
            }
            VulkanGpuTexture* colorGpu = asVk(frame.motion.get());
            VulkanGpuTexture* depthGpu = asVk(frame.depth.get());
            if (!colorGpu || !colorGpu->view() || !depthGpu || !depthGpu->view())
            {
                motionOk = false;
                break;
            }
            const VkImageView attachments[] = {colorGpu->view(), depthGpu->view()};
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_motionPass;
            info.attachmentCount = 2;
            info.pAttachments = attachments;
            info.width = width;
            info.height = height;
            info.layers = 1;
            frame.motionFramebuffer = VK_NULL_HANDLE;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &info, nullptr, &frame.motionFramebuffer),
                    "vkCreateFramebuffer(motion)"))
            {
                frame.motionFramebuffer = VK_NULL_HANDLE;
                motionOk = false;
            }
        }
        if (!motionOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Motion vectors are missing; moving edges stay on the current frame");
            }
            for (Frame& frame : m_frames)
            {
                if (frame.motionFramebuffer)
                {
                    vkDestroyFramebuffer(device.device(), frame.motionFramebuffer, nullptr);
                    frame.motionFramebuffer = VK_NULL_HANDLE;
                }
                frame.motion.reset();
            }
        }
        else
        {
            m_motionReady = true;
        }
    }

    m_outlineReady = false;
    if (m_outlinePass)
    {
        bool outlineOk = true;
        for (uint32_t i = 0; i < kMaxFrames && outlineOk; ++i)
        {
            Frame& frame = m_frames[i];
            frame.outline.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.outline ||
                !frame.outline->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA8Unorm))
            {
                outlineOk = false;
                break;
            }
            VulkanGpuTexture* colorGpu = asVk(frame.outline.get());
            VulkanGpuTexture* depthGpu = asVk(frame.depth.get());
            if (!colorGpu || !colorGpu->view() || !depthGpu || !depthGpu->view())
            {
                outlineOk = false;
                break;
            }
            const VkImageView attachments[] = {colorGpu->view(), depthGpu->view()};
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_outlinePass;
            info.attachmentCount = 2;
            info.pAttachments = attachments;
            info.width = width;
            info.height = height;
            info.layers = 1;
            frame.outlineFramebuffer = VK_NULL_HANDLE;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &info, nullptr, &frame.outlineFramebuffer),
                    "vkCreateFramebuffer(outline)"))
            {
                frame.outlineFramebuffer = VK_NULL_HANDLE;
                outlineOk = false;
            }
        }
        if (!outlineOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Selection outline is missing");
            }
            for (Frame& frame : m_frames)
            {
                if (frame.outlineFramebuffer)
                {
                    vkDestroyFramebuffer(device.device(), frame.outlineFramebuffer, nullptr);
                    frame.outlineFramebuffer = VK_NULL_HANDLE;
                }
                frame.outline.reset();
            }
        }
        else
        {
            m_outlineReady = true;
        }
    }

    m_blurReady = false;
    if (m_halfPass)
    {
        bool blurOk = true;
        for (uint32_t i = 0; i < kMaxFrames && blurOk; ++i)
        {
            Frame& frame = m_frames[i];
            frame.blur.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.blur ||
                !frame.blur->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA16F))
            {
                blurOk = false;
                break;
            }
            VulkanGpuTexture* colorGpu = asVk(frame.blur.get());
            if (!colorGpu || !colorGpu->view())
            {
                blurOk = false;
                break;
            }
            VkImageView view = colorGpu->view();
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_halfPass;
            info.attachmentCount = 1;
            info.pAttachments = &view;
            info.width = width;
            info.height = height;
            info.layers = 1;
            frame.blurFramebuffer = VK_NULL_HANDLE;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &info, nullptr, &frame.blurFramebuffer),
                    "vkCreateFramebuffer(blur)"))
            {
                frame.blurFramebuffer = VK_NULL_HANDLE;
                blurOk = false;
            }
        }
        if (!blurOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Motion blur is missing; moving meshes stay sharp");
            }
            for (Frame& frame : m_frames)
            {
                if (frame.blurFramebuffer)
                {
                    vkDestroyFramebuffer(device.device(), frame.blurFramebuffer, nullptr);
                    frame.blurFramebuffer = VK_NULL_HANDLE;
                }
                frame.blur.reset();
            }
        }
        else
        {
            m_blurReady = true;
        }
    }

    // The depth of field's picture: the same kind of target as the motion blur's.
    m_dofReady = false;
    if (m_halfPass)
    {
        bool dofOk = true;
        for (uint32_t i = 0; i < kMaxFrames && dofOk; ++i)
        {
            Frame& frame = m_frames[i];
            frame.dof.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
            if (!frame.dof ||
                !frame.dof->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA16F))
            {
                dofOk = false;
                break;
            }
            VulkanGpuTexture* colorGpu = asVk(frame.dof.get());
            if (!colorGpu || !colorGpu->view())
            {
                dofOk = false;
                break;
            }
            VkImageView view = colorGpu->view();
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_halfPass;
            info.attachmentCount = 1;
            info.pAttachments = &view;
            info.width = width;
            info.height = height;
            info.layers = 1;
            frame.dofFramebuffer = VK_NULL_HANDLE;
            if (!vkCheck(
                    vkCreateFramebuffer(device.device(), &info, nullptr, &frame.dofFramebuffer),
                    "vkCreateFramebuffer(depth of field)"))
            {
                frame.dofFramebuffer = VK_NULL_HANDLE;
                dofOk = false;
            }
        }
        if (!dofOk)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Depth of field is missing; the picture stays sharp");
            }
            for (Frame& frame : m_frames)
            {
                if (frame.dofFramebuffer)
                {
                    vkDestroyFramebuffer(device.device(), frame.dofFramebuffer, nullptr);
                    frame.dofFramebuffer = VK_NULL_HANDLE;
                }
                frame.dof.reset();
            }
        }
        else
        {
            m_dofReady = true;
        }
    }
    if (m_overdrawLive && !createOverdrawImages(device, textures, width, height))
    {
        m_overdrawLive = false;
    }
    return true;
}

VkFramebuffer VulkanDeferredTargets::overdrawFramebuffer(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].overdrawFramebuffer;
}

VkImageView VulkanDeferredTargets::overdrawColorView(uint32_t frame) const
{
    if (frame >= kMaxFrames || !m_frames[frame].overdrawColor)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* color = asVk(m_frames[frame].overdrawColor.get());
    return color ? color->view() : VK_NULL_HANDLE;
}

bool VulkanDeferredTargets::ensureOverdraw(
    VulkanDevice& device,
    GpuTextureFactory& textures,
    uint32_t width,
    uint32_t height)
{
    if (!m_overdrawPass || width == 0 || height == 0)
    {
        return false;
    }
    if (m_overdrawReady && m_overdrawW == width && m_overdrawH == height)
    {
        return true;
    }
    m_overdrawLive = true;
    return createOverdrawImages(device, textures, width, height);
}

void VulkanDeferredTargets::destroyOverdrawImages(VkDevice device)
{
    for (Frame& frame : m_frames)
    {
        if (frame.overdrawFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.overdrawFramebuffer, nullptr);
            frame.overdrawFramebuffer = VK_NULL_HANDLE;
        }
        frame.overdrawColor.reset();
        frame.overdrawDepth.reset();
    }
    m_overdrawReady = false;
    m_overdrawW = 0;
    m_overdrawH = 0;
}

bool VulkanDeferredTargets::createOverdrawImages(
    VulkanDevice& device,
    GpuTextureFactory& textures,
    uint32_t width,
    uint32_t height)
{
    destroyOverdrawImages(device.device());
    if (!m_overdrawPass || width == 0 || height == 0)
    {
        return false;
    }

    bool ok = true;
    for (uint32_t i = 0; i < kMaxFrames && ok; ++i)
    {
        Frame& frame = m_frames[i];
        frame.overdrawColor.reset(textures.create(GpuTextureUsage::ColorTarget, GpuTextureAccess::Dynamic));
        frame.overdrawDepth.reset(textures.create(GpuTextureUsage::DepthTarget, GpuTextureAccess::Dynamic));
        if (!frame.overdrawColor || !frame.overdrawDepth ||
            !frame.overdrawColor->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::RGBA16F) ||
            !frame.overdrawDepth->allocate(static_cast<int>(width), static_cast<int>(height), GpuTextureFormat::D32Float))
        {
            ok = false;
            break;
        }
        VulkanGpuTexture* color = asVk(frame.overdrawColor.get());
        VulkanGpuTexture* depth = asVk(frame.overdrawDepth.get());
        if (!color || !depth || !color->view() || !depth->view())
        {
            ok = false;
            break;
        }
        const VkImageView views[2] = {color->view(), depth->view()};
        VkFramebufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        info.renderPass = m_overdrawPass;
        info.attachmentCount = 2;
        info.pAttachments = views;
        info.width = width;
        info.height = height;
        info.layers = 1;
        if (!vkCheck(
                vkCreateFramebuffer(device.device(), &info, nullptr, &frame.overdrawFramebuffer),
                "vkCreateFramebuffer(overdraw)"))
        {
            frame.overdrawFramebuffer = VK_NULL_HANDLE;
            ok = false;
        }
    }
    if (!ok)
    {
        destroyOverdrawImages(device.device());
        return false;
    }
    m_overdrawReady = true;
    m_overdrawW = width;
    m_overdrawH = height;
    return true;
}

bool VulkanDeferredTargets::createShadows(VulkanDevice& device, int width, int height)
{
    destroyShadows(device.device());
    m_shadowAllocator = device.allocator();
    if (width <= 0 || height <= 0)
    {
        width = kShadowAtlasWidth;
        height = kShadowAtlasHeight;
    }

    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.format = VK_FORMAT_D32_SFLOAT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!vkCheck(
            vmaCreateImage(device.allocator(), &info, &allocInfo, &m_shadowImage, &m_shadowAlloc, nullptr),
            "vmaCreateImage(shadow atlas)"))
    {
        return false;
    }

    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = m_shadowImage;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = VK_FORMAT_D32_SFLOAT;
    view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    view.subresourceRange.levelCount = 1;
    view.subresourceRange.layerCount = 1;
    if (!vkCheck(vkCreateImageView(device.device(), &view, nullptr, &m_shadowAtlasView), "vkCreateImageView(shadow atlas)"))
    {
        return false;
    }

    VkFramebufferCreateInfo fb{};
    fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb.renderPass = m_shadowPass;
    fb.attachmentCount = 1;
    fb.pAttachments = &m_shadowAtlasView;
    fb.width = static_cast<uint32_t>(width);
    fb.height = static_cast<uint32_t>(height);
    fb.layers = 1;
    return vkCheck(
        vkCreateFramebuffer(device.device(), &fb, nullptr, &m_shadowFramebuffer), "vkCreateFramebuffer(shadow atlas)");
}

void VulkanDeferredTargets::destroyShadows(VkDevice device)
{
    if (m_shadowFramebuffer)
    {
        vkDestroyFramebuffer(device, m_shadowFramebuffer, nullptr);
        m_shadowFramebuffer = VK_NULL_HANDLE;
    }
    if (m_shadowAtlasView)
    {
        vkDestroyImageView(device, m_shadowAtlasView, nullptr);
        m_shadowAtlasView = VK_NULL_HANDLE;
    }
    if (m_shadowImage && m_shadowAllocator)
    {
        vmaDestroyImage(m_shadowAllocator, m_shadowImage, m_shadowAlloc);
        m_shadowImage = VK_NULL_HANDLE;
        m_shadowAlloc = VK_NULL_HANDLE;
    }
}

void VulkanDeferredTargets::destroyTargets(VkDevice device)
{
    m_outlineReady = false;
    destroyTaaHistory(device);
    for (Frame& frame : m_frames)
    {
        if (frame.geometryFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.geometryFramebuffer, nullptr);
            frame.geometryFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.lightingFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.lightingFramebuffer, nullptr);
            frame.lightingFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.depthResolveFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.depthResolveFramebuffer, nullptr);
            frame.depthResolveFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.decalFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.decalFramebuffer, nullptr);
            frame.decalFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.decalNormalFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.decalNormalFramebuffer, nullptr);
            frame.decalNormalFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.shadowMaskFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.shadowMaskFramebuffer, nullptr);
            frame.shadowMaskFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.occlusionFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.occlusionFramebuffer, nullptr);
            frame.occlusionFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.contactMaskFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.contactMaskFramebuffer, nullptr);
            frame.contactMaskFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.transparentFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.transparentFramebuffer, nullptr);
            frame.transparentFramebuffer = VK_NULL_HANDLE;
        }
        for (uint32_t level = 0; level < static_cast<uint32_t>(bloom::kLevels); ++level)
        {
            if (frame.bloomClearFramebuffer[level])
            {
                vkDestroyFramebuffer(device, frame.bloomClearFramebuffer[level], nullptr);
                frame.bloomClearFramebuffer[level] = VK_NULL_HANDLE;
            }
            if (frame.bloomLoadFramebuffer[level])
            {
                vkDestroyFramebuffer(device, frame.bloomLoadFramebuffer[level], nullptr);
                frame.bloomLoadFramebuffer[level] = VK_NULL_HANDLE;
            }
            frame.bloom[level].reset();
        }
        if (frame.bloomHdrLoadFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.bloomHdrLoadFramebuffer, nullptr);
            frame.bloomHdrLoadFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.halfSceneFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.halfSceneFramebuffer, nullptr);
            frame.halfSceneFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.halfMinMaxFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.halfMinMaxFramebuffer, nullptr);
            frame.halfMinMaxFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.halfColorFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.halfColorFramebuffer, nullptr);
            frame.halfColorFramebuffer = VK_NULL_HANDLE;
        }
        if (frame.aaFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.aaFramebuffer, nullptr);
            frame.aaFramebuffer = VK_NULL_HANDLE;
        }
        for (int slot = 0; slot < 2; ++slot)
        {
            VkFramebuffer& framebuffer = frame.temporalFramebuffer[static_cast<std::size_t>(slot)];
            if (framebuffer)
            {
                vkDestroyFramebuffer(device, framebuffer, nullptr);
                framebuffer = VK_NULL_HANDLE;
            }
            frame.temporal[static_cast<std::size_t>(slot)].reset();
        }
        if (frame.motionFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.motionFramebuffer, nullptr);
            frame.motionFramebuffer = VK_NULL_HANDLE;
        }
        frame.motion.reset();
        if (frame.outlineFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.outlineFramebuffer, nullptr);
            frame.outlineFramebuffer = VK_NULL_HANDLE;
        }
        frame.outline.reset();
        if (frame.blurFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.blurFramebuffer, nullptr);
            frame.blurFramebuffer = VK_NULL_HANDLE;
        }
        frame.blur.reset();
        if (frame.dofFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.dofFramebuffer, nullptr);
            frame.dofFramebuffer = VK_NULL_HANDLE;
        }
        frame.dof.reset();
        if (frame.overdrawFramebuffer)
        {
            vkDestroyFramebuffer(device, frame.overdrawFramebuffer, nullptr);
            frame.overdrawFramebuffer = VK_NULL_HANDLE;
        }
        frame.overdrawColor.reset();
        frame.overdrawDepth.reset();
        for (int slot = 0; slot < 2; ++slot)
        {
            if (frame.exposureClearFramebuffer[static_cast<std::size_t>(slot)])
            {
                vkDestroyFramebuffer(device, frame.exposureClearFramebuffer[static_cast<std::size_t>(slot)], nullptr);
                frame.exposureClearFramebuffer[static_cast<std::size_t>(slot)] = VK_NULL_HANDLE;
            }
            if (frame.exposureFramebuffer[static_cast<std::size_t>(slot)])
            {
                vkDestroyFramebuffer(device, frame.exposureFramebuffer[static_cast<std::size_t>(slot)], nullptr);
                frame.exposureFramebuffer[static_cast<std::size_t>(slot)] = VK_NULL_HANDLE;
            }
            frame.exposure[static_cast<std::size_t>(slot)].reset();
            frame.exposureReady[static_cast<std::size_t>(slot)] = false;
        }
        frame.exposureRead = 0;
        frame.halfScene.reset();
        frame.halfMinMax.reset();
        frame.halfColor.reset();
        frame.aa.reset();
        frame.albedo.reset();
        frame.normal.reset();
        frame.normalSample.reset();
        frame.depth.reset();
        frame.depthSample.reset();
        frame.hdr.reset();
        frame.shadowMask.reset();
        frame.occlusion.reset();
        frame.bentNormal.reset();
        frame.contactMask.reset();
    }
    m_bloomW = {};
    m_bloomH = {};
    m_bloomReady = false;
    m_halfW = 1;
    m_halfH = 1;
    m_halfReady = false;
    m_aaReady = false;
    m_temporalReady = false;
    m_motionReady = false;
    m_blurReady = false;
    m_dofReady = false;
    m_overdrawReady = false;
    m_overdrawW = 0;
    m_overdrawH = 0;
}

void VulkanDeferredTargets::destroy(VkDevice device)
{
    destroyShadows(device);
    destroyTargets(device);
    if (m_shadowPass)
    {
        vkDestroyRenderPass(device, m_shadowPass, nullptr);
        m_shadowPass = VK_NULL_HANDLE;
    }
    if (m_shadowMaskPass)
    {
        vkDestroyRenderPass(device, m_shadowMaskPass, nullptr);
        m_shadowMaskPass = VK_NULL_HANDLE;
    }
    if (m_screenOcclusionPass)
    {
        vkDestroyRenderPass(device, m_screenOcclusionPass, nullptr);
        m_screenOcclusionPass = VK_NULL_HANDLE;
    }
    if (m_lightingPass)
    {
        vkDestroyRenderPass(device, m_lightingPass, nullptr);
        m_lightingPass = VK_NULL_HANDLE;
    }
    if (m_skinPass)
    {
        vkDestroyRenderPass(device, m_skinPass, nullptr);
        m_skinPass = VK_NULL_HANDLE;
    }
    if (m_depthResolvePass)
    {
        vkDestroyRenderPass(device, m_depthResolvePass, nullptr);
        m_depthResolvePass = VK_NULL_HANDLE;
    }
    if (m_decalPass)
    {
        vkDestroyRenderPass(device, m_decalPass, nullptr);
        m_decalPass = VK_NULL_HANDLE;
    }
    if (m_decalNormalPass)
    {
        vkDestroyRenderPass(device, m_decalNormalPass, nullptr);
        m_decalNormalPass = VK_NULL_HANDLE;
    }
    if (m_transparentPass)
    {
        vkDestroyRenderPass(device, m_transparentPass, nullptr);
        m_transparentPass = VK_NULL_HANDLE;
    }
    if (m_geometryPass)
    {
        vkDestroyRenderPass(device, m_geometryPass, nullptr);
        m_geometryPass = VK_NULL_HANDLE;
    }
    if (m_geometryLoadPass)
    {
        vkDestroyRenderPass(device, m_geometryLoadPass, nullptr);
        m_geometryLoadPass = VK_NULL_HANDLE;
    }
    if (m_bloomClearPass)
    {
        vkDestroyRenderPass(device, m_bloomClearPass, nullptr);
        m_bloomClearPass = VK_NULL_HANDLE;
    }
    if (m_bloomLoadPass)
    {
        vkDestroyRenderPass(device, m_bloomLoadPass, nullptr);
        m_bloomLoadPass = VK_NULL_HANDLE;
    }
    if (m_halfPass)
    {
        vkDestroyRenderPass(device, m_halfPass, nullptr);
        m_halfPass = VK_NULL_HANDLE;
    }
    if (m_halfPairPass)
    {
        vkDestroyRenderPass(device, m_halfPairPass, nullptr);
        m_halfPairPass = VK_NULL_HANDLE;
    }
    if (m_aaPass)
    {
        vkDestroyRenderPass(device, m_aaPass, nullptr);
        m_aaPass = VK_NULL_HANDLE;
    }
    if (m_motionPass)
    {
        vkDestroyRenderPass(device, m_motionPass, nullptr);
        m_motionPass = VK_NULL_HANDLE;
    }
    if (m_motionLoadPass)
    {
        vkDestroyRenderPass(device, m_motionLoadPass, nullptr);
        m_motionLoadPass = VK_NULL_HANDLE;
    }
    if (m_outlinePass)
    {
        vkDestroyRenderPass(device, m_outlinePass, nullptr);
        m_outlinePass = VK_NULL_HANDLE;
    }
    m_outlineReady = false;
    if (m_exposurePass)
    {
        vkDestroyRenderPass(device, m_exposurePass, nullptr);
        m_exposurePass = VK_NULL_HANDLE;
    }
    if (m_exposureClearPass)
    {
        vkDestroyRenderPass(device, m_exposureClearPass, nullptr);
        m_exposureClearPass = VK_NULL_HANDLE;
    }
    if (m_overdrawPass)
    {
        vkDestroyRenderPass(device, m_overdrawPass, nullptr);
        m_overdrawPass = VK_NULL_HANDLE;
    }
    m_overdrawLive = false;
}

} // namespace mh
