#include "Render/Vulkan/VulkanLiquidSurface.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Platform.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace mh
{

VkShaderModule VulkanLiquidSurface::loadShader(const char* file)
{
    const auto path = executableDir() / "shaders" / "vulkan" / file;
    mh::files::Stream in(path);
    in.seekg(0, std::ios::end);
    if (!in)
    {
        logError("Liquid surface shader missing: %s", pathToUtf8(path).c_str());
        return VK_NULL_HANDLE;
    }
    const std::streamsize size = in.tellg();
    if (size <= 0 || size % 4 != 0)
    {
        return VK_NULL_HANDLE;
    }
    std::vector<std::uint32_t> code(static_cast<std::size_t>(size) / 4);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(code.data()), size);
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = static_cast<std::size_t>(size);
    info.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    if (!vkCheck(vkCreateShaderModule(m_device->device(), &info, nullptr, &module), "vkCreateShaderModule(liquid)"))
    {
        return VK_NULL_HANDLE;
    }
    return module;
}

bool VulkanLiquidSurface::create(
    VulkanDevice& device, VkRenderPass transparentPass, VkRenderPass shadowPass, std::uint32_t frameSlots)
{
    destroy();
    m_device = &device;
    if (!device.device() || !transparentPass || !shadowPass || frameSlots == 0)
    {
        return false;
    }
    const VkDevice vk = device.device();
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device.physicalDevice(), &props);
    const std::uint32_t align =
        std::max<std::uint32_t>(16, static_cast<std::uint32_t>(props.limits.minUniformBufferOffsetAlignment));
    m_stride = (static_cast<std::uint32_t>(sizeof(LiquidSurfaceBlock)) + align - 1) / align * align;
    m_shadowStride = (static_cast<std::uint32_t>(sizeof(LiquidShadowBlock)) + align - 1) / align * align;

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.maxLod = 0.f;
    if (!vkCheck(vkCreateSampler(vk, &sampler, nullptr, &m_linear), "vkCreateSampler(liquid linear)"))
    {
        return false;
    }
    // Depth is compared texel by texel.
    sampler.magFilter = VK_FILTER_NEAREST;
    sampler.minFilter = VK_FILTER_NEAREST;
    if (!vkCheck(vkCreateSampler(vk, &sampler, nullptr, &m_nearest), "vkCreateSampler(liquid nearest)"))
    {
        return false;
    }

    // The parameters, the picture, the depth, the grid, the shadow maps, the fog's picture.
    VkDescriptorSetLayoutBinding bindings[6]{};
    const VkDescriptorType types[6] = {
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
    for (std::uint32_t i = 0; i < 6; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType = types[i];
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 6;
    layoutInfo.pBindings = bindings;
    if (!vkCheck(vkCreateDescriptorSetLayout(vk, &layoutInfo, nullptr, &m_setLayout), "vkCreateDescriptorSetLayout(liquid)"))
    {
        return false;
    }

    // The shadow of a granular liquid: its block, one of many in a buffer, and the grid.
    VkDescriptorSetLayoutBinding shadowBindings[2]{};
    shadowBindings[0].binding = 0;
    shadowBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    shadowBindings[0].descriptorCount = 1;
    shadowBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    shadowBindings[1].binding = 1;
    shadowBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    shadowBindings[1].descriptorCount = 1;
    shadowBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo shadowLayoutInfo{};
    shadowLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    shadowLayoutInfo.bindingCount = 2;
    shadowLayoutInfo.pBindings = shadowBindings;
    if (!vkCheck(
            vkCreateDescriptorSetLayout(vk, &shadowLayoutInfo, nullptr, &m_shadowSetLayout),
            "vkCreateDescriptorSetLayout(liquid shadow)"))
    {
        return false;
    }

    const std::uint32_t sets = frameSlots * kMaxDraws;
    const VkDescriptorPoolSize sizes[4] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, sets},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * 4},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets * 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, sets}};
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = sets * 2;
    poolInfo.poolSizeCount = 4;
    poolInfo.pPoolSizes = sizes;
    if (!vkCheck(vkCreateDescriptorPool(vk, &poolInfo, nullptr, &m_pool), "vkCreateDescriptorPool(liquid)"))
    {
        return false;
    }

    m_slots.resize(frameSlots);
    for (Slot& slot : m_slots)
    {
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = static_cast<VkDeviceSize>(m_stride) * kMaxDraws;
        info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
        allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo made{};
        if (vmaCreateBuffer(device.allocator(), &info, &allocation, &slot.blocks, &slot.allocation, &made) != VK_SUCCESS ||
            !made.pMappedData)
        {
            logError("Liquid surface: no memory for its parameters");
            return false;
        }
        slot.mapped = made.pMappedData;
        VkDescriptorSetLayout layouts[kMaxDraws];
        std::fill(std::begin(layouts), std::end(layouts), m_setLayout);
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = m_pool;
        alloc.descriptorSetCount = kMaxDraws;
        alloc.pSetLayouts = layouts;
        if (!vkCheck(vkAllocateDescriptorSets(vk, &alloc, slot.sets), "vkAllocateDescriptorSets(liquid)"))
        {
            return false;
        }

        info.size = static_cast<VkDeviceSize>(m_shadowStride) * kMaxShadowCasts;
        made = VmaAllocationInfo{};
        if (vmaCreateBuffer(device.allocator(), &info, &allocation, &slot.shadowBlocks, &slot.shadowAllocation, &made) !=
                VK_SUCCESS ||
            !made.pMappedData)
        {
            logError("Liquid surface: no memory for the parameters of its shadows");
            return false;
        }
        slot.shadowMapped = made.pMappedData;
        std::fill(std::begin(layouts), std::end(layouts), m_shadowSetLayout);
        if (!vkCheck(vkAllocateDescriptorSets(vk, &alloc, slot.shadowSets), "vkAllocateDescriptorSets(liquid shadow)"))
        {
            return false;
        }
    }

    VkPipelineLayoutCreateInfo shadowPipelineLayout{};
    shadowPipelineLayout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    shadowPipelineLayout.setLayoutCount = 1;
    shadowPipelineLayout.pSetLayouts = &m_shadowSetLayout;
    if (!vkCheck(
            vkCreatePipelineLayout(vk, &shadowPipelineLayout, nullptr, &m_shadowLayout),
            "vkCreatePipelineLayout(liquid shadow)"))
    {
        return false;
    }

    VkPipelineLayoutCreateInfo pipelineLayout{};
    pipelineLayout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayout.setLayoutCount = 1;
    pipelineLayout.pSetLayouts = &m_setLayout;
    if (!vkCheck(vkCreatePipelineLayout(vk, &pipelineLayout, nullptr, &m_layout), "vkCreatePipelineLayout(liquid)"))
    {
        return false;
    }

    const VkShaderModule vert = loadShader("half_composite.vert.spv");
    const VkShaderModule frag = loadShader("liquid_surface.frag.spv");
    const VkShaderModule shadowFrag = loadShader("liquid_shadow.frag.spv");
    bool ok = vert && frag && shadowFrag;
    if (ok)
    {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vert;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = frag;
        stages[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
        inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{};
        viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo msaa{};
        msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        // No depth test: the shader stops its ray at the scene by itself.
        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        // The HDR alpha keeps what the lighting pass wrote there.
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        VkPipelineColorBlendStateCreateInfo blendState{};
        blendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blendState.attachmentCount = 1;
        blendState.pAttachments = &blend;
        const VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamics;
        VkGraphicsPipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &vertexInput;
        info.pInputAssemblyState = &inputAssembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &msaa;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &blendState;
        info.pDynamicState = &dynamic;
        info.layout = m_layout;
        info.renderPass = transparentPass;
        info.subpass = 0;
        ok = vkCheck(
            vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_pipeline),
            "vkCreateGraphicsPipelines(liquid)");
        if (ok)
        {
            // The shadow: depth alone, the nearer kept, written by the shader.
            stages[1].module = shadowFrag;
            depth.depthTestEnable = VK_TRUE;
            depth.depthWriteEnable = VK_TRUE;
            depth.depthCompareOp = VK_COMPARE_OP_LESS;
            blendState.attachmentCount = 0;
            blendState.pAttachments = nullptr;
            info.layout = m_shadowLayout;
            info.renderPass = shadowPass;
            ok = vkCheck(
                vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_shadowPipeline),
                "vkCreateGraphicsPipelines(liquid shadow)");
        }
    }
    for (VkShaderModule module : {vert, frag, shadowFrag})
    {
        if (module)
        {
            vkDestroyShaderModule(vk, module, nullptr);
        }
    }
    m_ready = ok;
    return ok;
}

void VulkanLiquidSurface::destroy()
{
    if (m_device && m_device->device())
    {
        const VkDevice vk = m_device->device();
        for (Slot& slot : m_slots)
        {
            if (slot.blocks)
            {
                vmaDestroyBuffer(m_device->allocator(), slot.blocks, slot.allocation);
            }
            if (slot.shadowBlocks)
            {
                vmaDestroyBuffer(m_device->allocator(), slot.shadowBlocks, slot.shadowAllocation);
            }
        }
        if (m_pipeline)
        {
            vkDestroyPipeline(vk, m_pipeline, nullptr);
        }
        if (m_shadowPipeline)
        {
            vkDestroyPipeline(vk, m_shadowPipeline, nullptr);
        }
        if (m_shadowLayout)
        {
            vkDestroyPipelineLayout(vk, m_shadowLayout, nullptr);
        }
        if (m_layout)
        {
            vkDestroyPipelineLayout(vk, m_layout, nullptr);
        }
        if (m_pool)
        {
            vkDestroyDescriptorPool(vk, m_pool, nullptr);
        }
        if (m_setLayout)
        {
            vkDestroyDescriptorSetLayout(vk, m_setLayout, nullptr);
        }
        if (m_shadowSetLayout)
        {
            vkDestroyDescriptorSetLayout(vk, m_shadowSetLayout, nullptr);
        }
        if (m_linear)
        {
            vkDestroySampler(vk, m_linear, nullptr);
        }
        if (m_nearest)
        {
            vkDestroySampler(vk, m_nearest, nullptr);
        }
    }
    m_slots.clear();
    m_pipeline = VK_NULL_HANDLE;
    m_shadowPipeline = VK_NULL_HANDLE;
    m_shadowLayout = VK_NULL_HANDLE;
    m_shadowSetLayout = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_pool = VK_NULL_HANDLE;
    m_setLayout = VK_NULL_HANDLE;
    m_linear = VK_NULL_HANDLE;
    m_nearest = VK_NULL_HANDLE;
    m_ready = false;
}

void VulkanLiquidSurface::record(
    VkCommandBuffer commands,
    std::uint32_t slotIndex,
    VkImageView scene,
    VkImageView depth,
    VkImageView shadowAtlas,
    VkSampler shadowSampler,
    VkImageView fogPicture,
    const std::vector<Draw>& draws)
{
    if (!m_ready || !commands || !scene || !depth || !shadowAtlas || !shadowSampler || !fogPicture || slotIndex >= m_slots.size() ||
        draws.empty())
    {
        return;
    }
    Slot& slot = m_slots[slotIndex];
    const std::uint32_t count = std::min<std::uint32_t>(static_cast<std::uint32_t>(draws.size()), kMaxDraws);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const Draw& draw = draws[i];
        if (!draw.cells)
        {
            continue;
        }
        std::memcpy(static_cast<std::uint8_t*>(slot.mapped) + static_cast<std::size_t>(m_stride) * i, &draw.block, sizeof(draw.block));
        VkDescriptorBufferInfo block{};
        block.buffer = slot.blocks;
        block.offset = static_cast<VkDeviceSize>(m_stride) * i;
        block.range = sizeof(LiquidSurfaceBlock);
        VkDescriptorImageInfo sceneInfo{};
        sceneInfo.sampler = m_linear;
        sceneInfo.imageView = scene;
        sceneInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo depthInfo{};
        depthInfo.sampler = m_nearest;
        depthInfo.imageView = depth;
        depthInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorBufferInfo grid{};
        grid.buffer = draw.cells;
        grid.range = VK_WHOLE_SIZE;
        VkDescriptorImageInfo shadowInfo{};
        shadowInfo.sampler = shadowSampler;
        shadowInfo.imageView = shadowAtlas;
        shadowInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        // Read by the texel: the sampler is not what filters it.
        VkDescriptorImageInfo fogInfo{};
        fogInfo.sampler = m_nearest;
        fogInfo.imageView = fogPicture;
        fogInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet writes[6]{};
        for (std::uint32_t w = 0; w < 6; ++w)
        {
            writes[w].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[w].dstSet = slot.sets[i];
            writes[w].dstBinding = w;
            writes[w].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &block;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &sceneInfo;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].pImageInfo = &depthInfo;
        writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[3].pBufferInfo = &grid;
        writes[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[4].pImageInfo = &shadowInfo;
        writes[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[5].pImageInfo = &fogInfo;
        vkUpdateDescriptorSets(m_device->device(), 6, writes, 0, nullptr);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &slot.sets[i], 0, nullptr);
        vkCmdDraw(commands, 3, 1, 0, 0);
    }
}

void VulkanLiquidSurface::prepareShadows(std::uint32_t slotIndex, const VkBuffer* cells, std::uint32_t count)
{
    if (!m_ready || slotIndex >= m_slots.size())
    {
        return;
    }
    Slot& slot = m_slots[slotIndex];
    for (std::uint32_t i = 0; i < kMaxDraws; ++i)
    {
        slot.shadowSetReady[i] = false;
        if (i >= count || !cells || !cells[i])
        {
            continue;
        }
        VkDescriptorBufferInfo block{};
        block.buffer = slot.shadowBlocks;
        block.range = sizeof(LiquidShadowBlock);
        VkDescriptorBufferInfo grid{};
        grid.buffer = cells[i];
        grid.range = VK_WHOLE_SIZE;
        VkWriteDescriptorSet writes[2]{};
        for (std::uint32_t w = 0; w < 2; ++w)
        {
            writes[w].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[w].dstSet = slot.shadowSets[i];
            writes[w].dstBinding = w;
            writes[w].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        writes[0].pBufferInfo = &block;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &grid;
        vkUpdateDescriptorSets(m_device->device(), 2, writes, 0, nullptr);
        slot.shadowSetReady[i] = true;
    }
}

std::uint32_t VulkanLiquidSurface::writeShadowBlock(
    std::uint32_t slotIndex, std::uint32_t index, const LiquidShadowBlock& block)
{
    if (!m_ready || slotIndex >= m_slots.size() || index >= kMaxShadowCasts)
    {
        return 0;
    }
    const std::uint32_t offset = m_shadowStride * index;
    std::memcpy(static_cast<std::uint8_t*>(m_slots[slotIndex].shadowMapped) + offset, &block, sizeof(block));
    return offset;
}

void VulkanLiquidSurface::recordShadow(
    VkCommandBuffer commands,
    std::uint32_t slotIndex,
    std::uint32_t liquid,
    std::uint32_t blockOffset,
    const LiquidShadowRect& rect) const
{
    if (!m_ready || !commands || slotIndex >= m_slots.size() || liquid >= kMaxDraws ||
        !m_slots[slotIndex].shadowSetReady[liquid] || rect.width <= 0 || rect.height <= 0)
    {
        return;
    }
    VkRect2D scissor{};
    scissor.offset = {rect.x, rect.y};
    scissor.extent = {static_cast<std::uint32_t>(rect.width), static_cast<std::uint32_t>(rect.height)};
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipeline);
    vkCmdBindDescriptorSets(
        commands,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        m_shadowLayout,
        0,
        1,
        &m_slots[slotIndex].shadowSets[liquid],
        1,
        &blockOffset);
    vkCmdDraw(commands, 3, 1, 0, 0);
}

} // namespace mh
