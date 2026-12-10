#include "MostlyHarmless/Window.h"

#include "MostlyHarmless/Log.h"

#if defined(__EMSCRIPTEN__)
#include "WebInput.h"
#else
#include <SDL.h>
#if defined(__APPLE__)
#include "Platform.h"
#include <cstdlib>
#include <filesystem>
#endif
#endif

namespace mh
{

Window::Window() = default;

Window::~Window()
{
    destroy();
}

bool Window::create(const WindowConfig& config, RendererType renderer)
{
    destroy();

#if defined(__EMSCRIPTEN__)
    (void)renderer;
    int width = 0;
    int height = 0;
    webSetCanvasSize(config.width, config.height, width, height);
    webInstallInput();
    m_width = width;
    m_height = height;
    m_windowedWidth = width;
    m_windowedHeight = height;
    return m_width > 0 && m_height > 0;
#else
    Uint32 flags = (config.shown ? SDL_WINDOW_SHOWN : SDL_WINDOW_HIDDEN) | SDL_WINDOW_RESIZABLE;
    if (config.fullscreen)
    {
        // The desktop's own mode, without a border: no change of display mode, so leaving
        // the game (alt-tab, a crash) leaves the desktop as it was.
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }
    if (renderer == RendererType::OpenGL)
    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
        flags |= SDL_WINDOW_OPENGL;
    }
    else if (renderer == RendererType::Vulkan)
    {
        flags |= SDL_WINDOW_VULKAN;
#if defined(__APPLE__)
        // A game built as an application carries MoltenVK, named by a file in its Resources.
        // The Vulkan loader is told to use that one alone, so a second MoltenVK installed on
        // the machine is not opened beside it. This is before the window: SDL starts the
        // loader when it makes a Vulkan window. Whoever set the variable is left alone.
        if (!std::getenv("VK_DRIVER_FILES") && !std::getenv("VK_ICD_FILENAMES"))
        {
            std::error_code ec;
            const std::filesystem::path bundled =
                executableDir().parent_path() / "Resources" / "vulkan" / "icd.d" / "MoltenVK_icd.json";
            if (std::filesystem::is_regular_file(bundled, ec))
            {
                setenv("VK_DRIVER_FILES", bundled.c_str(), 1);
            }
        }
#endif
    }

    m_window = SDL_CreateWindow(
        config.title.c_str(),
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        config.width,
        config.height,
        flags);

    if (!m_window && (flags & SDL_WINDOW_OPENGL))
    {
        logInfo("Retrying window creation without MSAA");
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
        m_window = SDL_CreateWindow(
            config.title.c_str(),
            SDL_WINDOWPOS_CENTERED,
            SDL_WINDOWPOS_CENTERED,
            config.width,
            config.height,
            flags);
    }

    if (!m_window)
    {
        logError("SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }

    m_width = config.width;
    m_height = config.height;
    m_windowedWidth = config.width;
    m_windowedHeight = config.height;
    if (config.fullscreen)
    {
        // The window is as large as the screen, not as the size asked for.
        int width = 0;
        int height = 0;
        SDL_GetWindowSize(m_window, &width, &height);
        if (width > 0 && height > 0)
        {
            m_width = width;
            m_height = height;
        }
    }
    return true;
#endif

}

void Window::setSize(int width, int height)
{
    m_width = width;
    m_height = height;
#if !defined(__EMSCRIPTEN__)
    // A window the person resized by hand keeps that size for the next time it is a window.
    // Filling the screen (full screen, maximized) is not a size they chose for it.
    if (m_window && width > 0 && height > 0 &&
        (SDL_GetWindowFlags(m_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED)) == 0)
    {
        m_windowedWidth = width;
        m_windowedHeight = height;
    }
#endif
}

bool Window::setResolution(int width, int height)
{
#if defined(__EMSCRIPTEN__)
    (void)width;
    (void)height;
    return false;
#else
    if (!m_window || width <= 0 || height <= 0)
    {
        return false;
    }
    m_windowedWidth = width;
    m_windowedHeight = height;
    const Uint32 flags = SDL_GetWindowFlags(m_window);
    if (flags & SDL_WINDOW_FULLSCREEN)
    {
        // SDL keeps it as the size to come back to; the screen stays as it is.
        SDL_SetWindowSize(m_window, width, height);
        return true;
    }
    if (flags & SDL_WINDOW_MAXIMIZED)
    {
        SDL_RestoreWindow(m_window);
    }
    SDL_SetWindowSize(m_window, width, height);
    // A window that grew from its corner can end partly off the screen.
    const int display = SDL_GetWindowDisplayIndex(m_window);
    SDL_SetWindowPosition(
        m_window,
        SDL_WINDOWPOS_CENTERED_DISPLAY(display < 0 ? 0 : display),
        SDL_WINDOWPOS_CENTERED_DISPLAY(display < 0 ? 0 : display));
    return true;
#endif
}

bool Window::setFullscreen(bool fullscreen)
{
#if defined(__EMSCRIPTEN__)
    (void)fullscreen;
    return false;
#else
    if (!m_window)
    {
        return false;
    }
    if (fullscreen == this->fullscreen())
    {
        return true;
    }
    // The desktop's own mode, as at start: the display mode is never changed.
    if (SDL_SetWindowFullscreen(m_window, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0)
    {
        logError("SDL_SetWindowFullscreen failed: %s", SDL_GetError());
        return false;
    }
    if (!fullscreen)
    {
        // A game that started in full screen comes back at the size it was given.
        SDL_SetWindowSize(m_window, m_windowedWidth, m_windowedHeight);
    }
    return true;
#endif
}

bool Window::fullscreen() const
{
#if defined(__EMSCRIPTEN__)
    return false;
#else
    return m_window && (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0;
#endif
}

bool Window::desktopSize(int& width, int& height) const
{
#if defined(__EMSCRIPTEN__)
    (void)width;
    (void)height;
    return false;
#else
    if (!m_window)
    {
        return false;
    }
    const int display = SDL_GetWindowDisplayIndex(m_window);
    SDL_DisplayMode mode;
    if (display < 0 || SDL_GetDesktopDisplayMode(display, &mode) != 0 || mode.w <= 0 || mode.h <= 0)
    {
        return false;
    }
    width = mode.w;
    height = mode.h;
    return true;
#endif
}

void Window::destroy()
{
#if !defined(__EMSCRIPTEN__)
    if (m_window)
    {
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
#else
    m_window = nullptr;
#endif
}

float Window::aspect() const
{
    if (m_height == 0)
    {
        return 1.f;
    }
    return static_cast<float>(m_width) / static_cast<float>(m_height);
}

} // namespace mh
