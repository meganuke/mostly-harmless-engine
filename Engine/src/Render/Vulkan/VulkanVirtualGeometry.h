#pragma once

#include "Render/Vulkan/VulkanDevice.h"

#include <cstdint>
#include <vector>

namespace mh
{

// Virtualized geometry on Vulkan (RenderSystem::drawVirtualGeometry), inside the G-buffer
// pass, once for each material: the clusters with large triangles drawn by the rasterizer
// from the compute buffers (virtual_hw.vert), then a triangle over the whole picture that
// reads what the compute programs rasterized of the others and writes albedo, normal and
// depth (virtual_resolve.frag).
//
// Each frame slot has its own descriptor set, written when the slot is recorded, so nothing
// the frame before still reads is overwritten.
class VulkanVirtualGeometry
{
public:
    // What the shaders are pushed: virtual_resolve.frag's block, which virtual_hw.vert and
    // virtual_hw.frag share.
    struct Push
    {
        float color[4];
        float params[4];
        float size[4];
    };

    // geometryPass: the G-buffer's two colours and its depth. materialLayout: the textures
    // of a material, as the other G-buffer pipelines take them at set 1. motionPass: the
    // motion target over the G-buffer's depth; null makes no motion pipelines. overlayPass:
    // the lit picture over that depth, where the transparent draws go. maskPass: the
    // outline's mask over that depth. Null makes no pipeline for it.
    bool create(
        VulkanDevice& device, VkRenderPass geometryPass, VkRenderPass motionPass, VkRenderPass overlayPass, VkRenderPass maskPass,
        VkDescriptorSetLayout materialLayout, std::uint32_t frameSlots);
    // The device is idle.
    void destroy();
    bool ready() const { return m_ready; }
    VkPipelineLayout layout() const { return m_layout; }
    // How many steps this device's rasterizer cuts a pixel into along each axis.
    int subpixelSteps() const { return m_subpixelSteps; }
    static constexpr VkShaderStageFlags kPushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    // virtual_types.glsl's: what a draw of every material's clusters is told when it is of
    // the materials of one kind.
    static constexpr float kDrawOneSided = 16.f;
    static constexpr float kDrawTwoSided = 32.f;

    // The seven buffers of the frame, in the order of the shaders' bindings. Inside the
    // G-buffer pass, its viewport set. Binds the buffers; each material is then its
    // textures at set 1, a push, and its two draws.
    bool begin(VkCommandBuffer commands, std::uint32_t slot, const VkBuffer buffers[7]);
    // The clusters the rasterizer draws, of the material pushed: an indirect draw whose four
    // words are at argsOffset of the visible list's buffer. twoSided: the material's
    // triangles are drawn whichever way they face (Material::doubleSided).
    void drawHardware(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset, bool twoSided = false);
    // The pixels of the clusters drawn in compute, of the material pushed.
    void drawResolve(VkCommandBuffer commands);
    // Motion vectors (virtual_motion_body.glsl), inside the motion pass, its viewport set,
    // in a frame begin was called for this slot: the buffers again, then after the caller's
    // push the rasterizer's clusters and then the pixels of the others, every material at
    // once. twoSided: no side is left out. In a frame that has a material with two sides
    // the caller draws the clusters twice, those of the materials with one side and then
    // those with two, saying which in its push (kVirtualDrawOneSided and
    // kVirtualDrawTwoSided of virtual_types.glsl).
    bool motionReady() const { return m_motion && m_motionHardware; }
    void bind(VkCommandBuffer commands, std::uint32_t slot);
    void drawMotionClusters(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset, bool twoSided = false);
    void drawMotionPixels(VkCommandBuffer commands);
    // The highlights and the dissolves' edges, added to the lit picture, and the outlines'
    // mask (virtual_overlay_body.glsl): inside that pass, after bind and the caller's push,
    // whose params.x says which. On the side that faces the view alone, whatever the
    // material, as a mesh's highlight and mask are.
    bool overlayReady() const { return m_overlay != VK_NULL_HANDLE; }
    bool maskReady() const { return m_mask != VK_NULL_HANDLE; }
    void drawOverlay(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset);
    void drawMask(VkCommandBuffer commands, VkBuffer visible, VkDeviceSize argsOffset);

private:
    VkShaderModule loadShader(const char* file);

    VulkanDevice* m_device = nullptr;
    bool m_ready = false;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    VkPipeline m_hardware = VK_NULL_HANDLE;
    VkPipeline m_motion = VK_NULL_HANDLE;
    VkPipeline m_motionHardware = VK_NULL_HANDLE;
    VkPipeline m_overlay = VK_NULL_HANDLE;
    VkPipeline m_mask = VK_NULL_HANDLE;
    // The two that draw clusters into the G-buffer and the motion target, with no side left
    // out. One that could not be made is null, and the pipeline that leaves the far side
    // out draws in its place.
    VkPipeline m_hardwareTwoSided = VK_NULL_HANDLE;
    VkPipeline m_motionHardwareTwoSided = VK_NULL_HANDLE;
    int m_subpixelSteps = 256;
    std::vector<VkDescriptorSet> m_sets;
};

} // namespace mh
