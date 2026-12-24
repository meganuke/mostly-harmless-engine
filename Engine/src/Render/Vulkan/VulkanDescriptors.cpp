#include "Render/Vulkan/VulkanDescriptors.h"

#include "MostlyHarmless/GpuBuffer.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Texture.h"
#include "Render/Vulkan/VulkanCommon.h"
#include "Render/Vulkan/VulkanGpuBuffer.h"
#include "Render/Vulkan/VulkanGpuTexture.h"

namespace mh
{
namespace
{

VulkanGpuTexture* asVk(Texture* texture)
{
    return texture && texture->gpu() ? static_cast<VulkanGpuTexture*>(texture->gpu()) : nullptr;
}

} // namespace

bool VulkanDescriptors::create(VulkanDevice& device)
{
    m_device = &device;
    return createLayouts() && createPool() && createSamplers() && allocateFrameSets();
}

bool VulkanDescriptors::createLayouts()
{
    // Binding 0 is the frame block. Binding 1 is the clustered light grid (LightClusters.h).
    // Binding 2 is the fog's own picture (fog.glsl, mhFogLit), for the transparent shaders.
    VkDescriptorSetLayoutBinding frameBindings[3]{};
    frameBindings[0].binding = 0;
    frameBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    frameBindings[0].descriptorCount = 1;
    frameBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    frameBindings[1].binding = 1;
    frameBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    frameBindings[1].descriptorCount = 1;
    frameBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    frameBindings[2].binding = 2;
    frameBindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    frameBindings[2].descriptorCount = 1;
    frameBindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo frameLayoutInfo{};
    frameLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    frameLayoutInfo.bindingCount = 3;
    frameLayoutInfo.pBindings = frameBindings;
    if (!vkCheck(vkCreateDescriptorSetLayout(m_device->device(), &frameLayoutInfo, nullptr, &m_frameLayout), "vkCreateDescriptorSetLayout(frame)"))
    {
        return false;
    }

    VkDescriptorSetLayoutBinding skinBinding{};
    skinBinding.binding = 0;
    skinBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    skinBinding.descriptorCount = 1;
    skinBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo skinLayoutInfo{};
    skinLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    skinLayoutInfo.bindingCount = 1;
    skinLayoutInfo.pBindings = &skinBinding;
    if (!vkCheck(vkCreateDescriptorSetLayout(m_device->device(), &skinLayoutInfo, nullptr, &m_skinLayout), "vkCreateDescriptorSetLayout(skin)"))
    {
        return false;
    }

    VkDescriptorSetLayoutBinding materialBindings[kMaterialBindings]{};
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        materialBindings[b].binding = static_cast<uint32_t>(b);
        materialBindings[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        materialBindings[b].descriptorCount = 1;
        materialBindings[b].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    VkDescriptorSetLayoutCreateInfo materialLayoutInfo{};
    materialLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    materialLayoutInfo.bindingCount = kMaterialBindings;
    materialLayoutInfo.pBindings = materialBindings;
    if (!vkCheck(vkCreateDescriptorSetLayout(m_device->device(), &materialLayoutInfo, nullptr, &m_materialLayout), "vkCreateDescriptorSetLayout(material)"))
    {
        return false;
    }

    // Binding 10 is the shadow atlas as plain depth (writeShadow). Binding 11 is the sky's
    // picture, a cube (writeSkyCube).
    VkDescriptorSetLayoutBinding debugBindings[kDebugBindings]{};
    for (uint32_t b = 0; b < kDebugBindings; ++b)
    {
        debugBindings[b].binding = b;
        debugBindings[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        debugBindings[b].descriptorCount = 1;
        debugBindings[b].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo debugLayoutInfo{};
    debugLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    debugLayoutInfo.bindingCount = kDebugBindings;
    debugLayoutInfo.pBindings = debugBindings;
    if (!vkCheck(vkCreateDescriptorSetLayout(m_device->device(), &debugLayoutInfo, nullptr, &m_debugLayout), "vkCreateDescriptorSetLayout(debug)"))
    {
        return false;
    }

    VkDescriptorSetLayoutBinding hdrBinding{};
    hdrBinding.binding = 0;
    hdrBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    hdrBinding.descriptorCount = 1;
    hdrBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo hdrLayoutInfo{};
    hdrLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    hdrLayoutInfo.bindingCount = 1;
    hdrLayoutInfo.pBindings = &hdrBinding;
    return vkCheck(vkCreateDescriptorSetLayout(m_device->device(), &hdrLayoutInfo, nullptr, &m_hdrLayout), "vkCreateDescriptorSetLayout(hdr)");
}

bool VulkanDescriptors::appendPool()
{
    if (!m_device || !m_device->device())
    {
        return false;
    }
    // Same budget as the first pool. A full one stays alive: its sets are still in use.
    VkDescriptorPoolSize poolSizes[4]{};
    poolSizes[3].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[3].descriptorCount = kMaxFrames;
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = kMaxFrames;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    poolSizes[1].descriptorCount = kMaxFrames;
    poolSizes[2].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    // A material set holds five.
    poolSizes[2].descriptorCount = 192 * kMaterialBindings;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = 192;
    poolInfo.poolSizeCount = 4;
    poolInfo.pPoolSizes = poolSizes;
    VkDescriptorPool created = VK_NULL_HANDLE;
    if (!vkCheck(vkCreateDescriptorPool(m_device->device(), &poolInfo, nullptr, &created), "vkCreateDescriptorPool"))
    {
        return false;
    }
    m_pools.push_back(created);
    m_pool = created;
    return true;
}

bool VulkanDescriptors::createPool()
{
    return appendPool();
}

bool VulkanDescriptors::allocateSet(VkDescriptorSetLayout layout, VkDescriptorSet& set, const char* what)
{
    set = VK_NULL_HANDLE;
    if (!m_device || !m_device->device() || !layout || !m_pool)
    {
        return false;
    }
    auto tryAlloc = [&](VkDescriptorPool pool) -> VkResult {
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = pool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &layout;
        return vkAllocateDescriptorSets(m_device->device(), &alloc, &set);
    };
    VkResult result = tryAlloc(m_pool);
    if (result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL)
    {
        set = VK_NULL_HANDLE;
        if (!appendPool())
        {
            logError("%s failed (VkResult %d)", what, static_cast<int>(result));
            return false;
        }
        logInfo("Vulkan descriptor pool full; opened pool %zu", m_pools.size());
        result = tryAlloc(m_pool);
    }
    if (result != VK_SUCCESS)
    {
        set = VK_NULL_HANDLE;
        logError("%s failed (VkResult %d)", what, static_cast<int>(result));
        return false;
    }
    // A validation message then names the set instead of printing a bare handle.
    m_device->nameObject(VK_OBJECT_TYPE_DESCRIPTOR_SET, reinterpret_cast<std::uint64_t>(set), what);
    return true;
}

bool VulkanDescriptors::createSamplers()
{
    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    // 16 covers a 64k texture. UI keeps maxLod 0 via the copy below.
    sampler.maxLod = 16.f;
    // Grazing faces (a column seen from above) need extra taps along the long axis.
    // 16 is the usual hardware cap. UI, shadows, and bloom copy or rebuild without it.
    if (m_device->samplerAnisotropy() && m_device->maxSamplerAnisotropy() > 1.f)
    {
        constexpr float kMaxAnisotropy = 16.f;
        const float limit = m_device->maxSamplerAnisotropy();
        sampler.anisotropyEnable = VK_TRUE;
        sampler.maxAnisotropy = limit < kMaxAnisotropy ? limit : kMaxAnisotropy;
    }
    if (!vkCheck(vkCreateSampler(m_device->device(), &sampler, nullptr, &m_sampler), "vkCreateSampler"))
    {
        return false;
    }

    // UI atlases: clamp-to-edge + linear + LOD0 (no mip wash from transparent padding).
    // ClampLinear from allocate/createTexture is applied here via m_uiSampler (not VkImage create).
    VkSamplerCreateInfo uiSampler = sampler;
    uiSampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    uiSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    uiSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    uiSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    uiSampler.maxLod = 0.f;
    uiSampler.anisotropyEnable = VK_FALSE;
    uiSampler.maxAnisotropy = 1.f;
    if (!vkCheck(vkCreateSampler(m_device->device(), &uiSampler, nullptr, &m_uiSampler), "vkCreateSampler(ui)"))
    {
        return false;
    }

    // Crisp sprites and tilemaps. Nearest, clamp, LOD 0. The UI atlas stays on m_uiSampler.
    VkSamplerCreateInfo pixelSampler = uiSampler;
    pixelSampler.magFilter = VK_FILTER_NEAREST;
    pixelSampler.minFilter = VK_FILTER_NEAREST;
    pixelSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    pixelSampler.maxLod = 0.f;
    pixelSampler.anisotropyEnable = VK_FALSE;
    pixelSampler.maxAnisotropy = 1.f;
    if (!vkCheck(vkCreateSampler(m_device->device(), &pixelSampler, nullptr, &m_pixelSampler), "vkCreateSampler(pixel)"))
    {
        return false;
    }

    VkSamplerCreateInfo debugSampler{};
    debugSampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    debugSampler.magFilter = VK_FILTER_NEAREST;
    debugSampler.minFilter = VK_FILTER_NEAREST;
    debugSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    debugSampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    debugSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    debugSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (!vkCheck(vkCreateSampler(m_device->device(), &debugSampler, nullptr, &m_debugSampler), "vkCreateSampler(debug)"))
    {
        return false;
    }

    // The sky's picture: linear between texels and between levels, every level. The shaders
    // pick the level themselves (sky.glsl).
    VkSamplerCreateInfo skySampler = debugSampler;
    skySampler.magFilter = VK_FILTER_LINEAR;
    skySampler.minFilter = VK_FILTER_LINEAR;
    skySampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    skySampler.minLod = 0.f;
    skySampler.maxLod = VK_LOD_CLAMP_NONE;
    if (!vkCheck(vkCreateSampler(m_device->device(), &skySampler, nullptr, &m_skySampler), "vkCreateSampler(sky)"))
    {
        return false;
    }

    // Hardware PCF: the sampler compares the four texels around a tap and returns their
    // weighted lit amount (sampler2DShadow). Lit when the receiver depth is at or
    // in front of the stored depth. A device that cannot filter D32 linearly keeps the
    // compare on the nearest texel.
    VkFormatProperties shadowFormat{};
    vkGetPhysicalDeviceFormatProperties(m_device->physicalDevice(), VK_FORMAT_D32_SFLOAT, &shadowFormat);
    const bool shadowLinear =
        (shadowFormat.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    if (!shadowLinear)
    {
        logInfo("Vulkan: D32 has no linear filter; shadow taps compare the nearest texel");
    }
    VkSamplerCreateInfo shadowSampler = debugSampler;
    shadowSampler.magFilter = shadowLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    shadowSampler.minFilter = shadowLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    shadowSampler.compareEnable = VK_TRUE;
    shadowSampler.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    shadowSampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    shadowSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    shadowSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (!vkCheck(vkCreateSampler(m_device->device(), &shadowSampler, nullptr, &m_shadowSampler), "vkCreateSampler(shadow)"))
    {
        return false;
    }

    VkSamplerCreateInfo bloomSampler{};
    bloomSampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    bloomSampler.magFilter = VK_FILTER_LINEAR;
    bloomSampler.minFilter = VK_FILTER_LINEAR;
    bloomSampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    bloomSampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    bloomSampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    bloomSampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    bloomSampler.maxLod = 0.f;
    return vkCheck(
        vkCreateSampler(m_device->device(), &bloomSampler, nullptr, &m_bloomSampler),
        "vkCreateSampler(bloom)");
}

bool VulkanDescriptors::allocateFrameSets()
{
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        Frame& frame = m_frames[i];

        if (!allocateSet(m_frameLayout, frame.frameSet, "vkAllocateDescriptorSets(frame)") ||
            !allocateSet(m_skinLayout, frame.skinSet, "vkAllocateDescriptorSets(skin)") ||
            !allocateSet(m_debugLayout, frame.debugSet, "vkAllocateDescriptorSets(debug)") ||
            !allocateSet(m_hdrLayout, frame.hdrSet, "vkAllocateDescriptorSets(hdr)") ||
            !allocateSet(m_hdrLayout, frame.litBounceSet, "vkAllocateDescriptorSets(litBounce)") ||
            !allocateSet(m_hdrLayout, frame.indirectIrrSet, "vkAllocateDescriptorSets(indirectIrr)") ||
            !allocateSet(m_hdrLayout, frame.indirectHistSet, "vkAllocateDescriptorSets(indirectHist)") ||
            !allocateSet(m_hdrLayout, frame.shaftsSet, "vkAllocateDescriptorSets(shafts)") ||
            !allocateSet(m_hdrLayout, frame.reflectLitSet, "vkAllocateDescriptorSets(reflectLit)") ||
            !allocateSet(m_hdrLayout, frame.skinLitSet, "vkAllocateDescriptorSets(skinLit)") ||
            !allocateSet(m_hdrLayout, frame.exposureSet, "vkAllocateDescriptorSets(exposure)") ||
            !allocateSet(m_hdrLayout, frame.exposureHistSet, "vkAllocateDescriptorSets(exposureHist)") ||
            !allocateSet(m_hdrLayout, frame.bloomHdrSampleSet, "vkAllocateDescriptorSets(bloomHdr)"))
        {
            return false;
        }
        for (uint32_t level = 0; level < static_cast<uint32_t>(bloom::kLevels); ++level)
        {
            if (!allocateSet(m_hdrLayout, frame.bloomMipSets[level], "vkAllocateDescriptorSets(bloomMip)"))
            {
                return false;
            }
        }
    }

    return allocateSet(m_hdrLayout, m_gradeSet, "vkAllocateDescriptorSets(grade)");
}

bool VulkanDescriptors::writeFrameUbo(uint32_t frame, GpuBuffer& ubo, VkDeviceSize size)
{
    if (frame >= kMaxFrames || !m_frames[frame].frameSet)
    {
        return false;
    }

    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = static_cast<VulkanGpuBuffer&>(ubo).buffer();
    bufferInfo.range = size;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].frameSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    return true;
}

bool VulkanDescriptors::writeFrameClusters(uint32_t frame, GpuBuffer& buffer, VkDeviceSize size)
{
    if (frame >= kMaxFrames || !m_frames[frame].frameSet)
    {
        return false;
    }

    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = static_cast<VulkanGpuBuffer&>(buffer).buffer();
    bufferInfo.range = size;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].frameSet;
    write.dstBinding = 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    return true;
}

void VulkanDescriptors::writeFrameFogPicture(uint32_t frame, VkImageView view)
{
    if (frame >= kMaxFrames || !view || !m_frames[frame].frameSet || !m_bloomSampler)
    {
        return;
    }
    // Read by the texel (texelFetch): the sampler is not what filters it.
    VkDescriptorImageInfo image{};
    image.sampler = m_bloomSampler;
    image.imageView = view;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].frameSet;
    write.dstBinding = 2;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

bool VulkanDescriptors::writeSkinUbo(uint32_t frame, GpuBuffer& ubo, VkDeviceSize range)
{
    if (frame >= kMaxFrames || !m_frames[frame].skinSet)
    {
        return false;
    }

    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = static_cast<VulkanGpuBuffer&>(ubo).buffer();
    bufferInfo.offset = 0;
    bufferInfo.range = range;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].skinSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    write.pBufferInfo = &bufferInfo;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    return true;
}

void VulkanDescriptors::writeScreenOcclusion(
    uint32_t frame,
    VkImageView occlusion,
    VkImageView bent,
    VkImageView lightingMask,
    VkImageView contactSrc)
{
    if (!m_device || frame >= kMaxFrames || !m_frames[frame].debugSet || !m_debugSampler)
    {
        return;
    }

    const VkImageView views[] = {lightingMask, occlusion, bent, contactSrc};
    const uint32_t bindings[] = {4, 7, 8, 9};
    VkDescriptorImageInfo images[4]{};
    VkWriteDescriptorSet writes[4]{};
    uint32_t count = 0;
    for (int i = 0; i < 4; ++i)
    {
        if (!views[i])
        {
            continue;
        }
        images[count].sampler = m_debugSampler;
        images[count].imageView = views[i];
        images[count].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[count].dstSet = m_frames[frame].debugSet;
        writes[count].dstBinding = bindings[i];
        writes[count].descriptorCount = 1;
        writes[count].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[count].pImageInfo = &images[count];
        ++count;
    }
    if (count > 0)
    {
        vkUpdateDescriptorSets(m_device->device(), count, writes, 0, nullptr);
    }
}

void VulkanDescriptors::writeGBuffer(const VulkanDeferredTargets& targets)
{
    {
        // The targets were made again: a soft particle set's depth view is gone, and a new
        // one may come back with the same handle. Each set is written again at its next use.
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        for (auto& cache : m_softParticles)
        {
            for (auto& entry : cache)
            {
                entry.second.views = {};
            }
        }
    }
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        Frame& frame = m_frames[i];
        if (!frame.debugSet || !frame.hdrSet || !targets.albedo(i))
        {
            continue;
        }

        VkDescriptorImageInfo images[3]{};
        images[0].sampler = m_debugSampler;
        images[0].imageView = targets.albedoView(i);
        images[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        images[1] = images[0];
        images[1].imageView = targets.normalView(i);
        images[2] = images[0];
        // Plain D32. The camera image is attached as stencil during lighting.
        images[2].imageView = targets.depthSampleView(i);

        VkWriteDescriptorSet writes[3]{};
        for (int b = 0; b < 3; ++b)
        {
            writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[b].dstSet = frame.debugSet;
            writes[b].dstBinding = static_cast<uint32_t>(b);
            writes[b].descriptorCount = 1;
            writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[b].pImageInfo = &images[b];
        }
        vkUpdateDescriptorSets(m_device->device(), 3, writes, 0, nullptr);

        if (targets.shadowMaskView(i))
        {
            VkDescriptorImageInfo maskImage = images[0];
            maskImage.imageView = targets.shadowMaskView(i);
            VkWriteDescriptorSet maskWrite{};
            maskWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            maskWrite.dstSet = frame.debugSet;
            maskWrite.dstBinding = 4;
            maskWrite.descriptorCount = 1;
            maskWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            maskWrite.pImageInfo = &maskImage;
            vkUpdateDescriptorSets(m_device->device(), 1, &maskWrite, 0, nullptr);
        }

        if (targets.cameraDepthView(i))
        {
            VkDescriptorImageInfo cameraImage = images[0];
            cameraImage.imageView = targets.cameraDepthView(i);
            VkWriteDescriptorSet cameraWrite{};
            cameraWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            cameraWrite.dstSet = frame.debugSet;
            cameraWrite.dstBinding = 5;
            cameraWrite.descriptorCount = 1;
            cameraWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            cameraWrite.pImageInfo = &cameraImage;
            vkUpdateDescriptorSets(m_device->device(), 1, &cameraWrite, 0, nullptr);
        }

        if (targets.normalSampleView(i))
        {
            VkDescriptorImageInfo normalImage = images[0];
            normalImage.imageView = targets.normalSampleView(i);
            VkWriteDescriptorSet normalWrite{};
            normalWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            normalWrite.dstSet = frame.debugSet;
            normalWrite.dstBinding = 6;
            normalWrite.descriptorCount = 1;
            normalWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            normalWrite.pImageInfo = &normalImage;
            vkUpdateDescriptorSets(m_device->device(), 1, &normalWrite, 0, nullptr);
        }

        VkDescriptorImageInfo hdrImage{};
        hdrImage.sampler = m_debugSampler;
        hdrImage.imageView = targets.hdrView(i);
        hdrImage.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet hdrWrite{};
        hdrWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        hdrWrite.dstSet = frame.hdrSet;
        hdrWrite.dstBinding = 0;
        hdrWrite.descriptorCount = 1;
        hdrWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        hdrWrite.pImageInfo = &hdrImage;
        vkUpdateDescriptorSets(m_device->device(), 1, &hdrWrite, 0, nullptr);
        if (targets.halfColorView(i))
        {
            writeHalfColor(i, targets.halfColorView(i));
        }
    }
}

VkDescriptorSet VulkanDescriptors::litBounceSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].litBounceSet;
}

void VulkanDescriptors::writeLitBounce(uint32_t frame, VkImageView litView)
{
    if (frame >= kMaxFrames || !litView || !m_frames[frame].litBounceSet || !m_debugSampler)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_debugSampler;
    image.imageView = litView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].litBounceSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::indirectIrrSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].indirectIrrSet;
}

void VulkanDescriptors::writeIndirectIrr(uint32_t frame, VkImageView view)
{
    if (frame >= kMaxFrames || !view || !m_frames[frame].indirectIrrSet || !m_bloomSampler)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_bloomSampler;
    image.imageView = view;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].indirectIrrSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::shaftsSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].shaftsSet;
}

void VulkanDescriptors::writeShafts(uint32_t frame, VkImageView view)
{
    if (frame >= kMaxFrames || !view || !m_frames[frame].shaftsSet || !m_bloomSampler)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_bloomSampler;
    image.imageView = view;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].shaftsSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::indirectHistSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].indirectHistSet;
}

void VulkanDescriptors::writeIndirectHist(uint32_t frame, VkImageView view)
{
    if (frame >= kMaxFrames || !view || !m_frames[frame].indirectHistSet || !m_debugSampler)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_debugSampler;
    image.imageView = view;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].indirectHistSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::reflectLitSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].reflectLitSet;
}

void VulkanDescriptors::writeReflectLit(uint32_t frame, VkImageView litView)
{
    if (frame >= kMaxFrames || !litView || !m_frames[frame].reflectLitSet || !m_debugSampler)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_debugSampler;
    image.imageView = litView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].reflectLitSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::skinLitSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].skinLitSet;
}

VkDescriptorSet VulkanDescriptors::exposureSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].exposureSet;
}

VkDescriptorSet VulkanDescriptors::exposureHistSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].exposureHistSet;
}

void VulkanDescriptors::writeExposure(uint32_t frame, VkImageView historyView, VkImageView currentView)
{
    if (frame >= kMaxFrames || !historyView || !currentView || !m_debugSampler ||
        !m_frames[frame].exposureSet || !m_frames[frame].exposureHistSet)
    {
        return;
    }
    VkDescriptorImageInfo images[2]{};
    images[0].sampler = m_debugSampler;
    images[0].imageView = historyView;
    images[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    images[1] = images[0];
    images[1].imageView = currentView;
    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = m_frames[frame].exposureHistSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &images[0];
    writes[1] = writes[0];
    writes[1].dstSet = m_frames[frame].exposureSet;
    writes[1].pImageInfo = &images[1];
    vkUpdateDescriptorSets(m_device->device(), 2, writes, 0, nullptr);
}

void VulkanDescriptors::writeSkyCube(uint32_t frame, VkImageView cubeView)
{
    if (!m_device || frame >= kMaxFrames || !m_frames[frame].debugSet || !m_skySampler || !cubeView)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_skySampler;
    image.imageView = cubeView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].debugSet;
    write.dstBinding = kSkyCubeBinding;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

bool VulkanDescriptors::writeGrade(VkImageView lutView)
{
    if (!lutView || !m_gradeSet || !m_uiSampler || !m_device)
    {
        return false;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_uiSampler;
    image.imageView = lutView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_gradeSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    return true;
}

void VulkanDescriptors::writeSkinLit(uint32_t frame, VkImageView litView)
{
    if (frame >= kMaxFrames || !litView || !m_frames[frame].skinLitSet || !m_debugSampler)
    {
        return;
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_debugSampler;
    image.imageView = litView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_frames[frame].skinLitSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::halfColorSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].halfColorSet;
}

void VulkanDescriptors::writeHalfColor(uint32_t frame, VkImageView colorView)
{
    if (frame >= kMaxFrames || !colorView || !m_device || !m_hdrLayout || !m_bloomSampler || !m_pool)
    {
        return;
    }
    Frame& slot = m_frames[frame];
    if (!slot.halfColorSet)
    {
        if (!allocateSet(m_hdrLayout, slot.halfColorSet, "vkAllocateDescriptorSets(halfColor)"))
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Half-res composite descriptors are missing; large particles stay full resolution");
            }
            return;
        }
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_bloomSampler;
    image.imageView = colorView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = slot.halfColorSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::aaSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].aaSet;
}

void VulkanDescriptors::writeAa(uint32_t frame, VkImageView colorView)
{
    if (frame >= kMaxFrames || !colorView || !m_device || !m_hdrLayout || !m_bloomSampler || !m_pool)
    {
        return;
    }
    Frame& slot = m_frames[frame];
    if (!slot.aaSet)
    {
        if (!allocateSet(m_hdrLayout, slot.aaSet, "vkAllocateDescriptorSets(aa)"))
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("SMAA descriptors are missing; edges stay aliased");
            }
            return;
        }
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_bloomSampler;
    image.imageView = colorView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = slot.aaSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::outlineSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].outlineSet;
}

void VulkanDescriptors::writeOutline(uint32_t frame, VkImageView colorView)
{
    if (frame >= kMaxFrames || !colorView || !m_device || !m_hdrLayout || !m_debugSampler || !m_pool)
    {
        return;
    }
    Frame& slot = m_frames[frame];
    if (!slot.outlineSet)
    {
        if (!allocateSet(m_hdrLayout, slot.outlineSet, "vkAllocateDescriptorSets(outline)"))
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Selection outline is missing");
            }
            return;
        }
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_debugSampler;
    image.imageView = colorView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = slot.outlineSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::temporalCurrentSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].temporalCurrentSet;
}

VkDescriptorSet VulkanDescriptors::temporalHistorySet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].temporalHistorySet;
}

VkDescriptorSet VulkanDescriptors::temporalDepthSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].temporalDepthSet;
}

VkDescriptorSet VulkanDescriptors::temporalVelocitySet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].temporalVelocitySet;
}

void VulkanDescriptors::writeTemporal(
    uint32_t frame,
    VkImageView currentView,
    VkImageView historyView,
    VkImageView depthView,
    VkImageView velocityView,
    bool linearHistory)
{
    if (frame >= kMaxFrames || !currentView || !historyView || !depthView || !velocityView || !m_device ||
        !m_hdrLayout || !m_debugSampler || !m_pool || (linearHistory && !m_bloomSampler))
    {
        return;
    }
    Frame& slot = m_frames[frame];
    VkDescriptorSet* sets[4] = {
        &slot.temporalCurrentSet, &slot.temporalHistorySet, &slot.temporalDepthSet, &slot.temporalVelocitySet};
    const VkImageView views[4] = {currentView, historyView, depthView, velocityView};
    for (int i = 0; i < 4; ++i)
    {
        if (!*sets[i])
        {
            if (!allocateSet(m_hdrLayout, *sets[i], "vkAllocateDescriptorSets(temporal)"))
            {
                static bool logged = false;
                if (!logged)
                {
                    logged = true;
                    logError("Temporal resolve descriptors are missing; the frame stays spatial");
                }
                return;
            }
        }
        VkDescriptorImageInfo image{};
        image.sampler = (i == 1 && linearHistory) ? m_bloomSampler : m_debugSampler;
        image.imageView = views[i];
        image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = *sets[i];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    }
}

VkDescriptorSet VulkanDescriptors::blurVelocitySet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].blurVelocitySet;
}

VkDescriptorSet VulkanDescriptors::blurColorSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].blurColorSet;
}

void VulkanDescriptors::writeBlur(uint32_t frame, VkImageView velocityView, VkImageView colorView)
{
    if (frame >= kMaxFrames || !velocityView || !colorView || !m_device || !m_hdrLayout || !m_debugSampler || !m_pool)
    {
        return;
    }
    Frame& slot = m_frames[frame];
    VkDescriptorSet* sets[2] = {&slot.blurVelocitySet, &slot.blurColorSet};
    const VkImageView views[2] = {velocityView, colorView};
    for (int i = 0; i < 2; ++i)
    {
        if (!*sets[i])
        {
            if (!allocateSet(m_hdrLayout, *sets[i], "vkAllocateDescriptorSets(blur)"))
            {
                return;
            }
        }
        VkDescriptorImageInfo image{};
        image.sampler = m_debugSampler;
        image.imageView = views[i];
        image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = *sets[i];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    }
}

VkDescriptorSet VulkanDescriptors::dofSourceSet(uint32_t frame) const
{
    return frame < kMaxFrames ? m_frames[frame].dofSourceSet : VK_NULL_HANDLE;
}

VkDescriptorSet VulkanDescriptors::dofDepthSet(uint32_t frame) const
{
    return frame < kMaxFrames ? m_frames[frame].dofDepthSet : VK_NULL_HANDLE;
}

VkDescriptorSet VulkanDescriptors::dofColorSet(uint32_t frame) const
{
    return frame < kMaxFrames ? m_frames[frame].dofColorSet : VK_NULL_HANDLE;
}

void VulkanDescriptors::writeDof(uint32_t frame, VkImageView sourceView, VkImageView depthView, VkImageView colorView)
{
    if (frame >= kMaxFrames || !sourceView || !depthView || !colorView || !m_device || !m_hdrLayout ||
        !m_debugSampler || !m_pool)
    {
        return;
    }
    Frame& slot = m_frames[frame];
    VkDescriptorSet* sets[3] = {&slot.dofSourceSet, &slot.dofDepthSet, &slot.dofColorSet};
    const VkImageView views[3] = {sourceView, depthView, colorView};
    // The taps of the blur fall between texels of the picture: it is read with a linear
    // filter. The depth is read texel by texel, and so is the result.
    const VkSampler samplers[3] = {m_uiSampler ? m_uiSampler : m_debugSampler, m_debugSampler, m_debugSampler};
    for (int i = 0; i < 3; ++i)
    {
        if (!*sets[i])
        {
            if (!allocateSet(m_hdrLayout, *sets[i], "vkAllocateDescriptorSets(depth of field)"))
            {
                return;
            }
        }
        VkDescriptorImageInfo image{};
        image.sampler = samplers[i];
        image.imageView = views[i];
        image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = *sets[i];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
    }
}

VkDescriptorSet VulkanDescriptors::overdrawSet(uint32_t frame) const
{
    if (frame >= kMaxFrames)
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].overdrawSet;
}

void VulkanDescriptors::writeOverdraw(uint32_t frame, VkImageView colorView)
{
    if (frame >= kMaxFrames || !colorView || !m_device || !m_hdrLayout || !m_debugSampler || !m_pool)
    {
        return;
    }
    Frame& slot = m_frames[frame];
    if (!slot.overdrawSet)
    {
        if (!allocateSet(m_hdrLayout, slot.overdrawSet, "vkAllocateDescriptorSets(overdraw)"))
        {
            return;
        }
    }
    VkDescriptorImageInfo image{};
    image.sampler = m_debugSampler;
    image.imageView = colorView;
    image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = slot.overdrawSet;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
}

VkDescriptorSet VulkanDescriptors::halfEffectSet(
    uint32_t frame,
    uint32_t slot,
    Texture* albedo,
    VkImageView sceneView,
    VkImageView minMaxView,
    Texture* second)
{
    if (frame >= kMaxFrames || slot >= kHalfEffectSets || !m_device || !m_materialLayout || !m_pool)
    {
        return VK_NULL_HANDLE;
    }
    VulkanGpuTexture* albedoGpu = asVk(albedo);
    if (!albedoGpu || !albedoGpu->view() || !minMaxView)
    {
        return VK_NULL_HANDLE;
    }
    if (!sceneView)
    {
        sceneView = minMaxView;
    }
    Frame& frameSlot = m_frames[frame];
    if (!frameSlot.halfEffectSets[slot])
    {
        if (!allocateSet(m_materialLayout, frameSlot.halfEffectSets[slot], "vkAllocateDescriptorSets(halfEffect)"))
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Half-res particle descriptors are missing; large particles stay full resolution");
            }
            return VK_NULL_HANDLE;
        }
    }
    VkDescriptorSet set = frameSlot.halfEffectSets[slot];
    VkDescriptorImageInfo images[kMaterialBindings]{};
    VkWriteDescriptorSet writes[kMaterialBindings]{};
    // Binding 4, the face mask of the material layout, is not read here: the albedo fills it.
    // Binding 3 is a card's second texture (particle_half.frag), filled and not read without one.
    VulkanGpuTexture* secondGpu = second ? asVk(second) : nullptr;
    const bool haveSecond = secondGpu && secondGpu->view();
    const VkImageView secondView = haveSecond ? secondGpu->view() : minMaxView;
    VkImageView views[] = {albedoGpu->view(), sceneView, minMaxView, secondView, albedoGpu->view()};
    // A crisp sprite is ClampNearest. The world sampler would soften it once the
    // quad is large enough to draw in this half-res pass.
    const VkSampler albedoSampler =
        albedoGpu->sampler() == GpuSamplerMode::ClampNearest && m_pixelSampler ? m_pixelSampler : m_sampler;
    VkSampler samplers[] = {
        albedoSampler, m_uiSampler, m_debugSampler, haveSecond ? m_sampler : m_debugSampler, albedoSampler};
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        images[b].sampler = samplers[b];
        images[b].imageView = views[b];
        images[b].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = set;
        writes[b].dstBinding = static_cast<uint32_t>(b);
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &images[b];
    }
    vkUpdateDescriptorSets(m_device->device(), kMaterialBindings, writes, 0, nullptr);
    return set;
}

void VulkanDescriptors::writeBloom(const VulkanDeferredTargets& targets)
{
    if (!m_bloomSampler)
    {
        return;
    }
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        Frame& frame = m_frames[i];
        if (!frame.bloomHdrSampleSet || !targets.hdr(i))
        {
            continue;
        }
        VkDescriptorImageInfo hdrImage{};
        hdrImage.sampler = m_bloomSampler;
        hdrImage.imageView = targets.hdrView(i);
        hdrImage.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet hdrWrite{};
        hdrWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        hdrWrite.dstSet = frame.bloomHdrSampleSet;
        hdrWrite.dstBinding = 0;
        hdrWrite.descriptorCount = 1;
        hdrWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        hdrWrite.pImageInfo = &hdrImage;
        vkUpdateDescriptorSets(m_device->device(), 1, &hdrWrite, 0, nullptr);

        for (uint32_t level = 0; level < static_cast<uint32_t>(bloom::kLevels); ++level)
        {
            if (!frame.bloomMipSets[level] || !targets.bloom(i, level))
            {
                continue;
            }
            VkDescriptorImageInfo mipImage{};
            mipImage.sampler = m_bloomSampler;
            mipImage.imageView = targets.bloomView(i, level);
            mipImage.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkWriteDescriptorSet mipWrite{};
            mipWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            mipWrite.dstSet = frame.bloomMipSets[level];
            mipWrite.dstBinding = 0;
            mipWrite.descriptorCount = 1;
            mipWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            mipWrite.pImageInfo = &mipImage;
            vkUpdateDescriptorSets(m_device->device(), 1, &mipWrite, 0, nullptr);
        }
    }
}

VkDescriptorSet VulkanDescriptors::bloomMipSet(uint32_t frame, uint32_t level) const
{
    if (frame >= kMaxFrames || level >= static_cast<uint32_t>(bloom::kLevels))
    {
        return VK_NULL_HANDLE;
    }
    return m_frames[frame].bloomMipSets[level];
}

void VulkanDescriptors::writeShadow(VkImageView shadowAtlasView)
{
    if (!shadowAtlasView || !m_shadowSampler)
    {
        return;
    }
    for (uint32_t i = 0; i < kMaxFrames; ++i)
    {
        Frame& frame = m_frames[i];
        if (!frame.debugSet)
        {
            continue;
        }
        VkDescriptorImageInfo image{};
        image.sampler = m_shadowSampler;
        image.imageView = shadowAtlasView;
        image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = frame.debugSet;
        write.dstBinding = 3;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vkUpdateDescriptorSets(m_device->device(), 1, &write, 0, nullptr);
        if (m_debugSampler)
        {
            // The same image with no compare: the stored depth, for the search of the
            // sun's occluders in the shadow mask pass.
            VkDescriptorImageInfo depth = image;
            depth.sampler = m_debugSampler;
            VkWriteDescriptorSet depthWrite = write;
            depthWrite.dstBinding = 10;
            depthWrite.pImageInfo = &depth;
            vkUpdateDescriptorSets(m_device->device(), 1, &depthWrite, 0, nullptr);
        }
    }
}

VkDescriptorSet VulkanDescriptors::refreshMaterialSet(
    std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash>& cache,
    const MaterialKey& key,
    VulkanGpuTexture* const gpus[kMaterialBindings],
    const VkSampler samplers[kMaterialBindings])
{
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        if (!gpus[b] || !gpus[b]->view() || !samplers[b])
        {
            return VK_NULL_HANDLE;
        }
    }

    auto cached = cache.find(key);
    const bool haveSet = cached != cache.end() && cached->second.set != VK_NULL_HANDLE;
    if (haveSet)
    {
        bool same = true;
        for (int b = 0; b < kMaterialBindings; ++b)
        {
            if (cached->second.views[b] != gpus[b]->view())
            {
                same = false;
                break;
            }
        }
        if (same)
        {
            return cached->second.set;
        }
    }

    VkDescriptorSet set = haveSet ? cached->second.set : VK_NULL_HANDLE;
    // A rewritten set stays in the pool that allocated it.
    VkDescriptorPool pool = haveSet ? cached->second.pool : VK_NULL_HANDLE;
    if (!set)
    {
        if (!allocateSet(m_materialLayout, set, "vkAllocateDescriptorSets(material)"))
        {
            return VK_NULL_HANDLE;
        }
        pool = m_pool;
    }

    VkDescriptorImageInfo images[kMaterialBindings]{};
    VkWriteDescriptorSet writes[kMaterialBindings]{};
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        images[b].sampler = samplers[b];
        images[b].imageView = gpus[b]->view();
        images[b].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = set;
        writes[b].dstBinding = static_cast<uint32_t>(b);
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &images[b];
    }
    vkUpdateDescriptorSets(m_device->device(), kMaterialBindings, writes, 0, nullptr);

    CachedMaterial entry;
    entry.set = set;
    entry.pool = pool;
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        entry.views[b] = gpus[b]->view();
    }
    if (haveSet)
    {
        cached->second = entry;
    }
    else
    {
        cache.emplace(key, entry);
    }
    return set;
}

VkDescriptorSet VulkanDescriptors::materialSet(
    Texture* albedo,
    Texture* normal,
    Texture* metallic,
    Texture* roughness,
    Texture* faceMask)
{
    // Always REPEAT+mip via m_sampler. UI ClampLinear textures must use uiMaterialSet.
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    VulkanGpuTexture* gpus[kMaterialBindings] = {
        asVk(albedo), asVk(normal), asVk(metallic), asVk(roughness), asVk(faceMask ? faceMask : albedo)};
    const VkSampler samplers[kMaterialBindings] = {m_sampler, m_sampler, m_sampler, m_sampler, m_sampler};
    return refreshMaterialSet(m_materials, MaterialKey{albedo, normal, metallic, roughness, faceMask}, gpus, samplers);
}

VkDescriptorSet VulkanDescriptors::uiMaterialSet(
    Texture* albedo,
    Texture* normal,
    Texture* metallic,
    Texture* roughness)
{
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    VulkanGpuTexture* gpus[kMaterialBindings] = {asVk(albedo), asVk(normal), asVk(metallic), asVk(roughness), asVk(albedo)};
    const VkSampler samplers[kMaterialBindings] = {m_uiSampler, m_uiSampler, m_uiSampler, m_uiSampler, m_uiSampler};
    return refreshMaterialSet(m_uiMaterials, MaterialKey{albedo, normal, metallic, roughness}, gpus, samplers);
}

VkDescriptorSet VulkanDescriptors::pixelMaterialSet(
    Texture* albedo,
    Texture* normal,
    Texture* metallic,
    Texture* roughness)
{
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    VulkanGpuTexture* gpus[kMaterialBindings] = {asVk(albedo), asVk(normal), asVk(metallic), asVk(roughness), asVk(albedo)};
    const VkSampler samplers[kMaterialBindings] = {
        m_pixelSampler, m_pixelSampler, m_pixelSampler, m_pixelSampler, m_pixelSampler};
    return refreshMaterialSet(m_pixelMaterials, MaterialKey{albedo, normal, metallic, roughness}, gpus, samplers);
}

VkDescriptorSet VulkanDescriptors::distortionSet(Texture* albedo, Texture* scene)
{
    // Separate from materialSet: binding 1 uses the clamp sampler, not REPEAT.
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    VulkanGpuTexture* sceneGpu = asVk(scene);
    VulkanGpuTexture* gpus[kMaterialBindings] = {asVk(albedo), sceneGpu, sceneGpu, sceneGpu, sceneGpu};
    const VkSampler samplers[kMaterialBindings] = {m_sampler, m_uiSampler, m_uiSampler, m_uiSampler, m_uiSampler};
    return refreshMaterialSet(m_distortion, MaterialKey{albedo, scene, scene, scene}, gpus, samplers);
}

VkDescriptorSet VulkanDescriptors::softParticleSet(
    uint32_t frame,
    Texture* albedo,
    VkImageView depth,
    Texture* second)
{
    VulkanGpuTexture* albedoGpu = asVk(albedo);
    VulkanGpuTexture* secondGpu = second ? asVk(second) : nullptr;
    if (frame >= kMaxFrames || !m_device || !m_materialLayout || !albedoGpu || !albedoGpu->view() ||
        !m_debugSampler || (!depth && !second) || (second && (!secondGpu || !secondGpu->view())))
    {
        return VK_NULL_HANDLE;
    }
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    // Bindings 2 and 4 of the material layout are filled and not read, and so are 1 and 3
    // of a card without the fade or without a second texture.
    const VkImageView depthView = depth ? depth : albedoGpu->view();
    const VkImageView secondView = secondGpu ? secondGpu->view() : albedoGpu->view();
    const VkImageView views[kMaterialBindings] = {
        albedoGpu->view(), depthView, depthView, secondView, albedoGpu->view()};
    auto& cache = m_softParticles[frame];
    const SoftParticleKey key{albedo, second, depth != VK_NULL_HANDLE};
    auto cached = cache.find(key);
    const bool haveSet = cached != cache.end() && cached->second.set != VK_NULL_HANDLE;
    if (haveSet)
    {
        bool same = true;
        for (int b = 0; b < kMaterialBindings; ++b)
        {
            same = same && cached->second.views[b] == views[b];
        }
        if (same)
        {
            return cached->second.set;
        }
    }
    VkDescriptorSet set = haveSet ? cached->second.set : VK_NULL_HANDLE;
    VkDescriptorPool pool = haveSet ? cached->second.pool : VK_NULL_HANDLE;
    if (!set)
    {
        if (!allocateSet(m_materialLayout, set, "vkAllocateDescriptorSets(softParticle)"))
        {
            return VK_NULL_HANDLE;
        }
        pool = m_pool;
    }
    // A crisp sprite keeps its nearest sampler, as in the half-res pass.
    const VkSampler albedoSampler =
        albedoGpu->sampler() == GpuSamplerMode::ClampNearest && m_pixelSampler ? m_pixelSampler : m_sampler;
    // The second texture repeats: it is the one that scrolls.
    const VkSampler samplers[kMaterialBindings] = {
        albedoSampler, m_debugSampler, m_debugSampler, m_sampler, albedoSampler};
    VkDescriptorImageInfo images[kMaterialBindings]{};
    VkWriteDescriptorSet writes[kMaterialBindings]{};
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        images[b].sampler = samplers[b];
        images[b].imageView = views[b];
        images[b].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = set;
        writes[b].dstBinding = static_cast<uint32_t>(b);
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &images[b];
    }
    vkUpdateDescriptorSets(m_device->device(), kMaterialBindings, writes, 0, nullptr);
    CachedMaterial entry;
    entry.set = set;
    entry.pool = pool;
    for (int b = 0; b < kMaterialBindings; ++b)
    {
        entry.views[b] = views[b];
    }
    cache[key] = entry;
    return set;
}

void VulkanDescriptors::retireSet(VkDescriptorSet set, VkDescriptorPool pool, uint32_t frameBin)
{
    if (set == VK_NULL_HANDLE || pool == VK_NULL_HANDLE || frameBin >= kMaxFrames)
    {
        return;
    }
    m_retiredSets[frameBin].push_back(RetiredSet{set, pool});
}

void VulkanDescriptors::dropTexture(Texture* texture, uint32_t frameBin)
{
    if (!texture)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_cacheMutex);
    auto dropCache = [&](std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash>& cache) {
        for (auto it = cache.begin(); it != cache.end();)
        {
            if (it->first.albedo == texture || it->first.normal == texture ||
                it->first.metallic == texture || it->first.roughness == texture ||
                it->first.faceMask == texture)
            {
                retireSet(it->second.set, it->second.pool, frameBin);
                it = cache.erase(it);
            }
            else
            {
                ++it;
            }
        }
    };
    dropCache(m_materials);
    dropCache(m_uiMaterials);
    dropCache(m_pixelMaterials);
    dropCache(m_distortion);
    for (auto& cache : m_softParticles)
    {
        for (auto entry = cache.begin(); entry != cache.end();)
        {
            if (std::get<0>(entry->first) == texture || std::get<1>(entry->first) == texture)
            {
                retireSet(entry->second.set, entry->second.pool, frameBin);
                entry = cache.erase(entry);
            }
            else
            {
                ++entry;
            }
        }
    }
}

void VulkanDescriptors::recycleFrame(uint32_t frameBin)
{
    if (frameBin >= kMaxFrames || !m_device || !m_device->device())
    {
        return;
    }
    std::vector<RetiredSet> retired;
    {
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        retired.swap(m_retiredSets[frameBin]);
    }
    if (retired.empty())
    {
        return;
    }
    // Each set is freed from the pool that allocated it.
    std::unordered_map<VkDescriptorPool, std::vector<VkDescriptorSet>> byPool;
    for (const RetiredSet& item : retired)
    {
        if (item.set == VK_NULL_HANDLE || item.pool == VK_NULL_HANDLE)
        {
            continue;
        }
        byPool[item.pool].push_back(item.set);
    }
    std::vector<RetiredSet> failed;
    for (const auto& entry : byPool)
    {
        const VkResult result = vkFreeDescriptorSets(
            m_device->device(),
            entry.first,
            static_cast<uint32_t>(entry.second.size()),
            entry.second.data());
        if (result != VK_SUCCESS)
        {
            logError("vkFreeDescriptorSets(material) failed (VkResult %d)", static_cast<int>(result));
            for (VkDescriptorSet set : entry.second)
            {
                failed.push_back(RetiredSet{set, entry.first});
            }
        }
    }
    if (!failed.empty())
    {
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        auto& bin = m_retiredSets[frameBin];
        bin.insert(bin.end(), failed.begin(), failed.end());
    }
}

void VulkanDescriptors::destroy()
{
    {
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        m_materials.clear();
        m_uiMaterials.clear();
        m_pixelMaterials.clear();
        m_distortion.clear();
        for (auto& cache : m_softParticles)
        {
            cache.clear();
        }
        for (auto& bin : m_retiredSets)
        {
            bin.clear();
        }
    }
    m_frames = {};
    m_gradeSet = VK_NULL_HANDLE;

    if (!m_device || !m_device->device())
    {
        m_pools.clear();
        m_pool = VK_NULL_HANDLE;
        m_device = nullptr;
        return;
    }

    const VkDevice device = m_device->device();
    if (m_shadowSampler)
    {
        vkDestroySampler(device, m_shadowSampler, nullptr);
        m_shadowSampler = VK_NULL_HANDLE;
    }
    if (m_skySampler)
    {
        vkDestroySampler(device, m_skySampler, nullptr);
        m_skySampler = VK_NULL_HANDLE;
    }
    if (m_bloomSampler)
    {
        vkDestroySampler(device, m_bloomSampler, nullptr);
        m_bloomSampler = VK_NULL_HANDLE;
    }
    if (m_debugSampler)
    {
        vkDestroySampler(device, m_debugSampler, nullptr);
        m_debugSampler = VK_NULL_HANDLE;
    }
    if (m_uiSampler)
    {
        vkDestroySampler(device, m_uiSampler, nullptr);
        m_uiSampler = VK_NULL_HANDLE;
    }
    if (m_pixelSampler)
    {
        vkDestroySampler(device, m_pixelSampler, nullptr);
        m_pixelSampler = VK_NULL_HANDLE;
    }
    if (m_sampler)
    {
        vkDestroySampler(device, m_sampler, nullptr);
        m_sampler = VK_NULL_HANDLE;
    }
    for (VkDescriptorPool pool : m_pools)
    {
        if (pool)
        {
            vkDestroyDescriptorPool(device, pool, nullptr);
        }
    }
    m_pools.clear();
    m_pool = VK_NULL_HANDLE;
    if (m_hdrLayout)
    {
        vkDestroyDescriptorSetLayout(device, m_hdrLayout, nullptr);
        m_hdrLayout = VK_NULL_HANDLE;
    }
    if (m_debugLayout)
    {
        vkDestroyDescriptorSetLayout(device, m_debugLayout, nullptr);
        m_debugLayout = VK_NULL_HANDLE;
    }
    if (m_materialLayout)
    {
        vkDestroyDescriptorSetLayout(device, m_materialLayout, nullptr);
        m_materialLayout = VK_NULL_HANDLE;
    }
    if (m_skinLayout)
    {
        vkDestroyDescriptorSetLayout(device, m_skinLayout, nullptr);
        m_skinLayout = VK_NULL_HANDLE;
    }
    if (m_frameLayout)
    {
        vkDestroyDescriptorSetLayout(device, m_frameLayout, nullptr);
        m_frameLayout = VK_NULL_HANDLE;
    }
    m_device = nullptr;
}

} // namespace mh
