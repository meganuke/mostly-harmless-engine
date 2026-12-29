#pragma once

#include <SDL.h>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace mh
{

// Something a game can own that holds a pointer to the device and handles made with it: a
// texture, a buffer, a shader module. A game may keep one past the renderer (a global that
// owns an atlas, destroyed when the program exits). The device knows every one that is alive,
// and when it is destroyed it has each of them free what it holds and forget the device, so
// that destroying the object later touches nothing.
class VulkanDeviceChild
{
public:
    // The device is about to be destroyed and is idle: free the handles now and drop the
    // pointer to it. Not to call VulkanDevice::untrack.
    virtual void deviceDestroyed() = 0;

protected:
    ~VulkanDeviceChild() = default;
};

class VulkanDevice
{
public:
    bool create(SDL_Window* window);
    void destroy();

    // Any thread. A child tracks itself when it is made and untracks itself when it is
    // destroyed, if it still has its device.
    void track(VulkanDeviceChild* child);
    void untrack(VulkanDeviceChild* child);

    VkInstance instance() const { return m_instance; }
    VkPhysicalDevice physicalDevice() const { return m_physical; }
    VkDevice device() const { return m_device; }
    VkQueue graphicsQueue() const { return m_graphicsQueue; }
    VkQueue presentQueue() const { return m_presentQueue; }
    VkCommandPool commandPool() const { return m_commandPool; }
    VkSurfaceKHR surface() const { return m_surface; }
    VmaAllocator allocator() const { return m_allocator; }
    uint32_t graphicsFamily() const { return m_graphicsFamily; }
    uint32_t presentFamily() const { return m_presentFamily; }

    bool submitImmediate(const std::function<void(VkCommandBuffer)>& record) const;
    // Frame thread. Takes the queue mutex only when the upload queue is this same VkQueue.
    VkResult submitGraphics(const VkSubmitInfo& submit, VkFence fence) const;
    VkResult queuePresent(const VkPresentInfoKHR& present) const;
    // Load thread. submitImmediate on that thread waits its own fence, not the frame queue.
    void beginWorkerUploads();
    void endWorkerUploads();
    // True on a thread between those two calls: the one that loads a scene.
    bool workerUploads() const;
    // Frame thread. Waits until the device has finished everything submitted to it, with the
    // load thread's submits held off meanwhile: vkDeviceWaitIdle may not run while another
    // thread submits to a queue of the device. deviceWaitIdle gives the result; waitIdle
    // takes a failure as the GPU lost, and does not return then.
    VkResult deviceWaitIdle() const;
    void waitIdle(const char* what) const;
    bool occlusionQueryPrecise() const { return m_occlusionQueryPrecise; }
    bool samplerAnisotropy() const { return m_samplerAnisotropy; }
    // BC7 and the other BC formats can be sampled. Desktop GPUs do. Mobile ones may not.
    bool textureCompressionBc() const { return m_textureCompressionBc; }
    // Meshes upload as 40-byte GpuVertex when true, as mh::Vertex otherwise.
    bool packedVertices() const { return m_packedVertices; }
    float maxSamplerAnisotropy() const { return m_maxSamplerAnisotropy; }
    // The cache every vkCreateGraphicsPipelines call takes. It starts from the file a
    // previous run left for this GPU and driver, so the driver does not compile again the
    // pipelines it has already seen: the stall of a first run, and of a pipeline first used
    // in the middle of a game, happens once per machine and driver. Any thread.
    VkPipelineCache pipelineCacheForCreate()
    {
        m_pipelineCacheDirty.store(true, std::memory_order_relaxed);
        return m_pipelineCache;
    }
    // Frame thread, once per frame. Writes the file a few seconds after the last pipeline
    // was created, on another thread, so a game that is killed keeps what it compiled.
    // destroy() writes it too.
    void tickPipelineCache();
    // Where the file is, empty when the cache is not kept on disk. MH_PIPELINE_CACHE names
    // another file, or turns it off with "off".
    const std::filesystem::path& pipelineCachePath() const { return m_pipelineCachePath; }

    // Debug name shown by the validation layers. Does nothing when they are not loaded.
    void nameObject(VkObjectType type, std::uint64_t handle, const char* name) const;

    // A texture can be destroyed while a submitted frame still samples it: a font atlas that
    // grows, a scene that unloads. Its image and views wait here until every frame that could
    // have used them has finished. Must be at least the number of frames in flight.
    static constexpr std::uint32_t kRetireFrames = 3;
    // Any thread. Null handles are skipped.
    void retireImage(VkImageView view, VkImageView sampleView, VkImage image, VmaAllocation allocation);
    // Frame thread, once per frame, after that frame slot's fence wait.
    void collectRetiredImages();
    // Frees everything now. Only when the device is idle, and so only on the frame thread
    // after waitIdle: on another thread the frame thread goes on submitting.
    void flushRetiredImages();

private:
    struct RetiredImage
    {
        VkImageView view = VK_NULL_HANDLE;
        VkImageView sampleView = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        std::uint32_t framesLeft = 0;
    };
    void freeRetiredImage(const RetiredImage& retired);
    std::mutex m_retiredMutex;
    std::vector<RetiredImage> m_retiredImages;

    std::mutex m_childrenMutex;
    std::unordered_set<VulkanDeviceChild*> m_children;

    bool createInstance(SDL_Window* window);
    bool createDebugMessenger();
    bool createSurface(SDL_Window* window);
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createAllocator();
    bool createCommandPool();
    void createPipelineCache();
    // Blocks until the file is written. Does nothing when no pipeline was created since the
    // last write.
    void savePipelineCache();
    void writePipelineCacheFile();
    bool submitTransfer(const std::function<void(VkCommandBuffer)>& record) const;
    // Locks only when uploads share m_graphicsQueue. Empty lock otherwise. For the frame
    // thread's submits; the load thread's take the mutex always (submitTransfer).
    std::unique_lock<std::mutex> lockSharedQueue() const;

    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_debug = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physical = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_graphicsQueue = VK_NULL_HANDLE;
    VkQueue m_presentQueue = VK_NULL_HANDLE;
    VkQueue m_transferQueue = VK_NULL_HANDLE;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkCommandPool m_transferPool = VK_NULL_HANDLE;
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    uint32_t m_graphicsFamily = 0;
    uint32_t m_presentFamily = 0;
    uint32_t m_graphicsQueueCount = 1;
    // True when the device only exposed one graphics queue. Submits then share a mutex.
    bool m_transferSharesGraphics = true;
    // Held by a submit to a queue two threads use, by every submit of the load thread, and
    // by the frame thread while it waits for the whole device.
    mutable std::mutex m_queueMutex;
    bool m_occlusionQueryPrecise = false;
    bool m_samplerAnisotropy = false;
    bool m_textureCompressionBc = false;
    bool m_packedVertices = false;
    float m_maxSamplerAnisotropy = 1.f;

    VkPipelineCache m_pipelineCache = VK_NULL_HANDLE;
    std::filesystem::path m_pipelineCachePath;
    std::atomic<bool> m_pipelineCacheDirty{false};
    // SDL_GetTicks64 when a pipeline was last seen created and not yet written. 0: none.
    std::uint64_t m_pipelineCacheDirtyAt = 0;
    std::thread m_pipelineCacheWriter;
    std::atomic<bool> m_pipelineCacheWriting{false};
};

} // namespace mh
