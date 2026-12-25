#include "Render/Vulkan/VulkanCompute.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Platform.h"
#include "Render/Vulkan/VulkanCommon.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace mh
{

namespace
{

constexpr std::uint32_t kMaxDispatchesPerFrame = 256;
// A parameter block starts on this, which is at least any device's uniform alignment.
constexpr std::uint32_t kParamStride = 256;

// Whatever one operation wrote is visible to the next, and to the draws after them.
void barrierBetween(VkCommandBuffer commands)
{
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                            VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                            VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(
        commands,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        0,
        1,
        &barrier,
        0,
        nullptr,
        0,
        nullptr);
}

} // namespace

bool VulkanCompute::create(VulkanDevice& device, std::uint32_t frameSlots)
{
    m_device = &device;
    VkDescriptorSetLayoutBinding bindings[1 + ComputeDispatch::kMaxBuffers]{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    for (std::uint32_t i = 1; i <= ComputeDispatch::kMaxBuffers; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = 1 + ComputeDispatch::kMaxBuffers;
    setInfo.pBindings = bindings;
    if (!vkCheck(vkCreateDescriptorSetLayout(device.device(), &setInfo, nullptr, &m_setLayout), "compute set layout"))
    {
        return false;
    }
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &m_setLayout;
    if (!vkCheck(vkCreatePipelineLayout(device.device(), &layoutInfo, nullptr, &m_layout), "compute pipeline layout"))
    {
        return false;
    }

    m_slots.resize(frameSlots);
    for (Slot& slot : m_slots)
    {
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxDispatchesPerFrame},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kMaxDispatchesPerFrame * ComputeDispatch::kMaxBuffers}};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = kMaxDispatchesPerFrame;
        poolInfo.poolSizeCount = 2;
        poolInfo.pPoolSizes = sizes;
        if (!vkCheck(vkCreateDescriptorPool(device.device(), &poolInfo, nullptr, &slot.pool), "compute pool") ||
            !makeStaging(static_cast<std::size_t>(kMaxDispatchesPerFrame) * kParamStride, true, slot.params))
        {
            return false;
        }
    }
    return true;
}

void VulkanCompute::destroy()
{
    if (!m_device || !m_device->device())
    {
        return;
    }
    const VkDevice device = m_device->device();
    for (Slot& slot : m_slots)
    {
        for (Staging& staging : slot.uploads)
        {
            freeStaging(staging);
        }
        for (Staging& staging : slot.readbacks)
        {
            freeStaging(staging);
        }
        freeStaging(slot.params);
        if (slot.pool)
        {
            vkDestroyDescriptorPool(device, slot.pool, nullptr);
        }
    }
    m_slots.clear();
    for (Program& program : m_programs)
    {
        if (program.pipeline)
        {
            vkDestroyPipeline(device, program.pipeline, nullptr);
        }
        if (program.module)
        {
            vkDestroyShaderModule(device, program.module, nullptr);
        }
    }
    m_programs.clear();
    for (auto& entry : m_buffers)
    {
        vmaDestroyBuffer(m_device->allocator(), entry.second.buffer, entry.second.allocation);
    }
    m_buffers.clear();
    for (Retired& retired : m_retired)
    {
        vmaDestroyBuffer(m_device->allocator(), retired.buffer.buffer, retired.buffer.allocation);
    }
    m_retired.clear();
    if (m_layout)
    {
        vkDestroyPipelineLayout(device, m_layout, nullptr);
        m_layout = VK_NULL_HANDLE;
    }
    if (m_setLayout)
    {
        vkDestroyDescriptorSetLayout(device, m_setLayout, nullptr);
        m_setLayout = VK_NULL_HANDLE;
    }
    m_queue.clear();
    m_lateQueue.clear();
    m_late = false;
    m_ready.clear();
}

bool VulkanCompute::makeStaging(std::size_t bytes, bool toGpu, Staging& out) const
{
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = std::max<std::size_t>(bytes, 4);
    info.usage = toGpu ? (VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
                       : VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = toGpu ? VMA_MEMORY_USAGE_CPU_TO_GPU : VMA_MEMORY_USAGE_GPU_TO_CPU;
    allocation.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo made{};
    if (vmaCreateBuffer(m_device->allocator(), &info, &allocation, &out.buffer, &out.allocation, &made) != VK_SUCCESS)
    {
        out = {};
        return false;
    }
    out.mapped = made.pMappedData;
    out.bytes = bytes;
    return out.mapped != nullptr;
}

void VulkanCompute::freeStaging(Staging& staging) const
{
    if (staging.buffer)
    {
        vmaDestroyBuffer(m_device->allocator(), staging.buffer, staging.allocation);
    }
    staging = {};
}

const VulkanCompute::Buffer* VulkanCompute::find(std::uint32_t id) const
{
    const auto found = m_buffers.find(id);
    return found != m_buffers.end() ? &found->second : nullptr;
}

VkBuffer VulkanCompute::buffer(std::uint32_t id) const
{
    const Buffer* found = find(id);
    return found ? found->buffer : VK_NULL_HANDLE;
}

std::uint32_t VulkanCompute::createBuffer(std::size_t bytes)
{
    if (!m_device || bytes == 0)
    {
        return 0;
    }
    bytes = (bytes + 3) & ~static_cast<std::size_t>(3);
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = bytes;
    // A simulation's buffer is also what a draw reads: instance matrices, indirect counts.
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    Buffer made;
    made.bytes = bytes;
    if (vmaCreateBuffer(m_device->allocator(), &info, &allocation, &made.buffer, &made.allocation, nullptr) != VK_SUCCESS)
    {
        logError("Compute: no memory for a buffer of %zu bytes", bytes);
        return 0;
    }
    const std::uint32_t id = m_nextBuffer++;
    m_buffers.emplace(id, made);
    Operation clear;
    clear.kind = Operation::Kind::Clear;
    clear.buffer = id;
    queue().push_back(std::move(clear));
    return id;
}

void VulkanCompute::destroyBuffer(std::uint32_t buffer)
{
    const auto found = m_buffers.find(buffer);
    if (found == m_buffers.end())
    {
        return;
    }
    // Frames already recorded may read it: kept one round of the slots longer.
    m_retired.push_back({found->second, static_cast<std::uint32_t>(m_slots.size()) + 1});
    m_buffers.erase(found);
}

std::size_t VulkanCompute::bufferBytes(std::uint32_t buffer) const
{
    const Buffer* found = find(buffer);
    return found ? found->bytes : 0;
}

void VulkanCompute::writeBuffer(std::uint32_t buffer, std::size_t offset, const void* data, std::size_t bytes)
{
    const Buffer* found = find(buffer);
    if (!found || !data || bytes == 0 || offset + bytes > found->bytes)
    {
        return;
    }
    Operation write;
    write.kind = Operation::Kind::Write;
    write.buffer = buffer;
    write.offset = offset;
    write.bytes = bytes;
    write.data.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + bytes);
    queue().push_back(std::move(write));
}

std::uint32_t VulkanCompute::program(const char* name)
{
    if (!m_device || !name || !name[0])
    {
        return 0;
    }
    for (std::size_t i = 0; i < m_programs.size(); ++i)
    {
        if (m_programs[i].name == name)
        {
            return m_programs[i].pipeline ? static_cast<std::uint32_t>(i + 1) : 0;
        }
    }
    // Remembered even when it fails: a missing program is reported once.
    Program made;
    made.name = name;
    const auto path = executableDir() / "shaders" / "vulkan" / (std::string(name) + ".comp.spv");
    std::vector<std::uint32_t> code;
    {
        mh::files::Stream in(path);
        in.seekg(0, std::ios::end);
        const std::streamsize size = in ? static_cast<std::streamsize>(in.tellg()) : 0;
        if (size > 0 && size % 4 == 0)
        {
            code.resize(static_cast<std::size_t>(size) / 4);
            in.seekg(0);
            in.read(reinterpret_cast<char*>(code.data()), size);
        }
    }
    if (code.empty())
    {
        logError("Compute program missing: %s", pathToUtf8(path).c_str());
    }
    else
    {
        VkShaderModuleCreateInfo moduleInfo{};
        moduleInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        moduleInfo.codeSize = code.size() * 4;
        moduleInfo.pCode = code.data();
        if (vkCheck(vkCreateShaderModule(m_device->device(), &moduleInfo, nullptr, &made.module), name))
        {
            VkComputePipelineCreateInfo pipeline{};
            pipeline.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
            pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            pipeline.stage.module = made.module;
            pipeline.stage.pName = "main";
            pipeline.layout = m_layout;
            if (!vkCheck(
                    vkCreateComputePipelines(
                        m_device->device(), m_device->pipelineCacheForCreate(), 1, &pipeline, nullptr, &made.pipeline),
                    name))
            {
                made.pipeline = VK_NULL_HANDLE;
            }
        }
    }
    m_programs.push_back(made);
    return made.pipeline ? static_cast<std::uint32_t>(m_programs.size()) : 0;
}

void VulkanCompute::dispatch(const ComputeDispatch& dispatch)
{
    if (dispatch.program == 0 || dispatch.program > m_programs.size() || dispatch.groupsX == 0 ||
        dispatch.groupsY == 0 || dispatch.groupsZ == 0)
    {
        return;
    }
    Operation run;
    run.kind = Operation::Kind::Dispatch;
    run.dispatch = dispatch;
    const std::uint32_t bytes = std::min(dispatch.paramBytes, ComputeDispatch::kMaxParamBytes);
    if (dispatch.params && bytes > 0)
    {
        run.data.assign(
            static_cast<const std::uint8_t*>(dispatch.params), static_cast<const std::uint8_t*>(dispatch.params) + bytes);
    }
    run.dispatch.params = nullptr;
    queue().push_back(std::move(run));
}

std::uint32_t VulkanCompute::requestReadback(std::uint32_t buffer, std::size_t offset, std::size_t bytes)
{
    const Buffer* found = find(buffer);
    if (!found || bytes == 0 || offset + bytes > found->bytes)
    {
        return 0;
    }
    Operation read;
    read.kind = Operation::Kind::Readback;
    read.buffer = buffer;
    read.offset = offset;
    read.bytes = bytes;
    read.ticket = m_nextTicket++;
    const std::uint32_t ticket = read.ticket;
    queue().push_back(std::move(read));
    return ticket;
}

bool VulkanCompute::takeReadback(std::uint32_t ticket, void* out, std::size_t bytes)
{
    const auto found = m_ready.find(ticket);
    if (found == m_ready.end())
    {
        return false;
    }
    if (out && bytes > 0)
    {
        std::memcpy(out, found->second.data(), std::min(bytes, found->second.size()));
    }
    m_ready.erase(found);
    return true;
}

void VulkanCompute::beginFrame(std::uint32_t slotIndex)
{
    if (!m_device || slotIndex >= m_slots.size())
    {
        return;
    }
    collectReadbacks(slotIndex);
    Slot& slot = m_slots[slotIndex];
    for (Staging& staging : slot.uploads)
    {
        freeStaging(staging);
    }
    slot.uploads.clear();
    vkResetDescriptorPool(m_device->device(), slot.pool, 0);
    slot.paramCursor = 0;
    for (std::size_t i = 0; i < m_retired.size();)
    {
        if (--m_retired[i].framesLeft == 0)
        {
            vmaDestroyBuffer(m_device->allocator(), m_retired[i].buffer.buffer, m_retired[i].buffer.allocation);
            m_retired.erase(m_retired.begin() + static_cast<std::ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }
}

void VulkanCompute::collectReadbacks(std::uint32_t slotIndex)
{
    if (!m_device || slotIndex >= m_slots.size())
    {
        return;
    }
    Slot& slot = m_slots[slotIndex];
    for (Staging& staging : slot.readbacks)
    {
        std::vector<std::uint8_t> bytes(staging.bytes);
        vmaInvalidateAllocation(m_device->allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
        std::memcpy(bytes.data(), staging.mapped, staging.bytes);
        m_ready[staging.ticket] = std::move(bytes);
        freeStaging(staging);
    }
    slot.readbacks.clear();
}

void VulkanCompute::record(VkCommandBuffer commands, std::uint32_t slotIndex)
{
    recordQueue(m_queue, commands, slotIndex);
}

void VulkanCompute::recordAfterScene(VkCommandBuffer commands, std::uint32_t slotIndex)
{
    recordQueue(m_lateQueue, commands, slotIndex);
}

void VulkanCompute::recordQueue(std::vector<Operation>& queue, VkCommandBuffer commands, std::uint32_t slotIndex)
{
    if (!m_device || slotIndex >= m_slots.size() || queue.empty())
    {
        queue.clear();
        return;
    }
    Slot& slot = m_slots[slotIndex];
    // What the frame before drew from these buffers is done before they change.
    barrierBetween(commands);
    for (Operation& operation : queue)
    {
        const Buffer* target = operation.kind == Operation::Kind::Dispatch ? nullptr : find(operation.buffer);
        switch (operation.kind)
        {
        case Operation::Kind::Clear:
            if (target)
            {
                vkCmdFillBuffer(commands, target->buffer, 0, VK_WHOLE_SIZE, 0);
            }
            break;
        case Operation::Kind::Write:
        {
            Staging staging;
            if (!target || !makeStaging(operation.bytes, true, staging))
            {
                break;
            }
            std::memcpy(staging.mapped, operation.data.data(), operation.bytes);
            vmaFlushAllocation(m_device->allocator(), staging.allocation, 0, VK_WHOLE_SIZE);
            VkBufferCopy region{};
            region.dstOffset = operation.offset;
            region.size = operation.bytes;
            vkCmdCopyBuffer(commands, staging.buffer, target->buffer, 1, &region);
            slot.uploads.push_back(staging);
            break;
        }
        case Operation::Kind::Readback:
        {
            Staging staging;
            if (!target || !makeStaging(operation.bytes, false, staging))
            {
                break;
            }
            staging.ticket = operation.ticket;
            VkBufferCopy region{};
            region.srcOffset = operation.offset;
            region.size = operation.bytes;
            vkCmdCopyBuffer(commands, target->buffer, staging.buffer, 1, &region);
            slot.readbacks.push_back(staging);
            break;
        }
        case Operation::Kind::Dispatch:
        {
            const ComputeDispatch& run = operation.dispatch;
            const Program& program = m_programs[run.program - 1];
            if (!program.pipeline)
            {
                break;
            }
            VkDescriptorSet set = VK_NULL_HANDLE;
            VkDescriptorSetAllocateInfo allocate{};
            allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocate.descriptorPool = slot.pool;
            allocate.descriptorSetCount = 1;
            allocate.pSetLayouts = &m_setLayout;
            if (slot.paramCursor >= kMaxDispatchesPerFrame ||
                vkAllocateDescriptorSets(m_device->device(), &allocate, &set) != VK_SUCCESS)
            {
                if (!m_poolLogged)
                {
                    m_poolLogged = true;
                    logError("Compute: more than %u dispatches in a frame; the rest are skipped", kMaxDispatchesPerFrame);
                }
                break;
            }
            const std::uint32_t paramOffset = slot.paramCursor * kParamStride;
            ++slot.paramCursor;
            std::memset(static_cast<std::uint8_t*>(slot.params.mapped) + paramOffset, 0, kParamStride);
            if (!operation.data.empty())
            {
                std::memcpy(
                    static_cast<std::uint8_t*>(slot.params.mapped) + paramOffset,
                    operation.data.data(),
                    operation.data.size());
            }
            vmaFlushAllocation(m_device->allocator(), slot.params.allocation, paramOffset, kParamStride);

            VkDescriptorBufferInfo infos[1 + ComputeDispatch::kMaxBuffers]{};
            VkWriteDescriptorSet writes[1 + ComputeDispatch::kMaxBuffers]{};
            std::uint32_t writeCount = 0;
            infos[0].buffer = slot.params.buffer;
            infos[0].offset = paramOffset;
            infos[0].range = kParamStride;
            writes[writeCount].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[writeCount].dstSet = set;
            writes[writeCount].dstBinding = 0;
            writes[writeCount].descriptorCount = 1;
            writes[writeCount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            writes[writeCount].pBufferInfo = &infos[0];
            ++writeCount;
            for (std::uint32_t i = 0; i < ComputeDispatch::kMaxBuffers; ++i)
            {
                const Buffer* bound = run.buffers[i] != 0 ? find(run.buffers[i]) : nullptr;
                if (!bound)
                {
                    continue;
                }
                infos[i + 1].buffer = bound->buffer;
                infos[i + 1].offset = 0;
                infos[i + 1].range = VK_WHOLE_SIZE;
                writes[writeCount].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[writeCount].dstSet = set;
                writes[writeCount].dstBinding = i + 1;
                writes[writeCount].descriptorCount = 1;
                writes[writeCount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[writeCount].pBufferInfo = &infos[i + 1];
                ++writeCount;
            }
            vkUpdateDescriptorSets(m_device->device(), writeCount, writes, 0, nullptr);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, program.pipeline);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, m_layout, 0, 1, &set, 0, nullptr);
            vkCmdDispatch(commands, run.groupsX, run.groupsY, run.groupsZ);
            break;
        }
        }
        barrierBetween(commands);
    }
    queue.clear();
}

} // namespace mh
