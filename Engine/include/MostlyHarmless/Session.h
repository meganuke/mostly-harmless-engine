#pragma once

#include <functional>

namespace mh
{

class CutscenePlayer;
class Input;
class InputMap;
class InputRouter;
class RenderSystem;
class SceneManager;
class Window;
struct Pointer;

namespace ui
{
class Canvas;
}

// Title session shared by session-scoped behaviours. Scene loads do not reset it.
struct Session
{
    bool paused = false;
    bool quitRequested = false;

    Input* device = nullptr;
    InputMap* actions = nullptr;
    InputRouter* router = nullptr;
    const Pointer* pointer = nullptr;
    RenderSystem* renderer = nullptr;
    SceneManager* scenes = nullptr;

    ui::Canvas* pauseCanvas = nullptr;

    std::function<void()> afterSceneLoad;
    std::function<void(bool open)> onPauseChanged;
    // The game's full-screen video (Cutscene.h). A session behaviour that opens a menu on a
    // key should leave it alone while cutscene->playing(): the key may be skipping it.
    CutscenePlayer* cutscene = nullptr;
    // The game's window (Window.h): setResolution and setFullscreen change it while the game
    // runs. Null where the window is not the game's own, as in the editor's play mode.
    Window* window = nullptr;
};

} // namespace mh
