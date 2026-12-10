#pragma once

#include "Render/Vulkan/VulkanDevice.h"

#include <vector>

namespace mh
{

class VulkanSwapchain
{
public:
    bool create(VulkanDevice& device, uint32_t width, uint32_t height);
    bool recreate(uint32_t width, uint32_t height);
    void setVsync(bool enabled) { m_vsync = enabled; }
    bool vsync() const { return m_vsync; }
    void destroy();

    VkSwapchainKHR handle() const { return m_swapchain; }
    VkRenderPass renderPass() const { return m_renderPass; }
    VkFramebuffer framebuffer(uint32_t index) const { return m_framebuffers[index]; }
    VkExtent2D extent() const { return m_extent; }
    uint32_t imageCount() const { return static_cast<uint32_t>(m_framebuffers.size()); }
    VkFormat colorFormat() const { return m_colorFormat; }
    VkImage image(uint32_t index) const
    {
        return index < m_images.size() ? m_images[index] : VK_NULL_HANDLE;
    }
    // True when the color images were created with TRANSFER_SRC.
    bool supportsColorCopy() const { return m_colorCopy; }

private:
    bool createSwapchain(uint32_t width, uint32_t height);
    bool createImageViews();
    bool createDepth();
    bool createRenderPass();
    bool createFramebuffers();

    VulkanDevice* m_device = nullptr;
    bool m_vsync = true;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    VkFormat m_colorFormat = VK_FORMAT_B8G8R8A8_SRGB;
    bool m_colorCopy = false;
    VkFormat m_depthFormat = VK_FORMAT_D32_SFLOAT;
    VkExtent2D m_extent{};
    std::vector<VkImage> m_images;
    std::vector<VkImageView> m_imageViews;
    std::vector<VkFramebuffer> m_framebuffers;
    VkImage m_depthImage = VK_NULL_HANDLE;
    VmaAllocation m_depthAlloc = VK_NULL_HANDLE;
    VkImageView m_depthView = VK_NULL_HANDLE;
};

} // namespace mh
