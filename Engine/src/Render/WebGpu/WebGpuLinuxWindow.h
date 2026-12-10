#pragma once

// Linux only. The window's native handles for a WebGPU surface, read in their own source file:
// the X11 headers SDL_syswm.h brings in define names (Success, None, Always) that the WebGPU
// header uses for its own enums, so the renderer's file cannot include them.

#include <cstdint>

struct SDL_Window;

namespace mh
{

struct LinuxWindowHandles
{
    // X11: the Display* and the Window. Both empty under Wayland.
    void* x11Display = nullptr;
    std::uint64_t x11Window = 0;
    // Wayland: the wl_display* and the wl_surface*. Both empty under X11.
    void* waylandDisplay = nullptr;
    void* waylandSurface = nullptr;
};

// False when the window is neither an X11 nor a Wayland one.
bool linuxWindowHandles(SDL_Window* window, LinuxWindowHandles& out);

} // namespace mh
