#include "ProjectStartWindow.h"

#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl2.h>

ProjectStartWindowResult runProjectStartWindow(
    const ProjectStartContext& context, std::string& error, const ProjectStartWindowOptions& options)
{
    error.clear();
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
    {
        error = std::string("SDL video: ") + SDL_GetError();
        return ProjectStartWindowResult::Failed;
    }
    // What the interface's renderer needs and no more: OpenGL 3.3 core.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    const Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (options.hidden ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    SDL_Window* window = SDL_CreateWindow("Mostly Harmless", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 860, 560, flags);
    if (!window)
    {
        error = std::string("window: ") + SDL_GetError();
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return ProjectStartWindowResult::Failed;
    }
    SDL_SetWindowMinimumSize(window, 560, 320);
    SDL_GLContext gl = SDL_GL_CreateContext(window);
    if (!gl || SDL_GL_MakeCurrent(window, gl) != 0)
    {
        error = std::string("OpenGL 3.3: ") + SDL_GetError();
        if (gl)
        {
            SDL_GL_DeleteContext(gl);
        }
        SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return ProjectStartWindowResult::Failed;
    }
    SDL_GL_SetSwapInterval(1);

    // An interface of its own, with nothing kept on the disk: the editor makes its own
    // afterwards, as if this one had never been.
    IMGUI_CHECKVERSION();
    ImGuiContext* earlier = ImGui::GetCurrentContext();
    ImGuiContext* ui = ImGui::CreateContext();
    ImGui::SetCurrentContext(ui);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ProjectStartWindowResult result = ProjectStartWindowResult::Closed;
    bool backends = ImGui_ImplSDL2_InitForOpenGL(window, gl);
    if (backends && !ImGui_ImplOpenGL3_Init("#version 330"))
    {
        ImGui_ImplSDL2_Shutdown();
        backends = false;
    }
    if (!backends)
    {
        error = "the interface's renderer did not start";
        result = ProjectStartWindowResult::Failed;
    }
    else
    {
        ProjectStart start;
        start.gather(context);
        bool running = true;
        // Frames still to draw without waiting: the interface settles over a few after
        // something happens (a row lit under the pointer, a hint shown after a moment).
        int lively = 3;
        for (int frame = 0; running; ++frame)
        {
            SDL_Event event;
            bool any = false;
            if (lively > 0)
            {
                any = SDL_PollEvent(&event) != 0;
            }
            else
            {
                // Nothing to draw anew: wait for the user, and look again now and then for
                // a hint that is due.
                any = SDL_WaitEventTimeout(&event, 250) != 0;
            }
            while (any)
            {
                ImGui_ImplSDL2_ProcessEvent(&event);
                if (event.type == SDL_QUIT)
                {
                    running = false;
                }
                else if (event.type == SDL_WINDOWEVENT && event.window.windowID == SDL_GetWindowID(window))
                {
                    if (event.window.event == SDL_WINDOWEVENT_CLOSE)
                    {
                        running = false;
                    }
                    else if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
                    {
                        // The user comes back to it, perhaps after closing another editor:
                        // the folders and the ports are read again.
                        start.gather(context);
                    }
                }
                lively = 3;
                any = SDL_PollEvent(&event) != 0;
            }
            if (!running)
            {
                break;
            }

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplSDL2_NewFrame();
            ImGui::NewFrame();
            const ProjectStart::Result chosen = start.draw(context);
            ImGui::Render();
            // The start window paints all of what it is drawn to, so nothing is cleared first.
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if (options.eachFrame && !options.eachFrame(frame))
            {
                running = false;
            }
            SDL_GL_SwapWindow(window);
            if (lively > 0)
            {
                --lively;
            }
            if (chosen == ProjectStart::Result::Opened)
            {
                result = ProjectStartWindowResult::Opened;
                running = false;
            }
            else if (chosen == ProjectStart::Result::Closed)
            {
                running = false;
            }
        }
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL2_Shutdown();
    }
    ImGui::DestroyContext(ui);
    ImGui::SetCurrentContext(earlier);
    SDL_GL_DeleteContext(gl);
    SDL_DestroyWindow(window);
    // The events of a window that is gone are not left for the editor's own.
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return result;
}
