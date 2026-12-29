#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Lod.h"
#include "MostlyHarmless/Types.h"

#include <filesystem>
#include <string>
#include <vector>

namespace mh
{

struct WindowConfig
{
    int width = 1280;
    int height = 720;
    std::string title = "Mostly Harmless";
    // The game shows the window. The bench hides it.
    bool shown = true;
    // The whole screen at the desktop's resolution, without a border. Width and height are
    // then the size the window takes when it is put back in a window.
    bool fullscreen = false;
};

struct EngineConfig
{
    RendererType renderer = RendererType::OpenGL;
    std::string rendererName = "opengl";
    bool debugGBuffer = false;
    WindowConfig window;
    // graphics.indirectBounces. Missing key keeps this default.
    int indirectBounces = 2;
    // graphics.textureCompression: "none" or "bc7". Missing key is none. With bc7 the game
    // loads the compressed copy the editor wrote next to a material texture, when it is there.
    bool textureCompression = false;
    // graphics.compressedUiSheets: true or false. Missing key is false. With true the game
    // loads the compressed copy of a UI atlas's image when one made from it lies beside it.
    bool compressedUiSheets = false;
    // graphics.antiAliasing: "smaa", "taa" or "off". Missing key is smaa.
    AntiAliasing antiAliasing = AntiAliasing::Smaa;
    // graphics.renderScale: 0.5 to 1. Missing key is 1. Used under taa only.
    float renderScale = 1.f;
    // graphics.shadowQuality: "low", "medium" or "high", the size of the shadow atlas and
    // the number of cascades (Render/ShadowAtlas.h, ShadowAtlasLayout). Missing key is high.
    ShadowQuality shadowQuality = ShadowQuality::High;
    // graphics.lod: "bias", "animation" ("off" or "on"), "animationDistance" and
    // "animationStopDistance" (Lod.h). Missing keys keep these defaults.
    LodSettings lod;
};

// "low", "medium" or "high", any case, to a shadow quality. False for anything else.
MH_API bool shadowQualityFromText(const std::string& text, ShadowQuality& out);
// The name graphics.shadowQuality stores.
MH_API const char* shadowQualityText(ShadowQuality quality);

MH_API EngineConfig loadEngineConfig();

// engine.json sits beside the executable and holds what the person playing may change: the
// renderer, the window's size and whether it fills the screen. Nothing else is read from it
// (the window's title is the project's; "debugGBuffer" is a development switch, read by
// loadEngineConfig and ignored by a release game).
//
// In a packaged game (build.json beside the executable) those three win over the project's
// own graphics: the build writes engine.json with the project's values, and whoever plays
// edits it. Running a project from the engine's build, the project's graphics win.
MH_API bool packagedGame();
MH_API void applyPlayerSettings(EngineConfig& config);
// Writes the window's size and whether it fills the screen into engine.json, leaving the
// rest of the file as it is, so the next start opens the window the same way. Nothing calls
// it by itself: a settings menu does, after Window::setResolution or setFullscreen. False
// when the size is not positive or the file cannot be written (a read-only install).
MH_API bool savePlayerWindow(int width, int height, bool fullscreen);

// A release game has no debug switches: the debug views and their keys are off whatever
// engine.json says. A game is one when its executable says so before it starts (the
// one-executable game, with the window title it was built with; an empty title keeps the
// project's), or when build.json beside it says "configuration": "prod".
MH_API void setReleaseGame(const std::string& title);
MH_API bool releaseGame();
MH_API const std::string& releaseGameTitle();

// Overlay project.json "graphics" onto cfg when present. Returns true if a graphics
// block was applied. Omits / missing file leave cfg unchanged (engine.json fallback).
// What "graphics.platforms" has for the platform this runs on (graphicsPlatform) goes over
// the project's own values.
MH_API bool applyProjectGraphics(EngineConfig& config, const std::filesystem::path& projectJsonPath);
// The same for a named platform, whatever this one is: what a package for it would read.
MH_API bool applyProjectGraphics(EngineConfig& config, const std::filesystem::path& projectJsonPath, const std::string& platform);
// The name of the platform this runs on, as "graphics.platforms" has it: "windows", "mac",
// "linux" or "web".
MH_API const char* graphicsPlatform();
// A "graphics" block as one platform reads it, both as JSON text: what the block's
// "platforms" has under that platform's name goes over the block's own values, key by key,
// and the keys of "window" and "lod" one by one. The answer has no "platforms". Text that is
// no JSON object comes back as "{}". What applyProjectGraphics reads, for whoever needs the
// same values without the engine's configuration: the editor's packager.
MH_API std::string platformGraphicsJson(const std::string& graphicsJson, const std::string& platform);

// project.json "scenes" (included, project-relative) and "startupScene".
// present is false when the scenes key is absent: such a project keeps startup.txt.
struct ProjectSceneList
{
    bool present = false;
    std::vector<std::string> scenes;
    std::string startupScene;
};

MH_API ProjectSceneList loadProjectScenes(const std::filesystem::path& projectJsonPath);

// project.json "sessionScripts": behaviour type ids Game starts with no node.
// present is false when the key is absent. A missing file is an empty list.
// A behaviour type id is a letter or underscore, then letters, digits, or underscore, at most 63.
struct ProjectSessionScripts
{
    bool present = false;
    std::vector<std::string> scripts;
};

MH_API bool isSessionScriptId(const std::string& id);
MH_API ProjectSessionScripts loadProjectSessionScripts(const std::filesystem::path& projectJsonPath);

// none keeps the image as it is. fadeToBlack blends it with the black clear:
// intro goes 0 to 1, outro goes 1 to 0.
enum class SplashTransition : std::uint8_t
{
    None = 0,
    FadeToBlack,
};

struct SplashFade
{
    SplashTransition type = SplashTransition::None;
    float seconds = 0.5f;
};

// project.json "splash". present is false when the key is absent.
// image is a project-relative file (empty means the game does not wait).
// seconds is the hold, an integer from 1 to 4. intro runs before it and
// outro after it. A missing intro or outro stays None. The game draws the
// image centered before it loads the startup scene. size 0 draws it at its
// pixel size; a size from 0 to 1 fits it, keeping its shape, inside that
// fraction of the window's width and height.
struct ProjectSplash
{
    bool present = false;
    std::string image;
    int seconds = 2;
    float size = 0.f;
    SplashFade intro;
    SplashFade outro;
};

// Empty text clears the image and returns true. A project-relative image path
// returns true. Anything else returns false and leaves out empty.
MH_API bool normalizeSplashImage(std::string text, std::string& out);
MH_API int clampSplashSeconds(int seconds);
// 0 to 4. A non-positive value, including NaN, becomes 0.
MH_API float clampSplashTransitionSeconds(float seconds);
// 0 to 1. A non-positive value, including NaN, becomes 0.
MH_API float clampSplashSize(float size);
// Width and height in pixels of the image as drawn in a frame of that size.
MH_API void splashDrawSize(int frameW, int frameH, int imageW, int imageH, float size, float& outW, float& outH);
MH_API const char* splashTransitionJsonId(SplashTransition type);
// Hold plus the intro and outro spans. None and a 0 second fade add nothing.
MH_API float splashDuration(const ProjectSplash& splash);
// Image alpha at elapsed seconds from the first presented frame.
MH_API float splashImageAlpha(const ProjectSplash& splash, float elapsed);
MH_API ProjectSplash loadProjectSplash(const std::filesystem::path& projectJsonPath);

} // namespace mh
