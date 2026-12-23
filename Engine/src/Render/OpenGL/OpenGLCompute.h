#pragma once

#include "MostlyHarmless/GpuCompute.h"

#include <glad/gl.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

// GpuCompute on OpenGL 4.3 and up (compute shaders and shader storage buffers came with
// it; a driver that gives less has no compute, and RenderSystem::compute is null). A
// program is the Vulkan GLSL source read as it is, with its version line changed and the
// "set = 0" of its layouts taken out. What is queued runs when execute() is called, at the
// start of endFrame, with a barrier after each operation. A readback is copied into a small
// buffer of its own and read when the driver says the copy is done (a fence), a frame or
// more later, so nothing waits.
class OpenGLCompute final : public GpuCompute
{
public:
    // True when this context can compute.
    bool create();
    void destroy();

    // Start of a frame: the readbacks whose copy is done are ready.
    void poll();
    // Runs everything queued. Leaves no program bound.
    void execute();
    // Runs what was queued for after the frame's meshes (beginAfterScene).
    void executeAfterScene();
    bool hasAfterScene() const { return !m_lateQueue.empty(); }
    // For a draw that reads a buffer. 0 for an unknown id.
    GLuint buffer(std::uint32_t id) const;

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
        GLuint name = 0;
        std::size_t bytes = 0;
    };
    struct Program
    {
        std::string name;
        GLuint program = 0;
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
    struct Pending
    {
        GLuint staging = 0;
        GLsync fence = nullptr;
        std::size_t bytes = 0;
        std::uint32_t ticket = 0;
    };

    const Buffer* find(std::uint32_t id) const;
    void run(std::vector<Operation>& queue);
    std::vector<Operation>& queue() { return m_late ? m_lateQueue : m_queue; }

    bool m_ready = false;
    GLuint m_params = 0;
    std::unordered_map<std::uint32_t, Buffer> m_buffers;
    std::uint32_t m_nextBuffer = 1;
    std::vector<Program> m_programs;
    std::vector<Operation> m_queue;
    // What was queued between beginAfterScene and endAfterScene.
    std::vector<Operation> m_lateQueue;
    bool m_late = false;
    std::vector<Pending> m_pending;
    std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> m_arrived;
    std::uint32_t m_nextTicket = 1;
};

} // namespace mh
