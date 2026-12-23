#pragma once

#include "MostlyHarmless/Api.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mh
{

// Work done by the GPU that is not drawing: simulation. One interface, implemented by each
// renderer (RenderSystem::compute), so what simulates is written once, against this, and a
// new backend only has to implement it.
//
// The rules are those of the weakest backend, WebGPU with its default limits, so anything
// written here runs on all of them: at most kMaxBuffers buffers a program, one small block
// of parameters, atomics on integers only, and nothing is ever read back at once.
//
// A program is a compute shader, written once in GLSL (Engine/shaders/vulkan/<name>.comp)
// and built to each backend's form. Its bindings are fixed: set 0, binding 0 is a uniform
// block of parameters (kMaxParamBytes at most, the program's only uniform block), bindings
// 1 to kMaxBuffers are the buffers of the dispatch, as std430 storage blocks declared
// plain `buffer`, never readonly. Every buffer a program declares has to be given.
//
// Everything is queued in the order it is called and done by the GPU at one point of the
// frame: before anything is drawn. Calls made after that point (after RenderSystem::endFrame
// began) wait for the next frame. A buffer is therefore never seen by the caller: it writes
// into it (writeBuffer), programs change it (dispatch), and a part of it comes back some
// frames later (requestReadback). Frame thread only.
struct ComputeDispatch
{
    static constexpr std::uint32_t kMaxBuffers = 8;
    static constexpr std::uint32_t kMaxParamBytes = 256;

    std::uint32_t program = 0;
    // buffers[i] is bound at binding i + 1. 0: nothing there.
    std::uint32_t buffers[kMaxBuffers] = {};
    // Copied when dispatch is called.
    const void* params = nullptr;
    std::uint32_t paramBytes = 0;
    // Work groups along each axis. A group's size is in the shader (local_size).
    std::uint32_t groupsX = 1;
    std::uint32_t groupsY = 1;
    std::uint32_t groupsZ = 1;
};

class MH_API GpuCompute
{
public:
    virtual ~GpuCompute();

    // A buffer that lives on the GPU, zeroed. 0 on failure. bytes is rounded up to 4.
    virtual std::uint32_t createBuffer(std::size_t bytes) = 0;
    // The GPU may still be using it: it goes when no frame does.
    virtual void destroyBuffer(std::uint32_t buffer) = 0;
    virtual std::size_t bufferBytes(std::uint32_t buffer) const = 0;
    // Queued: data is copied now and reaches the buffer before the dispatches called after.
    // offset is a multiple of 4.
    virtual void writeBuffer(std::uint32_t buffer, std::size_t offset, const void* data, std::size_t bytes) = 0;

    // The program called name (the file name without .comp). 0 when it is missing or does
    // not build. The same name gives the same program.
    virtual std::uint32_t program(const char* name) = 0;
    virtual void dispatch(const ComputeDispatch& dispatch) = 0;

    // A part of a buffer as it is after the dispatches queued so far, asked for now and
    // ready a few frames later. Returns a ticket, 0 on failure.
    virtual std::uint32_t requestReadback(std::uint32_t buffer, std::size_t offset, std::size_t bytes) = 0;
    // True once, when the bytes have arrived: they are copied to out (bytes of them at
    // most) and the ticket is spent. False while they have not, and for a ticket that is
    // spent or unknown. Plain memory, not a container: a renderer may be another module.
    virtual bool takeReadback(std::uint32_t ticket, void* out, std::size_t bytes) = 0;

    // Appended. What is queued between these two (writes, dispatches, readbacks) is kept
    // apart, in its order, for a renderer that runs it after the frame's meshes are in the
    // G-buffer and before anything else is drawn there (VirtualGeometryTarget::sceneDepth
    // says a renderer does). Only then may it be asked for: a renderer that does not split
    // its frame runs it with the rest, after it.
    virtual void beginAfterScene() {}
    virtual void endAfterScene() {}
};

// What RenderSystem::drawMeshInstances reads for each copy of the mesh: where it is, and
// the same turned into clip space with RenderSystem::instanceViewProjection (the product
// is done by whoever fills the buffer, so every pass that draws the copy again lands on the
// same pixel to the bit). 128 bytes, column-major, as a shader writes two mat4.
struct InstanceMatrices
{
    float world[16];
    float clip[16];
};

} // namespace mh
