#include "Render/Vulkan/VulkanGpuBuffer.h"

#include "MostlyHarmless/Log.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <cstdint>
#include <cstring>

namespace mh
{

VulkanGpuBuffer::VulkanGpuBuffer(GpuBufferUsage usage, GpuBufferAccess access, VulkanDevice* device)
    : GpuBuffer(usage, access)
    , m_device(device)
{
    if (m_device)
    {
        m_device->track(this);
    }
}

VulkanGpuBuffer::~VulkanGpuBuffer()
{
    destroy();
    if (m_device)
    {
        m_device->untrack(this);
    }
}

void VulkanGpuBuffer::deviceDestroyed()
{
    destroy();
    m_device = nullptr;
}

bool VulkanGpuBuffer::allocate(std::size_t bytes, const void* data)
{
    destroy();
    if (!m_device || bytes == 0)
    {
        logError("VulkanGpuBuffer allocate failed");
        return false;
    }

    VkBufferUsageFlags vkUsage = 0;
    switch (usage())
    {
    case GpuBufferUsage::Vertex:
        vkUsage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        break;
    case GpuBufferUsage::Index:
        vkUsage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        break;
    case GpuBufferUsage::Uniform:
        // Also a storage buffer: the clustered light grid is read through one.
        vkUsage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        break;
    }

    // Immutable geometry lives in device-local memory. Host-visible memory on a discrete GPU
    // without ReBAR is system RAM: every vertex fetch would cross PCIe each frame.
    if (access() == GpuBufferAccess::Immutable && usage() != GpuBufferUsage::Uniform && data)
    {
        if (allocateImmutable(vkUsage, bytes, data))
        {
            return true;
        }
        logError("VulkanGpuBuffer: device-local upload failed; using host-visible memory");
    }

    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    info.usage = vkUsage;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VmaAllocationInfo mapped{};
    if (!vkCheck(vmaCreateBuffer(m_device->allocator(), &info, &allocInfo, &m_buffer, &m_allocation, &mapped), "vmaCreateBuffer(GpuBuffer)"))
    {
        return false;
    }

    m_mapped = mapped.pMappedData;
    setSize(bytes);
    if (data && m_mapped)
    {
        std::memcpy(m_mapped, data, bytes);
    }
    return true;
}

bool VulkanGpuBuffer::allocateImmutable(VkBufferUsageFlags vkUsage, std::size_t bytes, const void* data)
{
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    info.usage = vkUsage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    // VMA's upload pattern: prefer device-local. Integrated GPUs and ReBAR give device-local
    // memory the host can write, so the data goes straight in. Otherwise copy through staging.
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                      VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT |
                      VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VmaAllocator allocator = m_device->allocator();
    VmaAllocationInfo created{};
    if (vmaCreateBuffer(allocator, &info, &allocInfo, &m_buffer, &m_allocation, &created) != VK_SUCCESS)
    {
        m_buffer = VK_NULL_HANDLE;
        m_allocation = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryPropertyFlags properties = 0;
    vmaGetAllocationMemoryProperties(allocator, m_allocation, &properties);
    if ((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0 && created.pMappedData)
    {
        std::memcpy(created.pMappedData, data, bytes);
        vmaFlushAllocation(allocator, m_allocation, 0, VK_WHOLE_SIZE);
        // Not kept mapped: an immutable buffer is never written again.
        setSize(bytes);
        return true;
    }

    VkBufferCreateInfo stagingInfo{};
    stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingInfo.size = bytes;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingMap{};
    if (vmaCreateBuffer(allocator, &stagingInfo, &stagingAllocInfo, &staging, &stagingAlloc, &stagingMap) != VK_SUCCESS ||
        !stagingMap.pMappedData)
    {
        if (staging)
        {
            vmaDestroyBuffer(allocator, staging, stagingAlloc);
        }
        destroy();
        return false;
    }
    std::memcpy(stagingMap.pMappedData, data, bytes);
    vmaFlushAllocation(allocator, stagingAlloc, 0, VK_WHOLE_SIZE);

    const VkBuffer target = m_buffer;
    const bool index = usage() == GpuBufferUsage::Index;
    // submitImmediate waits on its own fence, so the copy is done when it returns.
    const bool copied = m_device->submitImmediate([&](VkCommandBuffer cmd) {
        VkBufferCopy region{};
        region.size = bytes;
        vkCmdCopyBuffer(cmd, staging, target, 1, &region);
        // Make the transfer write visible to vertex input in later submissions.
        VkBufferMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = index ? VK_ACCESS_INDEX_READ_BIT : VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer = target;
        barrier.offset = 0;
        barrier.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(
            cmd,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
            0,
            0,
            nullptr,
            1,
            &barrier,
            0,
            nullptr);
    });
    vmaDestroyBuffer(allocator, staging, stagingAlloc);
    if (!copied)
    {
        destroy();
        return false;
    }
    setSize(bytes);
    return true;
}

void VulkanGpuBuffer::write(const void* data, std::size_t bytes, std::size_t offset)
{
    if (!m_mapped || !data)
    {
        return;
    }
    std::memcpy(static_cast<std::uint8_t*>(m_mapped) + offset, data, bytes);
}

void VulkanGpuBuffer::destroy()
{
    if (m_buffer && m_device)
    {
        vmaDestroyBuffer(m_device->allocator(), m_buffer, m_allocation);
    }
    m_buffer = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    m_mapped = nullptr;
    setSize(0);
}

VulkanGpuBufferFactory::VulkanGpuBufferFactory(VulkanDevice* device)
    : m_device(device)
{
}

GpuBuffer* VulkanGpuBufferFactory::create(GpuBufferUsage usage, GpuBufferAccess access)
{
    return new VulkanGpuBuffer(usage, access, m_device);
}

void VulkanGpuBufferFactory::destroy(GpuBuffer* buffer)
{
    delete buffer;
}

} // namespace mh
