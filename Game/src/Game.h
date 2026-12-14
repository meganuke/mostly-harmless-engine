#pragma once

#include "MostlyHarmless/BehaviourSystem.h"
#include "MostlyHarmless/BaseGame.h"
#include "MostlyHarmless/Cutscene.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/Session.h"
#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiFont.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/UiSprite.h"
#include "MostlyHarmless/Texture.h"
#include "DebugHost.h"

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

class Game : public mh::BaseGame
{
public:
    explicit Game(unsigned short debugPort = 0);
    // The language to start in when locale/ has it (--language, or ?lang= in the browser).
    // Empty picks the system's, then the project default.
    void setStartupLanguage(std::string code) { m_startupLanguage = std::move(code); }

protected:
    bool onStart() override;
    void beforeInputEvaluate() override;
    void afterPresent() override;
    bool onUpdate() override;
    void onFixedUpdate(float fixedDt) override;
    void onAfterSceneUpdate(float dt) override;
    void onDraw() override;
    void drawScene() override;
    mh::Scene* captureScene() override;
    void onShutDown() override;
    bool simulationPaused() const override { return debugWorldPaused(); }
    bool simulatePrimaryScene() const override;
    bool quitOnEscape() const override { return false; }

private:
    bool debugWorldPaused() const;
    std::string debugStatsText();
    void flushDebugHost();
    nlohmann::json handleDebugRequest(const nlohmann::json& request);
    nlohmann::json handleDebugInput(const nlohmann::json& request);
    nlohmann::json handleDebugScreenshot(const nlohmann::json& request);
    nlohmann::json handleDebugLanguage(const nlohmann::json& request);
    nlohmann::json handleDebugCutscene(const nlohmann::json& request);
    nlohmann::json handleDebugVideo(const nlohmann::json& request);
    void applyDebugDevice();
    void finishPresentedCapture();

    // After Single scene load: spawns the scene's level script, if one is set.
    void afterSceneLoad();
    // Private copy of GameBehaviours.dll. The executable does not import that DLL.
    bool loadGameBehaviours(std::string& error);
    nlohmann::json reloadGameBehaviours();
    nlohmann::json handleReplay(const nlohmann::json& request);
    nlohmann::json replayStatus() const;
    void finishReplay(bool capped);
    void loadReplayScene();
    bool primaryWorldRunning() const;
    mh::Scene& shownScene();
    // UI clicks record a path here. onUpdate loads it after the canvas finishes the click.
    std::string m_pendingScene;

    bool wantsDebugStatsHotkey() const override { return true; }
    void ensureDebugStatsHud();
    void updateDebugStatsHud();
    void shutdownDebugStatsHud();

    mh::ui::Canvas m_debugStatsCanvas;
    std::unique_ptr<mh::ui::SpriteWidget> m_debugStatsFrame;
    std::unique_ptr<mh::ui::SpriteWidget> m_debugStatsBg;
    std::unique_ptr<mh::ui::Label> m_debugStatsLabel;
    std::unique_ptr<mh::ui::Font> m_debugStatsFont;
    std::unique_ptr<mh::Texture> m_debugStatsWhite;
    bool m_debugStatsReady = false;
    bool m_debugStatsLoadFailed = false;
    bool m_debugStatsWasVisible = false;

    // FreeLibrary runs after m_behaviours and m_scenes are destroyed.
    struct BehaviourLibrary
    {
        BehaviourLibrary() = default;
        ~BehaviourLibrary();
        BehaviourLibrary(const BehaviourLibrary&) = delete;
        BehaviourLibrary& operator=(const BehaviourLibrary&) = delete;

        void* module = nullptr;
        std::string copyUtf8;
        int generation = 0;
    };

    unsigned short m_debugPort = 0;
    int m_debugStepFrames = 0;
    std::string m_startupLanguage;
    mh::CutscenePlayer m_cutscene;

    // Fixed ticks BaseGame drained this frame. onAfterSceneUpdate runs them, each one
    // followed by one physics tick, so gameplay and physics share one clock.
    int m_fixedTicksOwed = 0;
    float m_fixedDt = mh::PhysicsWorld::kStepDt;
    void runFixedTick(bool paused);

    // In-memory device tape. Not a world checkpoint. Cap is about five minutes.
    enum class ReplayMode
    {
        Idle,
        Recording,
        Playing,
    };
    struct ReplayTape
    {
        ReplayMode mode = ReplayMode::Idle;
        ReplayMode arm = ReplayMode::Idle;
        bool load = false;
        bool hold = false;
        bool seed = false;
        bool capped = false;
        int index = 0;
        std::vector<mh::Input> frames;
    };
    static constexpr int kReplayFrameCap = 3600;
    ReplayTape m_replay;

    // One device sample written by the debug `input` command. Last command wins.
    struct DebugDevice
    {
        bool armed = false;
        bool chained = false;
        bool hasX = false;
        bool hasY = false;
        float x = 0.f;
        float y = 0.f;
        float dx = 0.f;
        float dy = 0.f;
        float wheelX = 0.f;
        float wheelY = 0.f;
        bool scanDown[mh::Input::kScancodeCount]{};
        bool mouseDown[static_cast<int>(mh::MouseButton::Count)]{};
        bool prevScan[mh::Input::kScancodeCount]{};
        bool prevMouse[static_cast<int>(mh::MouseButton::Count)]{};
        std::string text;
        // A gamepad on slot 0, when the request names one.
        bool pad = false;
        bool padDown[static_cast<int>(mh::GamepadButton::Count)]{};
        bool prevPad[static_cast<int>(mh::GamepadButton::Count)]{};
        float padAxis[static_cast<int>(mh::GamepadAxis::Count)]{};
    };
    DebugDevice m_debugDevice;
    // UTF-8 path of a screenshot whose reply is still deferred.
    std::string m_screenshotPath;
    DebugHost m_debugHost;
    mh::Session m_session;
    BehaviourLibrary m_behaviourLibrary;
    std::unique_ptr<mh::SceneManager> m_scenes;
    mh::BehaviourSystem m_behaviours;
    // Session behaviour named by scene.json levelScript. Replaced on each Single load.
    mh::Behaviour* m_levelScript = nullptr;
};
