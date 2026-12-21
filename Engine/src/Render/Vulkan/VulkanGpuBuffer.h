#pragma once

#include "MostlyHarmless/GpuBuffer.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <vulkan/vulkan.h>

namespace mh
{

class VulkanGpuBuffer final : public GpuBuffer, public VulkanDeviceChild
{
public:
    VulkanGpuBuffer(GpuBufferUsage usage, GpuBufferAccess access, VulkanDevice* device);
    ~VulkanGpuBuffer() override;

    bool allocate(std::size_t bytes, const void* data) override;
    void write(const void* data, std::size_t bytes, std::size_t offset) override;
    void* mapped() const override { return m_mapped; }
    void destroy() override;
    void deviceDestroyed() override;

    VkBuffer buffer() const { return m_buffer; }

private:
    // Device-local, filled once. write() is a no-op afterwards (nothing stays mapped).
    bool allocateImmutable(VkBufferUsageFlags vkUsage, std::size_t bytes, const void* data);

    VulkanDevice* m_device = nullptr;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VmaAllocation m_allocation = VK_NULL_HANDLE;
    void* m_mapped = nullptr;
};

class VulkanGpuBufferFactory final : public GpuBufferFactory
{
public:
    explicit VulkanGpuBufferFactory(VulkanDevice* device);

    GpuBuffer* create(GpuBufferUsage usage, GpuBufferAccess access) override;
    void destroy(GpuBuffer* buffer) override;

private:
    VulkanDevice* m_device = nullptr;
};

} // namespace mh
