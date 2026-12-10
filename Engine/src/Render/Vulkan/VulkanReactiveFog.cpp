#include "Render/Vulkan/VulkanReactiveFog.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Platform.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace mh
{

namespace
{

// The push block every fog shader declares (std430 push constants: 12 vec4s).
struct FogPush
{
    float model[16];
    float viewProj[16];
    float extents[4]; // xyz half extents, w fog height
    float noise[4];   // column: scale, speed, edge fade, time. layers: xy inverse target size
    float field[4];   // xy field texel, z layer alpha, w column target / layer order
    float color[4];   // rgb fog color, w layer count
};
static_assert(sizeof(FogPush) == 192, "FogPush must match the shaders' push block");

constexpr std::uint32_t kMaxFogs = 64;
constexpr int kGridCells = 64;
// Fogs that stopped drawing for this many frames release their resources (far more than the
// frames in flight, so nothing is still in use).
constexpr std::uint64_t kForgetFrames = 120;

VkPipelineColorBlendAttachmentState premultiplied(VkColorComponentFlags mask)
{
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = mask;
    return blend;
}

constexpr VkColorComponentFlags kRgba =
    VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
constexpr VkColorComponentFlags kRgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;

void imageBarrier(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout from,
    VkImageLayout to,
    VkPipelineStageFlags srcStage,
    VkAccessFlags srcAccess,
    VkPipelineStageFlags dstStage,
    VkAccessFlags dstAccess)
{
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void setViewport(VkCommandBuffer cmd, std::uint32_t width, std::uint32_t height, bool flipped)
{
    VkViewport viewport{};
    viewport.width = static_cast<float>(width);
    viewport.height = flipped ? -static_cast<float>(height) : static_cast<float>(height);
    viewport.y = flipped ? static_cast<float>(height) : 0.f;
    viewport.maxDepth = 1.f;
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    VkRect2D scissor{};
    scissor.extent = {width, height};
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

} // namespace

VkShaderModule VulkanReactiveFog::loadShader(const char* file)
{
    const auto path = executableDir() / "shaders" / "vulkan" / file;
    mh::files::Stream in(path);
    in.seekg(0, std::ios::end);
    if (!in)
    {
        logError("Reactive fog shader missing: %s", pathToUtf8(path).c_str());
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
    if (!vkCheck(vkCreateShaderModule(m_device->device(), &info, nullptr, &module), "vkCreateShaderModule(fog)"))
    {
        return VK_NULL_HANDLE;
    }
    return module;
}

bool VulkanReactiveFog::create(
    VulkanDevice& device,
    VkRenderPass halfPass,
    VkRenderPass transparentPass,
    VkDescriptorSetLayout frameLayout)
{
    destroy();
    m_device = &device;
    m_frameLayout = frameLayout;
    m_halfPass = halfPass;
    if (!device.device() || !halfPass || !transparentPass || !frameLayout)
    {
        return false;
    }
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device.physicalDevice(), &props);
    if (props.limits.maxPushConstantsSize < sizeof(FogPush))
    {
        logError("Reactive fog needs %u bytes of push constants; this GPU has %u. Fog is off.",
            static_cast<unsigned>(sizeof(FogPush)), props.limits.maxPushConstantsSize);
        return false;
    }
    const VkDevice vk = device.device();

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.maxLod = 0.f;
    if (!vkCheck(vkCreateSampler(vk, &sampler, nullptr, &m_linear), "vkCreateSampler(fog linear)"))
    {
        return false;
    }
    // Depth and the shadow cubes are compared texel by texel.
    sampler.magFilter = VK_FILTER_NEAREST;
    sampler.minFilter = VK_FILTER_NEAREST;
    if (!vkCheck(vkCreateSampler(vk, &sampler, nullptr, &m_nearest), "vkCreateSampler(fog nearest)"))
    {
        return false;
    }

    auto makeLayout = [&](std::initializer_list<VkShaderStageFlags> stages, VkDescriptorSetLayout* out) {
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        std::uint32_t index = 0;
        for (VkShaderStageFlags stage : stages)
        {
            VkDescriptorSetLayoutBinding binding{};
            binding.binding = index++;
            binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            binding.descriptorCount = 1;
            binding.stageFlags = stage;
            bindings.push_back(binding);
        }
        VkDescriptorSetLayoutCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        info.pBindings = bindings.data();
        return vkCheck(vkCreateDescriptorSetLayout(vk, &info, nullptr, out), "vkCreateDescriptorSetLayout(fog)");
    };
    // Column: field, shadow atlas. Layers: field (vertex), column light, column opacity, depth.
    // Composite: the fog's half-res color.
    if (!makeLayout({VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_FRAGMENT_BIT}, &m_columnLayout) ||
        !makeLayout(
            {VK_SHADER_STAGE_VERTEX_BIT,
             VK_SHADER_STAGE_FRAGMENT_BIT,
             VK_SHADER_STAGE_FRAGMENT_BIT,
             VK_SHADER_STAGE_FRAGMENT_BIT},
            &m_layerLayout) ||
        !makeLayout({VK_SHADER_STAGE_FRAGMENT_BIT}, &m_compositeLayout))
    {
        return false;
    }

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = kMaxFogs * kFrames * 6 + kFrames;
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = kMaxFogs * kFrames * 2 + kFrames;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (!vkCheck(vkCreateDescriptorPool(vk, &poolInfo, nullptr, &m_pool), "vkCreateDescriptorPool(fog)"))
    {
        return false;
    }
    VkDescriptorSetLayout compositeLayouts[kFrames];
    std::fill(std::begin(compositeLayouts), std::end(compositeLayouts), m_compositeLayout);
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = m_pool;
    alloc.descriptorSetCount = kFrames;
    alloc.pSetLayouts = compositeLayouts;
    if (!vkCheck(vkAllocateDescriptorSets(vk, &alloc, m_compositeSets), "vkAllocateDescriptorSets(fog composite)"))
    {
        return false;
    }

    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push.size = sizeof(FogPush);
    auto makePipelineLayout = [&](std::initializer_list<VkDescriptorSetLayout> sets, bool pushes,
                                  VkPipelineLayout* out) {
        std::vector<VkDescriptorSetLayout> list(sets);
        VkPipelineLayoutCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        info.setLayoutCount = static_cast<std::uint32_t>(list.size());
        info.pSetLayouts = list.data();
        info.pushConstantRangeCount = pushes ? 1u : 0u;
        info.pPushConstantRanges = pushes ? &push : nullptr;
        return vkCheck(vkCreatePipelineLayout(vk, &info, nullptr, out), "vkCreatePipelineLayout(fog)");
    };
    if (!makePipelineLayout({m_frameLayout, m_columnLayout}, true, &m_columnPipelineLayout) ||
        !makePipelineLayout({m_frameLayout, m_layerLayout}, true, &m_fogLayout) ||
        !makePipelineLayout({m_compositeLayout}, false, &m_compositePipelineLayout))
    {
        return false;
    }
    if (!createPipelines(halfPass, transparentPass) || !createGrid())
    {
        return false;
    }
    m_ready = true;
    return true;
}

bool VulkanReactiveFog::createPipelines(VkRenderPass halfPass, VkRenderPass transparentPass)
{
    const VkDevice vk = m_device->device();
    const VkShaderModule fullscreenVert = loadShader("half_composite.vert.spv");
    const VkShaderModule compositeFrag = loadShader("half_composite.frag.spv");
    const VkShaderModule columnFrag = loadShader("reactive_fog_column.frag.spv");
    const VkShaderModule layerVert = loadShader("reactive_fog.vert.spv");
    const VkShaderModule layerFrag = loadShader("reactive_fog.frag.spv");
    bool ok = fullscreenVert && compositeFrag && columnFrag && layerVert && layerFrag;

    auto build = [&](VkShaderModule vert, VkShaderModule frag, VkRenderPass pass, VkPipelineLayout layout,
                     bool gridInput, const VkPipelineColorBlendAttachmentState& blend, VkPipeline* out) {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vert;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = frag;
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(float) * 2;
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        VkVertexInputAttributeDescription attribute{};
        attribute.location = 0;
        attribute.binding = 0;
        attribute.format = VK_FORMAT_R32G32_SFLOAT;
        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        if (gridInput)
        {
            vertexInput.vertexBindingDescriptionCount = 1;
            vertexInput.pVertexBindingDescriptions = &binding;
            vertexInput.vertexAttributeDescriptionCount = 1;
            vertexInput.pVertexAttributeDescriptions = &attribute;
        }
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
        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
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
        info.layout = layout;
        info.renderPass = pass;
        info.subpass = 0;
        return vkCheck(
            vkCreateGraphicsPipelines(vk, m_device->pipelineCacheForCreate(), 1, &info, nullptr, out), "vkCreateGraphicsPipelines(fog)");
    };

    VkPipelineColorBlendAttachmentState opaque{};
    opaque.colorWriteMask = kRgba;
    if (ok)
    {
        // Column targets: written as is. Layers: premultiplied "over" into the fog's half-res
        // target, coverage kept for the composite. Composite: over the HDR image, its alpha
        // (the lighting luminance) left alone.
        ok = build(fullscreenVert, columnFrag, halfPass, m_columnPipelineLayout, false, opaque, &m_column) &&
             build(layerVert, layerFrag, halfPass, m_fogLayout, true, premultiplied(kRgba), &m_layers) &&
             build(fullscreenVert, compositeFrag, transparentPass, m_compositePipelineLayout, false,
                 premultiplied(kRgb), &m_composite);
    }
    for (VkShaderModule module : {fullscreenVert, compositeFrag, columnFrag, layerVert, layerFrag})
    {
        if (module)
        {
            vkDestroyShaderModule(vk, module, nullptr);
        }
    }
    return ok;
}

bool VulkanReactiveFog::createGrid()
{
    std::vector<float> positions;
    positions.reserve(static_cast<std::size_t>((kGridCells + 1) * (kGridCells + 1) * 2));
    for (int z = 0; z <= kGridCells; ++z)
    {
        for (int x = 0; x <= kGridCells; ++x)
        {
            positions.push_back(static_cast<float>(x) / kGridCells);
            positions.push_back(static_cast<float>(z) / kGridCells);
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(kGridCells * kGridCells * 6));
    for (int z = 0; z < kGridCells; ++z)
    {
        for (int x = 0; x < kGridCells; ++x)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(z * (kGridCells + 1) + x);
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + static_cast<std::uint32_t>(kGridCells + 1);
            const std::uint32_t d = c + 1;
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
    }
    auto makeBuffer = [&](const void* data, std::size_t bytes, VkBufferUsageFlags usage, VkBuffer* buffer,
                          VmaAllocation* allocation) {
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = bytes;
        info.usage = usage;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo mapped{};
        if (!vkCheck(
                vmaCreateBuffer(m_device->allocator(), &info, &allocInfo, buffer, allocation, &mapped),
                "vmaCreateBuffer(fog grid)") ||
            !mapped.pMappedData)
        {
            return false;
        }
        std::memcpy(mapped.pMappedData, data, bytes);
        vmaFlushAllocation(m_device->allocator(), *allocation, 0, VK_WHOLE_SIZE);
        return true;
    };
    m_gridIndexCount = static_cast<std::uint32_t>(indices.size());
    return makeBuffer(positions.data(), positions.size() * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
               &m_gridVertices, &m_gridVertexAllocation) &&
           makeBuffer(indices.data(), indices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
               &m_gridIndices, &m_gridIndexAllocation);
}

bool VulkanReactiveFog::createImage(Image& out, int width, int height, VkFormat format, VkImageUsageFlags usage)
{
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (!vkCheck(
            vmaCreateImage(m_device->allocator(), &info, &alloc, &out.image, &out.allocation, nullptr),
            "vmaCreateImage(fog)"))
    {
        out = Image{};
        return false;
    }
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = out.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view.subresourceRange.levelCount = 1;
    view.subresourceRange.layerCount = 1;
    if (!vkCheck(vkCreateImageView(m_device->device(), &view, nullptr, &out.view), "vkCreateImageView(fog)"))
    {
        destroyImage(out);
        return false;
    }
    return true;
}

void VulkanReactiveFog::destroyImage(Image& image)
{
    if (image.view)
    {
        vkDestroyImageView(m_device->device(), image.view, nullptr);
    }
    if (image.image)
    {
        vmaDestroyImage(m_device->allocator(), image.image, image.allocation);
    }
    image = Image{};
}

bool VulkanReactiveFog::ensureHalf(std::uint32_t frame, std::uint32_t width, std::uint32_t height)
{
    if (m_halfFramebuffer[frame] && m_halfWidth[frame] == width && m_halfHeight[frame] == height)
    {
        return true;
    }
    // This frame's previous target is not in use: its fence was waited on.
    if (m_halfFramebuffer[frame])
    {
        vkDestroyFramebuffer(m_device->device(), m_halfFramebuffer[frame], nullptr);
        m_halfFramebuffer[frame] = VK_NULL_HANDLE;
    }
    destroyImage(m_half[frame]);
    m_halfWidth[frame] = 0;
    m_halfHeight[frame] = 0;
    if (width == 0 || height == 0 ||
        !createImage(m_half[frame], static_cast<int>(width), static_cast<int>(height), VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT))
    {
        return false;
    }
    VkFramebufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = m_halfPass;
    info.attachmentCount = 1;
    info.pAttachments = &m_half[frame].view;
    info.width = width;
    info.height = height;
    info.layers = 1;
    if (!vkCheck(vkCreateFramebuffer(m_device->device(), &info, nullptr, &m_halfFramebuffer[frame]),
            "vkCreateFramebuffer(fog half)"))
    {
        m_halfFramebuffer[frame] = VK_NULL_HANDLE;
        destroyImage(m_half[frame]);
        return false;
    }
    m_halfWidth[frame] = width;
    m_halfHeight[frame] = height;
    return true;
}

bool VulkanReactiveFog::buildFog(Fog& fog, int fieldWidth, int fieldHeight)
{
    fog.fieldWidth = fieldWidth;
    fog.fieldHeight = fieldHeight;
    // Twice the field resolution: the noise and shadows are finer than the simulation.
    fog.columnWidth = std::clamp(fieldWidth * 2, 32, 512);
    fog.columnHeight = std::clamp(fieldHeight * 2, 32, 512);
    const VkDeviceSize stagingBytes =
        static_cast<VkDeviceSize>(fieldWidth) * static_cast<VkDeviceSize>(fieldHeight) * 4u;
    for (PerFrame& per : fog.frames)
    {
        if (!createImage(per.field, fieldWidth, fieldHeight, VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
            !createImage(per.columnLight, fog.columnWidth, fog.columnHeight, VK_FORMAT_R16G16B16A16_SFLOAT,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) ||
            !createImage(per.columnOpacity, fog.columnWidth, fog.columnHeight, VK_FORMAT_R16G16B16A16_SFLOAT,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT))
        {
            return false;
        }
        VkBufferCreateInfo staging{};
        staging.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        staging.size = stagingBytes;
        staging.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo stagingAlloc{};
        stagingAlloc.usage = VMA_MEMORY_USAGE_AUTO;
        stagingAlloc.flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo mapped{};
        if (!vkCheck(
                vmaCreateBuffer(
                    m_device->allocator(), &staging, &stagingAlloc, &per.staging, &per.stagingAllocation, &mapped),
                "vmaCreateBuffer(fog staging)") ||
            !mapped.pMappedData)
        {
            return false;
        }
        per.stagingData = mapped.pMappedData;
        for (int target = 0; target < 2; ++target)
        {
            VkFramebufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            info.renderPass = m_halfPass;
            info.attachmentCount = 1;
            info.pAttachments = target == 0 ? &per.columnLight.view : &per.columnOpacity.view;
            info.width = static_cast<std::uint32_t>(fog.columnWidth);
            info.height = static_cast<std::uint32_t>(fog.columnHeight);
            info.layers = 1;
            VkFramebuffer* out = target == 0 ? &per.lightFramebuffer : &per.opacityFramebuffer;
            if (!vkCheck(vkCreateFramebuffer(m_device->device(), &info, nullptr, out), "vkCreateFramebuffer(fog)"))
            {
                *out = VK_NULL_HANDLE;
                return false;
            }
        }
        const VkDescriptorSetLayout layouts[] = {m_columnLayout, m_layerLayout};
        VkDescriptorSet sets[2]{};
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = m_pool;
        alloc.descriptorSetCount = 2;
        alloc.pSetLayouts = layouts;
        if (vkAllocateDescriptorSets(m_device->device(), &alloc, sets) != VK_SUCCESS)
        {
            return false;
        }
        per.columnSet = sets[0];
        per.layerSet = sets[1];
    }
    return true;
}

void VulkanReactiveFog::destroyFog(Fog& fog)
{
    const VkDevice vk = m_device->device();
    for (PerFrame& per : fog.frames)
    {
        if (per.lightFramebuffer)
        {
            vkDestroyFramebuffer(vk, per.lightFramebuffer, nullptr);
        }
        if (per.opacityFramebuffer)
        {
            vkDestroyFramebuffer(vk, per.opacityFramebuffer, nullptr);
        }
        destroyImage(per.field);
        destroyImage(per.columnLight);
        destroyImage(per.columnOpacity);
        if (per.staging)
        {
            vmaDestroyBuffer(m_device->allocator(), per.staging, per.stagingAllocation);
        }
        VkDescriptorSet sets[2] = {per.columnSet, per.layerSet};
        if (sets[0] && sets[1])
        {
            vkFreeDescriptorSets(vk, m_pool, 2, sets);
        }
        else if (sets[0] || sets[1])
        {
            VkDescriptorSet one = sets[0] ? sets[0] : sets[1];
            vkFreeDescriptorSets(vk, m_pool, 1, &one);
        }
        per = PerFrame{};
    }
}

void VulkanReactiveFog::queue(const ReactiveFogDraw& fog, std::uint32_t frame)
{
    if (!m_ready || frame >= kFrames || !fog.world || !fog.fieldTexels || fog.fieldWidth < 2 ||
        fog.fieldHeight < 2 || fog.layerCount < 1)
    {
        return;
    }
    auto found = m_fogs.find(fog.fogId);
    if (found == m_fogs.end())
    {
        if (m_fogs.size() >= kMaxFogs)
        {
            return;
        }
        found = m_fogs.emplace(fog.fogId, Fog{}).first;
    }
    Fog& entry = found->second;
    // Queued this frame: the forget pass in recordOffscreen must not free it while m_draws points at it.
    entry.lastUsed = m_frameCounter + 1;
    if (entry.fieldWidth != fog.fieldWidth || entry.fieldHeight != fog.fieldHeight)
    {
        // A new field size (rare: the resolution or box changed). The other frame in flight may
        // still read the old images, so wait before replacing them.
        if (entry.fieldWidth != 0)
        {
            vkDeviceWaitIdle(m_device->device());
            destroyFog(entry);
        }
        if (!buildFog(entry, fog.fieldWidth, fog.fieldHeight))
        {
            destroyFog(entry);
            m_fogs.erase(found);
            return;
        }
    }
    PerFrame& per = entry.frames[frame];
    if (!per.fieldWritten || per.version != fog.fieldVersion)
    {
        // This frame's staging buffer is free: its fence was waited on when the frame opened.
        std::memcpy(per.stagingData, fog.fieldTexels,
            static_cast<std::size_t>(fog.fieldWidth) * static_cast<std::size_t>(fog.fieldHeight) * 4u);
        vmaFlushAllocation(m_device->allocator(), per.stagingAllocation, 0, VK_WHOLE_SIZE);
        per.version = fog.fieldVersion;
        per.copyPending = true;
    }
    Draw draw;
    draw.params = fog;
    std::copy(fog.world, fog.world + 16, draw.world.m);
    draw.params.world = nullptr;
    draw.params.fieldTexels = nullptr;
    draw.fog = &entry;
    m_draws.push_back(draw);
}

std::uint64_t VulkanReactiveFog::recordOffscreen(VkCommandBuffer cmd, const Frame& frame)
{
    const std::uint32_t f = frame.index;
    ++m_frameCounter;
    if (f < kFrames)
    {
        m_halfDrawn[f] = false;
    }
    // Fogs that stopped drawing release their images (long after any frame used them).
    if ((m_frameCounter & 63u) == 0u)
    {
        for (auto it = m_fogs.begin(); it != m_fogs.end();)
        {
            if (m_frameCounter - it->second.lastUsed > kForgetFrames)
            {
                destroyFog(it->second);
                it = m_fogs.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    if (m_draws.empty() || f >= kFrames || !frame.frameSet || !frame.shadowAtlas || !frame.shadowSampler ||
        !frame.depth ||
        !ensureHalf(f, frame.halfWidth, frame.halfHeight))
    {
        m_draws.clear();
        return 0;
    }

    // 1. New fields: staging to image, in this frame's command buffer.
    for (const Draw& draw : m_draws)
    {
        PerFrame& per = draw.fog->frames[f];
        draw.fog->lastUsed = m_frameCounter;
        if (!per.copyPending)
        {
            continue;
        }
        imageBarrier(cmd, per.field.image,
            per.fieldWritten ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent = {
            static_cast<std::uint32_t>(draw.fog->fieldWidth), static_cast<std::uint32_t>(draw.fog->fieldHeight), 1};
        vkCmdCopyBufferToImage(cmd, per.staging, per.field.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        imageBarrier(cmd, per.field.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        per.fieldWritten = true;
        per.copyPending = false;
    }

    // 2. This frame's descriptors (its sets are not in use: the frame's fence was waited on).
    std::vector<VkDescriptorImageInfo> images;
    std::vector<VkWriteDescriptorSet> writes;
    images.reserve(m_draws.size() * 6 + 1);
    writes.reserve(m_draws.size() * 6 + 1);
    auto write = [&](VkDescriptorSet set, std::uint32_t binding, VkImageView view, VkSampler sampler) {
        VkDescriptorImageInfo info{};
        info.sampler = sampler;
        info.imageView = view;
        info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        images.push_back(info);
        VkWriteDescriptorSet entry{};
        entry.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        entry.dstSet = set;
        entry.dstBinding = binding;
        entry.descriptorCount = 1;
        entry.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes.push_back(entry);
    };
    for (const Draw& draw : m_draws)
    {
        const PerFrame& per = draw.fog->frames[f];
        write(per.columnSet, 0, per.field.view, m_linear);
        write(per.columnSet, 1, frame.shadowAtlas, frame.shadowSampler);
        write(per.layerSet, 0, per.field.view, m_linear);
        write(per.layerSet, 1, per.columnLight.view, m_linear);
        write(per.layerSet, 2, per.columnOpacity.view, m_linear);
        write(per.layerSet, 3, frame.depth, m_nearest);
    }
    write(m_compositeSets[f], 0, m_half[f].view, m_linear);
    for (std::size_t i = 0; i < writes.size(); ++i)
    {
        writes[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(m_device->device(), static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);

    auto fillPush = [&](FogPush& push, const Draw& draw) {
        const ReactiveFogDraw& fog = draw.params;
        std::memcpy(push.model, draw.world.m, sizeof(push.model));
        std::memcpy(push.viewProj, frame.viewProj.m, sizeof(push.viewProj));
        push.extents[0] = fog.extents[0];
        push.extents[1] = fog.extents[1];
        push.extents[2] = fog.extents[2];
        push.extents[3] = fog.fogHeight;
        push.field[0] = 1.f / static_cast<float>(fog.fieldWidth);
        push.field[1] = 1.f / static_cast<float>(fog.fieldHeight);
        push.color[0] = fog.color[0];
        push.color[1] = fog.color[1];
        push.color[2] = fog.color[2];
        push.color[3] = static_cast<float>(fog.layerCount);
    };
    const VkShaderStageFlags pushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    VkClearValue clear{};
    clear.color = {{0.f, 0.f, 0.f, 0.f}};

    // 3. Column passes: light + height, then opacity, over each fog floor.
    for (const Draw& draw : m_draws)
    {
        const PerFrame& per = draw.fog->frames[f];
        FogPush push{};
        fillPush(push, draw);
        push.noise[0] = draw.params.noiseScale;
        push.noise[1] = draw.params.noiseSpeed;
        push.noise[2] = draw.params.edgeFade;
        push.noise[3] = draw.params.time;
        const std::uint32_t width = static_cast<std::uint32_t>(draw.fog->columnWidth);
        const std::uint32_t height = static_cast<std::uint32_t>(draw.fog->columnHeight);
        for (int target = 0; target < 2; ++target)
        {
            VkRenderPassBeginInfo pass{};
            pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            pass.renderPass = m_halfPass;
            pass.framebuffer = target == 0 ? per.lightFramebuffer : per.opacityFramebuffer;
            pass.renderArea.extent = {width, height};
            pass.clearValueCount = 1;
            pass.pClearValues = &clear;
            vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
            // Unflipped: the fullscreen triangle's uv is the target's (and the field's) uv.
            setViewport(cmd, width, height, false);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_column);
            const VkDescriptorSet sets[] = {frame.frameSet, per.columnSet};
            vkCmdBindDescriptorSets(
                cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_columnPipelineLayout, 0, 2, sets, 0, nullptr);
            push.field[3] = static_cast<float>(target);
            vkCmdPushConstants(cmd, m_columnPipelineLayout, pushStages, 0, sizeof(push), &push);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRenderPass(cmd);
        }
    }

    // 4. Layers into the fog's own half-res target, back to front.
    const std::uint32_t halfW = m_halfWidth[f];
    const std::uint32_t halfH = m_halfHeight[f];
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = m_halfPass;
    pass.framebuffer = m_halfFramebuffer[f];
    pass.renderArea.extent = {halfW, halfH};
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
    setViewport(cmd, halfW, halfH, true);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layers);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_gridVertices, &offset);
    vkCmdBindIndexBuffer(cmd, m_gridIndices, 0, VK_INDEX_TYPE_UINT32);
    std::uint64_t triangles = 0;
    for (const Draw& draw : m_draws)
    {
        const ReactiveFogDraw& fog = draw.params;
        const PerFrame& per = draw.fog->frames[f];
        FogPush push{};
        fillPush(push, draw);
        push.noise[0] = 1.f / static_cast<float>(halfW);
        push.noise[1] = 1.f / static_cast<float>(halfH);
        // Opacity per layer, so a full column looks the same whatever the layer count.
        push.field[2] = 1.f - std::exp(-3.5f * std::max(0.f, fog.density) / static_cast<float>(fog.layerCount));
        // Bottom first when the camera looks down on the fog; top first from below it.
        const Matrix4 toLocal = draw.world.inverse();
        const float camLocalY = toLocal.m[1] * frame.cameraPos[0] + toLocal.m[5] * frame.cameraPos[1] +
                                toLocal.m[9] * frame.cameraPos[2] + toLocal.m[13];
        push.field[3] = camLocalY < -fog.extents[1] ? 1.f : 0.f;
        const VkDescriptorSet sets[] = {frame.frameSet, per.layerSet};
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_fogLayout, 0, 2, sets, 0, nullptr);
        vkCmdPushConstants(cmd, m_fogLayout, pushStages, 0, sizeof(push), &push);
        vkCmdDrawIndexed(cmd, m_gridIndexCount, static_cast<std::uint32_t>(fog.layerCount), 0, 0, 0);
        triangles += static_cast<std::uint64_t>(m_gridIndexCount / 3) * static_cast<std::uint64_t>(fog.layerCount);
    }
    vkCmdEndRenderPass(cmd);
    m_halfDrawn[f] = true;
    return triangles;
}

void VulkanReactiveFog::composite(VkCommandBuffer cmd, std::uint32_t frame)
{
    m_draws.clear();
    if (frame >= kFrames || !m_halfDrawn[frame] || !m_composite)
    {
        return;
    }
    m_halfDrawn[frame] = false;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_composite);
    vkCmdBindDescriptorSets(
        cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_compositePipelineLayout, 0, 1, &m_compositeSets[frame], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void VulkanReactiveFog::destroy()
{
    m_ready = false;
    m_draws.clear();
    if (!m_device || !m_device->device())
    {
        return;
    }
    const VkDevice vk = m_device->device();
    for (auto& entry : m_fogs)
    {
        destroyFog(entry.second);
    }
    m_fogs.clear();
    for (std::uint32_t f = 0; f < kFrames; ++f)
    {
        if (m_halfFramebuffer[f])
        {
            vkDestroyFramebuffer(vk, m_halfFramebuffer[f], nullptr);
            m_halfFramebuffer[f] = VK_NULL_HANDLE;
        }
        destroyImage(m_half[f]);
        m_halfWidth[f] = 0;
        m_halfHeight[f] = 0;
        m_halfDrawn[f] = false;
        m_compositeSets[f] = VK_NULL_HANDLE;
    }
    if (m_gridVertices)
    {
        vmaDestroyBuffer(m_device->allocator(), m_gridVertices, m_gridVertexAllocation);
    }
    if (m_gridIndices)
    {
        vmaDestroyBuffer(m_device->allocator(), m_gridIndices, m_gridIndexAllocation);
    }
    m_gridVertices = VK_NULL_HANDLE;
    m_gridIndices = VK_NULL_HANDLE;
    for (VkPipeline* pipeline : {&m_column, &m_layers, &m_composite})
    {
        if (*pipeline)
        {
            vkDestroyPipeline(vk, *pipeline, nullptr);
            *pipeline = VK_NULL_HANDLE;
        }
    }
    for (VkPipelineLayout* layout : {&m_columnPipelineLayout, &m_fogLayout, &m_compositePipelineLayout})
    {
        if (*layout)
        {
            vkDestroyPipelineLayout(vk, *layout, nullptr);
            *layout = VK_NULL_HANDLE;
        }
    }
    if (m_pool)
    {
        vkDestroyDescriptorPool(vk, m_pool, nullptr);
        m_pool = VK_NULL_HANDLE;
    }
    for (VkDescriptorSetLayout* layout : {&m_columnLayout, &m_layerLayout, &m_compositeLayout})
    {
        if (*layout)
        {
            vkDestroyDescriptorSetLayout(vk, *layout, nullptr);
            *layout = VK_NULL_HANDLE;
        }
    }
    for (VkSampler* sampler : {&m_linear, &m_nearest})
    {
        if (*sampler)
        {
            vkDestroySampler(vk, *sampler, nullptr);
            *sampler = VK_NULL_HANDLE;
        }
    }
}

} // namespace mh
