#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>

namespace mh
{

// CPU-side per-frame render counters (DEBUG HUD / tooling). Filled by RenderSystem.
struct MH_API FrameStats
{
    float dtSeconds = 0.f;
    float fpsSmoothed = 0.f;
    std::uint32_t drawCalls = 0;
    std::uint32_t triangles = 0;
    std::uint32_t drawsOpaque = 0;
    std::uint32_t drawsTransparent = 0;
    std::uint32_t drawsShadow = 0;
    std::uint32_t drawsUi = 0;
    std::uint32_t drawsPass = 0; // lighting / bloom / tonemap / debug fullscreen
    std::uint32_t lights = 0;
    // Camera draws skipped. Appended so earlier fields keep their offsets.
    std::uint32_t culledFrustum = 0;
    std::uint32_t culledOcclusion = 0;
    // GPU timestamp buckets from the last frame whose times came back, in milliseconds.
    // OpenGL leaves them at 0. Geometry includes the transparent meshes. Post includes the UI.
    // Vulkan measures between marks, so a bucket holds all the GPU did in that stretch. WebGPU
    // adds up its render passes: the compute passes (swarm, liquid) are in no bucket, and a
    // browser rounds each time to 0.1 ms.
    float gpuGeometryMs = 0.f;
    float gpuShadowMs = 0.f;
    float gpuLightMs = 0.f;
    float gpuBloomMs = 0.f;
    float gpuPostMs = 0.f;
    // CPU wall time for the same frame, in milliseconds. Fence waits for the previous
    // GPU frame. Present is the swapchain acquire plus the present call. Record is the
    // draw submission between those waits. The SDL event pump is outside the four.
    // WebGPU has no fence to wait on (0); its present is the copy to the canvas, in a browser.
    float cpuUpdateMs = 0.f;
    float cpuRecordMs = 0.f;
    float cpuFenceMs = 0.f;
    float cpuPresentMs = 0.f;
    // Skinned draws that found the palette ring full and fell back to bind pose.
    std::uint32_t skinDrawOverflows = 0;
};

} // namespace mh
