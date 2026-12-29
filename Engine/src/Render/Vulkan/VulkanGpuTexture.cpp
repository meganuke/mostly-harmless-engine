#include "Render/Vulkan/VulkanGpuTexture.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/TextureCodec.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mh
{
namespace
{

VkFormat vkFormatFrom(GpuTextureFormat format)
{
    switch (format)
    {
    case GpuTextureFormat::RGBA8Srgb:
        return VK_FORMAT_R8G8B8A8_SRGB;
    case GpuTextureFormat::RGBA16F:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case GpuTextureFormat::R8Unorm:
        return VK_FORMAT_R8_UNORM;
    case GpuTextureFormat::R11G11B10Float:
        return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    case GpuTextureFormat::D32Float:
        return VK_FORMAT_D32_SFLOAT;
    case GpuTextureFormat::D32FloatS8:
        return VK_FORMAT_D32_SFLOAT_S8_UINT;
    case GpuTextureFormat::BC7Unorm:
        return VK_FORMAT_BC7_UNORM_BLOCK;
    case GpuTextureFormat::BC5Unorm:
        return VK_FORMAT_BC5_UNORM_BLOCK;
    case GpuTextureFormat::BC7Srgb:
        return VK_FORMAT_BC7_SRGB_BLOCK;
    case GpuTextureFormat::RGBA8Unorm:
    default:
        return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

VkImageAspectFlags aspectFrom(GpuTextureUsage usage, GpuTextureFormat format)
{
    if (format == GpuTextureFormat::D32FloatS8)
    {
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    }
    if (format == GpuTextureFormat::D32Float || usage == GpuTextureUsage::DepthTarget)
    {
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    }
    return VK_IMAGE_ASPECT_COLOR_BIT;
}

VkImageUsageFlags usageFlags(GpuTextureUsage usage)
{
    switch (usage)
    {
    case GpuTextureUsage::ColorTarget:
        // TRANSFER_SRC: distortion copies the HDR target before the transparent pass.
        return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    case GpuTextureUsage::DepthTarget:
        // TRANSFER_SRC: the G-buffer's depth is copied to a buffer for the virtual geometry's
        // compute programs, when the scene's other meshes are to hide its clusters.
        return VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    case GpuTextureUsage::Sampled:
    default:
        // TRANSFER_DST stays on even with no initial pixels so the scene copy can be filled.
        // TRANSFER_SRC feeds vkCmdBlitImage when a material builds its mip chain.
        return VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
}

std::size_t pixelSize(GpuTextureFormat format)
{
    switch (format)
    {
    case GpuTextureFormat::RGBA16F:
        return 8;
    case GpuTextureFormat::R8Unorm:
        return 1;
    case GpuTextureFormat::R11G11B10Float:
        return 4;
    case GpuTextureFormat::RGBA8Unorm:
    case GpuTextureFormat::RGBA8Srgb:
    case GpuTextureFormat::D32Float:
    case GpuTextureFormat::D32FloatS8:
    default:
        return 4;
    }
}

void transitionImage(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageAspectFlags aspect,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    VkAccessFlags srcAccess,
    VkAccessFlags dstAccess,
    VkPipelineStageFlags srcStage,
    VkPipelineStageFlags dstStage,
    uint32_t baseMip,
    uint32_t mipCount)
{
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = baseMip;
    barrier.subresourceRange.levelCount = mipCount;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

int mipCountFor(int width, int height)
{
    int levels = 1;
    int w = width;
    int h = height;
    while (w > 1 || h > 1)
    {
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
        ++levels;
    }
    return levels;
}

bool formatCanBlit(VkPhysicalDevice physical, VkFormat format)
{
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(physical, format, &props);
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    return (props.optimalTilingFeatures & need) == need;
}

} // namespace

VulkanGpuTexture::VulkanGpuTexture(GpuTextureUsage usage, GpuTextureAccess access, VulkanDevice* device)
    : GpuTexture(usage, access)
    , m_device(device)
{
    if (m_device)
    {
        m_device->track(this);
    }
}

VulkanGpuTexture::~VulkanGpuTexture()
{
    destroy();
    if (m_device)
    {
        m_device->untrack(this);
    }
}

void VulkanGpuTexture::deviceDestroyed()
{
    // The image goes to the device's list, which it empties next.
    destroy();
    m_device = nullptr;
}

VulkanGpuTexture::LiveImage VulkanGpuTexture::takeLive()
{
    LiveImage live;
    live.image = m_image;
    live.allocation = m_allocation;
    live.view = m_view;
    live.sampleView = m_sampleView;
    live.format = m_vkFormat;
    live.width = width();
    live.height = height();
    live.gpuFormat = format();
    m_image = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    m_view = VK_NULL_HANDLE;
    m_sampleView = VK_NULL_HANDLE;
    m_vkFormat = VK_FORMAT_UNDEFINED;
    setExtent(0, 0, GpuTextureFormat::RGBA8Unorm);
    return live;
}

void VulkanGpuTexture::restoreLive(LiveImage& live)
{
    m_image = live.image;
    m_allocation = live.allocation;
    m_view = live.view;
    m_sampleView = live.sampleView;
    m_vkFormat = live.format;
    setExtent(live.width, live.height, live.gpuFormat);
    live = {};
}

void VulkanGpuTexture::releaseLive(LiveImage& live)
{
    if (m_device)
    {
        if (live.sampleView)
        {
            vkDestroyImageView(m_device->device(), live.sampleView, nullptr);
        }
        if (live.view)
        {
            vkDestroyImageView(m_device->device(), live.view, nullptr);
        }
        if (live.image)
        {
            vmaDestroyImage(m_device->allocator(), live.image, live.allocation);
        }
    }
    live = {};
}

bool VulkanGpuTexture::uploadColor(const void* pixels, int width, int height, GpuTextureFormat format)
{
    if (!m_device || !m_image || !pixels || width <= 0 || height <= 0)
    {
        return false;
    }
    const VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    const VkDeviceSize size =
        static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * pixelSize(format);

    VkBufferCreateInfo stagingInfo{};
    stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingInfo.size = size;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags =
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingMap{};
    if (!vkCheck(
            vmaCreateBuffer(m_device->allocator(), &stagingInfo, &stagingAllocInfo, &staging, &stagingAlloc, &stagingMap),
            "vmaCreateBuffer(GpuTexture upload)"))
    {
        return false;
    }
    std::memcpy(stagingMap.pMappedData, pixels, static_cast<std::size_t>(size));

    const bool submitted = m_device->submitImmediate([&](VkCommandBuffer cmd) {
        transitionImage(
            cmd,
            m_image,
            aspect,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_ACCESS_SHADER_READ_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            1);

        VkBufferImageCopy copy{};
        copy.imageSubresource.aspectMask = aspect;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        vkCmdCopyBufferToImage(cmd, staging, m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        transitionImage(
            cmd,
            m_image,
            aspect,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            1);
    });

    vmaDestroyBuffer(m_device->allocator(), staging, stagingAlloc);
    return submitted;
}

bool VulkanGpuTexture::allocate(
    int width,
    int height,
    GpuTextureFormat format,
    const void* pixels,
    GpuSamplerMode sampler)
{
    // Sampler mode is not baked into the VkImage. ClampLinear for UI atlases is
    // applied at draw via VulkanDescriptors::uiMaterialSet (m_uiSampler).
    // ClampNearest for a crisp sprite or tilemap is pixelMaterialSet (m_pixelSampler).
    // materialSet always binds m_sampler (REPEAT); do not draw UI or crisp art with that path.
    if (sampler == GpuSamplerMode::ClampLinear)
    {
        // Expected for UI -- honored by uiMaterialSet, not image create.
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logInfo("VulkanGpuTexture: ClampLinear deferred to uiMaterialSet (not image create)");
        }
    }
    // A new glyph fits the current page. Keep the VkImageView the UI descriptor already holds.
    const bool samePage = pixels && m_image && m_view && !m_sampleView && width == this->width() &&
                          height == this->height() && format == this->format() &&
                          sampler == GpuSamplerMode::ClampLinear && usage() == GpuTextureUsage::Sampled;
    if (samePage)
    {
        if (!uploadColor(pixels, width, height, format))
        {
            return false;
        }
        setSamplerMode(sampler);
        return true;
    }

    // Build the replacement first. submitImmediate below waits the queue before the old image is released.
    LiveImage retired = takeLive();
    if (!m_device || width <= 0 || height <= 0)
    {
        logError("VulkanGpuTexture allocate failed");
        releaseLive(retired);
        return false;
    }

    m_vkFormat = vkFormatFrom(format);
    const VkImageAspectFlags aspect = aspectFrom(usage(), format);
    // UI atlases and render targets stay one level. World materials match OpenGL's mip chain.
    const bool buildMips = usage() == GpuTextureUsage::Sampled && sampler == GpuSamplerMode::RepeatMipLinear &&
                           pixels != nullptr && aspect == VK_IMAGE_ASPECT_COLOR_BIT &&
                           formatCanBlit(m_device->physicalDevice(), m_vkFormat);
    const uint32_t mipLevels = buildMips ? static_cast<uint32_t>(mipCountFor(width, height)) : 1u;

    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = 1;
    info.format = m_vkFormat;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = usageFlags(usage());
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!vkCheck(vmaCreateImage(m_device->allocator(), &info, &allocInfo, &m_image, &m_allocation, nullptr), "vmaCreateImage(GpuTexture)"))
    {
        restoreLive(retired);
        return false;
    }

    if (pixels)
    {
        const VkDeviceSize size =
            static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * pixelSize(format);

        VkBufferCreateInfo stagingInfo{};
        stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        stagingInfo.size = size;
        stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

        VmaAllocationCreateInfo stagingAllocInfo{};
        stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        stagingAllocInfo.flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

        VkBuffer staging = VK_NULL_HANDLE;
        VmaAllocation stagingAlloc = VK_NULL_HANDLE;
        VmaAllocationInfo stagingMap{};
        if (!vkCheck(
                vmaCreateBuffer(m_device->allocator(), &stagingInfo, &stagingAllocInfo, &staging, &stagingAlloc, &stagingMap),
                "vmaCreateBuffer(GpuTexture staging)"))
        {
            destroy();
            restoreLive(retired);
            return false;
        }
        std::memcpy(stagingMap.pMappedData, pixels, static_cast<std::size_t>(size));

        m_device->submitImmediate([&](VkCommandBuffer cmd) {
            transitionImage(
                cmd,
                m_image,
                aspect,
                VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                1);

            VkBufferImageCopy copy{};
            copy.imageSubresource.aspectMask = aspect;
            copy.imageSubresource.layerCount = 1;
            copy.imageExtent = info.extent;
            vkCmdCopyBufferToImage(cmd, staging, m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

            if (mipLevels == 1)
            {
                transitionImage(
                    cmd,
                    m_image,
                    aspect,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0,
                    1);
                return;
            }

            transitionImage(
                cmd,
                m_image,
                aspect,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                1);

            int srcW = width;
            int srcH = height;
            for (uint32_t level = 1; level < mipLevels; ++level)
            {
                const int dstW = std::max(1, srcW / 2);
                const int dstH = std::max(1, srcH / 2);
                transitionImage(
                    cmd,
                    m_image,
                    aspect,
                    VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    0,
                    VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    level,
                    1);

                VkImageBlit blit{};
                blit.srcSubresource.aspectMask = aspect;
                blit.srcSubresource.mipLevel = level - 1;
                blit.srcSubresource.layerCount = 1;
                blit.srcOffsets[1] = {srcW, srcH, 1};
                blit.dstSubresource.aspectMask = aspect;
                blit.dstSubresource.mipLevel = level;
                blit.dstSubresource.layerCount = 1;
                blit.dstOffsets[1] = {dstW, dstH, 1};
                vkCmdBlitImage(
                    cmd,
                    m_image,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    m_image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    1,
                    &blit,
                    VK_FILTER_LINEAR);

                transitionImage(
                    cmd,
                    m_image,
                    aspect,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_ACCESS_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    level,
                    1);
                srcW = dstW;
                srcH = dstH;
            }

            transitionImage(
                cmd,
                m_image,
                aspect,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_READ_BIT,
                VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                0,
                mipLevels);
        });

        vmaDestroyBuffer(m_device->allocator(), staging, stagingAlloc);
    }

    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = m_image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = m_vkFormat;
    view.subresourceRange.aspectMask = aspect;
    view.subresourceRange.levelCount = mipLevels;
    view.subresourceRange.layerCount = 1;
    if (!vkCheck(vkCreateImageView(m_device->device(), &view, nullptr, &m_view), "vkCreateImageView(GpuTexture)"))
    {
        destroy();
        restoreLive(retired);
        return false;
    }
    if (format == GpuTextureFormat::D32FloatS8)
    {
        view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (!vkCheck(
                vkCreateImageView(m_device->device(), &view, nullptr, &m_sampleView),
                "vkCreateImageView(depthSample)"))
        {
            destroy();
            restoreLive(retired);
            return false;
        }
    }

    setSamplerMode(sampler);
    setExtent(width, height, format);
    releaseLive(retired);
    return true;
}

bool VulkanGpuTexture::allocateCompressed(const CompressedImage& image, GpuSamplerMode sampler)
{
    if (!m_device || image.empty() || usage() != GpuTextureUsage::Sampled || !m_device->textureCompressionBc())
    {
        return false;
    }
    // Build the replacement first, as allocate does.
    LiveImage retired = takeLive();
    const GpuTextureFormat format =
        image.twoChannel ? GpuTextureFormat::BC5Unorm : (image.srgb ? GpuTextureFormat::BC7Srgb : GpuTextureFormat::BC7Unorm);
    m_vkFormat = vkFormatFrom(format);
    const uint32_t mipLevels = static_cast<uint32_t>(image.levels.size());

    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {static_cast<uint32_t>(image.width), static_cast<uint32_t>(image.height), 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = 1;
    info.format = m_vkFormat;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    // The mips arrive compressed, so nothing is blitted and the image is never a blit source.
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!vkCheck(
            vmaCreateImage(m_device->allocator(), &info, &allocInfo, &m_image, &m_allocation, nullptr),
            "vmaCreateImage(GpuTexture compressed)"))
    {
        restoreLive(retired);
        return false;
    }

    VkBufferCreateInfo stagingInfo{};
    stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingInfo.size = image.data.size();
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags =
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingMap{};
    if (!vkCheck(
            vmaCreateBuffer(m_device->allocator(), &stagingInfo, &stagingAllocInfo, &staging, &stagingAlloc, &stagingMap),
            "vmaCreateBuffer(GpuTexture compressed staging)"))
    {
        destroy();
        restoreLive(retired);
        return false;
    }
    std::memcpy(stagingMap.pMappedData, image.data.data(), image.data.size());

    // One copy region per mip level, all from the one staging buffer.
    std::vector<VkBufferImageCopy> regions(mipLevels);
    for (uint32_t mip = 0; mip < mipLevels; ++mip)
    {
        const CompressedImage::Level& level = image.levels[mip];
        regions[mip].bufferOffset = level.offset;
        regions[mip].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        regions[mip].imageSubresource.mipLevel = mip;
        regions[mip].imageSubresource.layerCount = 1;
        regions[mip].imageExtent = {static_cast<uint32_t>(level.width), static_cast<uint32_t>(level.height), 1};
    }
    const bool submitted = m_device->submitImmediate([&](VkCommandBuffer cmd) {
        transitionImage(
            cmd,
            m_image,
            VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            mipLevels);
        vkCmdCopyBufferToImage(
            cmd, staging, m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels, regions.data());
        transitionImage(
            cmd,
            m_image,
            VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,
            mipLevels);
    });
    vmaDestroyBuffer(m_device->allocator(), staging, stagingAlloc);
    if (!submitted)
    {
        destroy();
        restoreLive(retired);
        return false;
    }

    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = m_image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = m_vkFormat;
    view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view.subresourceRange.levelCount = mipLevels;
    view.subresourceRange.layerCount = 1;
    if (!vkCheck(
            vkCreateImageView(m_device->device(), &view, nullptr, &m_view), "vkCreateImageView(GpuTexture compressed)"))
    {
        destroy();
        restoreLive(retired);
        return false;
    }
    setSamplerMode(sampler);
    setExtent(image.width, image.height, format);
    releaseLive(retired);
    return true;
}

bool VulkanGpuTexture::allocateCube(int size, int levels, const void* pixels)
{
    if (!m_device || size <= 0 || levels <= 0 || !pixels || usage() != GpuTextureUsage::Sampled)
    {
        return false;
    }
    // Build the replacement first, as allocate does.
    LiveImage retired = takeLive();
    m_vkFormat = VK_FORMAT_R8G8B8A8_SRGB;
    const uint32_t mipLevels = static_cast<uint32_t>(levels);
    static constexpr uint32_t kFaces = 6;

    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.extent = {static_cast<uint32_t>(size), static_cast<uint32_t>(size), 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = kFaces;
    info.format = m_vkFormat;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    // Every level arrives filled, so nothing is blitted.
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!vkCheck(
            vmaCreateImage(m_device->allocator(), &info, &allocInfo, &m_image, &m_allocation, nullptr),
            "vmaCreateImage(GpuTexture cube)"))
    {
        restoreLive(retired);
        return false;
    }

    // One copy region per level: its six faces follow one another in the buffer, which is
    // how a copy of six layers reads them.
    std::vector<VkBufferImageCopy> regions(mipLevels);
    VkDeviceSize total = 0;
    for (uint32_t level = 0; level < mipLevels; ++level)
    {
        const uint32_t edge = std::max(1u, static_cast<uint32_t>(size) >> level);
        regions[level].bufferOffset = total;
        regions[level].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        regions[level].imageSubresource.mipLevel = level;
        regions[level].imageSubresource.baseArrayLayer = 0;
        regions[level].imageSubresource.layerCount = kFaces;
        regions[level].imageExtent = {edge, edge, 1};
        total += static_cast<VkDeviceSize>(edge) * edge * 4u * kFaces;
    }

    VkBufferCreateInfo stagingInfo{};
    stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingInfo.size = total;
    stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags =
        VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingMap{};
    if (!vkCheck(
            vmaCreateBuffer(m_device->allocator(), &stagingInfo, &stagingAllocInfo, &staging, &stagingAlloc, &stagingMap),
            "vmaCreateBuffer(GpuTexture cube staging)"))
    {
        destroy();
        restoreLive(retired);
        return false;
    }
    std::memcpy(stagingMap.pMappedData, pixels, static_cast<std::size_t>(total));

    const auto barrier = [this, mipLevels](
                             VkCommandBuffer cmd,
                             VkImageLayout oldLayout,
                             VkImageLayout newLayout,
                             VkAccessFlags srcAccess,
                             VkAccessFlags dstAccess,
                             VkPipelineStageFlags srcStage,
                             VkPipelineStageFlags dstStage) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = m_image;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = mipLevels;
        b.subresourceRange.layerCount = kFaces;
        b.srcAccessMask = srcAccess;
        b.dstAccessMask = dstAccess;
        vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    };
    const bool submitted = m_device->submitImmediate([&](VkCommandBuffer cmd) {
        barrier(
            cmd,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdCopyBufferToImage(cmd, staging, m_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels, regions.data());
        barrier(
            cmd,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    });
    vmaDestroyBuffer(m_device->allocator(), staging, stagingAlloc);
    if (!submitted)
    {
        destroy();
        restoreLive(retired);
        return false;
    }

    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = m_image;
    view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    view.format = m_vkFormat;
    view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view.subresourceRange.levelCount = mipLevels;
    view.subresourceRange.layerCount = kFaces;
    if (!vkCheck(vkCreateImageView(m_device->device(), &view, nullptr, &m_view), "vkCreateImageView(GpuTexture cube)"))
    {
        destroy();
        restoreLive(retired);
        return false;
    }
    setSamplerMode(GpuSamplerMode::ClampLinear);
    setExtent(size, size, GpuTextureFormat::RGBA8Srgb);
    setCube(true);
    releaseLive(retired);
    return true;
}

void VulkanGpuTexture::destroy()
{
    if (!m_device)
    {
        return;
    }
    // Not freed here: a frame already submitted may still sample this image. The device
    // frees it once those frames have finished.
    m_device->retireImage(m_view, m_sampleView, m_image, m_allocation);
    m_sampleView = VK_NULL_HANDLE;
    m_view = VK_NULL_HANDLE;
    m_image = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    m_vkFormat = VK_FORMAT_UNDEFINED;
    setExtent(0, 0, GpuTextureFormat::RGBA8Unorm);
    setCube(false);
}

VulkanGpuTextureFactory::VulkanGpuTextureFactory(VulkanDevice* device)
    : m_device(device)
{
}

GpuTexture* VulkanGpuTextureFactory::create(GpuTextureUsage usage, GpuTextureAccess access)
{
    return new VulkanGpuTexture(usage, access, m_device);
}

void VulkanGpuTextureFactory::destroy(GpuTexture* texture)
{
    delete texture;
}

} // namespace mh
