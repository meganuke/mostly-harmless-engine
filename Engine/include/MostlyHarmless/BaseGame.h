#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/InputRouter.h"
#include "MostlyHarmless/Timer.h"

#include <memory>

namespace mh
{

class Window;
class RenderSystem;
class Scene;
class CameraScreen;
class SdlGamepads;

class MH_API BaseGame
{
public:
    BaseGame();
    virtual ~BaseGame();

    bool gameStart();
    void gameLoop();
    void shutDown();

protected:
    virtual bool onStart() = 0;
    virtual bool onUpdate() = 0;
    // Fixed PhysicsWorld::kStepDt ticks drained before scene->update. Default empty.
    // The editor integrates inside Scene::update. The game only counts the ticks here
    // and runs them from onAfterSceneUpdate, each fixed tick paired with one
    // PhysicsWorld::tick(). Do not step PhysicsWorld from onFixedUpdate.
    virtual void onFixedUpdate(float fixedDt) { (void)fixedDt; }
    // After the primary scene update, before beginFrame. Default empty.
    // Still called when simulatePrimaryScene() is false, so a joined step can run.
    // Also called while simulationPaused(). Scene update stays skipped.
    virtual void onAfterSceneUpdate(float dt) { (void)dt; }
    virtual void onDraw() = 0;
    virtual void drawScene();
    // False skips m_scene->update. onAfterSceneUpdate still runs. Default true.
    virtual bool simulatePrimaryScene() const { return true; }
    virtual void onOverlay() {}
    virtual bool simulationPaused() const { return false; }
    virtual void onShutDown() = 0;
    // Default follows Input::relativeCapture (off until a behaviour asks). Editor forces off.
    virtual bool captureRelativeMouse() const { return input.relativeCapture(); }
    // Editor keeps Escape→quit. Game returns false so Escape can open the pause menu.
    virtual bool quitOnEscape() const { return true; }
    // When true, BaseGame enables SDL text input (IME). Default: a routed canvas wants text.
    // Editor also checks ImGui.
    virtual bool wantsTextInput() const;
    virtual void configure(EngineConfig& config) { (void)config; }

    // Game enables F12 HUD in Debug and Release. Editor leaves this false.
    virtual bool wantsDebugStatsHotkey() const { return false; }
    // True: the window takes the project's icon (project.json build.windows.icon). Game does.
    // The editor returns false and keeps its own.
    virtual bool wantsProjectWindowIcon() const { return true; }
    bool debugStatsVisible() const { return m_showDebugStats; }

    // nativeEvent is SDL_Event*. Kept untyped so the public header stays SDL-free.
    virtual void onEvent(const void* nativeEvent) { (void)nativeEvent; }

    // After the device sample, before InputMap::evaluate. Default empty.
    // Appended last so Debug and Release keep the same slot.
    virtual void beforeInputEvaluate() {}

    // After present(), once the presented image exists. Default empty.
    // Appended after beforeInputEvaluate.
    virtual void afterPresent() {}

    // The scene whose captures (Scene::requestCapture) the game draws: the one it shows.
    // Appended after afterPresent.
    virtual Scene* captureScene() { return m_scene.get(); }

    Window& window() { return *m_window; }
    RenderSystem& renderer() { return *m_renderSystem; }
    Scene& scene() { return *m_scene; }
    // Replaces the live scene. The new object's address stays put. Null is ignored.
    // Caller destroys GPU resources of the previous scene first.
    void installScene(std::unique_ptr<Scene> next);

    // Project splash, if one is set. Holds the image centered before the caller
    // loads the startup scene. Returns false when the window was closed.
    bool presentProjectSplash();
    bool splashWindowClosed() const { return m_splashClosed; }

    Input input;
    InputMap inputMap;
    InputRouter router;
    Timer time;

    // True for one check after relative mouse is re-enabled (avoids look snap).
    bool shouldIgnoreMouseLook();

    // Forces this frame's dt and clears the fixed accumulator, so the frame is one 1/60 step.
    void setSimulationDelta(float deltaSeconds)
    {
        time.setDeltaTime(deltaSeconds);
        m_fixedRemainder = 0.f;
    }
    void resetFixedClock() { m_fixedRemainder = 0.f; }
    // Time left on the fixed clock after this frame's ticks, in [0, kStepDt).
    float fixedRemainder() const { return m_fixedRemainder; }

private:
    void runFrame();

    bool m_running = false;
    bool m_started = false;
    bool m_splashClosed = false;
    std::unique_ptr<Window> m_window;
    std::unique_ptr<RenderSystem> m_renderSystem;
    std::unique_ptr<Scene> m_scene;
    int m_suppressMouseLookFrames = 0;
    // Accumulator for onFixedUpdate (kStepDt). The game drives physics ticks from it.
    float m_fixedRemainder = 0.f;
    bool m_showDebugStats = false;
    // Frames a capture has been awaited from the renderer.
    int m_captureWait = 0;
    void drawCaptureFrame();
    void collectCapture();
#if !defined(__EMSCRIPTEN__)
    // The desktop's gamepads (SdlGamepads.h). The web player polls the browser's instead.
    std::unique_ptr<SdlGamepads> m_gamepads;
#endif
    // Appended. The frames of the shown scene's CameraScreens (CameraScreen.h), drawn before
    // the frame the window shows; and the screen whose picture a renderer that reads it
    // back later still owes, with the frames it has been waited for.
    void drawCameraScreens();
    CameraScreen* m_screenAwaited = nullptr;
    int m_screenWait = 0;
};

} // namespace mh
