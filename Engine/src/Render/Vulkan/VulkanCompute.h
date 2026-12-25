#pragma once

#include "MostlyHarmless/GpuCompute.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

// GpuCompute on Vulkan. Buffers are device memory; a write goes through a staging buffer of
// the frame, a readback through one of its own that is read when the frame slot it was
// recorded in comes round again (its fence has been waited for by then), which is as many
// frames later as there are frame slots. Everything queued is recorded into the frame's
// command buffer by record(), outside any render pass, with a full barrier between two
// operations: a program reads what the one before wrote.
class VulkanCompute final : public GpuCompute
{
public:
    bool create(VulkanDevice& device, std::uint32_t frameSlots);
    // The device is idle.
    void destroy();

    // After the slot's fence was waited for: the readbacks recorded in it are ready, and
    // what it used is given back.
    void beginFrame(std::uint32_t slot);
    // The readbacks recorded in a slot whose fence is signalled, taken before its turn.
    void collectReadbacks(std::uint32_t slot);
    // Records everything queued. Outside a render pass.
    void record(VkCommandBuffer commands, std::uint32_t slot);
    // Records what was queued for after the frame's meshes (beginAfterScene). Outside a
    // render pass.
    void recordAfterScene(VkCommandBuffer commands, std::uint32_t slot);
    bool hasAfterScene() const { return !m_lateQueue.empty(); }
    // For a draw that reads a buffer. Null for an unknown id.
    VkBuffer buffer(std::uint32_t id) const;

    std::uint32_t createBuffer(std::size_t bytes) override;
    void destroyBuffer(std::uint32_t buffer) override;
    std::size_t bufferBytes(std::uint32_t buffer) const override;
    void writeBuffer(std::uint32_t buffer, std::size_t offset, const void* data, std::size_t bytes) override;
    std::uint32_t program(const char* name) override;
    void dispatch(const ComputeDispatch& dispatch) override;
    std::uint32_t requestReadback(std::uint32_t buffer, std::size_t offset, std::size_t bytes) override;
    bool takeReadback(std::uint32_t ticket, void* out, std::size_t bytes) override;
    void beginAfterScene() override { m_late = true; }
    void endAfterScene() override { m_late = false; }

private:
    struct Buffer
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        std::size_t bytes = 0;
    };
    struct Program
    {
        std::string name;
        VkShaderModule module = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    struct Operation
    {
        enum class Kind
        {
            Clear,
            Write,
            Dispatch,
            Readback,
        };
        Kind kind = Kind::Clear;
        std::uint32_t buffer = 0;
        std::size_t offset = 0;
        std::size_t bytes = 0;
        // Write: the bytes. Dispatch: the parameters.
        std::vector<std::uint8_t> data;
        ComputeDispatch dispatch;
        std::uint32_t ticket = 0;
    };
    struct Staging
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        void* mapped = nullptr;
        std::size_t bytes = 0;
        std::uint32_t ticket = 0;
    };
    struct Slot
    {
        VkDescriptorPool pool = VK_NULL_HANDLE;
        // The parameter blocks of the slot's dispatches, one after another.
        Staging params;
        std::uint32_t paramCursor = 0;
        std::vector<Staging> uploads;
        std::vector<Staging> readbacks;
    };
    struct Retired
    {
        Buffer buffer;
        std::uint32_t framesLeft = 0;
    };

    bool makeStaging(std::size_t bytes, bool toGpu, Staging& out) const;
    void freeStaging(Staging& staging) const;
    const Buffer* find(std::uint32_t id) const;
    void recordQueue(std::vector<Operation>& queue, VkCommandBuffer commands, std::uint32_t slot);
    std::vector<Operation>& queue() { return m_late ? m_lateQueue : m_queue; }

    VulkanDevice* m_device = nullptr;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    std::vector<Slot> m_slots;
    std::unordered_map<std::uint32_t, Buffer> m_buffers;
    std::uint32_t m_nextBuffer = 1;
    std::vector<Program> m_programs;
    std::vector<Operation> m_queue;
    // What was queued between beginAfterScene and endAfterScene.
    std::vector<Operation> m_lateQueue;
    bool m_late = false;
    std::vector<Retired> m_retired;
    std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> m_ready;
    std::uint32_t m_nextTicket = 1;
    bool m_poolLogged = false;
};

} // namespace mh
