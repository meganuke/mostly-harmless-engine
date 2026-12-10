#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/RenderSystem.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace mh
{

// Reactive fog for the Vulkan renderer (see ReactiveFog and the OpenGL pass for the look).
// Per frame: the field texture is copied in when it changed, a column pass works out the
// light, height and opacity over the fog floor, the stacked layers draw at half resolution,
// and the result is composited over the HDR image.
//
// Every per-fog resource exists once per frame in flight, and the field copy is recorded in
// that frame's own command buffer, so nothing waits on the GPU and nothing the previous frame
// still reads is overwritten.
class VulkanReactiveFog
{
public:
    static constexpr std::uint32_t kFrames = 2;

    // halfPass: one RGBA16F color attachment, cleared, ends shader-readable (column targets and
    // the half-res layers). transparentPass: the HDR image and depth, loaded (composite).
    bool create(
        VulkanDevice& device,
        VkRenderPass halfPass,
        VkRenderPass transparentPass,
        VkDescriptorSetLayout frameLayout);
    void destroy();
    bool ready() const { return m_ready; }

    // Queues one fog for this frame and stages its field if it changed. Call while the frame
    // is open (its fence has been waited on).
    void queue(const ReactiveFogDraw& fog, std::uint32_t frame);
    bool hasWork() const { return !m_draws.empty(); }
    // Drops anything queued but not recorded (a frame without a transparent pass).
    void resetFrame() { m_draws.clear(); }

    struct Frame
    {
        std::uint32_t index = 0;
        VkDescriptorSet frameSet = VK_NULL_HANDLE;
        VkImageView shadowAtlas = VK_NULL_HANDLE;
        VkSampler shadowSampler = VK_NULL_HANDLE; // depth compare, for shadowAtlas
        VkImageView depth = VK_NULL_HANDLE; // full-res sampled depth, shader-readable
        std::uint32_t halfWidth = 0;
        std::uint32_t halfHeight = 0;
        Matrix4 viewProj;
        float cameraPos[3]{};
    };
    // Outside any render pass: field copies, column passes and the layers into the fog's own
    // half-res target. Returns the layer triangles drawn (for the frame stats).
    std::uint64_t recordOffscreen(VkCommandBuffer commandBuffer, const Frame& frame);
    // Inside the transparent pass (HDR + depth, flipped viewport set): blends the fog over the
    // HDR image, leaving its alpha alone. Clears the queue.
    void composite(VkCommandBuffer commandBuffer, std::uint32_t frame);

private:
    struct Image
    {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    struct PerFrame
    {
        Image field;
        VkBuffer staging = VK_NULL_HANDLE;
        VmaAllocation stagingAllocation = VK_NULL_HANDLE;
        void* stagingData = nullptr;
        std::uint32_t version = 0;
        bool fieldWritten = false;  // the image holds data (shader-readable layout)
        bool copyPending = false;   // staging holds a newer field to copy this frame
        Image columnLight;
        Image columnOpacity;
        VkFramebuffer lightFramebuffer = VK_NULL_HANDLE;
        VkFramebuffer opacityFramebuffer = VK_NULL_HANDLE;
        VkDescriptorSet columnSet = VK_NULL_HANDLE;
        VkDescriptorSet layerSet = VK_NULL_HANDLE;
    };
    struct Fog
    {
        int fieldWidth = 0;
        int fieldHeight = 0;
        int columnWidth = 0;
        int columnHeight = 0;
        std::uint64_t lastUsed = 0;
        PerFrame frames[kFrames];
    };
    struct Draw
    {
        ReactiveFogDraw params;
        Matrix4 world;
        Fog* fog = nullptr;
    };

    bool createImage(Image& out, int width, int height, VkFormat format, VkImageUsageFlags usage);
    void destroyImage(Image& image);
    bool ensureHalf(std::uint32_t frame, std::uint32_t width, std::uint32_t height);
    bool buildFog(Fog& fog, int fieldWidth, int fieldHeight);
    void destroyFog(Fog& fog);
    bool createPipelines(VkRenderPass halfPass, VkRenderPass transparentPass);
    bool createGrid();
    VkShaderModule loadShader(const char* file);

    VulkanDevice* m_device = nullptr;
    bool m_ready = false;
    VkSampler m_linear = VK_NULL_HANDLE;
    VkSampler m_nearest = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_frameLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_columnLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_layerLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_compositeLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_compositeSets[kFrames]{};
    // The fog's own half-res target: the particle half pass clears the shared one.
    Image m_half[kFrames];
    VkFramebuffer m_halfFramebuffer[kFrames]{};
    std::uint32_t m_halfWidth[kFrames]{};
    std::uint32_t m_halfHeight[kFrames]{};
    bool m_halfDrawn[kFrames]{};
    VkPipelineLayout m_fogLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_columnPipelineLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_compositePipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_column = VK_NULL_HANDLE;
    VkPipeline m_layers = VK_NULL_HANDLE;
    VkPipeline m_composite = VK_NULL_HANDLE;
    VkRenderPass m_halfPass = VK_NULL_HANDLE;
    VkBuffer m_gridVertices = VK_NULL_HANDLE;
    VmaAllocation m_gridVertexAllocation = VK_NULL_HANDLE;
    VkBuffer m_gridIndices = VK_NULL_HANDLE;
    VmaAllocation m_gridIndexAllocation = VK_NULL_HANDLE;
    std::uint32_t m_gridIndexCount = 0;
    std::uint64_t m_frameCounter = 0;
    std::unordered_map<std::uint64_t, Fog> m_fogs;
    std::vector<Draw> m_draws;
};

} // namespace mh
