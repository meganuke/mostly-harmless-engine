#include "Render/Vulkan/VulkanSwapchain.h"

#include "MostlyHarmless/Log.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>
#include <cstdint>

namespace mh
{
namespace
{

VkSurfaceFormatKHR pickSurfaceFormat(VkPhysicalDevice physical, VkSurfaceKHR surface)
{
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, formats.data());

    for (const auto& format : formats)
    {
        if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
        {
            return format;
        }
    }
    return formats.front();
}

VkPresentModeKHR pickPresentMode(VkPhysicalDevice physical, VkSurfaceKHR surface, bool vsync)
{
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, modes.data());
    if (!vsync)
    {
        for (auto mode : modes)
        {
            if (mode == VK_PRESENT_MODE_IMMEDIATE_KHR)
            {
                return mode;
            }
        }
    }
    for (auto mode : modes)
    {
        if (mode == VK_PRESENT_MODE_MAILBOX_KHR)
        {
            return mode;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

bool pickDepthFormat(VkPhysicalDevice physical, VkFormat& out)
{
    const VkFormat candidates[] = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT};
    for (VkFormat format : candidates)
    {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(physical, format, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
        {
            out = format;
            return true;
        }
    }
    return false;
}

VkImageAspectFlags depthAspect(VkFormat format)
{
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    if (format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D24_UNORM_S8_UINT)
    {
        aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
    }
    return aspect;
}

} // namespace

bool VulkanSwapchain::create(VulkanDevice& device, uint32_t width, uint32_t height)
{
    m_device = &device;
    if (!pickDepthFormat(device.physicalDevice(), m_depthFormat))
    {
        logError("No supported depth format");
        return false;
    }

    m_noSize = false;
    if (!createSwapchain(width, height))
    {
        // No size, no pictures: the pass alone, for what is built on it.
        return m_noSize && createRenderPass();
    }
    return createImageViews() &&
           createDepth() &&
           createRenderPass() &&
           createFramebuffers();
}

bool VulkanSwapchain::recreate(uint32_t width, uint32_t height)
{
    if (!m_device)
    {
        return false;
    }
    VulkanDevice* device = m_device;
    destroy();
    return create(*device, width, height) && m_swapchain != VK_NULL_HANDLE;
}

void VulkanSwapchain::destroy()
{
    if (!m_device || !m_device->device())
    {
        return;
    }

    const VkDevice device = m_device->device();
    for (VkFramebuffer fb : m_framebuffers)
    {
        vkDestroyFramebuffer(device, fb, nullptr);
    }
    m_framebuffers.clear();

    if (m_renderPass)
    {
        vkDestroyRenderPass(device, m_renderPass, nullptr);
        m_renderPass = VK_NULL_HANDLE;
    }
    if (m_depthView)
    {
        vkDestroyImageView(device, m_depthView, nullptr);
        m_depthView = VK_NULL_HANDLE;
    }
    if (m_depthImage)
    {
        vmaDestroyImage(m_device->allocator(), m_depthImage, m_depthAlloc);
        m_depthImage = VK_NULL_HANDLE;
        m_depthAlloc = VK_NULL_HANDLE;
    }
    for (VkImageView view : m_imageViews)
    {
        vkDestroyImageView(device, view, nullptr);
    }
    m_imageViews.clear();
    m_images.clear();

    if (m_swapchain)
    {
        vkDestroySwapchainKHR(device, m_swapchain, nullptr);
        m_swapchain = VK_NULL_HANDLE;
    }
}

bool VulkanSwapchain::createSwapchain(uint32_t width, uint32_t height)
{
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_device->physicalDevice(), m_device->surface(), &caps);

    const VkSurfaceFormatKHR surfaceFormat = pickSurfaceFormat(m_device->physicalDevice(), m_device->surface());
    const VkPresentModeKHR presentMode =
        pickPresentMode(m_device->physicalDevice(), m_device->surface(), m_vsync);
    m_colorFormat = surfaceFormat.format;
    m_colorCopy = false;

    if (caps.currentExtent.width != UINT32_MAX)
    {
        m_extent = caps.currentExtent;
    }
    else
    {
        m_extent.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        m_extent.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    if (m_extent.width == 0 || m_extent.height == 0)
    {
        // A minimized window: the surface has no size until it is shown.
        m_noSize = true;
        return false;
    }

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount)
    {
        imageCount = caps.maxImageCount;
    }

    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = m_device->surface();
    info.minImageCount = imageCount;
    info.imageFormat = m_colorFormat;
    info.imageColorSpace = surfaceFormat.colorSpace;
    info.imageExtent = m_extent;
    info.imageArrayLayers = 1;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    m_colorCopy = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    if (m_colorCopy)
    {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    info.imageUsage = usage;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = presentMode;
    info.clipped = VK_TRUE;

    const uint32_t families[] = {m_device->graphicsFamily(), m_device->presentFamily()};
    if (m_device->graphicsFamily() != m_device->presentFamily())
    {
        info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        info.queueFamilyIndexCount = 2;
        info.pQueueFamilyIndices = families;
    }
    else
    {
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    if (!vkCheck(vkCreateSwapchainKHR(m_device->device(), &info, nullptr, &m_swapchain), "vkCreateSwapchainKHR"))
    {
        return false;
    }

    vkGetSwapchainImagesKHR(m_device->device(), m_swapchain, &imageCount, nullptr);
    m_images.resize(imageCount);
    vkGetSwapchainImagesKHR(m_device->device(), m_swapchain, &imageCount, m_images.data());
    return true;
}

bool VulkanSwapchain::createImageViews()
{
    m_imageViews.resize(m_images.size());
    for (size_t i = 0; i < m_images.size(); ++i)
    {
        VkImageViewCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        info.image = m_images[i];
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = m_colorFormat;
        info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        info.subresourceRange.levelCount = 1;
        info.subresourceRange.layerCount = 1;
        if (!vkCheck(vkCreateImageView(m_device->device(), &info, nullptr, &m_imageViews[i]), "vkCreateImageView"))
        {
            return false;
        }
    }
    return true;
}

bool VulkanSwapchain::createDepth()
{
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {m_extent.width, m_extent.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = m_depthFormat;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO;
    alloc.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!vkCheck(
            vmaCreateImage(m_device->allocator(), &imageInfo, &alloc, &m_depthImage, &m_depthAlloc, nullptr),
            "vmaCreateImage(depth)"))
    {
        return false;
    }

    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = m_depthImage;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = m_depthFormat;
    view.subresourceRange.aspectMask = depthAspect(m_depthFormat);
    view.subresourceRange.levelCount = 1;
    view.subresourceRange.layerCount = 1;
    return vkCheck(vkCreateImageView(m_device->device(), &view, nullptr, &m_depthView), "vkCreateImageView(depth)");
}

bool VulkanSwapchain::createRenderPass()
{
    VkAttachmentDescription color{};
    color.format = m_colorFormat;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentDescription depth{};
    depth.format = m_depthFormat;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef{};
    colorRef.attachment = 0;
    colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthRef{};
    depthRef.attachment = 1;
    depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.srcAccessMask = 0;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    const VkAttachmentDescription attachments[] = {color, depth};
    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = 2;
    info.pAttachments = attachments;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 1;
    info.pDependencies = &dependency;
    return vkCheck(vkCreateRenderPass(m_device->device(), &info, nullptr, &m_renderPass), "vkCreateRenderPass");
}

bool VulkanSwapchain::createFramebuffers()
{
    m_framebuffers.resize(m_imageViews.size());
    for (size_t i = 0; i < m_imageViews.size(); ++i)
    {
        const VkImageView attachments[] = {m_imageViews[i], m_depthView};
        VkFramebufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        info.renderPass = m_renderPass;
        info.attachmentCount = 2;
        info.pAttachments = attachments;
        info.width = m_extent.width;
        info.height = m_extent.height;
        info.layers = 1;
        if (!vkCheck(vkCreateFramebuffer(m_device->device(), &info, nullptr, &m_framebuffers[i]), "vkCreateFramebuffer"))
        {
            return false;
        }
    }
    return true;
}

} // namespace mh
