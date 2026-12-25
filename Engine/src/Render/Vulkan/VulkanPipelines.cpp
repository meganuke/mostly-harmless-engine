#include "Render/Vulkan/VulkanPipelines.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/LightShafts.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/Decal.h"
#include "MostlyHarmless/StencilLight.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/VisualStyle.h"
#include "Platform.h"
#include "Render/GpuVertex.h"
#include "Render/Vulkan/VulkanCommon.h"
#include "Render/Vulkan/VulkanDescriptors.h"
#include "Render/Vulkan/VulkanProgram.h"
#include "Render/ShadowMaps.h"

#include "MostlyHarmless/Types.h"

#include <cstddef>
#include <cstring>

namespace mh
{
namespace
{

constexpr uint32_t kFullscreenAdditive = 1u;
constexpr uint32_t kFullscreenDepthLess = 2u;
constexpr uint32_t kFullscreenStencilMark = 4u;
constexpr uint32_t kFullscreenStencilShade = 8u;
constexpr uint32_t kFullscreenStencilRestore = 16u;
constexpr uint32_t kFullscreenNoColor = 32u;
constexpr uint32_t kFullscreenDepthReplace = 64u;
constexpr uint32_t kFullscreenPremul = 128u;
constexpr uint32_t kFullscreenStencilSkin = 256u;
// The scene's fog: its colour blended in by its alpha, the target's alpha left alone.
constexpr uint32_t kFullscreenFog = 512u;

// Mesh vertex attributes for either upload layout (see VulkanGpuMeshCache): the 40-byte
// GpuVertex when the device reads packed formats, mh::Vertex otherwise. Same locations and
// same float inputs in the shaders either way.
enum class MeshAttr
{
    Position,
    TexCoord,
    Normal,
    Tangent,
    BitangentSign,
    Color,
    // The ink line's normal (packHullNormals): the four bytes from bitangentSign, of which
    // yzw is the normal. mh::Vertex has no room for it, so there the four floats that end
    // with the normal are read, and yzw is the vertex's own normal.
    HullNormal,
};

std::uint32_t meshVertexStride(bool packed)
{
    return static_cast<std::uint32_t>(packed ? sizeof(GpuVertex) : sizeof(Vertex));
}

void setMeshAttribute(VkVertexInputAttributeDescription& attr, MeshAttr field, bool packed)
{
    switch (field)
    {
    case MeshAttr::Position:
        attr.format = VK_FORMAT_R32G32B32_SFLOAT;
        attr.offset = static_cast<uint32_t>(packed ? offsetof(GpuVertex, position) : offsetof(Vertex, position));
        break;
    case MeshAttr::TexCoord:
        attr.format = VK_FORMAT_R32G32_SFLOAT;
        attr.offset = static_cast<uint32_t>(packed ? offsetof(GpuVertex, texCoord) : offsetof(Vertex, texCoord));
        break;
    case MeshAttr::Normal:
        attr.format = packed ? VK_FORMAT_A2B10G10R10_SNORM_PACK32 : VK_FORMAT_R32G32B32_SFLOAT;
        attr.offset = static_cast<uint32_t>(packed ? offsetof(GpuVertex, normal) : offsetof(Vertex, normal));
        break;
    case MeshAttr::Tangent:
        attr.format = packed ? VK_FORMAT_A2B10G10R10_SNORM_PACK32 : VK_FORMAT_R32G32B32_SFLOAT;
        attr.offset = static_cast<uint32_t>(packed ? offsetof(GpuVertex, tangent) : offsetof(Vertex, tangent));
        break;
    case MeshAttr::BitangentSign:
        attr.format = packed ? VK_FORMAT_R8_SNORM : VK_FORMAT_R32_SFLOAT;
        attr.offset =
            static_cast<uint32_t>(packed ? offsetof(GpuVertex, bitangentSign) : offsetof(Vertex, bitangentSign));
        break;
    case MeshAttr::Color:
        attr.format = packed ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R32G32B32A32_SFLOAT;
        attr.offset = static_cast<uint32_t>(packed ? offsetof(GpuVertex, color) : offsetof(Vertex, color));
        break;
    case MeshAttr::HullNormal:
        attr.format = packed ? VK_FORMAT_R8G8B8A8_SNORM : VK_FORMAT_R32G32B32A32_SFLOAT;
        attr.offset = static_cast<uint32_t>(
            packed ? offsetof(GpuVertex, bitangentSign) : offsetof(Vertex, normal) - sizeof(float));
        break;
    }
}

void addSkinVertexInput(
    VkVertexInputBindingDescription* bindings,
    std::uint32_t& bindingCount,
    VkVertexInputAttributeDescription* attrs,
    std::uint32_t& attrCount)
{
    bindings[bindingCount].binding = 1;
    bindings[bindingCount].stride = sizeof(SkinInfluence);
    bindings[bindingCount].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    ++bindingCount;

    attrs[attrCount].location = 6;
    attrs[attrCount].binding = 1;
    attrs[attrCount].format = VK_FORMAT_R16G16B16A16_UINT;
    attrs[attrCount].offset = static_cast<uint32_t>(offsetof(SkinInfluence, joints));
    ++attrCount;

    attrs[attrCount].location = 7;
    attrs[attrCount].binding = 1;
    attrs[attrCount].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[attrCount].offset = static_cast<uint32_t>(offsetof(SkinInfluence, weights));
    ++attrCount;
}

// One InstanceRecord per instance on binding 2, read by instance.inc.glsl: the world matrix at
// locations 8 to 11 and the camera clip matrix at 12 to 15.
// Every draw on these pipelines binds the frame instance buffer, single draws included.
void addInstanceVertexInput(
    VkVertexInputBindingDescription* bindings,
    std::uint32_t& bindingCount,
    VkVertexInputAttributeDescription* attrs,
    std::uint32_t& attrCount)
{
    bindings[bindingCount].binding = 2;
    bindings[bindingCount].stride = sizeof(InstanceRecord);
    bindings[bindingCount].inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
    ++bindingCount;

    // Two matrices, four columns each.
    for (std::uint32_t column = 0; column < 8; ++column)
    {
        attrs[attrCount].location = 8 + column;
        attrs[attrCount].binding = 2;
        attrs[attrCount].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        attrs[attrCount].offset = column * 4u * static_cast<std::uint32_t>(sizeof(float));
        ++attrCount;
    }
}

} // namespace

bool VulkanPipelines::create(
    VulkanDevice& device,
    ProgramFactory& programs,
    const VulkanDescriptors& descriptors,
    VkRenderPass geometryPass,
    VkRenderPass lightingPass,
    VkRenderPass transparentPass,
    VkRenderPass swapchainPass,
    VkRenderPass bloomClearPass,
    VkRenderPass bloomLoadPass,
    VkRenderPass shadowMaskPass,
    VkRenderPass depthResolvePass,
    VkRenderPass decalPass,
    VkRenderPass decalNormalPass,
    VkRenderPass halfParticlePass,
    VkRenderPass skinPass,
    VkRenderPass exposurePass,
    VkRenderPass screenOcclusionPass)
{
    m_device = &device;
    m_programs = &programs;
    m_geometryPass = geometryPass;
    const bool ok = createLayouts(descriptors) &&
                    createLighting(lightingPass, shadowMaskPass, depthResolvePass, screenOcclusionPass) &&
                    createDecals(decalPass, decalNormalPass) && createTransparent(transparentPass) &&
                    createPresent(swapchainPass) && createBloom(bloomClearPass, bloomLoadPass) &&
                    createHalf(bloomClearPass);
    m_halfParticlePass = halfParticlePass;
    if (ok && skinPass && m_screenBounceLayout)
    {
        if (!createFullscreen(
                "skin_scatter.vert.spv",
                "skin_scatter.frag.spv",
                skinPass,
                m_screenBounceLayout,
                1,
                &m_skinScatter,
                kFullscreenAdditive | kFullscreenStencilSkin))
        {
            if (m_skinScatter)
            {
                vkDestroyPipeline(device.device(), m_skinScatter, nullptr);
                m_skinScatter = VK_NULL_HANDLE;
            }
            logError("Skin scatter pipeline failed; skin stays sharp");
        }
    }
    if (ok && exposurePass && m_exposureLayout)
    {
        if (!createFullscreen(
                "tonemap.vert.spv",
                "exposure_meter.frag.spv",
                exposurePass,
                m_exposureLayout,
                1,
                &m_exposureMeter))
        {
            if (m_exposureMeter)
            {
                vkDestroyPipeline(device.device(), m_exposureMeter, nullptr);
                m_exposureMeter = VK_NULL_HANDLE;
            }
            logError("Exposure meter pipeline failed; exposure stays 1");
        }
    }
    return ok;
}

bool VulkanPipelines::recreatePresent(VkRenderPass swapchainPass)
{
    return createPresent(swapchainPass);
}

void VulkanPipelines::destroy()
{
    if (!m_device || !m_device->device())
    {
        m_device = nullptr;
        m_programs = nullptr;
        return;
    }

    const VkDevice device = m_device->device();
    destroyPresent();
    destroyBloom();
    destroyHalf();
    for (auto& [_, cached] : m_geometry)
    {
        if (cached.pipeline)
        {
            vkDestroyPipeline(device, cached.pipeline, nullptr);
        }
        if (cached.equalPipeline)
        {
            vkDestroyPipeline(device, cached.equalPipeline, nullptr);
        }
    }
    m_geometry.clear();
    if (m_depthPrepass.pipeline)
    {
        vkDestroyPipeline(device, m_depthPrepass.pipeline, nullptr);
        m_depthPrepass.pipeline = VK_NULL_HANDLE;
    }
    m_depthPrepass.vertex.reset();
    m_depthPrepass.fragment.reset();
    m_depthPrepassTried = false;

    auto destroyLayout = [&](VkPipelineLayout& layout) {
        if (layout)
        {
            vkDestroyPipelineLayout(device, layout, nullptr);
            layout = VK_NULL_HANDLE;
        }
    };
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };

    destroyPipeline(m_shadow);
    destroyPipeline(m_shadowCutout);
    destroyPipeline(m_shadowPoint);
    destroyPipeline(m_lighting);
    destroyPipeline(m_lightingDisney);
    destroyPipeline(m_lightingToon);
    destroyPipeline(m_lightingComic);
    destroyPipeline(m_lightingWatercolor);
    destroyPipeline(m_lightingAdd);
    destroyPipeline(m_lightingDisneyAdd);
    destroyPipeline(m_lightingToonAdd);
    destroyPipeline(m_lightingComicAdd);
    destroyPipeline(m_lightingWatercolorAdd);
    destroyPipeline(m_lightingAddWide);
    destroyPipeline(m_lightingDisneyAddWide);
    destroyPipeline(m_lightingToonAddWide);
    destroyPipeline(m_lightingComicAddWide);
    destroyPipeline(m_lightingWatercolorAddWide);
    destroyPipeline(m_lightingSoftToon);
    destroyPipeline(m_lightingSoftToonAdd);
    destroyPipeline(m_lightingSoftToonAddWide);
    destroyPipeline(m_lightVolume);
    destroyPipeline(m_lightMark);
    destroyPipeline(m_lightRestore);
    destroyPipeline(m_depthResolve);
    destroyPipeline(m_decal);
    destroyPipeline(m_decalNormal);
    destroyPipeline(m_shadowMask);
    destroyPipeline(m_screenOcclusion);
    destroyPipeline(m_contactShadow);
    destroyPipeline(m_transparent);
    destroyPipeline(m_transparentAdditive);
    destroyPipeline(m_transparentEmissive);
    destroyPipeline(m_transparentOpaque);
    for (auto& entry : m_namedTransparent)
    {
        if (entry.second)
        {
            vkDestroyPipeline(device, entry.second, nullptr);
        }
    }
    m_namedTransparent.clear();
    destroyPipeline(m_ui);
    destroyPipeline(m_occlusionBox);
    m_occlusionVert.reset();
    m_occlusionFrag.reset();
    m_occlusionTried = false;
    destroyLayout(m_occlusionLayout);
    destroyLayout(m_shadowLayout);
    destroyLayout(m_lightingLayout);
    destroyLayout(m_volumeLayout);
    destroyLayout(m_decalLayout);
    destroyLayout(m_tonemapLayout);
    destroyLayout(m_tonemapDrawLayout);
    destroyLayout(m_temporalLayout);
    destroyPipeline(m_motion);
    destroyPipeline(m_motionShutter);
    m_motionVert.reset();
    m_motionFrag.reset();
    destroyLayout(m_motionLayout);
    destroyPipeline(m_motionHull);
    destroyPipeline(m_motionHullShutter);
    m_motionHullVert.reset();
    m_motionHullFrag.reset();
    destroyLayout(m_motionHullLayout);
    destroyPipeline(m_outline);
    destroyPipeline(m_outlineRing);
    m_outlineVert.reset();
    m_outlineFrag.reset();
    destroyLayout(m_outlineLayout);
    destroyPipeline(m_motionBlur);
    destroyLayout(m_motionBlurLayout);
    destroyPipeline(m_depthOfField);
    destroyLayout(m_depthOfFieldLayout);
    destroyPipeline(m_overdrawGequal);
    destroyPipeline(m_overdrawEqual);
    m_overdrawVert.reset();
    m_overdrawFrag.reset();
    destroyLayout(m_overdrawLayout);
    destroyLayout(m_exposureLayout);
    destroyPipeline(m_exposureMeter);
    destroyPipeline(m_tonemapAa);
    destroyPipeline(m_smaaTarget);
    destroyPipeline(m_taaResolve);
    destroyLayout(m_debugLayout);
    destroyLayout(m_screenBounceLayout);
    destroyLayout(m_screenReflectLayout);
    destroyPipeline(m_indirectTrace);
    destroyPipeline(m_indirectApply);
    destroyLayout(m_indirectTraceLayout);
    destroyLayout(m_indirectApplyLayout);
    destroyPipeline(m_shaftsMarch);
    destroyPipeline(m_shaftsApply);
    destroyLayout(m_shaftsMarchLayout);
    destroyLayout(m_shaftsApplyLayout);
    destroyLayout(m_bloomLayout);
    destroyLayout(m_uiLayout);
    destroyLayout(m_transparentLayout);
    destroyLayout(m_geometryLayout);

    m_geometryPass = VK_NULL_HANDLE;
    m_transparentPass = VK_NULL_HANDLE;
    m_programs = nullptr;
    m_device = nullptr;
}

std::string geometryCacheKey(const std::string& shaderName, bool doubleSided)
{
    if (!doubleSided)
    {
        return shaderName;
    }
    return shaderName + "#twoside";
}

VkPipeline VulkanPipelines::geometry(const std::string& shaderName, bool doubleSided)
{
    if (shaderName.empty() || !m_programs || !m_device)
    {
        logError("Material is missing a shader name");
        return VK_NULL_HANDLE;
    }

    const std::string key = geometryCacheKey(shaderName, doubleSided);
    auto it = m_geometry.find(key);
    if (it != m_geometry.end())
    {
        return it->second.pipeline;
    }

    CachedGeometry cached;
    const VkPipeline pipeline = createGeometryPipeline(
        cached,
        shaderName,
        VK_COMPARE_OP_GREATER_OR_EQUAL,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        false,
        true,
        doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);
    cached.pipeline = pipeline;
    m_geometry.emplace(key, std::move(cached));
    return pipeline;
}

VkPipeline VulkanPipelines::geometryEqual(const std::string& shaderName, bool doubleSided)
{
    if (!geometry(shaderName, doubleSided))
    {
        return VK_NULL_HANDLE;
    }
    const auto it = m_geometry.find(geometryCacheKey(shaderName, doubleSided));
    if (it == m_geometry.end())
    {
        return VK_NULL_HANDLE;
    }
    if (it->second.equalPipeline)
    {
        return it->second.equalPipeline;
    }
    it->second.equalPipeline = createGeometryPipeline(
        it->second,
        shaderName,
        VK_COMPARE_OP_EQUAL,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        true,
        true,
        doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);
    return it->second.equalPipeline;
}

VkPipeline VulkanPipelines::depthPrepass()
{
    if (m_depthPrepassTried)
    {
        return m_depthPrepass.pipeline;
    }
    m_depthPrepassTried = true;
    if (!m_programs || !m_device)
    {
        return VK_NULL_HANDLE;
    }
    m_depthPrepass.pipeline = createGeometryPipeline(
        m_depthPrepass,
        "depth_prepass",
        VK_COMPARE_OP_GREATER_OR_EQUAL,
        0,
        false,
        false);
    return m_depthPrepass.pipeline;
}

VkPipeline VulkanPipelines::occlusionBox()
{
    if (m_occlusionTried)
    {
        return m_occlusionBox;
    }
    m_occlusionTried = true;
    if (!m_programs || !m_device || !m_geometryPass)
    {
        return VK_NULL_HANDLE;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    m_occlusionVert.reset(m_programs->create("occlusion_box_vs", ProgramType::Vertex));
    m_occlusionVert->setSourceFile(shaderDir / "occlusion_box.vert.spv");
    m_occlusionFrag.reset(m_programs->create("occlusion_box_fs", ProgramType::Fragment));
    m_occlusionFrag->setSourceFile(shaderDir / "occlusion_box.frag.spv");
    if (!m_occlusionVert->load() || !m_occlusionFrag->load())
    {
        return VK_NULL_HANDLE;
    }

    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    range.size = 96;
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &layoutInfo, nullptr, &m_occlusionLayout),
            "vkCreatePipelineLayout(occlusion)"))
    {
        m_occlusionLayout = VK_NULL_HANDLE;
        return VK_NULL_HANDLE;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*m_occlusionVert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*m_occlusionFrag).fillPipelineStage(stages[1]);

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

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    depth.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachments[2]{};
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 2;
    blend.pAttachments = blendAttachments;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_occlusionLayout;
    pipeline.renderPass = m_geometryPass;
    pipeline.subpass = 0;

    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_occlusionBox),
            "vkCreateGraphicsPipelines(occlusion)"))
    {
        m_occlusionBox = VK_NULL_HANDLE;
    }
    return m_occlusionBox;
}

bool VulkanPipelines::createLayouts(const VulkanDescriptors& descriptors)
{
    VkPushConstantRange geometryPush{};
    geometryPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    geometryPush.size = kGeometryPushConstantSize;

    const VkDescriptorSetLayout geometrySets[] = {
        descriptors.frameLayout(), descriptors.materialLayout(), descriptors.skinLayout()};
    VkPipelineLayoutCreateInfo geometryInfo{};
    geometryInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    geometryInfo.setLayoutCount = 3;
    geometryInfo.pSetLayouts = geometrySets;
    geometryInfo.pushConstantRangeCount = 1;
    geometryInfo.pPushConstantRanges = &geometryPush;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &geometryInfo, nullptr, &m_geometryLayout), "vkCreatePipelineLayout"))
    {
        return false;
    }

    VkPushConstantRange transparentPush{};
    transparentPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    transparentPush.size = kTransparentPushConstantSize;
    VkPipelineLayoutCreateInfo transparentInfo = geometryInfo;
    transparentInfo.pPushConstantRanges = &transparentPush;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &transparentInfo, nullptr, &m_transparentLayout),
            "vkCreatePipelineLayout(transparent)"))
    {
        return false;
    }

    VkPushConstantRange shadowPush{};
    shadowPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    shadowPush.size = kShadowPushConstantSize;
    const VkDescriptorSetLayout shadowSets[] = {descriptors.skinLayout(), descriptors.materialLayout()};
    VkPipelineLayoutCreateInfo shadowLayoutInfo{};
    shadowLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    shadowLayoutInfo.setLayoutCount = 2;
    shadowLayoutInfo.pSetLayouts = shadowSets;
    shadowLayoutInfo.pushConstantRangeCount = 1;
    shadowLayoutInfo.pPushConstantRanges = &shadowPush;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &shadowLayoutInfo, nullptr, &m_shadowLayout), "vkCreatePipelineLayout(shadow)"))
    {
        return false;
    }

    const VkDescriptorSetLayout lightSets[] = {descriptors.frameLayout(), descriptors.debugLayout()};
    VkPushConstantRange lightPush{};
    lightPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    lightPush.size = static_cast<uint32_t>(sizeof(StencilLightPush));
    VkPipelineLayoutCreateInfo lightInfo{};
    lightInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    lightInfo.setLayoutCount = 2;
    lightInfo.pSetLayouts = lightSets;
    lightInfo.pushConstantRangeCount = 1;
    lightInfo.pPushConstantRanges = &lightPush;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &lightInfo, nullptr, &m_lightingLayout), "vkCreatePipelineLayout(light)"))
    {
        return false;
    }

    VkPushConstantRange volumePush{};
    volumePush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    volumePush.size = static_cast<uint32_t>(sizeof(StencilVolumePush));
    VkPipelineLayoutCreateInfo volumeInfo{};
    volumeInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    volumeInfo.pushConstantRangeCount = 1;
    volumeInfo.pPushConstantRanges = &volumePush;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &volumeInfo, nullptr, &m_volumeLayout), "vkCreatePipelineLayout(volume)"))
    {
        return false;
    }

    const VkDescriptorSetLayout decalSets[] = {
        descriptors.frameLayout(), descriptors.debugLayout(), descriptors.materialLayout()};
    VkPushConstantRange decalPush{};
    decalPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    decalPush.size = static_cast<uint32_t>(sizeof(DecalPush));
    VkPipelineLayoutCreateInfo decalInfo{};
    decalInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    decalInfo.setLayoutCount = 3;
    decalInfo.pSetLayouts = decalSets;
    decalInfo.pushConstantRangeCount = 1;
    decalInfo.pPushConstantRanges = &decalPush;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &decalInfo, nullptr, &m_decalLayout), "vkCreatePipelineLayout(decal)"))
    {
        return false;
    }

    VkDescriptorSetLayout hdrLayout = descriptors.hdrLayout();
    VkPipelineLayoutCreateInfo tonemapInfo{};
    tonemapInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    tonemapInfo.setLayoutCount = 1;
    tonemapInfo.pSetLayouts = &hdrLayout;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &tonemapInfo, nullptr, &m_tonemapLayout), "vkCreatePipelineLayout(tonemap)"))
    {
        return false;
    }

    // The picture, the exposure, the engine's grade table, and the scene's, which comes
    // as a material set so it has that cache's care of textures still in use.
    const VkDescriptorSetLayout tonemapSets[] = {hdrLayout, hdrLayout, hdrLayout, descriptors.materialLayout()};
    // tonemap.frag's GradeFlags: two vec4, the second with the scene grade's blend.
    VkPushConstantRange gradePush{};
    gradePush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gradePush.size = 32;
    VkPipelineLayoutCreateInfo tonemapDrawInfo{};
    tonemapDrawInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    tonemapDrawInfo.setLayoutCount = 4;
    tonemapDrawInfo.pSetLayouts = tonemapSets;
    tonemapDrawInfo.pushConstantRangeCount = 1;
    tonemapDrawInfo.pPushConstantRanges = &gradePush;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &tonemapDrawInfo, nullptr, &m_tonemapDrawLayout),
            "vkCreatePipelineLayout(tonemapDraw)"))
    {
        return false;
    }

    // Two mat4s and a vec4. Set 3 is the velocity image. Missing layout keeps the frame on spatial SMAA.
    const VkDescriptorSetLayout temporalSets[] = {hdrLayout, hdrLayout, hdrLayout, hdrLayout};
    VkPushConstantRange temporalPush{};
    temporalPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    temporalPush.size = 144;
    VkPipelineLayoutCreateInfo temporalInfo{};
    temporalInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    temporalInfo.setLayoutCount = 4;
    temporalInfo.pSetLayouts = temporalSets;
    temporalInfo.pushConstantRangeCount = 1;
    temporalInfo.pPushConstantRanges = &temporalPush;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &temporalInfo, nullptr, &m_temporalLayout),
            "vkCreatePipelineLayout(temporal)"))
    {
        m_temporalLayout = VK_NULL_HANDLE;
        logError("Temporal resolve pipeline failed; the frame stays spatial");
    }

    // Skin palette, the previous one (the same layout as set 1), plus two mat4s. A missing
    // layout leaves moving edges on the camera resolve.
    const VkDescriptorSetLayout motionSets[] = {descriptors.skinLayout(), descriptors.skinLayout()};
    const VkDescriptorSetLayout motionSet = motionSets[0];
    VkPushConstantRange motionPush{};
    motionPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    motionPush.size = 128;
    VkPipelineLayoutCreateInfo motionInfo{};
    motionInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    motionInfo.setLayoutCount = 2;
    motionInfo.pSetLayouts = motionSets;
    motionInfo.pushConstantRangeCount = 1;
    motionInfo.pPushConstantRanges = &motionPush;
    if (!motionSet ||
        !vkCheck(
            vkCreatePipelineLayout(m_device->device(), &motionInfo, nullptr, &m_motionLayout),
            "vkCreatePipelineLayout(motion)"))
    {
        m_motionLayout = VK_NULL_HANDLE;
        logError("Motion vectors are missing; moving edges stay on the current frame");
    }
    // The ink line's motion: the same two palettes, and its own block (motion_hull.vert),
    // which the fragment reads for the dissolve.
    VkPushConstantRange motionHullPush{};
    motionHullPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    motionHullPush.size = kMotionHullPushSize;
    VkPipelineLayoutCreateInfo motionHullInfo = motionInfo;
    motionHullInfo.pPushConstantRanges = &motionHullPush;
    if (!motionSet ||
        !vkCheck(
            vkCreatePipelineLayout(m_device->device(), &motionHullInfo, nullptr, &m_motionHullLayout),
            "vkCreatePipelineLayout(motionHull)"))
    {
        m_motionHullLayout = VK_NULL_HANDLE;
        logError("Ink line motion is missing; a moving line stays on the current frame under TAA");
    }

    VkDescriptorSetLayout outlineSet = descriptors.skinLayout();
    VkPushConstantRange outlinePush{};
    outlinePush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    outlinePush.size = kOutlinePushConstantSize;
    VkPipelineLayoutCreateInfo outlineInfo{};
    outlineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    outlineInfo.setLayoutCount = 1;
    outlineInfo.pSetLayouts = &outlineSet;
    outlineInfo.pushConstantRangeCount = 1;
    outlineInfo.pPushConstantRanges = &outlinePush;
    if (!outlineSet ||
        !vkCheck(
            vkCreatePipelineLayout(m_device->device(), &outlineInfo, nullptr, &m_outlineLayout),
            "vkCreatePipelineLayout(outline)"))
    {
        m_outlineLayout = VK_NULL_HANDLE;
        logError("Selection outline is missing");
    }

    // HDR plus velocity. A missing layout leaves moving meshes sharp.
    const VkDescriptorSetLayout blurSets[] = {hdrLayout, hdrLayout};
    VkPipelineLayoutCreateInfo blurInfo{};
    blurInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    blurInfo.setLayoutCount = 2;
    blurInfo.pSetLayouts = blurSets;
    if (!hdrLayout ||
        !vkCheck(
            vkCreatePipelineLayout(m_device->device(), &blurInfo, nullptr, &m_motionBlurLayout),
            "vkCreatePipelineLayout(motionBlur)"))
    {
        m_motionBlurLayout = VK_NULL_HANDLE;
        logError("Motion blur is missing; moving meshes stay sharp");
    }

    // The picture plus the depth, and the camera's focus. A missing layout leaves the
    // picture sharp.
    VkPushConstantRange focusPush{};
    focusPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    focusPush.size = kDepthOfFieldPushSize;
    VkPipelineLayoutCreateInfo focusInfo{};
    focusInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    focusInfo.setLayoutCount = 2;
    focusInfo.pSetLayouts = blurSets;
    focusInfo.pushConstantRangeCount = 1;
    focusInfo.pPushConstantRanges = &focusPush;
    if (!hdrLayout ||
        !vkCheck(
            vkCreatePipelineLayout(m_device->device(), &focusInfo, nullptr, &m_depthOfFieldLayout),
            "vkCreatePipelineLayout(depthOfField)"))
    {
        m_depthOfFieldLayout = VK_NULL_HANDLE;
        logError("Depth of field is missing; the picture stays sharp");
    }

    VkDescriptorSetLayout overdrawSet = descriptors.skinLayout();
    VkPushConstantRange overdrawPush{};
    overdrawPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    overdrawPush.size = kGeometryPushConstantSize;
    VkPipelineLayoutCreateInfo overdrawInfo{};
    overdrawInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    overdrawInfo.setLayoutCount = 1;
    overdrawInfo.pSetLayouts = &overdrawSet;
    overdrawInfo.pushConstantRangeCount = 1;
    overdrawInfo.pPushConstantRanges = &overdrawPush;
    if (!overdrawSet ||
        !vkCheck(
            vkCreatePipelineLayout(m_device->device(), &overdrawInfo, nullptr, &m_overdrawLayout),
            "vkCreatePipelineLayout(overdraw)"))
    {
        m_overdrawLayout = VK_NULL_HANDLE;
        logError("Quad overdraw view is missing");
    }

    const VkDescriptorSetLayout exposureSets[] = {hdrLayout, descriptors.debugLayout(), hdrLayout};
    VkPushConstantRange exposurePush{};
    exposurePush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    exposurePush.size = 16;
    VkPipelineLayoutCreateInfo exposureInfo{};
    exposureInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    exposureInfo.setLayoutCount = 3;
    exposureInfo.pSetLayouts = exposureSets;
    exposureInfo.pushConstantRangeCount = 1;
    exposureInfo.pPushConstantRanges = &exposurePush;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &exposureInfo, nullptr, &m_exposureLayout),
            "vkCreatePipelineLayout(exposure)"))
    {
        return false;
    }

    VkDescriptorSetLayout debugLayout = descriptors.debugLayout();
    VkPipelineLayoutCreateInfo debugInfo{};
    debugInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    debugInfo.setLayoutCount = 1;
    debugInfo.pSetLayouts = &debugLayout;
    if (!vkCheck(vkCreatePipelineLayout(m_device->device(), &debugInfo, nullptr, &m_debugLayout), "vkCreatePipelineLayout(debug)"))
    {
        return false;
    }

    const VkDescriptorSetLayout bounceSets[] = {descriptors.debugLayout(), descriptors.hdrLayout()};
    VkPipelineLayoutCreateInfo bounceInfo{};
    bounceInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    bounceInfo.setLayoutCount = 2;
    bounceInfo.pSetLayouts = bounceSets;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &bounceInfo, nullptr, &m_screenBounceLayout),
            "vkCreatePipelineLayout(screenBounce)"))
    {
        return false;
    }

    VkPushConstantRange reflectPush{};
    reflectPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    reflectPush.size = sizeof(float) * 16;
    const VkDescriptorSetLayout reflectSets[] = {
        descriptors.frameLayout(), descriptors.debugLayout(), descriptors.hdrLayout()};
    VkPipelineLayoutCreateInfo reflectInfo{};
    reflectInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    reflectInfo.setLayoutCount = 3;
    reflectInfo.pSetLayouts = reflectSets;
    reflectInfo.pushConstantRangeCount = 1;
    reflectInfo.pPushConstantRanges = &reflectPush;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &reflectInfo, nullptr, &m_screenReflectLayout),
            "vkCreatePipelineLayout(screenReflect)"))
    {
        return false;
    }

    // Bloom: single sampled source + fragment push (2x vec4).
    VkPushConstantRange bloomPush{};
    bloomPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bloomPush.size = 32;
    VkDescriptorSetLayout bloomSet = descriptors.hdrLayout();
    VkPipelineLayoutCreateInfo bloomInfo{};
    bloomInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    bloomInfo.setLayoutCount = 1;
    bloomInfo.pSetLayouts = &bloomSet;
    bloomInfo.pushConstantRangeCount = 1;
    bloomInfo.pPushConstantRanges = &bloomPush;
    if (!vkCheck(
            vkCreatePipelineLayout(m_device->device(), &bloomInfo, nullptr, &m_bloomLayout),
            "vkCreatePipelineLayout(bloom)"))
    {
        return false;
    }

    // UI: material set (albedo at binding 0) plus mvp, color, time, and three color effects.
    // 160 bytes. Vertex uses the first 80. Fragment reads the tail. One range covers both.
    VkPushConstantRange uiPush{};
    uiPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    uiPush.size = 160;
    VkDescriptorSetLayout uiSet = descriptors.materialLayout();
    VkPipelineLayoutCreateInfo uiInfo{};
    uiInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    uiInfo.setLayoutCount = 1;
    uiInfo.pSetLayouts = &uiSet;
    uiInfo.pushConstantRangeCount = 1;
    uiInfo.pPushConstantRanges = &uiPush;
    return vkCheck(vkCreatePipelineLayout(m_device->device(), &uiInfo, nullptr, &m_uiLayout), "vkCreatePipelineLayout(ui)");
}

bool VulkanPipelines::createLighting(
    VkRenderPass lightingPass,
    VkRenderPass shadowMaskPass,
    VkRenderPass depthResolvePass,
    VkRenderPass screenOcclusionPass)
{
    auto drop = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(m_device->device(), pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    drop(m_lighting);
    drop(m_lightingDisney);
    drop(m_lightingToon);
    drop(m_lightingComic);
    drop(m_lightingWatercolor);
    drop(m_lightingAdd);
    drop(m_lightingDisneyAdd);
    drop(m_lightingToonAdd);
    drop(m_lightingComicAdd);
    drop(m_lightingWatercolorAdd);
    drop(m_lightingAddWide);
    drop(m_lightingDisneyAddWide);
    drop(m_lightingToonAddWide);
    drop(m_lightingComicAddWide);
    drop(m_lightingWatercolorAddWide);
    drop(m_lightingSoftToon);
    drop(m_lightingSoftToonAdd);
    drop(m_lightingSoftToonAddWide);
    drop(m_lightVolume);
    drop(m_lightMark);
    drop(m_lightRestore);
    drop(m_depthResolve);
    drop(m_shadowMask);
    drop(m_screenOcclusion);
    drop(m_contactShadow);

    const char* lightFrags[] = {
        "deferred_light.frag.spv",
        "lighting_disney.frag.spv",
        "lighting_toon.frag.spv",
        "lighting_comic.frag.spv",
        "lighting_watercolor.frag.spv",
        "lighting_soft_toon.frag.spv"};
    constexpr int kLightFrags = 6;
    VkPipeline* ambientPipes[kLightFrags] = {
        &m_lighting, &m_lightingDisney, &m_lightingToon, &m_lightingComic, &m_lightingWatercolor, &m_lightingSoftToon};
    VkPipeline* shadePipes[kLightFrags] = {
        &m_lightingAdd,
        &m_lightingDisneyAdd,
        &m_lightingToonAdd,
        &m_lightingComicAdd,
        &m_lightingWatercolorAdd,
        &m_lightingSoftToonAdd};
    VkPipeline* widePipes[kLightFrags] = {
        &m_lightingAddWide,
        &m_lightingDisneyAddWide,
        &m_lightingToonAddWide,
        &m_lightingComicAddWide,
        &m_lightingWatercolorAddWide,
        &m_lightingSoftToonAddWide};
    bool lighting = true;
    for (int i = 0; i < kLightFrags; ++i)
    {
        lighting = lighting && createFullscreen(
                                   "deferred_light.vert.spv",
                                   lightFrags[i],
                                   lightingPass,
                                   m_lightingLayout,
                                   1,
                                   ambientPipes[i]);
    }
    if (!lighting)
    {
        return false;
    }
    for (int i = 0; i < kLightFrags; ++i)
    {
        if (!createFullscreen(
                "deferred_light.vert.spv",
                lightFrags[i],
                lightingPass,
                m_lightingLayout,
                1,
                shadePipes[i],
                kFullscreenAdditive | kFullscreenStencilShade) ||
            !createFullscreen(
                "deferred_light.vert.spv",
                lightFrags[i],
                lightingPass,
                m_lightingLayout,
                1,
                widePipes[i],
                kFullscreenAdditive))
        {
            logError("Stencil light pipeline failed for %s", lightFrags[i]);
        }
    }
    if (m_volumeLayout &&
        !createFullscreen(
            "light_volume.vert.spv",
            "light_volume.frag.spv",
            lightingPass,
            m_volumeLayout,
            1,
            &m_lightVolume,
            kFullscreenDepthLess | kFullscreenStencilMark | kFullscreenNoColor))
    {
        logError("Stencil volume pipeline failed; lights fall back to a fullscreen add");
    }
    if (!createFullscreen(
            "light_mark.vert.spv",
            "light_mark.frag.spv",
            lightingPass,
            m_lightingLayout,
            1,
            &m_lightMark,
            kFullscreenDepthLess | kFullscreenStencilMark | kFullscreenNoColor) ||
        !createFullscreen(
            "light_restore.vert.spv",
            "light_restore.frag.spv",
            lightingPass,
            m_lightingLayout,
            1,
            &m_lightRestore,
            kFullscreenStencilRestore | kFullscreenNoColor))
    {
        logError("Stencil mark or restore pipeline failed; lights fall back to a fullscreen add");
    }
    if (depthResolvePass &&
        !createFullscreen(
            "deferred_light.vert.spv",
            "depth_resolve.frag.spv",
            depthResolvePass,
            m_lightingLayout,
            0,
            &m_depthResolve,
            kFullscreenDepthReplace))
    {
        logError("Depth resolve pipeline failed");
        return false;
    }
    if (!shadowMaskPass)
    {
        return true;
    }
    if (!createFullscreen(
            "shadow_mask.vert.spv",
            "shadow_mask.frag.spv",
            shadowMaskPass,
            m_lightingLayout,
            1,
            &m_shadowMask))
    {
        return false;
    }
    if (!createFullscreen(
            "shadow_mask.vert.spv",
            "contact_shadow.frag.spv",
            shadowMaskPass,
            m_lightingLayout,
            1,
            &m_contactShadow))
    {
        drop(m_contactShadow);
        logError("Contact shadow pipeline failed; the sun mask stays as the cascades wrote it");
    }
    if (screenOcclusionPass &&
        !createFullscreen(
            "shadow_mask.vert.spv",
            "screen_occlusion.frag.spv",
            screenOcclusionPass,
            m_lightingLayout,
            2,
            &m_screenOcclusion))
    {
        drop(m_screenOcclusion);
        logError("Screen occlusion pipeline failed; ambient stays undarkened");
    }
    return true;
}

VkPipeline VulkanPipelines::createUnlitMeshPipeline(
    Program& vertex,
    Program& fragment,
    VkRenderPass renderPass,
    VkBool32 blendEnable,
    VkBlendFactor dstBlendFactor,
    VkBool32 depthWrite,
    VkCompareOp depthCompare,
    VkCullModeFlags cullMode,
    VkBool32 depthTest,
    VkColorComponentFlags colorWriteMask,
    VkBlendFactor srcBlendFactor,
    bool hullNormals,
    VkBlendOp colorBlendOp)
{
    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(vertex).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(fragment).fillPipelineStage(stages[1]);
    // How this pipeline blends, for the scene's fog (fog.glsl, mhFogForward): constant 0 of
    // a fragment shader that declares it (fog_frame_vulkan.glsl). One that does not ignores it.
    std::int32_t fogBlend = 0;
    if (blendEnable && srcBlendFactor == VK_BLEND_FACTOR_ZERO && dstBlendFactor == VK_BLEND_FACTOR_SRC_COLOR)
    {
        fogBlend = 2;
    }
    else if (blendEnable && dstBlendFactor == VK_BLEND_FACTOR_ONE)
    {
        fogBlend = 1;
    }
    VkSpecializationMapEntry fogEntry{};
    fogEntry.constantID = 0;
    fogEntry.offset = 0;
    fogEntry.size = sizeof(fogBlend);
    VkSpecializationInfo fogSpecialization{};
    fogSpecialization.mapEntryCount = 1;
    fogSpecialization.pMapEntries = &fogEntry;
    fogSpecialization.dataSize = sizeof(fogBlend);
    fogSpecialization.pData = &fogBlend;
    stages[1].pSpecializationInfo = &fogSpecialization;

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[9]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    setMeshAttribute(attrs[1], MeshAttr::TexCoord, packed);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    setMeshAttribute(attrs[2], MeshAttr::Normal, packed);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    setMeshAttribute(attrs[3], MeshAttr::Tangent, packed);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    setMeshAttribute(attrs[4], MeshAttr::BitangentSign, packed);
    attrs[5].location = 5;
    attrs[5].binding = 0;
    setMeshAttribute(attrs[5], MeshAttr::Color, packed);
    std::uint32_t bindingCount = 1;
    std::uint32_t attrCount = 6;
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);
    if (hullNormals)
    {
        attrs[attrCount].location = 8;
        attrs[attrCount].binding = 0;
        setMeshAttribute(attrs[attrCount], MeshAttr::HullNormal, packed);
        ++attrCount;
    }

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = bindingCount;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = attrCount;
    vertexInput.pVertexAttributeDescriptions = attrs;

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
    raster.cullMode = cullMode;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo msaa{};
    msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = depthTest;
    depth.depthWriteEnable = depthTest ? depthWrite : VK_FALSE;
    depth.depthCompareOp = depthCompare;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.blendEnable = blendEnable;
    blendAttachment.srcColorBlendFactor = srcBlendFactor;
    blendAttachment.dstColorBlendFactor = dstBlendFactor;
    blendAttachment.colorBlendOp = colorBlendOp;
    blendAttachment.srcAlphaBlendFactor = srcBlendFactor;
    blendAttachment.dstAlphaBlendFactor = dstBlendFactor;
    blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.colorWriteMask = colorWriteMask;

    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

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
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = m_transparentLayout;
    info.renderPass = renderPass;
    info.subpass = 0;

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &info, nullptr, &pipeline),
            "vkCreateGraphicsPipelines(unlit)"))
    {
        return VK_NULL_HANDLE;
    }
    return pipeline;
}

bool VulkanPipelines::createTransparent(VkRenderPass transparentPass)
{
    m_transparentPass = transparentPass;
    const VkDevice device = m_device->device();
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(m_transparent);
    destroyPipeline(m_transparentAdditive);
    destroyPipeline(m_transparentEmissive);
    destroyPipeline(m_transparentOpaque);
    for (auto& entry : m_namedTransparent)
    {
        destroyPipeline(entry.second);
    }
    m_namedTransparent.clear();

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    std::unique_ptr<Program> vert(m_programs->create("transparent_vs", ProgramType::Vertex));
    vert->setSourceFile(shaderDir / "transparent.vert.spv");
    std::unique_ptr<Program> frag(m_programs->create("transparent_fs", ProgramType::Fragment));
    frag->setSourceFile(shaderDir / "transparent.frag.spv");
    if (!vert->load() || !frag->load())
    {
        return false;
    }

    m_transparent = createUnlitMeshPipeline(
        *vert,
        *frag,
        transparentPass,
        VK_TRUE,
        VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        VK_FALSE,
        VK_COMPARE_OP_GREATER);
    // Particle/sprite Additive: master NONE cull. Camera depth is reverse-Z.
    m_transparentAdditive = createUnlitMeshPipeline(
        *vert, *frag, transparentPass, VK_TRUE, VK_BLEND_FACTOR_ONE, VK_FALSE, VK_COMPARE_OP_GREATER);
    // Emissive overlay: greater-or-equal + back-cull (do not double-ADD faces).
    m_transparentEmissive = createUnlitMeshPipeline(
        *vert,
        *frag,
        transparentPass,
        VK_TRUE,
        VK_BLEND_FACTOR_ONE,
        VK_FALSE,
        VK_COMPARE_OP_GREATER_OR_EQUAL,
        VK_CULL_MODE_BACK_BIT);
    m_transparentOpaque = createUnlitMeshPipeline(
        *vert, *frag, transparentPass, VK_FALSE, VK_BLEND_FACTOR_ONE, VK_TRUE, VK_COMPARE_OP_GREATER);
    return m_transparent && m_transparentAdditive && m_transparentEmissive && m_transparentOpaque;
}

VkPipeline VulkanPipelines::namedTransparent(const std::string& shaderName, int blendMode)
{
    if (shaderName.empty() || !m_programs || !m_device || !m_transparentPass)
    {
        return VK_NULL_HANDLE;
    }

    const std::string key = shaderName + "#" + std::to_string(blendMode);
    const auto it = m_namedTransparent.find(key);
    if (it != m_namedTransparent.end())
    {
        return it->second;
    }

    VkPipeline pipeline = VK_NULL_HANDLE;
    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    std::unique_ptr<Program> vert(m_programs->create(shaderName + "_vs", ProgramType::Vertex));
    vert->setSourceFile(shaderDir / (shaderName + ".vert.spv"));
    std::unique_ptr<Program> frag(m_programs->create(shaderName + "_fs", ProgramType::Fragment));
    frag->setSourceFile(shaderDir / (shaderName + ".frag.spv"));
    if (vert->load() && frag->load())
    {
        VkBool32 blendEnable = VK_TRUE;
        VkBlendFactor src = VK_BLEND_FACTOR_ONE;
        VkBlendFactor dst = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        VkBool32 depthWrite = VK_FALSE;
        VkCompareOp depthCompare = VK_COMPARE_OP_GREATER;
        const bool water = shaderName == "water";
        VkCullModeFlags cullMode = water ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
        if (shaderName == "outline_hull")
        {
            // The ink line: the back faces of the mesh, pushed out past its silhouette.
            // Where they are behind its front faces the depth test drops them. It is
            // opaque, and writes its depth: the depth of field and the temporal resolve
            // then find it at its mesh's distance, and its motion pass draws over it.
            cullMode = VK_CULL_MODE_FRONT_BIT;
            depthWrite = VK_TRUE;
        }
        VkColorComponentFlags writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (water)
        {
            writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        }
        if (blendMode == 1)
        {
            // Additive (particles/sprites): master NONE. Depth compare stays greater.
            dst = VK_BLEND_FACTOR_ONE;
        }
        else if (blendMode == 2)
        {
            blendEnable = VK_FALSE;
            depthWrite = VK_TRUE;
        }
        else if (blendMode == 3)
        {
            // Emissive overlay: greater-or-equal + back-cull.
            dst = VK_BLEND_FACTOR_ONE;
            depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
            cullMode = VK_CULL_MODE_BACK_BIT;
        }
        else if (blendMode == 4)
        {
            // Multiply: dst.rgb *= src. Leave HDR alpha alone.
            src = VK_BLEND_FACTOR_ZERO;
            dst = VK_BLEND_FACTOR_SRC_COLOR;
            writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        }
        VkBlendOp colorOp = VK_BLEND_OP_ADD;
        if (blendMode == 5)
        {
            // Subtract: dst.rgb -= src.rgb. Leave HDR alpha alone.
            dst = VK_BLEND_FACTOR_ONE;
            colorOp = VK_BLEND_OP_REVERSE_SUBTRACT;
            writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        }
        pipeline = createUnlitMeshPipeline(
            *vert,
            *frag,
            m_transparentPass,
            blendEnable,
            dst,
            depthWrite,
            depthCompare,
            cullMode,
            VK_TRUE,
            writeMask,
            src,
            shaderName == "outline_hull",
            colorOp);
    }

    m_namedTransparent.emplace(key, pipeline);
    return pipeline;
}

VkPipeline VulkanPipelines::namedHalf(const std::string& shaderName, int blendMode)
{
    if (shaderName.empty() || !m_programs || !m_device || !m_halfParticlePass)
    {
        return VK_NULL_HANDLE;
    }

    const std::string key = shaderName + "#" + std::to_string(blendMode);
    const auto it = m_namedHalf.find(key);
    if (it != m_namedHalf.end())
    {
        return it->second;
    }

    VkPipeline pipeline = VK_NULL_HANDLE;
    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    std::unique_ptr<Program> vert(m_programs->create(shaderName + "_half_vs", ProgramType::Vertex));
    vert->setSourceFile(shaderDir / (shaderName + ".vert.spv"));
    std::unique_ptr<Program> frag(m_programs->create(shaderName + "_half_fs", ProgramType::Fragment));
    frag->setSourceFile(shaderDir / (shaderName + ".frag.spv"));
    if (vert->load() && frag->load())
    {
        VkBool32 blendEnable = VK_TRUE;
        VkBlendFactor dst = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        VkColorComponentFlags writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (blendMode == 1 || blendMode == 3)
        {
            dst = VK_BLEND_FACTOR_ONE;
            // Cleared alpha stays 0 so the premultiplied composite adds, matching full-res ONE, ONE.
            writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        }
        else if (blendMode == 2)
        {
            blendEnable = VK_FALSE;
        }
        pipeline = createUnlitMeshPipeline(
            *vert,
            *frag,
            m_halfParticlePass,
            blendEnable,
            dst,
            VK_FALSE,
            VK_COMPARE_OP_ALWAYS,
            VK_CULL_MODE_NONE,
            VK_FALSE,
            writeMask);
    }

    m_namedHalf.emplace(key, pipeline);
    return pipeline;
}

void VulkanPipelines::destroyPresent()
{
    if (!m_device || !m_device->device())
    {
        return;
    }
    if (m_tonemap)
    {
        vkDestroyPipeline(m_device->device(), m_tonemap, nullptr);
        m_tonemap = VK_NULL_HANDLE;
    }
    if (m_smaa)
    {
        vkDestroyPipeline(m_device->device(), m_smaa, nullptr);
        m_smaa = VK_NULL_HANDLE;
    }
    if (m_temporal)
    {
        vkDestroyPipeline(m_device->device(), m_temporal, nullptr);
        m_temporal = VK_NULL_HANDLE;
    }
    if (m_taaPresent)
    {
        vkDestroyPipeline(m_device->device(), m_taaPresent, nullptr);
        m_taaPresent = VK_NULL_HANDLE;
    }
    if (m_debug)
    {
        vkDestroyPipeline(m_device->device(), m_debug, nullptr);
        m_debug = VK_NULL_HANDLE;
    }
    if (m_ui)
    {
        vkDestroyPipeline(m_device->device(), m_ui, nullptr);
        m_ui = VK_NULL_HANDLE;
    }
    if (m_overdrawView)
    {
        vkDestroyPipeline(m_device->device(), m_overdrawView, nullptr);
        m_overdrawView = VK_NULL_HANDLE;
    }
    if (m_outlineRing)
    {
        vkDestroyPipeline(m_device->device(), m_outlineRing, nullptr);
        m_outlineRing = VK_NULL_HANDLE;
    }
}

bool VulkanPipelines::createPresent(VkRenderPass swapchainPass)
{
    destroyPresent();
    const bool ok = createFullscreen(
                        "tonemap.vert.spv",
                        "tonemap.frag.spv",
                        swapchainPass,
                        m_tonemapDrawLayout,
                        1,
                        &m_tonemap) &&
                    createFullscreen(
                        "gbuffer_debug.vert.spv",
                        "gbuffer_debug.frag.spv",
                        swapchainPass,
                        m_debugLayout,
                        1,
                        &m_debug) &&
                    createUi(swapchainPass);
    if (ok &&
        !createFullscreen("tonemap.vert.spv", "smaa.frag.spv", swapchainPass, m_tonemapLayout, 1, &m_smaa))
    {
        if (m_smaa)
        {
            vkDestroyPipeline(m_device->device(), m_smaa, nullptr);
            m_smaa = VK_NULL_HANDLE;
        }
        logError("SMAA pipeline failed; edges stay aliased");
    }
    if (ok && m_temporalLayout &&
        !createFullscreen("tonemap.vert.spv", "temporal.frag.spv", swapchainPass, m_temporalLayout, 1, &m_temporal))
    {
        if (m_temporal)
        {
            vkDestroyPipeline(m_device->device(), m_temporal, nullptr);
            m_temporal = VK_NULL_HANDLE;
        }
        logError("Temporal resolve pipeline failed; the frame stays spatial");
    }
    if (ok && m_tonemapLayout &&
        !createFullscreen(
            "tonemap.vert.spv", "taa_present.frag.spv", swapchainPass, m_tonemapLayout, 1, &m_taaPresent))
    {
        if (m_taaPresent)
        {
            vkDestroyPipeline(m_device->device(), m_taaPresent, nullptr);
            m_taaPresent = VK_NULL_HANDLE;
        }
        logError("Temporal anti-aliasing present pipeline failed; the frame stays on SMAA");
    }
    if (ok && m_tonemapLayout &&
        !createFullscreen(
            "tonemap.vert.spv", "overdraw_view.frag.spv", swapchainPass, m_tonemapLayout, 1, &m_overdrawView))
    {
        if (m_overdrawView)
        {
            vkDestroyPipeline(m_device->device(), m_overdrawView, nullptr);
            m_overdrawView = VK_NULL_HANDLE;
        }
        logError("Quad overdraw view is missing");
    }
    if (ok && m_tonemapLayout &&
        !createFullscreen(
            "tonemap.vert.spv",
            "outline_ring.frag.spv",
            swapchainPass,
            m_tonemapLayout,
            1,
            &m_outlineRing,
            kFullscreenPremul))
    {
        if (m_outlineRing)
        {
            vkDestroyPipeline(m_device->device(), m_outlineRing, nullptr);
            m_outlineRing = VK_NULL_HANDLE;
        }
        logError("Selection outline is missing");
    }
    return ok;
}

bool VulkanPipelines::createAa(VkRenderPass aaPass)
{
    if (m_device && m_device->device() && m_tonemapAa)
    {
        vkDestroyPipeline(m_device->device(), m_tonemapAa, nullptr);
        m_tonemapAa = VK_NULL_HANDLE;
    }
    if (m_device && m_device->device() && m_smaaTarget)
    {
        vkDestroyPipeline(m_device->device(), m_smaaTarget, nullptr);
        m_smaaTarget = VK_NULL_HANDLE;
    }
    if (!aaPass || !m_tonemapDrawLayout)
    {
        return true;
    }
    if (!createFullscreen(
            "tonemap.vert.spv", "tonemap.frag.spv", aaPass, m_tonemapDrawLayout, 1, &m_tonemapAa))
    {
        if (m_tonemapAa)
        {
            vkDestroyPipeline(m_device->device(), m_tonemapAa, nullptr);
            m_tonemapAa = VK_NULL_HANDLE;
        }
        logError("SMAA color target pipeline failed; edges stay aliased");
    }
    if (m_tonemapLayout &&
        !createFullscreen("tonemap.vert.spv", "smaa.frag.spv", aaPass, m_tonemapLayout, 1, &m_smaaTarget))
    {
        if (m_smaaTarget)
        {
            vkDestroyPipeline(m_device->device(), m_smaaTarget, nullptr);
            m_smaaTarget = VK_NULL_HANDLE;
        }
        logError("Temporal resolve pipeline failed; the frame stays spatial");
    }
    return true;
}

bool VulkanPipelines::createTaa(VkRenderPass historyPass)
{
    if (m_device && m_device->device() && m_taaResolve)
    {
        vkDestroyPipeline(m_device->device(), m_taaResolve, nullptr);
        m_taaResolve = VK_NULL_HANDLE;
    }
    if (!historyPass || !m_temporalLayout)
    {
        return true;
    }
    if (!createFullscreen(
            "tonemap.vert.spv", "taa_resolve.frag.spv", historyPass, m_temporalLayout, 1, &m_taaResolve))
    {
        if (m_taaResolve)
        {
            vkDestroyPipeline(m_device->device(), m_taaResolve, nullptr);
            m_taaResolve = VK_NULL_HANDLE;
        }
        logError("Temporal anti-aliasing resolve pipeline failed; the frame stays on SMAA");
    }
    return true;
}

bool VulkanPipelines::createMotion(VkRenderPass motionPass)
{
    if (m_device && m_device->device())
    {
        if (m_motion)
        {
            vkDestroyPipeline(m_device->device(), m_motion, nullptr);
            m_motion = VK_NULL_HANDLE;
        }
        if (m_motionShutter)
        {
            vkDestroyPipeline(m_device->device(), m_motionShutter, nullptr);
            m_motionShutter = VK_NULL_HANDLE;
        }
    }
    m_motionVert.reset();
    m_motionFrag.reset();
    if (!m_device || !m_programs || !motionPass || !m_motionLayout)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
        return false;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    m_motionVert.reset(m_programs->create("motion_vs", ProgramType::Vertex));
    m_motionVert->setSourceFile(shaderDir / "motion.vert.spv");
    m_motionFrag.reset(m_programs->create("motion_fs", ProgramType::Fragment));
    m_motionFrag->setSourceFile(shaderDir / "motion.frag.spv");
    if (!m_motionVert->load() || !m_motionFrag->load())
    {
        m_motionVert.reset();
        m_motionFrag.reset();
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*m_motionVert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*m_motionFrag).fillPipelineStage(stages[1]);

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[7]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    setMeshAttribute(attrs[1], MeshAttr::TexCoord, packed);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    setMeshAttribute(attrs[2], MeshAttr::Normal, packed);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    setMeshAttribute(attrs[3], MeshAttr::Tangent, packed);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    setMeshAttribute(attrs[4], MeshAttr::BitangentSign, packed);
    std::uint32_t bindingCount = 1;
    std::uint32_t attrCount = 5;
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = bindingCount;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = attrCount;
    vertexInput.pVertexAttributeDescriptions = attrs;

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
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo msaa{};
    msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_EQUAL;
    depth.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    // RG is this slot's history uv. BA stays at the clear so the shutter pass can fill it.
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_motionLayout;
    pipeline.renderPass = motionPass;
    pipeline.subpass = 0;

    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_motion),
            "vkCreateGraphicsPipelines(motion)"))
    {
        if (m_motion)
        {
            vkDestroyPipeline(m_device->device(), m_motion, nullptr);
            m_motion = VK_NULL_HANDLE;
        }
        m_motionVert.reset();
        m_motionFrag.reset();
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
        return false;
    }

    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_motionShutter),
            "vkCreateGraphicsPipelines(motionShutter)"))
    {
        if (m_motionShutter)
        {
            vkDestroyPipeline(m_device->device(), m_motionShutter, nullptr);
            m_motionShutter = VK_NULL_HANDLE;
        }
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion blur is missing; moving meshes stay sharp");
        }
    }
    return true;
}

bool VulkanPipelines::createMotionHull(VkRenderPass motionPass)
{
    if (m_device && m_device->device())
    {
        if (m_motionHull)
        {
            vkDestroyPipeline(m_device->device(), m_motionHull, nullptr);
            m_motionHull = VK_NULL_HANDLE;
        }
        if (m_motionHullShutter)
        {
            vkDestroyPipeline(m_device->device(), m_motionHullShutter, nullptr);
            m_motionHullShutter = VK_NULL_HANDLE;
        }
    }
    m_motionHullVert.reset();
    m_motionHullFrag.reset();
    const auto missing = []() {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Ink line motion is missing; a moving line stays on the current frame under TAA");
        }
        return false;
    };
    if (!m_device || !m_programs || !motionPass || !m_motionHullLayout)
    {
        return missing();
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    m_motionHullVert.reset(m_programs->create("motion_hull_vs", ProgramType::Vertex));
    m_motionHullVert->setSourceFile(shaderDir / "motion_hull.vert.spv");
    m_motionHullFrag.reset(m_programs->create("motion_hull_fs", ProgramType::Fragment));
    m_motionHullFrag->setSourceFile(shaderDir / "motion_hull.frag.spv");
    if (!m_motionHullVert->load() || !m_motionHullFrag->load())
    {
        m_motionHullVert.reset();
        m_motionHullFrag.reset();
        return missing();
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*m_motionHullVert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*m_motionHullFrag).fillPipelineStage(stages[1]);

    // The line's colour pipeline reads these (createUnlitMeshPipeline with hullNormals):
    // the vertex colour's alpha thins the line, and location 8 is the normal it is pushed
    // along.
    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attrs[9]{};
    const MeshAttr fields[] = {
        MeshAttr::Position, MeshAttr::TexCoord, MeshAttr::Normal, MeshAttr::Tangent, MeshAttr::BitangentSign, MeshAttr::Color};
    std::uint32_t attrCount = 0;
    for (std::uint32_t i = 0; i < 6; ++i)
    {
        attrs[attrCount].location = i;
        attrs[attrCount].binding = 0;
        setMeshAttribute(attrs[attrCount], fields[i], packed);
        ++attrCount;
    }
    attrs[attrCount].location = 8;
    attrs[attrCount].binding = 0;
    setMeshAttribute(attrs[attrCount], MeshAttr::HullNormal, packed);
    ++attrCount;
    std::uint32_t bindingCount = 1;
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = bindingCount;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = attrCount;
    vertexInput.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    // The hull's back faces, as the line draws them.
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_FRONT_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo msaa{};
    msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // Nearer or equal over the depth the line wrote: the vertex stage pulls the hull a
    // little nearer than the line drew it (kHullMotionNearer).
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    depth.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_motionHullLayout;
    pipeline.renderPass = motionPass;
    pipeline.subpass = 0;
    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_motionHull),
            "vkCreateGraphicsPipelines(motionHull)"))
    {
        m_motionHull = VK_NULL_HANDLE;
        m_motionHullVert.reset();
        m_motionHullFrag.reset();
        return missing();
    }
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_motionHullShutter),
            "vkCreateGraphicsPipelines(motionHullShutter)"))
    {
        m_motionHullShutter = VK_NULL_HANDLE;
    }
    return true;
}

bool VulkanPipelines::createOutline(VkRenderPass outlinePass)
{
    if (m_device && m_device->device() && m_outline)
    {
        vkDestroyPipeline(m_device->device(), m_outline, nullptr);
        m_outline = VK_NULL_HANDLE;
    }
    m_outlineVert.reset();
    m_outlineFrag.reset();
    if (!m_device || !m_programs || !outlinePass || !m_outlineLayout)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
        return false;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    m_outlineVert.reset(m_programs->create("outline_mask_vs", ProgramType::Vertex));
    m_outlineVert->setSourceFile(shaderDir / "outline_mask.vert.spv");
    m_outlineFrag.reset(m_programs->create("outline_mask_fs", ProgramType::Fragment));
    m_outlineFrag->setSourceFile(shaderDir / "outline_mask.frag.spv");
    if (!m_outlineVert->load() || !m_outlineFrag->load())
    {
        m_outlineVert.reset();
        m_outlineFrag.reset();
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*m_outlineVert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*m_outlineFrag).fillPipelineStage(stages[1]);

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[7]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    setMeshAttribute(attrs[1], MeshAttr::TexCoord, packed);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    setMeshAttribute(attrs[2], MeshAttr::Normal, packed);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    setMeshAttribute(attrs[3], MeshAttr::Tangent, packed);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    setMeshAttribute(attrs[4], MeshAttr::BitangentSign, packed);
    std::uint32_t bindingCount = 1;
    std::uint32_t attrCount = 5;
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = bindingCount;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = attrCount;
    vertexInput.pVertexAttributeDescriptions = attrs;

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
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;
    // The mask is drawn without the TAA jitter over a depth that has it, so no fragment
    // lands on the depth its mesh wrote: it is brought a little nearer (depth is reversed)
    // and passes where it is at least as near as what is there.
    raster.depthBiasEnable = VK_TRUE;
    raster.depthBiasConstantFactor = 16.f;
    raster.depthBiasSlopeFactor = 2.f;

    VkPipelineMultisampleStateCreateInfo msaa{};
    msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    depth.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                     VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_outlineLayout;
    pipeline.renderPass = outlinePass;
    pipeline.subpass = 0;

    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_outline),
            "vkCreateGraphicsPipelines(outline)"))
    {
        if (m_outline)
        {
            vkDestroyPipeline(m_device->device(), m_outline, nullptr);
            m_outline = VK_NULL_HANDLE;
        }
        m_outlineVert.reset();
        m_outlineFrag.reset();
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
        return false;
    }
    return true;
}

bool VulkanPipelines::createMotionBlur(VkRenderPass pass)
{
    if (m_device && m_device->device() && m_motionBlur)
    {
        vkDestroyPipeline(m_device->device(), m_motionBlur, nullptr);
        m_motionBlur = VK_NULL_HANDLE;
    }
    if (!pass || !m_motionBlurLayout)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion blur is missing; moving meshes stay sharp");
        }
        return false;
    }
    if (!createFullscreen(
            "tonemap.vert.spv", "motion_blur.frag.spv", pass, m_motionBlurLayout, 1, &m_motionBlur))
    {
        if (m_motionBlur)
        {
            vkDestroyPipeline(m_device->device(), m_motionBlur, nullptr);
            m_motionBlur = VK_NULL_HANDLE;
        }
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion blur is missing; moving meshes stay sharp");
        }
        return false;
    }
    return true;
}

bool VulkanPipelines::createDepthOfField(VkRenderPass pass)
{
    if (m_device && m_device->device() && m_depthOfField)
    {
        vkDestroyPipeline(m_device->device(), m_depthOfField, nullptr);
        m_depthOfField = VK_NULL_HANDLE;
    }
    if (!pass || !m_depthOfFieldLayout ||
        !createFullscreen(
            "tonemap.vert.spv", "depth_of_field.frag.spv", pass, m_depthOfFieldLayout, 1, &m_depthOfField))
    {
        if (m_device && m_device->device() && m_depthOfField)
        {
            vkDestroyPipeline(m_device->device(), m_depthOfField, nullptr);
        }
        m_depthOfField = VK_NULL_HANDLE;
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Depth of field is missing; the picture stays sharp");
        }
        return false;
    }
    return true;
}

bool VulkanPipelines::createOverdraw(VkRenderPass pass)
{
    auto dropPipeline = [&](VkPipeline& pipeline) {
        if (m_device && m_device->device() && pipeline)
        {
            vkDestroyPipeline(m_device->device(), pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    dropPipeline(m_overdrawGequal);
    dropPipeline(m_overdrawEqual);
    m_overdrawVert.reset();
    m_overdrawFrag.reset();
    if (!m_device || !m_programs || !pass || !m_overdrawLayout)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Quad overdraw view is missing");
        }
        return false;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    m_overdrawVert.reset(m_programs->create("overdraw_vs", ProgramType::Vertex));
    m_overdrawVert->setSourceFile(shaderDir / "overdraw.vert.spv");
    m_overdrawFrag.reset(m_programs->create("overdraw_fs", ProgramType::Fragment));
    m_overdrawFrag->setSourceFile(shaderDir / "overdraw.frag.spv");
    if (!m_overdrawVert->load() || !m_overdrawFrag->load())
    {
        m_overdrawVert.reset();
        m_overdrawFrag.reset();
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Quad overdraw view is missing");
        }
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*m_overdrawVert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*m_overdrawFrag).fillPipelineStage(stages[1]);

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attrs[7]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    setMeshAttribute(attrs[1], MeshAttr::TexCoord, packed);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    setMeshAttribute(attrs[2], MeshAttr::Normal, packed);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    setMeshAttribute(attrs[3], MeshAttr::Tangent, packed);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    setMeshAttribute(attrs[4], MeshAttr::BitangentSign, packed);
    std::uint32_t bindingCount = 1;
    std::uint32_t attrCount = 5;
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);

    auto makePipeline = [&](VkCompareOp compare, VkPipeline* out) -> bool {
        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = bindingCount;
        vertexInput.pVertexBindingDescriptions = bindings;
        vertexInput.vertexAttributeDescriptionCount = attrCount;
        vertexInput.pVertexAttributeDescriptions = attrs;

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
        raster.cullMode = VK_CULL_MODE_BACK_BIT;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;

        VkPipelineMultisampleStateCreateInfo msaa{};
        msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = compare;

        VkPipelineColorBlendAttachmentState blendAttachment{};
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = 1;
        blend.pAttachments = &blendAttachment;

        const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamicStates;

        VkGraphicsPipelineCreateInfo pipeline{};
        pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipeline.stageCount = 2;
        pipeline.pStages = stages;
        pipeline.pVertexInputState = &vertexInput;
        pipeline.pInputAssemblyState = &inputAssembly;
        pipeline.pViewportState = &viewport;
        pipeline.pRasterizationState = &raster;
        pipeline.pMultisampleState = &msaa;
        pipeline.pDepthStencilState = &depth;
        pipeline.pColorBlendState = &blend;
        pipeline.pDynamicState = &dynamic;
        pipeline.layout = m_overdrawLayout;
        pipeline.renderPass = pass;
        pipeline.subpass = 0;
        return vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, out),
            "vkCreateGraphicsPipelines(overdraw)");
    };

    if (!makePipeline(VK_COMPARE_OP_GREATER_OR_EQUAL, &m_overdrawGequal) ||
        !makePipeline(VK_COMPARE_OP_EQUAL, &m_overdrawEqual))
    {
        dropPipeline(m_overdrawGequal);
        dropPipeline(m_overdrawEqual);
        m_overdrawVert.reset();
        m_overdrawFrag.reset();
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Quad overdraw view is missing");
        }
        return false;
    }
    return true;
}

void VulkanPipelines::destroyBloom()
{
    if (!m_device || !m_device->device())
    {
        m_bloomPrefilter = VK_NULL_HANDLE;
        m_bloomDownsample = VK_NULL_HANDLE;
        m_bloomUpsampleAdd = VK_NULL_HANDLE;
        m_bloomCombine = VK_NULL_HANDLE;
        m_screenBounce = VK_NULL_HANDLE;
        m_screenReflect = VK_NULL_HANDLE;
        m_skinScatter = VK_NULL_HANDLE;
        m_distanceFog = VK_NULL_HANDLE;
        return;
    }
    const VkDevice device = m_device->device();
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(m_bloomPrefilter);
    destroyPipeline(m_bloomDownsample);
    destroyPipeline(m_bloomUpsampleAdd);
    destroyPipeline(m_bloomCombine);
    destroyPipeline(m_screenBounce);
    destroyPipeline(m_screenReflect);
    destroyPipeline(m_skinScatter);
    destroyPipeline(m_distanceFog);
}

void VulkanPipelines::destroyHalf()
{
    if (!m_device || !m_device->device())
    {
        m_halfMinMax = VK_NULL_HANDLE;
        m_halfScene = VK_NULL_HANDLE;
        m_halfComposite = VK_NULL_HANDLE;
        m_namedHalf.clear();
        m_halfParticlePass = VK_NULL_HANDLE;
        return;
    }
    const VkDevice device = m_device->device();
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(m_halfMinMax);
    destroyPipeline(m_halfScene);
    destroyPipeline(m_halfComposite);
    for (auto& entry : m_namedHalf)
    {
        destroyPipeline(entry.second);
    }
    m_namedHalf.clear();
    m_halfParticlePass = VK_NULL_HANDLE;
}

bool VulkanPipelines::createHalf(VkRenderPass halfPass)
{
    destroyHalf();
    if (!halfPass || !m_debugLayout || !m_tonemapLayout)
    {
        return true;
    }
    if (!createFullscreen(
            "half_minmax.vert.spv",
            "half_minmax.frag.spv",
            halfPass,
            m_debugLayout,
            1,
            &m_halfMinMax) ||
        !createFullscreen(
            "half_scene.vert.spv", "half_scene.frag.spv", halfPass, m_tonemapLayout, 1, &m_halfScene))
    {
        destroyHalf();
        logError("Half-res downsample pipeline failed; the frame is unchanged");
        return true;
    }
    if (m_transparentPass &&
        !createFullscreen(
            "half_composite.vert.spv",
            "half_composite.frag.spv",
            m_transparentPass,
            m_tonemapLayout,
            1,
            &m_halfComposite,
            kFullscreenPremul))
    {
        if (m_halfComposite)
        {
            vkDestroyPipeline(m_device->device(), m_halfComposite, nullptr);
            m_halfComposite = VK_NULL_HANDLE;
        }
        logError("Half-res composite pipeline failed; large particles stay full resolution");
    }
    return true;
}

bool VulkanPipelines::createBloom(VkRenderPass bloomClearPass, VkRenderPass bloomLoadPass)
{
    destroyBloom();
    if (!bloomClearPass || !bloomLoadPass || !m_bloomLayout)
    {
        return true; // Soft / optional — treat missing bloom passes as no-op success
    }
    const bool bloom = createFullscreen(
                           "bloom_prefilter.vert.spv",
                           "bloom_prefilter.frag.spv",
                           bloomClearPass,
                           m_bloomLayout,
                           1,
                           &m_bloomPrefilter) &&
                       createFullscreen(
                           "bloom_downsample.vert.spv",
                           "bloom_downsample.frag.spv",
                           bloomClearPass,
                           m_bloomLayout,
                           1,
                           &m_bloomDownsample) &&
                       createFullscreen(
                           "bloom_upsample.vert.spv",
                           "bloom_upsample.frag.spv",
                           bloomLoadPass,
                           m_bloomLayout,
                           1,
                           &m_bloomUpsampleAdd,
                           true) &&
                       createFullscreen(
                           "bloom_combine.vert.spv",
                           "bloom_combine.frag.spv",
                           bloomLoadPass,
                           m_bloomLayout,
                           1,
                           &m_bloomCombine,
                           true);
    if (bloom && m_screenBounceLayout)
    {
        createFullscreen(
            "indirect_screen.vert.spv",
            "indirect_screen.frag.spv",
            bloomLoadPass,
            m_screenBounceLayout,
            1,
            &m_screenBounce,
            kFullscreenAdditive);
    }
    if (bloom && m_screenReflectLayout)
    {
        createFullscreen(
            "reflection_screen.vert.spv",
            "reflection_screen.frag.spv",
            bloomLoadPass,
            m_screenReflectLayout,
            1,
            &m_screenReflect,
            kFullscreenAdditive);
    }
    if (bloom && m_lightingLayout)
    {
        // The scene's fog over the lit picture: the frame block and the G-buffer's depth,
        // through the lighting pass's layout.
        createFullscreen(
            "deferred_light.vert.spv",
            "distance_fog.frag.spv",
            bloomLoadPass,
            m_lightingLayout,
            1,
            &m_distanceFog,
            kFullscreenFog);
    }
    return bloom;
}

bool VulkanPipelines::createIndirect(
    const VulkanDescriptors& descriptors, VkRenderPass halfPass, VkRenderPass loadPass)
{
    if (!m_device || !m_device->device())
    {
        return false;
    }
    const VkDevice device = m_device->device();
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    auto destroyLayout = [&](VkPipelineLayout& layout) {
        if (layout)
        {
            vkDestroyPipelineLayout(device, layout, nullptr);
            layout = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(m_indirectTrace);
    destroyPipeline(m_indirectApply);
    destroyLayout(m_indirectTraceLayout);
    destroyLayout(m_indirectApplyLayout);

    if (!halfPass || !loadPass || !descriptors.frameLayout() || !descriptors.debugLayout() ||
        !descriptors.hdrLayout())
    {
        logError("Indirect light is missing; Disney stays on the direct lights");
        return true;
    }

    VkPushConstantRange tracePush{};
    tracePush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    tracePush.size = 16;
    const VkDescriptorSetLayout traceSets[] = {
        descriptors.frameLayout(), descriptors.debugLayout(), descriptors.hdrLayout(), descriptors.hdrLayout()};
    VkPipelineLayoutCreateInfo traceInfo{};
    traceInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    traceInfo.setLayoutCount = 4;
    traceInfo.pSetLayouts = traceSets;
    traceInfo.pushConstantRangeCount = 1;
    traceInfo.pPushConstantRanges = &tracePush;
    if (!vkCheck(
            vkCreatePipelineLayout(device, &traceInfo, nullptr, &m_indirectTraceLayout),
            "vkCreatePipelineLayout(indirectTrace)"))
    {
        m_indirectTraceLayout = VK_NULL_HANDLE;
        logError("Indirect light is missing; Disney stays on the direct lights");
        return true;
    }

    VkPushConstantRange applyPush{};
    applyPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    applyPush.size = 16;
    const VkDescriptorSetLayout applySets[] = {descriptors.debugLayout(), descriptors.hdrLayout()};
    VkPipelineLayoutCreateInfo applyInfo{};
    applyInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    applyInfo.setLayoutCount = 2;
    applyInfo.pSetLayouts = applySets;
    applyInfo.pushConstantRangeCount = 1;
    applyInfo.pPushConstantRanges = &applyPush;
    if (!vkCheck(
            vkCreatePipelineLayout(device, &applyInfo, nullptr, &m_indirectApplyLayout),
            "vkCreatePipelineLayout(indirectApply)"))
    {
        m_indirectApplyLayout = VK_NULL_HANDLE;
        logError("Indirect light is missing; Disney stays on the direct lights");
        return true;
    }

    if (!createFullscreen(
            "indirect_trace.vert.spv",
            "indirect_trace.frag.spv",
            halfPass,
            m_indirectTraceLayout,
            1,
            &m_indirectTrace) ||
        !createFullscreen(
            "indirect_apply.vert.spv",
            "indirect_apply.frag.spv",
            loadPass,
            m_indirectApplyLayout,
            1,
            &m_indirectApply,
            kFullscreenAdditive))
    {
        destroyPipeline(m_indirectTrace);
        destroyPipeline(m_indirectApply);
        logError("Indirect light is missing; Disney stays on the direct lights");
    }
    return true;
}

bool VulkanPipelines::createLightShafts(
    const VulkanDescriptors& descriptors, VkRenderPass halfPairPass, VkRenderPass loadPass)
{
    if (!m_device || !m_device->device())
    {
        return false;
    }
    const VkRenderPass halfPass = halfPairPass;
    const VkDevice device = m_device->device();
    auto destroyPipeline = [&](VkPipeline& pipeline) {
        if (pipeline)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
            pipeline = VK_NULL_HANDLE;
        }
    };
    auto destroyLayout = [&](VkPipelineLayout& layout) {
        if (layout)
        {
            vkDestroyPipelineLayout(device, layout, nullptr);
            layout = VK_NULL_HANDLE;
        }
    };
    destroyPipeline(m_shaftsMarch);
    destroyPipeline(m_shaftsApply);
    destroyLayout(m_shaftsMarchLayout);
    destroyLayout(m_shaftsApplyLayout);

    if (!halfPass || !loadPass || !descriptors.frameLayout() || !descriptors.debugLayout() ||
        !descriptors.hdrLayout())
    {
        logError("Light shafts are missing; the scene draws without them");
        return true;
    }

    // The march: the frame block (lights, shadow maps, fog), the G-buffer's depth and the
    // atlas, and the shafts block as push constants (LightShaftBlock, 128 bytes, the most
    // every device takes).
    VkPushConstantRange marchPush{};
    marchPush.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    marchPush.size = sizeof(float) * 4 * kLightShaftBlockVectors;
    const VkDescriptorSetLayout marchSets[] = {descriptors.frameLayout(), descriptors.debugLayout()};
    VkPipelineLayoutCreateInfo marchInfo{};
    marchInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    marchInfo.setLayoutCount = 2;
    marchInfo.pSetLayouts = marchSets;
    marchInfo.pushConstantRangeCount = 1;
    marchInfo.pPushConstantRanges = &marchPush;
    // The upsample: the frame block (the camera), the depth, and the half-size picture.
    const VkDescriptorSetLayout applySets[] = {
        descriptors.frameLayout(), descriptors.debugLayout(), descriptors.hdrLayout()};
    VkPipelineLayoutCreateInfo applyInfo{};
    applyInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    applyInfo.setLayoutCount = 3;
    applyInfo.pSetLayouts = applySets;
    if (!vkCheck(
            vkCreatePipelineLayout(device, &marchInfo, nullptr, &m_shaftsMarchLayout),
            "vkCreatePipelineLayout(shaftsMarch)") ||
        !vkCheck(
            vkCreatePipelineLayout(device, &applyInfo, nullptr, &m_shaftsApplyLayout),
            "vkCreatePipelineLayout(shaftsApply)"))
    {
        destroyLayout(m_shaftsMarchLayout);
        destroyLayout(m_shaftsApplyLayout);
        logError("Light shafts are missing; the scene draws without them");
        return true;
    }

    if (!createFullscreen(
            "indirect_apply.vert.spv", "light_shafts.frag.spv", halfPass, m_shaftsMarchLayout, 2, &m_shaftsMarch) ||
        !createFullscreen(
            "indirect_apply.vert.spv",
            "light_shafts_apply.frag.spv",
            loadPass,
            m_shaftsApplyLayout,
            1,
            &m_shaftsApply,
            kFullscreenAdditive))
    {
        destroyPipeline(m_shaftsMarch);
        destroyPipeline(m_shaftsApply);
        logError("Light shafts are missing; the scene draws without them");
    }
    return true;
}

bool VulkanPipelines::createUi(VkRenderPass swapchainPass)
{
    if (m_ui)
    {
        vkDestroyPipeline(m_device->device(), m_ui, nullptr);
        m_ui = VK_NULL_HANDLE;
    }
    if (!m_uiLayout)
    {
        return false;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    std::unique_ptr<Program> vert(m_programs->create("ui_vs", ProgramType::Vertex));
    vert->setSourceFile(shaderDir / "ui.vert.spv");
    std::unique_ptr<Program> frag(m_programs->create("ui_fs", ProgramType::Fragment));
    frag->setSourceFile(shaderDir / "ui.frag.spv");
    if (!vert->load() || !frag->load())
    {
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*vert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*frag).fillPipelineStage(stages[1]);

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = meshVertexStride(packed);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[6]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    setMeshAttribute(attrs[1], MeshAttr::TexCoord, packed);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    setMeshAttribute(attrs[2], MeshAttr::Normal, packed);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    setMeshAttribute(attrs[3], MeshAttr::Tangent, packed);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    setMeshAttribute(attrs[4], MeshAttr::BitangentSign, packed);
    attrs[5].location = 5;
    attrs[5].binding = 0;
    setMeshAttribute(attrs[5], MeshAttr::Color, packed);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &binding;
    vertexInput.vertexAttributeDescriptionCount = 6;
    vertexInput.pVertexAttributeDescriptions = attrs;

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
    depth.depthTestEnable = VK_FALSE;
    depth.depthWriteEnable = VK_FALSE;
    depth.depthCompareOp = VK_COMPARE_OP_ALWAYS;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.blendEnable = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                     VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blendAttachment;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_uiLayout;
    pipeline.renderPass = swapchainPass;
    pipeline.subpass = 0;

    return vkCheck(
        vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &m_ui),
        "vkCreateGraphicsPipelines(ui)");
}

bool VulkanPipelines::createDecals(VkRenderPass decalPass, VkRenderPass decalNormalPass)
{
    if (!m_device || !m_programs || !m_decalLayout || (!decalPass && !decalNormalPass))
    {
        return true;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    auto make = [&](const char* vertFile, const char* fragFile, const char* vertLabel, const char* fragLabel,
                    VkRenderPass pass, bool blend, VkPipeline* outPipeline) {
        if (!pass || !outPipeline)
        {
            return true;
        }
        std::unique_ptr<Program> vert(m_programs->create(vertLabel, ProgramType::Vertex));
        vert->setSourceFile(shaderDir / vertFile);
        std::unique_ptr<Program> frag(m_programs->create(fragLabel, ProgramType::Fragment));
        frag->setSourceFile(shaderDir / fragFile);
        if (!vert->load() || !frag->load())
        {
            return false;
        }

        VkPipelineShaderStageCreateInfo stages[2]{};
        static_cast<VulkanProgram&>(*vert).fillPipelineStage(stages[0]);
        static_cast<VulkanProgram&>(*frag).fillPipelineStage(stages[1]);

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
        raster.cullMode = VK_CULL_MODE_FRONT_BIT;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.f;

        VkPipelineMultisampleStateCreateInfo msaa{};
        msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;

        VkPipelineColorBlendAttachmentState blendAttachment{};
        blendAttachment.blendEnable = blend ? VK_TRUE : VK_FALSE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;

        VkPipelineColorBlendStateCreateInfo blendState{};
        blendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blendState.attachmentCount = 1;
        blendState.pAttachments = &blendAttachment;

        const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamicStates;

        VkGraphicsPipelineCreateInfo pipeline{};
        pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipeline.stageCount = 2;
        pipeline.pStages = stages;
        pipeline.pVertexInputState = &vertexInput;
        pipeline.pInputAssemblyState = &inputAssembly;
        pipeline.pViewportState = &viewport;
        pipeline.pRasterizationState = &raster;
        pipeline.pMultisampleState = &msaa;
        pipeline.pDepthStencilState = &depth;
        pipeline.pColorBlendState = &blendState;
        pipeline.pDynamicState = &dynamic;
        pipeline.layout = m_decalLayout;
        pipeline.renderPass = pass;
        pipeline.subpass = 0;
        if (!vkCheck(
                vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, outPipeline),
                vertFile))
        {
            *outPipeline = VK_NULL_HANDLE;
            return false;
        }
        return true;
    };

    if (decalPass && !make("decal.vert.spv", "decal.frag.spv", "decal_vs", "decal_fs", decalPass, true, &m_decal))
    {
        logError("Decal pipeline failed; decals will not draw");
    }
    if (decalNormalPass &&
        !make(
            "decal_normal.vert.spv",
            "decal_normal.frag.spv",
            "decal_normal_vs",
            "decal_normal_fs",
            decalNormalPass,
            false,
            &m_decalNormal))
    {
        logError("Decal normal pipeline failed; normal decals will not draw");
    }
    return true;
}

bool VulkanPipelines::createFullscreen(
    const char* vertFile,
    const char* fragFile,
    VkRenderPass renderPass,
    VkPipelineLayout layout,
    uint32_t colorAttachmentCount,
    VkPipeline* outPipeline,
    uint32_t flags)
{
    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    std::unique_ptr<Program> vert(m_programs->create(std::string(vertFile) + "_vs", ProgramType::Vertex));
    vert->setSourceFile(shaderDir / vertFile);
    std::unique_ptr<Program> frag(m_programs->create(std::string(fragFile) + "_fs", ProgramType::Fragment));
    frag->setSourceFile(shaderDir / fragFile);
    if (!vert->load() || !frag->load())
    {
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*vert).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*frag).fillPipelineStage(stages[1]);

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

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = (flags & (kFullscreenDepthLess | kFullscreenDepthReplace)) ? VK_TRUE : VK_FALSE;
    depth.depthWriteEnable = (flags & kFullscreenDepthReplace) ? VK_TRUE : VK_FALSE;
    depth.depthCompareOp = (flags & kFullscreenDepthLess) ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_ALWAYS;
    if (flags & (kFullscreenStencilMark | kFullscreenStencilShade | kFullscreenStencilRestore | kFullscreenStencilSkin))
    {
        depth.stencilTestEnable = VK_TRUE;
        VkStencilOpState face{};
        face.failOp = VK_STENCIL_OP_KEEP;
        face.depthFailOp = VK_STENCIL_OP_KEEP;
        face.passOp = VK_STENCIL_OP_KEEP;
        face.compareOp = VK_COMPARE_OP_ALWAYS;
        face.compareMask = 0xFFu;
        face.writeMask = 0;
        face.reference = 0;
        if (flags & kFullscreenStencilMark)
        {
            face.passOp = VK_STENCIL_OP_INVERT;
            face.writeMask = static_cast<uint32_t>(kStencilLightMark);
        }
        else if (flags & kFullscreenStencilShade)
        {
            face.compareOp = VK_COMPARE_OP_EQUAL;
            face.compareMask = static_cast<uint32_t>(stencilShadeCompareMask());
            face.reference = static_cast<uint32_t>(stencilShadeReference(kStencilModelLit));
        }
        else if (flags & kFullscreenStencilRestore)
        {
            face.passOp = VK_STENCIL_OP_REPLACE;
            face.writeMask = static_cast<uint32_t>(kStencilLightMark);
        }
        else if (flags & kFullscreenStencilSkin)
        {
            face.compareOp = VK_COMPARE_OP_EQUAL;
            face.compareMask = static_cast<uint32_t>(kStencilSkinBit);
            face.reference = static_cast<uint32_t>(kStencilSkinBit);
        }
        depth.front = face;
        depth.back = face;
    }

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = (flags & kFullscreenNoColor)
                                         ? 0u
                                         : (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT);
    if (flags & kFullscreenAdditive)
    {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    else if (flags & kFullscreenPremul)
    {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    else if (flags & kFullscreenFog)
    {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    }

    const uint32_t blendCount = colorAttachmentCount > 2u ? 2u : colorAttachmentCount;
    VkPipelineColorBlendAttachmentState blendAttachments[2]{};
    blendAttachments[0] = blendAttachment;
    blendAttachments[1] = blendAttachment;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = blendCount;
    blend.pAttachments = blendCount > 0 ? blendAttachments : nullptr;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = layout;
    pipeline.renderPass = renderPass;
    pipeline.subpass = 0;

    return vkCheck(
        vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, outPipeline),
        vertFile);
}

VkPipeline VulkanPipelines::createGeometryPipeline(
    CachedGeometry& cached,
    const std::string& shaderName,
    VkCompareOp compare,
    VkColorComponentFlags colorMask,
    bool reuseModules,
    bool writeModelStencil,
    VkCullModeFlags cullMode)
{
    if (!reuseModules)
    {
        const auto shaderDir = executableDir() / "shaders" / "vulkan";
        const char* source = opaqueShaderSource(shaderName.c_str());
        const std::string sourceName = source ? source : shaderName;
        cached.vertex.reset(m_programs->create(shaderName + "_vs", ProgramType::Vertex));
        cached.vertex->setSourceFile(shaderDir / (sourceName + ".vert.spv"));
        cached.fragment.reset(m_programs->create(shaderName + "_fs", ProgramType::Fragment));
        cached.fragment->setSourceFile(shaderDir / (sourceName + ".frag.spv"));
        if (!cached.vertex->load() || !cached.fragment->load())
        {
            return VK_NULL_HANDLE;
        }
    }
    else if (!cached.vertex || !cached.fragment)
    {
        return VK_NULL_HANDLE;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(*cached.vertex).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(*cached.fragment).fillPipelineStage(stages[1]);

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[3]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[16]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    attrs[1].location = 1;
    attrs[1].binding = 0;
    setMeshAttribute(attrs[1], MeshAttr::TexCoord, packed);
    attrs[2].location = 2;
    attrs[2].binding = 0;
    setMeshAttribute(attrs[2], MeshAttr::Normal, packed);
    attrs[3].location = 3;
    attrs[3].binding = 0;
    setMeshAttribute(attrs[3], MeshAttr::Tangent, packed);
    attrs[4].location = 4;
    attrs[4].binding = 0;
    setMeshAttribute(attrs[4], MeshAttr::BitangentSign, packed);
    std::uint32_t bindingCount = 1;
    std::uint32_t attrCount = 5;
    // The vertex colour, for the surface shaders that read it: every style's own tints the
    // albedo with it, and a terrain's has its paint there. The others (debug) are not handed
    // an attribute they would leave unused, which the validation layers report for every
    // such pipeline.
    const char* sourceName = opaqueShaderSource(shaderName.c_str());
    static const char* const kTinted[] = {
        "gbuffer", "gbuffer_cutout", "gbuffer_disney", "gbuffer_disney_cutout", "gbuffer_comic", "gbuffer_comic_cutout",
        "gbuffer_comic_nonormal", "gbuffer_comic_nonormal_cutout", "gbuffer_watercolor", "gbuffer_watercolor_cutout",
        "gbuffer_toon", "gbuffer_toon_cutout", "gbuffer_terrain", "gbuffer_terrain_disney", "gbuffer_terrain_comic",
        "gbuffer_terrain_comic_nonormal", "gbuffer_terrain_watercolor", "gbuffer_terrain_toon"};
    bool tinted = false;
    for (const char* name : kTinted)
    {
        tinted = tinted || (sourceName && std::strcmp(sourceName, name) == 0);
    }
    if (tinted)
    {
        attrs[attrCount].location = 5;
        attrs[attrCount].binding = 0;
        setMeshAttribute(attrs[attrCount], MeshAttr::Color, packed);
        ++attrCount;
    }
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);
    addInstanceVertexInput(bindings, bindingCount, attrs, attrCount);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = bindingCount;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = attrCount;
    vertexInput.pVertexAttributeDescriptions = attrs;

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
    raster.cullMode = cullMode;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo msaa{};
    msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = compare;
    if (writeModelStencil)
    {
        depth.stencilTestEnable = VK_TRUE;
        VkStencilOpState face{};
        face.failOp = VK_STENCIL_OP_KEEP;
        face.passOp = VK_STENCIL_OP_REPLACE;
        face.depthFailOp = VK_STENCIL_OP_KEEP;
        face.compareOp = VK_COMPARE_OP_ALWAYS;
        face.compareMask = 0xFFu;
        const bool skin = shaderName == "gbuffer_skin";
        face.writeMask = static_cast<uint32_t>(kStencilModelBits | kStencilSkinBit);
        face.reference = static_cast<uint32_t>(skin ? (kStencilModelLit | kStencilSkinBit) : kStencilModelLit);
        depth.front = face;
        depth.back = face;
    }

    VkPipelineColorBlendAttachmentState blendAttachments[2]{};
    blendAttachments[0].colorWriteMask = colorMask;
    blendAttachments[1] = blendAttachments[0];

    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 2;
    blend.pAttachments = blendAttachments;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_geometryLayout;
    pipeline.renderPass = m_geometryPass;
    pipeline.subpass = 0;

    VkPipeline handle = VK_NULL_HANDLE;
    if (!vkCheck(
            vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &handle),
            "vkCreateGraphicsPipelines"))
    {
        return VK_NULL_HANDLE;
    }
    return handle;
}

bool VulkanPipelines::createShadowPipeline(
    VkRenderPass shadowPass,
    Program& vertex,
    Program& fragment,
    VkBool32 depthBiasEnable,
    VkPipeline* outPipeline,
    bool sampleAlbedo)
{
    if (!outPipeline)
    {
        return false;
    }
    *outPipeline = VK_NULL_HANDLE;

    VkPipelineShaderStageCreateInfo stages[2]{};
    static_cast<VulkanProgram&>(vertex).fillPipelineStage(stages[0]);
    static_cast<VulkanProgram&>(fragment).fillPipelineStage(stages[1]);

    const bool packed = m_device && m_device->packedVertices();
    VkVertexInputBindingDescription bindings[3]{};
    bindings[0].binding = 0;
    bindings[0].stride = meshVertexStride(packed);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[12]{};
    attrs[0].location = 0;
    attrs[0].binding = 0;
    setMeshAttribute(attrs[0], MeshAttr::Position, packed);
    std::uint32_t bindingCount = 1;
    std::uint32_t attrCount = 1;
    if (sampleAlbedo)
    {
        attrs[attrCount].location = 1;
        attrs[attrCount].binding = 0;
        setMeshAttribute(attrs[attrCount], MeshAttr::TexCoord, packed);
        ++attrCount;
    }
    addSkinVertexInput(bindings, bindingCount, attrs, attrCount);
    addInstanceVertexInput(bindings, bindingCount, attrs, attrCount);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = bindingCount;
    vertexInput.pVertexBindingDescriptions = bindings;
    vertexInput.vertexAttributeDescriptionCount = attrCount;
    vertexInput.pVertexAttributeDescriptions = attrs;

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
    raster.depthBiasEnable = depthBiasEnable;
    // FragDepth replaces the depth, so bias on the point pipeline would not land.
    // The sun uses the same slope and constant as OpenGL's polygon offset.
    if (depthBiasEnable)
    {
        raster.depthBiasConstantFactor = kShadowBiasConstant;
        raster.depthBiasSlopeFactor = kShadowBiasSlope;
    }
    raster.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo msaa{};
    msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;

    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = 2;
    pipeline.pStages = stages;
    pipeline.pVertexInputState = &vertexInput;
    pipeline.pInputAssemblyState = &inputAssembly;
    pipeline.pViewportState = &viewport;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &msaa;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.pDynamicState = &dynamic;
    pipeline.layout = m_shadowLayout;
    pipeline.renderPass = shadowPass;
    pipeline.subpass = 0;

    return vkCheck(
        vkCreateGraphicsPipelines(m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, outPipeline),
        depthBiasEnable ? "vkCreateGraphicsPipelines(shadow)" : "vkCreateGraphicsPipelines(shadow point)");
}

bool VulkanPipelines::createShadow(VkRenderPass shadowPass)
{
    if (!m_device || !m_programs || !shadowPass || !m_shadowLayout)
    {
        return false;
    }
    if (m_shadow)
    {
        vkDestroyPipeline(m_device->device(), m_shadow, nullptr);
        m_shadow = VK_NULL_HANDLE;
    }
    if (m_shadowCutout)
    {
        vkDestroyPipeline(m_device->device(), m_shadowCutout, nullptr);
        m_shadowCutout = VK_NULL_HANDLE;
    }
    if (m_shadowPoint)
    {
        vkDestroyPipeline(m_device->device(), m_shadowPoint, nullptr);
        m_shadowPoint = VK_NULL_HANDLE;
    }

    const auto shaderDir = executableDir() / "shaders" / "vulkan";
    std::unique_ptr<Program> vert(m_programs->create("shadow_vs", ProgramType::Vertex));
    vert->setSourceFile(shaderDir / "shadow.vert.spv");
    std::unique_ptr<Program> frag(m_programs->create("shadow_fs", ProgramType::Fragment));
    frag->setSourceFile(shaderDir / "shadow.frag.spv");
    std::unique_ptr<Program> pointFrag(m_programs->create("shadow_point_fs", ProgramType::Fragment));
    pointFrag->setSourceFile(shaderDir / "shadow_point.frag.spv");
    if (!vert->load() || !frag->load() || !pointFrag->load())
    {
        return false;
    }

    if (!createShadowPipeline(shadowPass, *vert, *frag, VK_TRUE, &m_shadow))
    {
        return false;
    }
    std::unique_ptr<Program> cutoutVert(m_programs->create("shadow_cutout_vs", ProgramType::Vertex));
    cutoutVert->setSourceFile(shaderDir / "shadow_cutout.vert.spv");
    std::unique_ptr<Program> cutoutFrag(m_programs->create("shadow_cutout_fs", ProgramType::Fragment));
    cutoutFrag->setSourceFile(shaderDir / "shadow_cutout.frag.spv");
    if (cutoutVert->load() && cutoutFrag->load())
    {
        if (!createShadowPipeline(shadowPass, *cutoutVert, *cutoutFrag, VK_TRUE, &m_shadowCutout, true))
        {
            logError("Cutout shadow pipeline failed");
            m_shadowCutout = VK_NULL_HANDLE;
        }
    }
    else
    {
        logError("Cutout shadow shader failed to load");
    }
    return createShadowPipeline(shadowPass, *vert, *pointFrag, VK_FALSE, &m_shadowPoint);
}

} // namespace mh
