#include "Render/WebGpu/WebGpuLinuxWindow.h"

#include <SDL.h>
#include <SDL_syswm.h>

namespace mh
{

bool linuxWindowHandles(SDL_Window* window, LinuxWindowHandles& out)
{
    out = {};
    if (!window)
    {
        return false;
    }
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info))
    {
        return false;
    }
#if defined(SDL_VIDEO_DRIVER_X11)
    if (info.subsystem == SDL_SYSWM_X11)
    {
        out.x11Display = info.info.x11.display;
        out.x11Window = static_cast<std::uint64_t>(info.info.x11.window);
        return out.x11Display != nullptr && out.x11Window != 0;
    }
#endif
#if defined(SDL_VIDEO_DRIVER_WAYLAND)
    if (info.subsystem == SDL_SYSWM_WAYLAND)
    {
        out.waylandDisplay = info.info.wl.display;
        out.waylandSurface = info.info.wl.surface;
        return out.waylandDisplay != nullptr && out.waylandSurface != nullptr;
    }
#endif
    return false;
}

} // namespace mh
