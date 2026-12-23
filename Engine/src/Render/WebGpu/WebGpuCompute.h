#pragma once

// Included by WebGpuRenderSystem.cpp only, after <webgpu/webgpu_cpp.h>: the WebGPU renderer
// is one translation unit, and its own module on the desktop.

#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

// GpuCompute on WebGPU, on the desktop (Dawn) and in the browser: the backend whose limits
// the interface is cut to. A program is the WGSL that tint made of the SPIR-V of its GLSL
// (shaders/webgpu/<name>.comp.wgsl). Its bind group has exactly the bindings the WGSL
// declares (the pipeline's own layout holds no others), which are found by reading the
// text. Each dispatch is a compute pass of its own on the frame's encoder, so what one
// wrote the next reads. A write that follows a dispatch or a readback of its frame goes
// through a staging buffer and a copy on the encoder, to keep its place among them: the
// queue's own write would land before all of them. A write ahead of them all is the
// queue's own. A readback is a copy to a mappable buffer, mapped after the frame is
// submitted; its callback hands the bytes over.
//
// What a frame needs again the next frame is kept: the parameter block of each dispatch,
// its bind group, the mappable buffers. Making them anew each frame is a call into the
// browser apiece.
class WebGpuCompute final : public GpuCompute
{
public:
    void create(const wgpu::Device& device, const wgpu::Queue& queue, const std::filesystem::path& shaderDirectory)
    {
        m_device = device;
        m_queue = queue;
        m_directory = shaderDirectory;
    }

    void destroy()
    {
        m_queueOps.clear();
        m_lateOps.clear();
        m_late = false;
        m_buffers.clear();
        m_programs.clear();
        m_staged.clear();
        m_arrived->clear();
        m_params.clear();
        m_groups.clear();
        m_mappable->clear();
        m_device = nullptr;
        m_queue = nullptr;
    }

    bool ready() const { return m_device != nullptr; }

    // Records everything queued on the frame's encoder, before its passes.
    void execute(wgpu::CommandEncoder& encoder)
    {
        m_nextParams = 0;
        if (!m_device || m_queueOps.empty())
        {
            m_queueOps.clear();
            return;
        }
        run(encoder, false);
    }

    // Records what was queued for after the frame's meshes (beginAfterScene), between two
    // passes of the frame's encoder. Its dispatches take the parameter blocks after the ones
    // execute gave out.
    void executeAfterScene(wgpu::CommandEncoder& encoder)
    {
        if (!m_device || m_lateOps.empty())
        {
            m_lateOps.clear();
            return;
        }
        // A write here keeps its place among the encoder's commands: the queue's own would
        // land before every pass of the frame.
        run(encoder, true);
    }

    bool hasAfterScene() const { return !m_lateOps.empty(); }
    void beginAfterScene() override { m_late = true; }
    void endAfterScene() override { m_late = false; }

private:
    void run(wgpu::CommandEncoder& encoder, bool late)
    {
        auto& ops = late ? m_lateOps : m_queueOps;
        if (!late)
        {
            ++m_frame;
        }
        // Bind groups no dispatch asked for in a few frames: each holds its buffers alive.
        if ((m_frame & 7u) == 0u)
        {
            m_groups.erase(
                std::remove_if(
                    m_groups.begin(),
                    m_groups.end(),
                    [&](const Group& group) { return group.usedFrame + 8u < m_frame; }),
                m_groups.end());
        }
        std::size_t& nextParams = m_nextParams;
        // Until the first dispatch or readback, a write can be the queue's own.
        bool ordered = late;
        for (Operation& operation : ops)
        {
            switch (operation.kind)
            {
            case Operation::Kind::Write:
            {
                const Buffer* target = find(operation.buffer);
                if (!target)
                {
                    break;
                }
                if (!ordered)
                {
                    m_queue.WriteBuffer(target->buffer, operation.offset, operation.data.data(), operation.data.size());
                    break;
                }
                wgpu::BufferDescriptor desc;
                desc.usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
                desc.size = operation.data.size();
                wgpu::Buffer staging = m_device.CreateBuffer(&desc);
                if (!staging)
                {
                    break;
                }
                m_queue.WriteBuffer(staging, 0, operation.data.data(), operation.data.size());
                encoder.CopyBufferToBuffer(staging, 0, target->buffer, operation.offset, operation.data.size());
                break;
            }
            case Operation::Kind::Readback:
            {
                const Buffer* target = find(operation.buffer);
                if (!target)
                {
                    break;
                }
                ordered = true;
                Staged staged;
                // One a finished readback gave back, when it has the size.
                for (std::size_t i = 0; i < m_mappable->size(); ++i)
                {
                    if ((*m_mappable)[i].bytes == operation.bytes)
                    {
                        staged.buffer = (*m_mappable)[i].buffer;
                        m_mappable->erase(m_mappable->begin() + static_cast<std::ptrdiff_t>(i));
                        break;
                    }
                }
                if (!staged.buffer)
                {
                    wgpu::BufferDescriptor desc;
                    desc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
                    desc.size = operation.bytes;
                    staged.buffer = m_device.CreateBuffer(&desc);
                }
                if (!staged.buffer)
                {
                    break;
                }
                staged.bytes = operation.bytes;
                staged.ticket = operation.ticket;
                encoder.CopyBufferToBuffer(target->buffer, operation.offset, staged.buffer, 0, operation.bytes);
                m_staged.push_back(staged);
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
                ordered = true;
                wgpu::BindGroupEntry entries[1 + ComputeDispatch::kMaxBuffers];
                std::uint32_t entryCount = 0;
                bool complete = true;
                if (program.usesParams)
                {
                    // Each dispatch of the frame has its own block: the queue writes them all
                    // before the first pass runs. The same dispatch gets the same one next frame.
                    if (nextParams == m_params.size())
                    {
                        wgpu::BufferDescriptor desc;
                        desc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
                        desc.size = ComputeDispatch::kMaxParamBytes;
                        m_params.push_back(m_device.CreateBuffer(&desc));
                    }
                    wgpu::Buffer params = m_params[nextParams++];
                    std::uint8_t bytes[ComputeDispatch::kMaxParamBytes] = {};
                    if (!operation.data.empty())
                    {
                        std::memcpy(bytes, operation.data.data(), operation.data.size());
                    }
                    if (params)
                    {
                        m_queue.WriteBuffer(params, 0, bytes, sizeof(bytes));
                    }
                    entries[entryCount].binding = 0;
                    entries[entryCount].buffer = params;
                    entries[entryCount].offset = 0;
                    entries[entryCount].size = ComputeDispatch::kMaxParamBytes;
                    ++entryCount;
                    complete = complete && params != nullptr;
                }
                for (std::uint32_t i = 0; i < ComputeDispatch::kMaxBuffers; ++i)
                {
                    if (!program.usesBuffer[i])
                    {
                        continue;
                    }
                    const Buffer* bound = run.buffers[i] != 0 ? find(run.buffers[i]) : nullptr;
                    if (!bound)
                    {
                        complete = false;
                        break;
                    }
                    entries[entryCount].binding = i + 1;
                    entries[entryCount].buffer = bound->buffer;
                    entries[entryCount].offset = 0;
                    entries[entryCount].size = bound->bytes;
                    ++entryCount;
                }
                if (!complete)
                {
                    if (!m_incompleteLogged)
                    {
                        m_incompleteLogged = true;
                        logError("Compute: %s was dispatched without a buffer it declares", program.name.c_str());
                    }
                    break;
                }
                // The group of this program over these buffers, when a frame already made it.
                wgpu::BindGroup group;
                for (Group& kept : m_groups)
                {
                    bool same = kept.program == run.program && kept.buffers.size() == entryCount;
                    for (std::uint32_t i = 0; same && i < entryCount; ++i)
                    {
                        same = kept.buffers[i].Get() == entries[i].buffer.Get() && kept.bindings[i] == entries[i].binding &&
                               kept.sizes[i] == entries[i].size;
                    }
                    if (same)
                    {
                        kept.usedFrame = m_frame;
                        group = kept.group;
                        break;
                    }
                }
                if (!group)
                {
                    Program& owner = m_programs[run.program - 1];
                    if (!owner.layout)
                    {
                        owner.layout = owner.pipeline.GetBindGroupLayout(0);
                    }
                    wgpu::BindGroupDescriptor groupDesc;
                    groupDesc.layout = owner.layout;
                    groupDesc.entryCount = entryCount;
                    groupDesc.entries = entries;
                    group = m_device.CreateBindGroup(&groupDesc);
                    if (!group)
                    {
                        break;
                    }
                    Group made;
                    made.program = run.program;
                    made.group = group;
                    made.usedFrame = m_frame;
                    for (std::uint32_t i = 0; i < entryCount; ++i)
                    {
                        // Held, so that the handle compared above cannot go to another buffer.
                        made.buffers.push_back(entries[i].buffer);
                        made.bindings.push_back(entries[i].binding);
                        made.sizes.push_back(entries[i].size);
                    }
                    m_groups.push_back(std::move(made));
                }
                wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
                pass.SetPipeline(program.pipeline);
                pass.SetBindGroup(0, group);
                pass.DispatchWorkgroups(run.groupsX, run.groupsY, run.groupsZ);
                pass.End();
                break;
            }
            }
        }
        ops.clear();
    }

public:
    // After the frame's commands were submitted: the copies it made can be mapped.
    void afterSubmit()
    {
        for (Staged& staged : m_staged)
        {
            std::shared_ptr<Arrived> arrived = m_arrived;
            std::shared_ptr<std::vector<Mappable>> mappable = m_mappable;
            wgpu::Buffer buffer = staged.buffer;
            const std::size_t bytes = staged.bytes;
            const std::uint32_t ticket = staged.ticket;
            buffer.MapAsync(
                wgpu::MapMode::Read,
                0,
                bytes,
                wgpu::CallbackMode::AllowSpontaneous,
                [arrived, mappable, buffer, bytes, ticket](wgpu::MapAsyncStatus status, wgpu::StringView) {
                    std::vector<std::uint8_t> data(bytes, 0);
                    if (status == wgpu::MapAsyncStatus::Success)
                    {
                        if (const void* mapped = buffer.GetConstMappedRange(0, bytes))
                        {
                            std::memcpy(data.data(), mapped, bytes);
                        }
                        buffer.Unmap();
                        // Free for the next readback of this size. A few are in flight at a
                        // time; more than that are let go.
                        if (mappable->size() < 16)
                        {
                            mappable->push_back({buffer, bytes});
                        }
                    }
                    (*arrived)[ticket] = std::move(data);
                });
        }
        m_staged.clear();
    }

    wgpu::Buffer buffer(std::uint32_t id) const
    {
        const Buffer* found = find(id);
        return found ? found->buffer : nullptr;
    }

    std::uint32_t createBuffer(std::size_t bytes) override
    {
        if (!m_device || bytes == 0)
        {
            return 0;
        }
        bytes = (bytes + 3) & ~static_cast<std::size_t>(3);
        wgpu::BufferDescriptor desc;
        // A simulation's buffer is also what a draw reads: instance matrices, indirect counts.
        desc.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst |
                     wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Indirect;
        desc.size = bytes;
        Buffer made;
        made.buffer = m_device.CreateBuffer(&desc);
        made.bytes = bytes;
        if (!made.buffer)
        {
            logError("Compute: no memory for a buffer of %zu bytes", bytes);
            return 0;
        }
        const std::uint32_t id = m_nextBuffer++;
        m_buffers.emplace(id, made);
        return id;
    }

    void destroyBuffer(std::uint32_t buffer) override
    {
        // The handle keeps the memory for as long as a submitted frame holds it. A kept bind
        // group would hold it too, for good if no frame has work again: those go with it.
        if (const Buffer* found = find(buffer))
        {
            const WGPUBuffer handle = found->buffer.Get();
            m_groups.erase(
                std::remove_if(
                    m_groups.begin(),
                    m_groups.end(),
                    [&](const Group& group) {
                        return std::any_of(group.buffers.begin(), group.buffers.end(), [&](const wgpu::Buffer& held) {
                            return held.Get() == handle;
                        });
                    }),
                m_groups.end());
        }
        m_buffers.erase(buffer);
    }

    std::size_t bufferBytes(std::uint32_t buffer) const override
    {
        const Buffer* found = find(buffer);
        return found ? found->bytes : 0;
    }

    void writeBuffer(std::uint32_t buffer, std::size_t offset, const void* data, std::size_t bytes) override
    {
        const Buffer* found = find(buffer);
        if (!found || !data || bytes == 0 || (offset & 3) != 0 || offset + bytes > found->bytes)
        {
            return;
        }
        Operation write;
        write.kind = Operation::Kind::Write;
        write.buffer = buffer;
        write.offset = offset;
        // A copy between buffers is whole words.
        write.data.assign((bytes + 3) & ~static_cast<std::size_t>(3), 0);
        std::memcpy(write.data.data(), data, bytes);
        if (offset + write.data.size() > found->bytes)
        {
            write.data.resize(found->bytes - offset);
        }
        (m_late ? m_lateOps : m_queueOps).push_back(std::move(write));
    }

    std::uint32_t program(const char* name) override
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
        Program made;
        made.name = name;
        const std::filesystem::path file = m_directory / (std::string(name) + ".comp.wgsl");
        std::string code;
        {
            // As readText in WebGpuRenderSystem.cpp: no standard container crosses to the engine.
            const auto wide = file.u8string();
            const std::string utf8(wide.begin(), wide.end());
            mh::files::readRaw(
                utf8.c_str(),
                [](void* user, const void* data, std::size_t size) {
                    static_cast<std::string*>(user)->assign(static_cast<const char*>(data), size);
                },
                &code);
        }
        if (code.empty())
        {
            logError("Compute program missing: %s", file.string().c_str());
        }
        else
        {
            // Which bindings it declares: "@binding(n)".
            const std::string needle = "@binding(";
            for (std::size_t at = code.find(needle); at != std::string::npos; at = code.find(needle, at + 1))
            {
                const unsigned long binding = std::strtoul(code.c_str() + at + needle.size(), nullptr, 10);
                if (binding == 0)
                {
                    made.usesParams = true;
                }
                else if (binding <= ComputeDispatch::kMaxBuffers)
                {
                    made.usesBuffer[binding - 1] = true;
                }
            }
            wgpu::ShaderSourceWGSL wgsl;
            wgsl.code = code.c_str();
            wgpu::ShaderModuleDescriptor moduleDesc;
            moduleDesc.nextInChain = &wgsl;
            wgpu::ShaderModule module = m_device.CreateShaderModule(&moduleDesc);
            if (module)
            {
                wgpu::ComputePipelineDescriptor desc;
                desc.compute.module = module;
                desc.compute.entryPoint = "main";
                made.pipeline = m_device.CreateComputePipeline(&desc);
            }
            if (!made.pipeline)
            {
                logError("Compute program %s does not build", name);
            }
        }
        m_programs.push_back(made);
        return made.pipeline ? static_cast<std::uint32_t>(m_programs.size()) : 0;
    }

    void dispatch(const ComputeDispatch& dispatch) override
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
                static_cast<const std::uint8_t*>(dispatch.params),
                static_cast<const std::uint8_t*>(dispatch.params) + bytes);
        }
        run.dispatch.params = nullptr;
        (m_late ? m_lateOps : m_queueOps).push_back(std::move(run));
    }

    std::uint32_t requestReadback(std::uint32_t buffer, std::size_t offset, std::size_t bytes) override
    {
        const Buffer* found = find(buffer);
        if (!found || bytes == 0 || (offset & 3) != 0 || offset + bytes > found->bytes)
        {
            return 0;
        }
        Operation read;
        read.kind = Operation::Kind::Readback;
        read.buffer = buffer;
        read.offset = offset;
        read.bytes = std::min((bytes + 3) & ~static_cast<std::size_t>(3), found->bytes - offset);
        read.ticket = m_nextTicket++;
        const std::uint32_t ticket = read.ticket;
        (m_late ? m_lateOps : m_queueOps).push_back(std::move(read));
        return ticket;
    }

    bool takeReadback(std::uint32_t ticket, void* out, std::size_t bytes) override
    {
        const auto found = m_arrived->find(ticket);
        if (found == m_arrived->end())
        {
            return false;
        }
        if (out && bytes > 0)
        {
            std::memcpy(out, found->second.data(), std::min(bytes, found->second.size()));
        }
        m_arrived->erase(found);
        return true;
    }

private:
    struct Buffer
    {
        wgpu::Buffer buffer;
        std::size_t bytes = 0;
    };
    struct Program
    {
        std::string name;
        wgpu::ComputePipeline pipeline;
        // The pipeline's own layout, asked for at its first dispatch.
        wgpu::BindGroupLayout layout;
        bool usesParams = false;
        bool usesBuffer[ComputeDispatch::kMaxBuffers] = {};
    };
    struct Operation
    {
        enum class Kind
        {
            Write,
            Dispatch,
            Readback,
        };
        Kind kind = Kind::Write;
        std::uint32_t buffer = 0;
        std::size_t offset = 0;
        std::size_t bytes = 0;
        std::vector<std::uint8_t> data;
        ComputeDispatch dispatch;
        std::uint32_t ticket = 0;
    };
    struct Staged
    {
        wgpu::Buffer buffer;
        std::size_t bytes = 0;
        std::uint32_t ticket = 0;
    };
    using Arrived = std::unordered_map<std::uint32_t, std::vector<std::uint8_t>>;
    struct Group
    {
        std::uint32_t program = 0;
        std::vector<wgpu::Buffer> buffers;
        std::vector<std::uint32_t> bindings;
        std::vector<std::uint64_t> sizes;
        wgpu::BindGroup group;
        std::uint64_t usedFrame = 0;
    };
    struct Mappable
    {
        wgpu::Buffer buffer;
        std::size_t bytes = 0;
    };

    const Buffer* find(std::uint32_t id) const
    {
        const auto found = m_buffers.find(id);
        return found != m_buffers.end() ? &found->second : nullptr;
    }

    wgpu::Device m_device;
    wgpu::Queue m_queue;
    std::filesystem::path m_directory;
    std::unordered_map<std::uint32_t, Buffer> m_buffers;
    std::uint32_t m_nextBuffer = 1;
    std::vector<Program> m_programs;
    std::vector<Operation> m_queueOps;
    // What was queued between beginAfterScene and endAfterScene.
    std::vector<Operation> m_lateOps;
    bool m_late = false;
    // The next dispatch's parameter block, from execute through executeAfterScene.
    std::size_t m_nextParams = 0;
    std::vector<Staged> m_staged;
    // Shared with the map callbacks, which may run after this object is gone.
    std::shared_ptr<Arrived> m_arrived = std::make_shared<Arrived>();
    std::uint32_t m_nextTicket = 1;
    // The parameter blocks, one per dispatch of a frame in order.
    std::vector<wgpu::Buffer> m_params;
    std::vector<Group> m_groups;
    // Shared with the map callbacks, as m_arrived is.
    std::shared_ptr<std::vector<Mappable>> m_mappable = std::make_shared<std::vector<Mappable>>();
    // Counts the frames that had work.
    std::uint64_t m_frame = 0;
    bool m_incompleteLogged = false;
};

} // namespace mh
