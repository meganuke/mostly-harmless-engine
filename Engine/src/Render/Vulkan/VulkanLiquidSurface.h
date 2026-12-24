#pragma once

#include "Render/LiquidSurfacePass.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <cstdint>
#include <vector>

namespace mh
{

// The surface of a liquid on Vulkan (RenderSystem::drawLiquidSurface, liquid_surface.glsl):
// a full-screen triangle inside the transparent pass that reads the liquid's grid from its
// compute buffer, the lit picture as it was copied before the pass, and the depth.
//
// Each frame slot has its own parameter blocks and descriptor sets, written when the slot
// is recorded (its fence has been waited for), so nothing the frame before still reads is
// overwritten.
class VulkanLiquidSurface
{
public:
    // The most surfaces drawn in a frame; the rest are left out.
    static constexpr std::uint32_t kMaxDraws = 8;

    // The most shadows of liquids drawn in a frame, over all the maps; the rest are left out.
    static constexpr std::uint32_t kMaxShadowCasts = 256;

    // transparentPass: the HDR image and depth, loaded. shadowPass: the shadow atlas.
    bool create(VulkanDevice& device, VkRenderPass transparentPass, VkRenderPass shadowPass, std::uint32_t frameSlots);
    // The device is idle.
    void destroy();
    bool ready() const { return m_ready; }

    struct Draw
    {
        LiquidSurfaceBlock block;
        VkBuffer cells = VK_NULL_HANDLE;
    };
    // Inside the transparent pass, its viewport set. scene is the copy of the lit picture
    // and depth the depth the lighting samples, both shader-readable; shadowAtlas is the
    // shadow maps, with the sampler that compares them; fogPicture is the fog's own picture
    // (fog.glsl, mhFogLit), shader-readable too.
    void record(
        VkCommandBuffer commands,
        std::uint32_t slot,
        VkImageView scene,
        VkImageView depth,
        VkImageView shadowAtlas,
        VkSampler shadowSampler,
        VkImageView fogPicture,
        const std::vector<Draw>& draws);

    // The shadows of the granular liquids (liquid_shadow.glsl), in three steps.
    // Before the frame's maps are recorded, on the frame's thread: the grids of the liquids
    // that cast, kMaxDraws at most, each known after by its place in this list.
    void prepareShadows(std::uint32_t slot, const VkBuffer* cells, std::uint32_t count);
    // The block of one liquid in one map, on the frame's thread. index is the number of
    // the cast in the frame, under kMaxShadowCasts. Returns where the block is, for
    // recordShadow.
    std::uint32_t writeShadowBlock(std::uint32_t slot, std::uint32_t index, const LiquidShadowBlock& block);
    // Inside the shadow pass, the map's viewport set: on any thread, into its own commands.
    // It leaves the scissor on rect.
    void recordShadow(
        VkCommandBuffer commands,
        std::uint32_t slot,
        std::uint32_t liquid,
        std::uint32_t blockOffset,
        const LiquidShadowRect& rect) const;

private:
    struct Slot
    {
        VkBuffer blocks = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        void* mapped = nullptr;
        VkDescriptorSet sets[kMaxDraws]{};
        VkBuffer shadowBlocks = VK_NULL_HANDLE;
        VmaAllocation shadowAllocation = VK_NULL_HANDLE;
        void* shadowMapped = nullptr;
        VkDescriptorSet shadowSets[kMaxDraws]{};
        bool shadowSetReady[kMaxDraws]{};
    };

    VkShaderModule loadShader(const char* file);

    VulkanDevice* m_device = nullptr;
    bool m_ready = false;
    std::uint32_t m_stride = 0;
    VkSampler m_linear = VK_NULL_HANDLE;
    VkSampler m_nearest = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    std::uint32_t m_shadowStride = 0;
    VkDescriptorSetLayout m_shadowSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_shadowLayout = VK_NULL_HANDLE;
    VkPipeline m_shadowPipeline = VK_NULL_HANDLE;
    std::vector<Slot> m_slots;
};

} // namespace mh
