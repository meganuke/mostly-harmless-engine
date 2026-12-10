#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Config.h"

struct SDL_Window;

namespace mh
{

class MH_API Window
{
public:
    Window();
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool create(const WindowConfig& config, RendererType renderer);
    void destroy();
    // The size the window has now, as its events report it. It does not change the window:
    // setResolution does.
    void setSize(int width, int height);

    // Changing the window while the game runs. Both ask the system, and the new size arrives
    // as the same event a person dragging the border sends: the game's loop then resizes the
    // renderer and the camera, so width() and height() are the new ones from the next frame.
    //
    // setResolution is the size of the window when it is not full screen. In full screen the
    // image is always the desktop's size, and the size given here is kept for when the window
    // comes back. False when the size is not positive or there is no window (the browser).
    bool setResolution(int width, int height);
    // The whole screen at the desktop's resolution, without a border, or back to a window.
    bool setFullscreen(bool fullscreen);
    bool fullscreen() const;
    // The size the window has, or will have again, when it is not full screen.
    int windowedWidth() const { return m_windowedWidth; }
    int windowedHeight() const { return m_windowedHeight; }
    // The resolution of the screen the window is on: what full screen shows, and the largest
    // size worth offering in a settings menu. False when it is not known.
    bool desktopSize(int& width, int& height) const;

    int width() const { return m_width; }
    int height() const { return m_height; }
    float aspect() const;

    SDL_Window* native() const { return m_window; }

private:
    SDL_Window* m_window = nullptr;
    int m_width = 0;
    int m_height = 0;
    int m_windowedWidth = 0;
    int m_windowedHeight = 0;
};

} // namespace mh
