#pragma once

#include "MostlyHarmless/GpuTexture.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <vulkan/vulkan.h>

namespace mh
{

class VulkanGpuTexture final : public GpuTexture, public VulkanDeviceChild
{
public:
    VulkanGpuTexture(GpuTextureUsage usage, GpuTextureAccess access, VulkanDevice* device);
    ~VulkanGpuTexture() override;

    bool allocate(
        int width,
        int height,
        GpuTextureFormat format,
        const void* pixels = nullptr,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) override;
    bool allocateCompressed(const CompressedImage& image, GpuSamplerMode sampler) override;
    bool allocateCube(int size, int levels, const void* pixels) override;
    void destroy() override;
    void deviceDestroyed() override;

    VkImage image() const { return m_image; }
    VkImageView view() const { return m_view; }
    // Depth aspect only. A depth+stencil view cannot be sampled.
    VkImageView sampleView() const { return m_sampleView ? m_sampleView : m_view; }
    VkFormat vkFormat() const { return m_vkFormat; }

private:
    struct LiveImage
    {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkImageView sampleView = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        int width = 0;
        int height = 0;
        GpuTextureFormat gpuFormat = GpuTextureFormat::RGBA8Unorm;
    };

    // Moves the current image out so a replacement can be built before the old one is destroyed.
    LiveImage takeLive();
    void restoreLive(LiveImage& live);
    void releaseLive(LiveImage& live);
    bool uploadColor(const void* pixels, int width, int height, GpuTextureFormat format);

    VulkanDevice* m_device = nullptr;
    VkImage m_image = VK_NULL_HANDLE;
    VmaAllocation m_allocation = VK_NULL_HANDLE;
    VkImageView m_view = VK_NULL_HANDLE;
    VkImageView m_sampleView = VK_NULL_HANDLE;
    VkFormat m_vkFormat = VK_FORMAT_UNDEFINED;
};

class VulkanGpuTextureFactory final : public GpuTextureFactory
{
public:
    explicit VulkanGpuTextureFactory(VulkanDevice* device);

    GpuTexture* create(GpuTextureUsage usage, GpuTextureAccess access) override;
    void destroy(GpuTexture* texture) override;

private:
    VulkanDevice* m_device = nullptr;
};

} // namespace mh
