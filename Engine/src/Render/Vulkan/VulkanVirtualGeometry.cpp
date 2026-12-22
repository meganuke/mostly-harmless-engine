#include "Render/Vulkan/VulkanVirtualGeometry.h"

#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Platform.h"
#include "MostlyHarmless/StencilLight.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>
#include <ios>

namespace mh
{

namespace
{
constexpr std::uint32_t kBuffers = 7;
}

VkShaderModule VulkanVirtualGeometry::loadShader(const char* file)
{
    const auto path = executableDir() / "shaders" / "vulkan" / file;
    mh::files::Stream in(path);
    in.seekg(0, std::ios::end);
    if (!in)
    {
        logError("Virtual geometry shader missing: %s", pathToUtf8(path).c_str());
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
    if (!vkCheck(vkCreateShaderModule(m_device->device(), &info, nullptr, &module), "vkCreateShaderModule(virtual)"))
    {
        return VK_NULL_HANDLE;
    }
    return module;
}

bool VulkanVirtualGeometry::create(
    VulkanDevice& device, VkRenderPass geometryPass, VkRenderPass motionPass, VkRenderPass overlayPass, VkRenderPass maskPass,
    VkDescriptorSetLayout materialLayout, std::uint32_t frameSlots)
{
    destroy();
    m_device = &device;
    if (!device.device() || !geometryPass || !materialLayout || frameSlots == 0)
    {
        return false;
    }
    const VkDevice vk = device.device();
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device.physicalDevice(), &props);
    m_subpixelSteps = 1 << std::min<std::uint32_t>(props.limits.subPixelPrecisionBits, 12u);

    VkDescriptorSetLayoutBinding bindings[kBuffers]{};
    for (std::uint32_t i = 0; i < kBuffers; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = kBuffers;
    layoutInfo.pBindings = bindings;
    if (!vkCheck(vkCreateDescriptorSetLayout(vk, &layoutInfo, nullptr, &m_setLayout), "vkCreateDescriptorSetLayout(virtual)"))
    {
        return false;
    }

    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, frameSlots * kBuffers};
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = frameSlots;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (!vkCheck(vkCreateDescriptorPool(vk, &poolInfo, nullptr, &m_pool), "vkCreateDescriptorPool(virtual)"))
    {
        return false;
    }
    m_sets.assign(frameSlots, VK_NULL_HANDLE);
    const std::vector<VkDescriptorSetLayout> layouts(frameSlots, m_setLayout);
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = m_pool;
    alloc.descriptorSetCount = frameSlots;
    alloc.pSetLayouts = layouts.data();
    if (!vkCheck(vkAllocateDescriptorSets(vk, &alloc, m_sets.data()), "vkAllocateDescriptorSets(virtual)"))
    {
        return false;
    }

    const VkDescriptorSetLayout setLayouts[2] = {m_setLayout, materialLayout};
    VkPushConstantRange push{};
    push.stageFlags = kPushStages;
    push.size = sizeof(Push);
    VkPipelineLayoutCreateInfo pipelineLayout{};
    pipelineLayout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayout.setLayoutCount = 2;
    pipelineLayout.pSetLayouts = setLayouts;
    pipelineLayout.pushConstantRangeCount = 1;
    pipelineLayout.pPushConstantRanges = &push;
    if (!vkCheck(vkCreatePipelineLayout(vk, &pipelineLayout, nullptr, &m_layout), "vkCreatePipelineLayout(virtual)"))
    {
        return false;
    }

    const VkShaderModule vert = loadShader("half_composite.vert.spv");
    const VkShaderModule frag = loadShader("virtual_resolve.frag.spv");
    const VkShaderModule hardwareVert = loadShader("virtual_hw.vert.spv");
    const VkShaderModule hardwareFrag = loadShader("virtual_hw.frag.spv");
    bool ok = vert && frag && hardwareVert && hardwareFrag;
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
        // The shader writes the depth the rasterizer kept: the nearer wins, as for any mesh
        // of this pass, where the nearest depth is the largest.
        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_GREATER;
        // And the stencil every mesh of this pass writes (VulkanPipelines.cpp): a lit model,
        // with the skin's bit cleared, so the skin's scatter and the lights' volumes take a
        // virtual mesh's pixels as they take a mesh's.
        depth.stencilTestEnable = VK_TRUE;
        depth.front.failOp = VK_STENCIL_OP_KEEP;
        depth.front.passOp = VK_STENCIL_OP_REPLACE;
        depth.front.depthFailOp = VK_STENCIL_OP_KEEP;
        depth.front.compareOp = VK_COMPARE_OP_ALWAYS;
        depth.front.compareMask = 0xFFu;
        depth.front.writeMask = static_cast<std::uint32_t>(kStencilModelBits | kStencilSkinBit);
        depth.front.reference = static_cast<std::uint32_t>(kStencilModelLit);
        depth.back = depth.front;
        VkPipelineColorBlendAttachmentState blend[2]{};
        for (VkPipelineColorBlendAttachmentState& target : blend)
        {
            target.colorWriteMask =
                VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        }
        VkPipelineColorBlendStateCreateInfo blendState{};
        blendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blendState.attachmentCount = 2;
        blendState.pAttachments = blend;
        // A pipeline that draws clusters has a twin with no side left out, for the materials
        // with two sides (Material::doubleSided). Made right after it, from the same state.
        VkGraphicsPipelineCreateInfo info{};
        const auto twin = [&](VkPipeline& out, const char* what) {
            raster.cullMode = VK_CULL_MODE_NONE;
            if (!vkCheck(vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &out), what))
            {
                out = VK_NULL_HANDLE;
                logError("Vulkan: virtual geometry draws one side of a material with two where the rasterizer draws it");
            }
            raster.cullMode = VK_CULL_MODE_BACK_BIT;
        };
        const VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamics;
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
        info.renderPass = geometryPass;
        info.subpass = 0;
        ok = vkCheck(
            vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_pipeline),
            "vkCreateGraphicsPipelines(virtual)");
        if (ok)
        {
            // The clusters with large triangles, as any mesh of this pass: the side that
            // faces the view, the nearer kept.
            stages[0].module = hardwareVert;
            stages[1].module = hardwareFrag;
            raster.cullMode = VK_CULL_MODE_BACK_BIT;
            depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
            ok = vkCheck(
                vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_hardware),
                "vkCreateGraphicsPipelines(virtual hardware)");
            if (ok)
            {
                twin(m_hardwareTwoSided, "vkCreateGraphicsPipelines(virtual hardware, two sides)");
            }
        }
        // The draws after the G-buffer's write no stencil.
        depth.stencilTestEnable = VK_FALSE;
        if (ok && motionPass)
        {
            // Into the motion target, over the depth the G-buffer kept: tested for equality
            // and not written. The pixels write the depth the compute programs kept, which
            // is the one the resolve wrote; the clusters are placed by the expression that
            // drew them, both invariant.
            const VkShaderModule motionFrag = loadShader("virtual_motion.frag.spv");
            const VkShaderModule motionHardwareVert = loadShader("virtual_hw_motion.vert.spv");
            const VkShaderModule motionHardwareFrag = loadShader("virtual_hw_motion.frag.spv");
            bool motionOk = motionFrag && motionHardwareVert && motionHardwareFrag;
            if (motionOk)
            {
                stages[0].module = vert;
                stages[1].module = motionFrag;
                raster.cullMode = VK_CULL_MODE_NONE;
                depth.depthWriteEnable = VK_FALSE;
                depth.depthCompareOp = VK_COMPARE_OP_EQUAL;
                blendState.attachmentCount = 1;
                info.renderPass = motionPass;
                motionOk = vkCheck(
                    vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_motion),
                    "vkCreateGraphicsPipelines(virtual motion)");
            }
            if (motionOk)
            {
                stages[0].module = motionHardwareVert;
                stages[1].module = motionHardwareFrag;
                raster.cullMode = VK_CULL_MODE_BACK_BIT;
                motionOk = vkCheck(
                    vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_motionHardware),
                    "vkCreateGraphicsPipelines(virtual hardware motion)");
                if (motionOk)
                {
                    twin(m_motionHardwareTwoSided, "vkCreateGraphicsPipelines(virtual hardware motion, two sides)");
                }
            }
            for (VkShaderModule module : {motionFrag, motionHardwareVert, motionHardwareFrag})
            {
                if (module)
                {
                    vkDestroyShaderModule(vk, module, nullptr);
                }
            }
            if (!motionOk)
            {
                logError("Vulkan: virtual geometry has no motion vectors; a virtual mesh that moves smears under temporal anti-aliasing");
            }
        }
        if (ok && (overlayPass || maskPass))
        {
            // The rasterizer's clusters again, over the depth they wrote: tested for equality
            // and not written, placed by the expression that drew them.
            const VkShaderModule overlayVert = loadShader("virtual_overlay.vert.spv");
            const VkShaderModule overlayFrag = loadShader("virtual_overlay.frag.spv");
            bool overlayOk = overlayVert && overlayFrag;
            if (overlayOk)
            {
                stages[0].module = overlayVert;
                stages[1].module = overlayFrag;
                raster.cullMode = VK_CULL_MODE_BACK_BIT;
                depth.depthWriteEnable = VK_FALSE;
                depth.depthCompareOp = VK_COMPARE_OP_EQUAL;
                blendState.attachmentCount = 1;
                if (maskPass)
                {
                    // The mask is drawn without the frame's jitter (the ring is drawn on the
                    // resolved picture) over a depth that has it, so it is brought a little
                    // nearer and passes where it is at least as near, as a mesh's mask.
                    info.renderPass = maskPass;
                    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
                    raster.depthBiasEnable = VK_TRUE;
                    raster.depthBiasConstantFactor = 16.f;
                    raster.depthBiasSlopeFactor = 2.f;
                    overlayOk = vkCheck(
                        vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_mask),
                        "vkCreateGraphicsPipelines(virtual outline mask)");
                    depth.depthCompareOp = VK_COMPARE_OP_EQUAL;
                    raster.depthBiasEnable = VK_FALSE;
                    raster.depthBiasConstantFactor = 0.f;
                    raster.depthBiasSlopeFactor = 0.f;
                }
                if (overlayOk && overlayPass)
                {
                    // Added to the picture, as a mesh's highlight is.
                    blend[0].blendEnable = VK_TRUE;
                    blend[0].srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                    blend[0].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
                    blend[0].colorBlendOp = VK_BLEND_OP_ADD;
                    blend[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                    blend[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                    blend[0].alphaBlendOp = VK_BLEND_OP_ADD;
                    info.renderPass = overlayPass;
                    overlayOk = vkCheck(
                        vkCreateGraphicsPipelines(vk, device.pipelineCacheForCreate(), 1, &info, nullptr, &m_overlay),
                        "vkCreateGraphicsPipelines(virtual overlay)");
                }
            }
            for (VkShaderModule module : {overlayVert, overlayFrag})
            {
                if (module)
                {
                    vkDestroyShaderModule(vk, module, nullptr);
                }
            }
            if (!overlayOk)
            {
                logError("Vulkan: virtual geometry draws no highlight, dissolve edge or outline");
            }
        }
    }
    for (VkShaderModule module : {vert, frag, hardwareVert, hardwareFrag})
    {
        if (module)
        {
            vkDestroyShaderModule(vk, module, nullptr);
        }
    }
    m_ready = ok;
    return ok;
}

void VulkanVirtualGeometry::destroy()
{
    if (m_device && m_device->device())
    {
        const VkDevice vk = m_device->device();
        if (m_pipeline)
        {
            vkDestroyPipeline(vk, m_pipeline, nullptr);
        }
        if (m_hardware)
        {
            vkDestroyPipeline(vk, m_hardware, nullptr);
        }
        if (m_motion)
        {
            vkDestroyPipeline(vk, m_motion, nullptr);
        }
        if (m_motionHardware)
        {
            vkDestroyPipeline(vk, m_motionHardware, nullptr);
        }
        if (m_overlay)
        {
            vkDestroyPipeline(vk, m_overlay, nullptr);
        }
        if (m_mask)
        {
            vkDestroyPipeline(vk, m_mask, nullptr);
        }
        for (const VkPipeline pipeline : {m_hardwareTwoSided, m_motionHardwareTwoSided})
        {
            if (pipeline)
            {
                vkDestroyPipeline(vk, pipeline, nullptr);
            }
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
    }
    m_sets.clear();
    m_pipeline = VK_NULL_HANDLE;
    m_hardware = VK_NULL_HANDLE;
    m_motion = VK_NULL_HANDLE;
    m_motionHardware = VK_NULL_HANDLE;
    m_overlay = VK_NULL_HANDLE;
    m_mask = VK_NULL_HANDLE;
    m_hardwareTwoSided = VK_NULL_HANDLE;
    m_motionHardwareTwoSided = VK_NULL_HANDLE;
    m_layout = VK_NULL_HANDLE;
    m_pool = VK_NULL_HANDLE;
    m_setLayout = VK_NULL_HANDLE;
    m_ready = false;
}

bool VulkanVirtualGeometry::begin(VkCommandBuffer commands, std::uint32_t slot, const VkBuffer buffers[7])
{
    if (!m_ready || !commands || slot >= m_sets.size())
    {
        return false;
    }
    VkDescriptorBufferInfo infos[kBuffers]{};
    VkWriteDescriptorSet writes[kBuffers]{};
    for (std::uint32_t i = 0; i < kBuffers; ++i)
    {
        if (!buffers[i])
        {
            return false;
        }
        infos[i].buffer = buffers[i];
        infos[i].range = VK_WHOLE_SIZE;
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = m_sets[slot];
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &infos[i];
    }
    vkUpdateDescriptorSets(m_device->device(), kBuffers, writes, 0, nullptr);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &m_sets[slot], 0, nullptr);
    return true;
}

void VulkanVirtualGeometry::drawHardware(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset, bool twoSided)
{
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, twoSided && m_hardwareTwoSided ? m_hardwareTwoSided : m_hardware);
    vkCmdDrawIndirect(commands, visible, argsOffset, 1, 4 * sizeof(std::uint32_t));
}

void VulkanVirtualGeometry::bind(VkCommandBuffer commands, std::uint32_t slot)
{
    if (slot < m_sets.size())
    {
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &m_sets[slot], 0, nullptr);
    }
}

void VulkanVirtualGeometry::drawMotionClusters(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset, bool twoSided)
{
    vkCmdBindPipeline(
        commands, VK_PIPELINE_BIND_POINT_GRAPHICS, twoSided && m_motionHardwareTwoSided ? m_motionHardwareTwoSided : m_motionHardware);
    vkCmdDrawIndirect(commands, visible, argsOffset, 1, 4 * sizeof(std::uint32_t));
}

void VulkanVirtualGeometry::drawMotionPixels(VkCommandBuffer commands)
{
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_motion);
    vkCmdDraw(commands, 3, 1, 0, 0);
}

void VulkanVirtualGeometry::drawOverlay(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset)
{
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_overlay);
    vkCmdDrawIndirect(commands, visible, argsOffset, 1, 4 * sizeof(std::uint32_t));
}

void VulkanVirtualGeometry::drawMask(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset)
{
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_mask);
    vkCmdDrawIndirect(commands, visible, argsOffset, 1, 4 * sizeof(std::uint32_t));
}

void VulkanVirtualGeometry::drawResolve(VkCommandBuffer commands)
{
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdDraw(commands, 3, 1, 0, 0);
}

} // namespace mh
