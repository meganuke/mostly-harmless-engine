#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <SDL_vulkan.h>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4100 4127 4189 4324)
#endif
#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 1
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include "Render/Vulkan/VulkanDevice.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#if defined(__APPLE__)
#include <dlfcn.h>
#endif
#include <string>
#include <vector>

namespace mh
{
namespace
{

#ifdef NDEBUG
constexpr bool kEnableValidation = false;
#else
constexpr bool kEnableValidation = true;
#endif

const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void*)
{
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
    {
        logError("Vulkan: %s", data->pMessage);
    }
    else if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
    {
        logInfo("Vulkan warning: %s", data->pMessage);
    }
    return VK_FALSE;
}

bool hasValidationLayer()
{
    uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> layers(count);
    vkEnumerateInstanceLayerProperties(&count, layers.data());
    for (const auto& layer : layers)
    {
        if (std::strcmp(layer.layerName, kValidationLayer) == 0)
        {
            return true;
        }
    }
    return false;
}

VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo()
{
    VkDebugUtilsMessengerCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = debugCallback;
    return info;
}

} // namespace

#if defined(__APPLE__)
namespace
{
// macOS has no Vulkan of its own: it is MoltenVK (Vulkan over Metal), behind the Vulkan loader
// this library is linked to. SDL looks for the loader by name in the system's folders, where
// it is not when it came from Homebrew or sits beside the program, so SDL is given the file
// this library already uses.
bool loadVulkanForWindow()
{
    if (SDL_Vulkan_LoadLibrary(nullptr) == 0)
    {
        return true;
    }
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&vkCreateInstance), &info) && info.dli_fname)
    {
        return SDL_Vulkan_LoadLibrary(info.dli_fname) == 0;
    }
    return false;
}

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name)
{
    for (const auto& ext : list)
    {
        if (std::strcmp(ext.extensionName, name) == 0)
        {
            return true;
        }
    }
    return false;
}
} // namespace
#endif

bool VulkanDevice::create(SDL_Window* window)
{
#if defined(__APPLE__)
    if (!loadVulkanForWindow())
#else
    if (SDL_Vulkan_LoadLibrary(nullptr) != 0)
#endif
    {
        logError("SDL_Vulkan_LoadLibrary failed: %s", SDL_GetError());
        return false;
    }

    const bool ok = createInstance(window) &&
           createDebugMessenger() &&
           createSurface(window) &&
           pickPhysicalDevice() &&
           createLogicalDevice() &&
           createAllocator() &&
           createCommandPool();
    if (!ok)
    {
        return false;
    }
    createPipelineCache();
    return true;
}

namespace
{

// A cache file larger than this is dropped and started again: it has gathered pipelines of
// builds that no longer exist.
constexpr std::size_t kPipelineCacheMaxBytes = 64u * 1024u * 1024u;
// How long after the last pipeline was created the file is written.
constexpr std::uint64_t kPipelineCacheQuietMs = 5000;

// The header every driver writes first (VkPipelineCacheHeaderVersionOne). A file of another
// GPU or driver build is not handed to the driver at all.
bool pipelineCacheMatches(const std::vector<char>& data, const VkPhysicalDeviceProperties& gpu)
{
    if (data.size() < 16 + VK_UUID_SIZE || data.size() > kPipelineCacheMaxBytes)
    {
        return false;
    }
    std::uint32_t header[4] = {};
    std::memcpy(header, data.data(), sizeof(header));
    return header[0] >= 16 + VK_UUID_SIZE &&
           header[1] == static_cast<std::uint32_t>(VK_PIPELINE_CACHE_HEADER_VERSION_ONE) &&
           header[2] == gpu.vendorID &&
           header[3] == gpu.deviceID &&
           std::memcmp(data.data() + 16, gpu.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

std::filesystem::path pipelineCacheFile(const VkPhysicalDeviceProperties& gpu)
{
    if (const char* chosen = std::getenv("MH_PIPELINE_CACHE"))
    {
        const std::string text = chosen;
        if (text.empty() || text == "off" || text == "0")
        {
            return {};
        }
        return pathFromUtf8(text);
    }
    // The user's folder: a packaged game may sit where it cannot write.
    char* pref = SDL_GetPrefPath("MostlyHarmless", "cache");
    if (!pref)
    {
        return {};
    }
    const std::filesystem::path folder = pathFromUtf8(pref);
    SDL_free(pref);
    char name[64];
    std::snprintf(name, sizeof(name), "vulkan-pipelines-%04x-%04x.bin", gpu.vendorID, gpu.deviceID);
    return folder / name;
}

} // namespace

void VulkanDevice::createPipelineCache()
{
    VkPhysicalDeviceProperties gpu{};
    vkGetPhysicalDeviceProperties(m_physical, &gpu);
    m_pipelineCachePath = pipelineCacheFile(gpu);

    std::vector<char> data;
    if (!m_pipelineCachePath.empty())
    {
        std::ifstream file(m_pipelineCachePath, std::ios::binary);
        if (file)
        {
            data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            if (!pipelineCacheMatches(data, gpu))
            {
                logInfo("Vulkan: pipeline cache file is of another GPU or driver; starting a new one");
                data.clear();
            }
        }
    }

    VkPipelineCacheCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    info.initialDataSize = data.size();
    info.pInitialData = data.empty() ? nullptr : data.data();
    if (vkCreatePipelineCache(m_device, &info, nullptr, &m_pipelineCache) != VK_SUCCESS && !data.empty())
    {
        // The driver did not take the file. An empty cache still serves this run.
        info.initialDataSize = 0;
        info.pInitialData = nullptr;
        data.clear();
        vkCreatePipelineCache(m_device, &info, nullptr, &m_pipelineCache);
    }
    if (!m_pipelineCache)
    {
        // Pipelines are then created with no cache.
        m_pipelineCachePath.clear();
        return;
    }
    if (!m_pipelineCachePath.empty())
    {
        logInfo(
            "Vulkan: pipeline cache %s (%zu KB read)",
            pathToUtf8(m_pipelineCachePath).c_str(),
            data.size() / 1024);
    }
}

void VulkanDevice::writePipelineCacheFile()
{
    std::size_t size = 0;
    if (vkGetPipelineCacheData(m_device, m_pipelineCache, &size, nullptr) != VK_SUCCESS || size == 0 ||
        size > kPipelineCacheMaxBytes)
    {
        return;
    }
    std::vector<char> data(size);
    // VK_INCOMPLETE: a pipeline was added between the two calls. What was read is whole.
    const VkResult result = vkGetPipelineCacheData(m_device, m_pipelineCache, &size, data.data());
    if ((result != VK_SUCCESS && result != VK_INCOMPLETE) || size == 0)
    {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(m_pipelineCachePath.parent_path(), ec);
    // Written beside the file and renamed over it: a reader never sees half a file, and an
    // editor and a game that write at once leave one whole file.
    std::filesystem::path partial = m_pipelineCachePath;
    partial += "." + std::to_string(static_cast<unsigned long long>(SDL_GetPerformanceCounter())) + ".tmp";
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            return;
        }
        file.write(data.data(), static_cast<std::streamsize>(size));
        if (!file)
        {
            file.close();
            std::filesystem::remove(partial, ec);
            return;
        }
    }
    std::filesystem::rename(partial, m_pipelineCachePath, ec);
    if (ec)
    {
        std::filesystem::remove(partial, ec);
    }
}

void VulkanDevice::tickPipelineCache()
{
    if (!m_pipelineCache || m_pipelineCachePath.empty())
    {
        return;
    }
    if (m_pipelineCacheWriter.joinable() && !m_pipelineCacheWriting.load(std::memory_order_acquire))
    {
        m_pipelineCacheWriter.join();
    }
    const std::uint64_t now = SDL_GetTicks64();
    if (m_pipelineCacheDirty.exchange(false, std::memory_order_relaxed))
    {
        // Still being created: wait for the burst to end.
        m_pipelineCacheDirtyAt = now != 0 ? now : 1;
        return;
    }
    if (m_pipelineCacheDirtyAt == 0 || now - m_pipelineCacheDirtyAt < kPipelineCacheQuietMs ||
        m_pipelineCacheWriter.joinable())
    {
        return;
    }
    m_pipelineCacheDirtyAt = 0;
    m_pipelineCacheWriting.store(true, std::memory_order_release);
    m_pipelineCacheWriter = std::thread([this] {
        writePipelineCacheFile();
        m_pipelineCacheWriting.store(false, std::memory_order_release);
    });
}

void VulkanDevice::savePipelineCache()
{
    if (m_pipelineCacheWriter.joinable())
    {
        m_pipelineCacheWriter.join();
    }
    if (!m_pipelineCache || m_pipelineCachePath.empty())
    {
        return;
    }
    const bool dirty = m_pipelineCacheDirty.exchange(false, std::memory_order_relaxed);
    if (dirty || m_pipelineCacheDirtyAt != 0)
    {
        m_pipelineCacheDirtyAt = 0;
        writePipelineCacheFile();
    }
}

void VulkanDevice::retireImage(VkImageView view, VkImageView sampleView, VkImage image, VmaAllocation allocation)
{
    if (!m_device || (!view && !sampleView && !image))
    {
        return;
    }
    RetiredImage retired;
    retired.view = view;
    retired.sampleView = sampleView;
    retired.image = image;
    retired.allocation = allocation;
    retired.framesLeft = kRetireFrames;
    std::lock_guard<std::mutex> lock(m_retiredMutex);
    m_retiredImages.push_back(retired);
}

void VulkanDevice::freeRetiredImage(const RetiredImage& retired)
{
    if (retired.sampleView)
    {
        vkDestroyImageView(m_device, retired.sampleView, nullptr);
    }
    if (retired.view)
    {
        vkDestroyImageView(m_device, retired.view, nullptr);
    }
    if (retired.image && m_allocator)
    {
        vmaDestroyImage(m_allocator, retired.image, retired.allocation);
    }
}

void VulkanDevice::collectRetiredImages()
{
    std::lock_guard<std::mutex> lock(m_retiredMutex);
    std::size_t kept = 0;
    for (RetiredImage& retired : m_retiredImages)
    {
        if (retired.framesLeft > 0)
        {
            --retired.framesLeft;
        }
        if (retired.framesLeft == 0)
        {
            freeRetiredImage(retired);
        }
        else
        {
            m_retiredImages[kept++] = retired;
        }
    }
    m_retiredImages.resize(kept);
}

void VulkanDevice::flushRetiredImages()
{
    std::lock_guard<std::mutex> lock(m_retiredMutex);
    if (m_device)
    {
        for (const RetiredImage& retired : m_retiredImages)
        {
            freeRetiredImage(retired);
        }
    }
    m_retiredImages.clear();
}

void VulkanDevice::track(VulkanDeviceChild* child)
{
    std::lock_guard<std::mutex> lock(m_childrenMutex);
    m_children.insert(child);
}

void VulkanDevice::untrack(VulkanDeviceChild* child)
{
    std::lock_guard<std::mutex> lock(m_childrenMutex);
    m_children.erase(child);
}

void VulkanDevice::destroy()
{
    // What the game still holds is freed here and left with no device: a texture, a buffer
    // or a shader destroyed after the renderer does nothing.
    std::vector<VulkanDeviceChild*> left;
    {
        std::lock_guard<std::mutex> lock(m_childrenMutex);
        left.assign(m_children.begin(), m_children.end());
        m_children.clear();
    }
    for (VulkanDeviceChild* child : left)
    {
        child->deviceDestroyed();
    }
    // Callers wait for the device before this. The allocator below owns these images.
    flushRetiredImages();
    savePipelineCache();
    if (m_pipelineCache)
    {
        vkDestroyPipelineCache(m_device, m_pipelineCache, nullptr);
        m_pipelineCache = VK_NULL_HANDLE;
    }
    if (m_allocator)
    {
        // Something still allocated here is a leak, and the allocator only asserts on it
        // without a word about what it is: say first what is left, with its size and use.
        VmaTotalStatistics left{};
        vmaCalculateStatistics(m_allocator, &left);
        if (left.total.statistics.allocationCount > 0)
        {
            logError("Vulkan: %u allocation(s) of %llu bytes not freed at shutdown",
                     left.total.statistics.allocationCount,
                     static_cast<unsigned long long>(left.total.statistics.allocationBytes));
            char* map = nullptr;
            vmaBuildStatsString(m_allocator, &map, VK_TRUE);
            if (map)
            {
                // The map names every block; only the lines of what is still in use matter.
                const std::string text(map);
                vmaFreeStatsString(m_allocator, map);
                std::size_t at = 0;
                while ((at = text.find("\"Type\"", at)) != std::string::npos)
                {
                    const std::size_t end = text.find('}', at);
                    const std::string item = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
                    if (item.find("\"FREE\"") == std::string::npos)
                    {
                        logError("Vulkan:   {%s}", item.c_str());
                    }
                    at = end == std::string::npos ? text.size() : end;
                }
            }
        }
        vmaDestroyAllocator(m_allocator);
        m_allocator = VK_NULL_HANDLE;
    }
    if (m_transferPool)
    {
        vkDestroyCommandPool(m_device, m_transferPool, nullptr);
        m_transferPool = VK_NULL_HANDLE;
    }
    if (m_commandPool)
    {
        vkDestroyCommandPool(m_device, m_commandPool, nullptr);
        m_commandPool = VK_NULL_HANDLE;
    }
    if (m_device)
    {
        vkDestroyDevice(m_device, nullptr);
        m_device = VK_NULL_HANDLE;
    }
    if (m_surface)
    {
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
        m_surface = VK_NULL_HANDLE;
    }
    if (m_debug)
    {
        auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroyMessenger)
        {
            destroyMessenger(m_instance, m_debug, nullptr);
        }
        m_debug = VK_NULL_HANDLE;
    }
    if (m_instance)
    {
        vkDestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
    }

    m_physical = VK_NULL_HANDLE;
    m_graphicsQueue = VK_NULL_HANDLE;
    m_presentQueue = VK_NULL_HANDLE;
    m_transferQueue = VK_NULL_HANDLE;
    m_transferSharesGraphics = true;
}

bool VulkanDevice::createInstance(SDL_Window* window)
{
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Mostly Harmless";
    app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app.pEngineName = "MostlyHarmless";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = VK_API_VERSION_1_2;

    unsigned int extCount = 0;
    if (!SDL_Vulkan_GetInstanceExtensions(window, &extCount, nullptr))
    {
        logError("SDL_Vulkan_GetInstanceExtensions failed: %s", SDL_GetError());
        return false;
    }

    std::vector<const char*> extensions(extCount);
    if (!SDL_Vulkan_GetInstanceExtensions(window, &extCount, extensions.data()))
    {
        logError("SDL_Vulkan_GetInstanceExtensions failed: %s", SDL_GetError());
        return false;
    }

    std::vector<const char*> layers;
    VkDebugUtilsMessengerCreateInfoEXT debugInfo{};
    if (kEnableValidation && hasValidationLayer())
    {
        layers.push_back(kValidationLayer);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        debugInfo = debugCreateInfo();
    }
    else if (kEnableValidation)
    {
        logInfo("Vulkan validation layers not available");
    }

    VkInstanceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    info.enabledLayerCount = static_cast<uint32_t>(layers.size());
    info.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();
    if (!layers.empty())
    {
        info.pNext = &debugInfo;
    }

#if defined(__APPLE__)
    // The loader hides MoltenVK, a driver that is not the whole of Vulkan, unless asked for.
    {
        uint32_t available = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &available, nullptr);
        std::vector<VkExtensionProperties> instanceExts(available);
        vkEnumerateInstanceExtensionProperties(nullptr, &available, instanceExts.data());
        instanceExts.resize(available);
        if (hasExtension(instanceExts, "VK_KHR_portability_enumeration"))
        {
            extensions.push_back("VK_KHR_portability_enumeration");
            info.flags |= 0x00000001; // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
            info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
            info.ppEnabledExtensionNames = extensions.data();
        }
    }
#endif

    return vkCheck(vkCreateInstance(&info, nullptr, &m_instance), "vkCreateInstance");
}

bool VulkanDevice::createDebugMessenger()
{
    if (!kEnableValidation || !m_instance)
    {
        return true;
    }

    auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT"));
    if (!createMessenger)
    {
        return true;
    }

    const VkDebugUtilsMessengerCreateInfoEXT info = debugCreateInfo();
    return vkCheck(createMessenger(m_instance, &info, nullptr, &m_debug), "vkCreateDebugUtilsMessengerEXT");
}

void VulkanDevice::nameObject(VkObjectType type, std::uint64_t handle, const char* name) const
{
    if (!m_debug || !m_device || !handle || !name)
    {
        return;
    }
    static const auto setName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetInstanceProcAddr(m_instance, "vkSetDebugUtilsObjectNameEXT"));
    if (!setName)
    {
        return;
    }
    VkDebugUtilsObjectNameInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = name;
    setName(m_device, &info);
}

bool VulkanDevice::createSurface(SDL_Window* window)
{
    if (!SDL_Vulkan_CreateSurface(window, m_instance, &m_surface))
    {
        logError("SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        return false;
    }
    return true;
}

bool VulkanDevice::pickPhysicalDevice()
{
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
    if (count == 0)
    {
        logError("No Vulkan physical devices found");
        return false;
    }

    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_instance, &count, devices.data());

    int bestScore = -1;
    for (VkPhysicalDevice candidate : devices)
    {
        uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());

        int graphics = -1;
        int present = -1;
        for (uint32_t i = 0; i < familyCount; ++i)
        {
            if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
            {
                graphics = static_cast<int>(i);
            }
            VkBool32 presentSupport = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, m_surface, &presentSupport);
            if (presentSupport)
            {
                present = static_cast<int>(i);
            }
            if (graphics == static_cast<int>(i) && presentSupport)
            {
                break;
            }
        }

        if (graphics < 0 || present < 0)
        {
            continue;
        }

        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        vkEnumerateDeviceExtensionProperties(candidate, nullptr, &extCount, exts.data());
        bool swapchain = false;
        for (const auto& ext : exts)
        {
            if (std::strcmp(ext.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0)
            {
                swapchain = true;
                break;
            }
        }
        if (!swapchain)
        {
            continue;
        }

        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(candidate, &props);
        int score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 1000 : 100;
        if (score > bestScore)
        {
            bestScore = score;
            m_physical = candidate;
            m_graphicsFamily = static_cast<uint32_t>(graphics);
            m_presentFamily = static_cast<uint32_t>(present);
            m_graphicsQueueCount = families[static_cast<std::size_t>(graphics)].queueCount;
            logInfo("Vulkan device: %s", props.deviceName);
        }
    }

    if (!m_physical)
    {
        logError("No suitable Vulkan device with swapchain support");
        return false;
    }
    return true;
}

bool VulkanDevice::createLogicalDevice()
{
    std::set<uint32_t> uniqueFamilies = {m_graphicsFamily, m_presentFamily};
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    // Index 0 stays the frame queue. Index 1, when the family has it, uploads in parallel.
    const float priorities[2] = {1.f, 1.f};
    uint32_t graphicsQueues = m_graphicsQueueCount < 2u ? m_graphicsQueueCount : 2u;
    if (graphicsQueues < 1u)
    {
        graphicsQueues = 1u;
    }
    for (uint32_t family : uniqueFamilies)
    {
        VkDeviceQueueCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        info.queueFamilyIndex = family;
        info.queueCount = family == m_graphicsFamily ? graphicsQueues : 1u;
        info.pQueuePriorities = priorities;
        queueInfos.push_back(info);
    }

    const char* deviceExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkPhysicalDeviceFeatures available{};
    vkGetPhysicalDeviceFeatures(m_physical, &available);
    if (!available.imageCubeArray)
    {
        logError("Vulkan device lacks imageCubeArray (needed for point-light cubemap shadows)");
        return false;
    }
    VkPhysicalDeviceFeatures features{};
    features.imageCubeArray = VK_TRUE;
    features.occlusionQueryPrecise = available.occlusionQueryPrecise;
    m_occlusionQueryPrecise = available.occlusionQueryPrecise == VK_TRUE;
    features.samplerAnisotropy = available.samplerAnisotropy;
    m_samplerAnisotropy = available.samplerAnisotropy == VK_TRUE;
    features.textureCompressionBC = available.textureCompressionBC;
    m_textureCompressionBc = available.textureCompressionBC == VK_TRUE;
    {
        // GpuVertex needs snorm 10:10:10:2 normals, half4 color and snorm8 sign as vertex input.
        // The packed normal format is optional in Vulkan; without it meshes keep mh::Vertex.
        auto vertexInput = [this](VkFormat format) {
            VkFormatProperties properties{};
            vkGetPhysicalDeviceFormatProperties(m_physical, format, &properties);
            return (properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) != 0;
        };
        m_packedVertices = vertexInput(VK_FORMAT_A2B10G10R10_SNORM_PACK32) &&
                           vertexInput(VK_FORMAT_R16G16B16A16_SFLOAT) && vertexInput(VK_FORMAT_R8_SNORM);
        if (!m_packedVertices)
        {
            logInfo("Vulkan: packed vertex formats unavailable; meshes use the 64-byte vertex");
        }
    }
    if (m_samplerAnisotropy)
    {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(m_physical, &props);
        m_maxSamplerAnisotropy = props.limits.maxSamplerAnisotropy;
        if (m_maxSamplerAnisotropy < 1.f)
        {
            m_maxSamplerAnisotropy = 1.f;
        }
    }

    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.queueCreateInfoCount = static_cast<uint32_t>(queueInfos.size());
    info.pQueueCreateInfos = queueInfos.data();
    info.pEnabledFeatures = &features;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = deviceExts;
#if defined(__APPLE__)
    // A device that offers VK_KHR_portability_subset (MoltenVK) must be created with it.
    const char* portableExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, "VK_KHR_portability_subset"};
    {
        uint32_t available = 0;
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &available, nullptr);
        std::vector<VkExtensionProperties> deviceExtList(available);
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &available, deviceExtList.data());
        deviceExtList.resize(available);
        if (hasExtension(deviceExtList, "VK_KHR_portability_subset"))
        {
            info.enabledExtensionCount = 2;
            info.ppEnabledExtensionNames = portableExts;
        }
    }
#endif

    if (!vkCheck(vkCreateDevice(m_physical, &info, nullptr, &m_device), "vkCreateDevice"))
    {
        return false;
    }

    vkGetDeviceQueue(m_device, m_graphicsFamily, 0, &m_graphicsQueue);
    vkGetDeviceQueue(m_device, m_presentFamily, 0, &m_presentQueue);
    if (graphicsQueues >= 2u)
    {
        vkGetDeviceQueue(m_device, m_graphicsFamily, 1, &m_transferQueue);
        m_transferSharesGraphics = false;
        logInfo("Vulkan upload queue: second graphics queue");
    }
    else
    {
        m_transferQueue = m_graphicsQueue;
        m_transferSharesGraphics = true;
        logInfo("Vulkan upload queue: shared graphics queue");
    }
    return true;
}

bool VulkanDevice::createAllocator()
{
    VmaAllocatorCreateInfo info{};
    info.physicalDevice = m_physical;
    info.device = m_device;
    info.instance = m_instance;
    info.vulkanApiVersion = VK_API_VERSION_1_2;
    return vkCheck(vmaCreateAllocator(&info, &m_allocator), "vmaCreateAllocator");
}

bool VulkanDevice::createCommandPool()
{
    VkCommandPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    info.queueFamilyIndex = m_graphicsFamily;
    if (!vkCheck(vkCreateCommandPool(m_device, &info, nullptr, &m_commandPool), "vkCreateCommandPool"))
    {
        return false;
    }
    // Separate pool: command pools are not thread-safe, and the load thread records here.
    return vkCheck(vkCreateCommandPool(m_device, &info, nullptr, &m_transferPool), "vkCreateCommandPool(transfer)");
}

namespace
{
thread_local bool g_workerUploads = false;
}

std::unique_lock<std::mutex> VulkanDevice::lockSharedQueue() const
{
    std::unique_lock<std::mutex> lock(m_queueMutex, std::defer_lock);
    if (m_transferSharesGraphics)
    {
        lock.lock();
    }
    return lock;
}

void VulkanDevice::beginWorkerUploads()
{
    g_workerUploads = true;
}

void VulkanDevice::endWorkerUploads()
{
    g_workerUploads = false;
}

bool VulkanDevice::workerUploads() const
{
    return g_workerUploads;
}

VkResult VulkanDevice::deviceWaitIdle() const
{
    if (!m_device)
    {
        return VK_SUCCESS;
    }
    // The frames are submitted and presented on this thread. The load thread submits its
    // uploads on its own queue or on this one, and waits here until the device has finished.
    const std::lock_guard<std::mutex> lock(m_queueMutex);
    return vkDeviceWaitIdle(m_device);
}

void VulkanDevice::waitIdle(const char* what) const
{
    const VkResult result = deviceWaitIdle();
    if (result != VK_SUCCESS)
    {
        gpuLost(what, static_cast<int>(result));
    }
}

VkResult VulkanDevice::submitGraphics(const VkSubmitInfo& submit, VkFence fence) const
{
    const auto lock = lockSharedQueue();
    return vkQueueSubmit(m_graphicsQueue, 1, &submit, fence);
}

VkResult VulkanDevice::queuePresent(const VkPresentInfoKHR& present) const
{
    std::unique_lock<std::mutex> lock(m_queueMutex, std::defer_lock);
    if (m_transferSharesGraphics && m_presentQueue == m_graphicsQueue)
    {
        lock.lock();
    }
    return vkQueuePresentKHR(m_presentQueue, &present);
}

bool VulkanDevice::submitTransfer(const std::function<void(VkCommandBuffer)>& record) const
{
    if (!m_transferPool || !m_transferQueue)
    {
        return false;
    }

    VkCommandBufferAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = m_transferPool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (!vkCheck(vkAllocateCommandBuffers(m_device, &alloc, &cmd), "vkAllocateCommandBuffers(transfer)"))
    {
        return false;
    }

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin);
    record(cmd);
    vkEndCommandBuffer(cmd);

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    if (!vkCheck(vkCreateFence(m_device, &fenceInfo, nullptr, &fence), "vkCreateFence(transfer)"))
    {
        vkFreeCommandBuffers(m_device, m_transferPool, 1, &cmd);
        return false;
    }

    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    bool ok = false;
    {
        // Always, and not only when the queue is the frames': the frame thread holds this
        // while it waits for the whole device (deviceWaitIdle), which no submit may cross.
        const std::lock_guard<std::mutex> lock(m_queueMutex);
        ok = vkCheck(vkQueueSubmit(m_transferQueue, 1, &submit, fence), "vkQueueSubmit(transfer)");
    }
    if (ok)
    {
        // This fence only. Waiting the graphics queue here stalls every frame.
        // A lost device never wakes an infinite wait.
        ok = vkCheck(vkWaitForFences(m_device, 1, &fence, VK_TRUE, kGpuWaitNs), "vkWaitForFences(transfer)");
    }
    vkDestroyFence(m_device, fence, nullptr);
    vkFreeCommandBuffers(m_device, m_transferPool, 1, &cmd);
    return ok;
}

bool VulkanDevice::submitImmediate(const std::function<void(VkCommandBuffer)>& record) const
{
    if (g_workerUploads)
    {
        return submitTransfer(record);
    }

    VkCommandBufferAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = m_commandPool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (!vkCheck(vkAllocateCommandBuffers(m_device, &alloc, &cmd), "vkAllocateCommandBuffers"))
    {
        return false;
    }

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin);
    record(cmd);
    vkEndCommandBuffer(cmd);

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    if (!vkCheck(vkCreateFence(m_device, &fenceInfo, nullptr, &fence), "vkCreateFence"))
    {
        vkFreeCommandBuffers(m_device, m_commandPool, 1, &cmd);
        return false;
    }

    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    bool ok = false;
    {
        const auto lock = lockSharedQueue();
        ok = vkCheck(vkQueueSubmit(m_graphicsQueue, 1, &submit, fence), "vkQueueSubmit");
    }
    if (ok)
    {
        // vkQueueWaitIdle does not return after the driver resets. This fence does, at kGpuWaitNs.
        ok = vkCheck(vkWaitForFences(m_device, 1, &fence, VK_TRUE, kGpuWaitNs), "vkWaitForFences");
    }
    vkDestroyFence(m_device, fence, nullptr);
    vkFreeCommandBuffers(m_device, m_commandPool, 1, &cmd);
    return ok;
}

} // namespace mh
