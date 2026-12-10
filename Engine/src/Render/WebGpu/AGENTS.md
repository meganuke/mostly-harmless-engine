# WebGPU backend

This folder is compiled into its own DLL, `MostlyHarmlessWebGpu`, and into the browser player.

## The runtime boundary

`MostlyHarmlessWebGpu.dll` uses the release C++ runtime in every configuration (`/MD`,
`_ITERATOR_DEBUG_LEVEL=0` in `Engine/CMakeLists.txt`), because Dawn is a release build. In a
Debug build the engine DLL uses the debug runtime, so a `std::string`, `std::vector` or
`std::filesystem::path` has a different layout on each side.

- Call the engine only through functions whose arguments and results are plain pointers and
  numbers, or engine classes this code never looks inside. Read files with
  `mh::files::readRaw`.
- Do not read members of the base `RenderSystem` directly.
- The mismatch does not show in Release. After changing anything that crosses the boundary,
  build `MostlyHarmlessWebGpu` and `EngineTests` in Debug and run
  `build/bin/Debug/EngineTests.exe`.

## Per-frame code

In a browser each of these is a round trip to the GPU process, and a few hundred of them per
frame bring the game to ten frames per second.

- No waited error scope (`PushErrorScope` and a wait on `PopErrorScope`) in anything that runs
  each frame. Errors reach the uncaptured error callback.
- No `CreateBuffer`, `CreateBindGroup` or `GetBindGroupLayout` per draw. Use the helpers in
  `WebGpuRenderSystem.cpp`: `frameUniform` and `frameUniformWith` for uniform blocks,
  `cachedGroup` for bind groups, `layoutOf` for layouts. `WebGpuCompute.h` reuses its objects
  the same way.
- Before comparing two per-draw blocks, zero the fields the shader does not read, or every draw
  gets a block of its own.

## Shaders

The fragment and compute shaders are the Vulkan GLSL of `Engine/shaders/vulkan/`, compiled to
SPIR-V and turned into WGSL with tint at build time. Vertex WGSL negates clip-space Y once.
