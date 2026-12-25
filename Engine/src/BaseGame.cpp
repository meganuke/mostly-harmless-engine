#include "MostlyHarmless/BaseGame.h"
#include "FilesJson.h"
#include "MostlyHarmless/TextureCodec.h"

#include "MostlyHarmless/Audio.h"

#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/GpuTexture.h"
#include "MostlyHarmless/Hardware.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/Window.h"
#include "Platform.h"

#if defined(__EMSCRIPTEN__)
#include "WebInput.h"
#include "WebSdlScancode.h"
#include <emscripten.h>
#else
#include "SdlGamepads.h"
#include <SDL.h>
#endif

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <vector>

namespace mh
{
namespace
{

#if !defined(__EMSCRIPTEN__)
void applyWindowIcon(SDL_Window* window)
{
    if (window == nullptr)
    {
        return;
    }
    const std::filesystem::path projectJson = contentDir() / "project.json";
    mh::JsonFile file(projectJson);
    if (!file)
    {
        return;
    }

    std::string relativeText;
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.is_object() || !json.contains("build") || !json["build"].is_object())
        {
            return;
        }
        const nlohmann::json& build = json["build"];
        if (!build.contains("windows") || !build["windows"].is_object())
        {
            return;
        }
        const nlohmann::json& windows = build["windows"];
        if (!windows.contains("icon") || !windows["icon"].is_string())
        {
            return;
        }
        relativeText = windows["icon"].get<std::string>();
    }
    catch (const std::exception& ex)
    {
        logError("Could not read the window icon from project.json: %s", ex.what());
        return;
    }
    if (relativeText.empty())
    {
        return;
    }

    const std::filesystem::path relative = pathFromUtf8(relativeText);
    if (relative.is_absolute())
    {
        logError("Window icon path has to stay inside the project");
        return;
    }
    for (const std::filesystem::path& part : relative)
    {
        if (part == "..")
        {
            logError("Window icon path has to stay inside the project");
            return;
        }
    }
    const std::filesystem::path full = contentDir() / relative.lexically_normal();
    std::error_code ec;
    const std::filesystem::path under = std::filesystem::relative(full, contentDir(), ec);
    if (ec || under.empty() || *under.begin() == "..")
    {
        logError("Window icon path has to stay inside the project");
        return;
    }

    Image image;
    if (!loadImage(full, image, ColorSpace::sRGB) || image.empty())
    {
        logError("Could not load the window icon %s", relativeText.c_str());
        return;
    }
    const std::size_t bytes =
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4u;
    if (image.pixels.size() < bytes)
    {
        logError("Could not load the window icon %s", relativeText.c_str());
        return;
    }

    // RGBA32 matches the loader's byte order (R, G, B, A) on this machine.
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(
        0, image.width, image.height, 32, SDL_PIXELFORMAT_RGBA32);
    if (surface == nullptr || SDL_LockSurface(surface) != 0)
    {
        logError("Could not create the window icon: %s", SDL_GetError());
        if (surface != nullptr)
        {
            SDL_FreeSurface(surface);
        }
        return;
    }
    auto* dest = static_cast<std::uint8_t*>(surface->pixels);
    const int rowBytes = image.width * 4;
    for (int y = 0; y < image.height; ++y)
    {
        std::memcpy(
            dest + static_cast<std::size_t>(y) * static_cast<std::size_t>(surface->pitch),
            image.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(rowBytes),
            static_cast<std::size_t>(rowBytes));
    }
    SDL_UnlockSurface(surface);
    SDL_SetWindowIcon(window, surface);
    SDL_FreeSurface(surface);
}
#endif

bool isTextEditRepeatKey(Key key)
{
    switch (key)
    {
    case Key::Backspace:
    case Key::Delete:
    case Key::Return:
    case Key::Left:
    case Key::Right:
        return true;
    default:
        return false;
    }
}

} // namespace

BaseGame::BaseGame() = default;

bool BaseGame::wantsTextInput() const
{
    return router.wantsText();
}

BaseGame::~BaseGame()
{
    shutDown();
}

void BaseGame::installScene(std::unique_ptr<Scene> next)
{
    if (next)
    {
        m_scene = std::move(next);
    }
}

bool BaseGame::gameStart()
{
#if !defined(__EMSCRIPTEN__)
    if (SDL_Init(SDL_INIT_VIDEO) < 0)
    {
        logError("SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    // Gamepads are optional: a machine where they do not start still runs on keys and mouse.
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0)
    {
        m_gamepads = std::make_unique<SdlGamepads>();
        m_gamepads->openPresent(input);
    }
    else
    {
        logInfo("Gamepads unavailable: %s", SDL_GetError());
    }
#endif

    EngineConfig config = loadEngineConfig();
    // Project graphics overlay (when present) before configure/window create so Game
    // and Build honor project.json; engine.json is the fallback when the project has none.
    applyProjectGraphics(config, contentDir() / "project.json");
#if !defined(__EMSCRIPTEN__)
    // In a packaged game engine.json is what the person playing chose: it wins.
    if (packagedGame())
    {
        applyPlayerSettings(config);
    }
#endif
    if (releaseGame())
    {
        config.debugGBuffer = false;
        if (!releaseGameTitle().empty())
        {
            config.window.title = releaseGameTitle();
        }
    }
    configure(config);
    logInfo("Renderer: %s", config.rendererName.c_str());
    logInfo("CPU threads: %u", hardwareThreadCount());
    logInfo("Content: %s", pathToUtf8(contentDir()).c_str());

    m_window = std::make_unique<Window>();
    if (!m_window->create(config.window, config.renderer))
    {
        return false;
    }
#if !defined(__EMSCRIPTEN__)
    if (wantsProjectWindowIcon())
    {
        applyWindowIcon(m_window->native());
    }
#endif

    m_renderSystem = createRenderSystem(config.renderer);
    if (!m_renderSystem || !m_renderSystem->init(*m_window))
    {
        logError("Failed to initialize render system");
        return false;
    }

    m_renderSystem->setDebugGBuffer(config.debugGBuffer);
    m_renderSystem->setIndirectBounces(config.indirectBounces);
    m_renderSystem->setAntiAliasing(config.antiAliasing);
    m_renderSystem->setRenderScale(config.renderScale);
    m_renderSystem->setShadowQuality(config.shadowQuality);
    setLodSettings(config.lod);
    // The editor's configure leaves this off: it edits the images and always shows them.
    setTextureCompression(config.textureCompression);
    setUiSheetCompression(config.compressedUiSheets);
    if (config.textureCompression)
    {
        logInfo(
            "Texture compression: bc7 (%s)",
            m_renderSystem->supportsCompressedTextures() ? "supported" : "not supported here, images load uncompressed");
    }
    if (config.debugGBuffer)
    {
        logInfo("G-buffer debug view on (F1 to toggle)");
    }

    m_scene = std::make_unique<Scene>();

    // Soft-fail OK: missing device must not abort gameStart.
    if (!audio::init())
    {
        logInfo("Audio init soft-failed; continuing without sound");
    }

    time.start();

    if (!onStart())
    {
        if (m_splashClosed)
        {
            // The window was closed on the splash. main() still enters the loop,
            // which exits immediately, and then shutDown.
            m_started = true;
            return true;
        }
        logError("Game onStart failed");
        return false;
    }

    if (captureRelativeMouse())
    {
#if defined(__EMSCRIPTEN__)
        webSetRelativeMouse(true);
#else
        if (SDL_SetRelativeMouseMode(SDL_TRUE) != 0)
        {
            logInfo("Relative mouse mode unavailable: %s", SDL_GetError());
        }
#endif
    }

    m_started = true;
    m_running = true;
    return true;
}

void BaseGame::runFrame()
{
    input.beginFrame();

#if defined(__EMSCRIPTEN__)
    WebFrameEvent event;
    while (webPollEvent(event))
    {
        if (event.kind == WebFrameEvent::Kind::Quit)
        {
            m_running = false;
        }
        else if (event.kind == WebFrameEvent::Kind::Key)
        {
            const Key key = keyFromScancode(event.scancode);
            if (!event.repeat)
            {
                input.onScancode(event.scancode, event.down);
            }
            if (key != Key::Count && (!event.repeat || (event.down && isTextEditRepeatKey(key))))
            {
                input.onKey(key, event.down);
            }
        }
        else if (event.kind == WebFrameEvent::Kind::Resize)
        {
            m_window->setSize(event.width, event.height);
            if (m_renderSystem)
            {
                m_renderSystem->resize(event.width, event.height);
            }
            if (m_scene)
            {
                if (Camera* camera = m_scene->camera())
                {
                    camera->setAspect(m_window->aspect());
                }
            }
        }
        else if (event.kind == WebFrameEvent::Kind::MouseMove)
        {
            input.onMouseMove(event.x, event.y, event.dx, event.dy);
        }
        else if (event.kind == WebFrameEvent::Kind::MouseButton)
        {
            MouseButton button = MouseButton::Count;
            if (event.button == 0)
            {
                button = MouseButton::Left;
            }
            else if (event.button == 1)
            {
                button = MouseButton::Right;
            }
            else if (event.button == 2)
            {
                button = MouseButton::Middle;
            }
            if (button != MouseButton::Count)
            {
                input.onMouseButton(button, event.down);
            }
        }
        else if (event.kind == WebFrameEvent::Kind::Wheel)
        {
            input.onMouseWheel(event.wheelX, event.wheelY);
        }
        else if (event.kind == WebFrameEvent::Kind::Text)
        {
            input.onTextInput(event.text);
        }
    }
    webPollGamepads(input);
#else
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
            onEvent(&event);
            if (m_gamepads && m_gamepads->handleEvent(&event, input))
            {
                continue;
            }
            if (event.type == SDL_QUIT)
            {
                m_running = false;
            }
            else if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP)
            {
                const SDL_Scancode scancode = event.key.keysym.scancode;
                const Key key = keyFromScancode(static_cast<int>(scancode));
                const bool down = event.type == SDL_KEYDOWN;
                // Gameplay bindings use the rising edge only. Text fields still repeat edit keys.
                if (!event.key.repeat)
                {
                    input.onScancode(static_cast<int>(scancode), down);
                }
                if (key != Key::Count && (!event.key.repeat || (down && isTextEditRepeatKey(key))))
                {
                    input.onKey(key, down);
                }
            }
            else if (event.type == SDL_WINDOWEVENT &&
                     (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                      event.window.event == SDL_WINDOWEVENT_RESIZED))
            {
                const int width = event.window.data1;
                const int height = event.window.data2;
                m_window->setSize(width, height);
                if (m_renderSystem)
                {
                    int frameWidth = width;
                    int frameHeight = height;
                    if (std::strcmp(m_renderSystem->name(), "opengl") == 0 && m_window->native())
                    {
                        int drawableW = 0;
                        int drawableH = 0;
                        SDL_GL_GetDrawableSize(m_window->native(), &drawableW, &drawableH);
                        if (drawableW > 0 && drawableH > 0)
                        {
                            frameWidth = drawableW;
                            frameHeight = drawableH;
                        }
                    }
                    m_renderSystem->resize(frameWidth, frameHeight);
                }
                if (m_scene)
                {
                    if (Camera* camera = m_scene->camera())
                    {
                        camera->setAspect(m_window->aspect());
                    }
                }
            }
            else if (event.type == SDL_MOUSEMOTION)
            {
                input.onMouseMove(
                    static_cast<float>(event.motion.x),
                    static_cast<float>(event.motion.y),
                    static_cast<float>(event.motion.xrel),
                    static_cast<float>(event.motion.yrel));
            }
            else if (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP)
            {
                MouseButton button = MouseButton::Count;
                if (event.button.button == SDL_BUTTON_LEFT)
                {
                    button = MouseButton::Left;
                }
                else if (event.button.button == SDL_BUTTON_RIGHT)
                {
                    button = MouseButton::Right;
                }
                else if (event.button.button == SDL_BUTTON_MIDDLE)
                {
                    button = MouseButton::Middle;
                }
                if (button != MouseButton::Count)
                {
                    input.onMouseButton(button, event.type == SDL_MOUSEBUTTONDOWN);
                }
            }
            else if (event.type == SDL_MOUSEWHEEL)
            {
                // preciseX/Y keep a partial notch. The integer fields drop it.
                input.onMouseWheel(event.wheel.preciseX, event.wheel.preciseY);
            }
            else if (event.type == SDL_TEXTINPUT)
            {
                input.onTextInput(event.text.text);
            }
        }
#endif

#if defined(__EMSCRIPTEN__)
        const double updateStart = emscripten_get_now();
#else
        const std::uint64_t updateStart = SDL_GetPerformanceCounter();
#endif
        time.update();
        audio::update();

        // Replay copies the device here. evaluate has not sampled it yet.
        beforeInputEvaluate();

        inputMap.evaluate(input);
        if (m_window)
        {
            router.route(input, m_window->width(), m_window->height(), time.deltaTime());
        }
        inputMap.applyCapture(router.textFocusedAtStart(), router.pointerCaptured());

#if defined(__EMSCRIPTEN__)
        webSetTextInput(wantsTextInput());
#else
        if (wantsTextInput())
        {
            SDL_StartTextInput();
        }
        else
        {
            SDL_StopTextInput();
        }
#endif

        if (input.wasPressed(Key::Escape) && quitOnEscape())
        {
            m_running = false;
        }

        // The debug views are development tools: a release game has no key for them.
        if (!releaseGame() && input.wasPressed(Key::F1))
        {
            m_renderSystem->setDebugGBuffer(!m_renderSystem->debugGBuffer());
            logInfo("G-buffer debug view: %s", m_renderSystem->debugGBuffer() ? "on" : "off");
        }

        // Scancode, not Key::F2: the editor already uses F2 to rename a library asset,
        // and growing the Key enum would change Input's size inside BaseGame.
        if (!releaseGame() && input.wasScancodePressed(SDL_SCANCODE_F2))
        {
            m_renderSystem->setDebugOverdraw(!m_renderSystem->debugOverdraw());
            logInfo("Quad overdraw view: %s", m_renderSystem->debugOverdraw() ? "on" : "off");
        }

        if (!releaseGame() && wantsDebugStatsHotkey() && input.wasPressed(Key::F12))
        {
            m_showDebugStats = !m_showDebugStats;
            logInfo("Debug stats: %s", m_showDebugStats ? "on" : "off");
        }

        // Simulated pose is what gameplay reads. The draw pose is published after the step.
        if (m_scene)
        {
            m_scene->physics().restoreRenderPoses();
        }

        if (!onUpdate())
        {
            m_running = false;
            return;
        }

        // Sync relative mouse AFTER onUpdate so Game can open/close modal first.
        // When re-enabling, suppress look for one frame to avoid a snap from residual deltas.
        {
            const bool wantRelative = captureRelativeMouse();
#if defined(__EMSCRIPTEN__)
            webApplyRumble(input);
            const bool relativeOn = webRelativeMouse();
            if (wantRelative && !relativeOn)
            {
                webSetRelativeMouse(true);
                m_suppressMouseLookFrames = 1;
            }
            else if (!wantRelative && relativeOn)
            {
                webSetRelativeMouse(false);
            }
#else
            if (m_gamepads)
            {
                m_gamepads->applyRumble(input);
            }
            const bool relativeOn = SDL_GetRelativeMouseMode() == SDL_TRUE;
            if (wantRelative && !relativeOn)
            {
                if (SDL_SetRelativeMouseMode(SDL_TRUE) != 0)
                {
                    logInfo("Relative mouse mode unavailable: %s", SDL_GetError());
                }
                else
                {
                    m_suppressMouseLookFrames = 1;
                }
            }
            else if (!wantRelative && relativeOn)
            {
                SDL_SetRelativeMouseMode(SDL_FALSE);
            }
#endif
        }

        // Fixed ~1/60 ticks before scene/physics. Same clock and cap as PhysicsWorld.
        // The drain also runs while paused. The game skips world behaviours then.
        {
            float dt = time.deltaTime();
            if (dt > 0.25f)
            {
                dt = 0.25f;
            }
            m_fixedRemainder += dt;
            constexpr float kFixedDt = PhysicsWorld::kStepDt;
            int ticks = 0;
            while (m_fixedRemainder >= kFixedDt && ticks < PhysicsWorld::kMaxTicksPerStep)
            {
                m_fixedRemainder -= kFixedDt;
                onFixedUpdate(kFixedDt);
                ++ticks;
            }
            // Past the cap the frame's extra time is dropped. Carrying it as debt would
            // run every later frame at the cap until it drained.
            if (m_fixedRemainder >= kFixedDt)
            {
                m_fixedRemainder = std::fmod(m_fixedRemainder, kFixedDt);
            }
        }

        if (m_scene)
        {
            if (!simulationPaused() && simulatePrimaryScene())
            {
                m_scene->update(time.deltaTime());
            }
            // Parked primary and pause still reach here. Physics stays in the override.
            onAfterSceneUpdate(time.deltaTime());
        }

        m_renderSystem->setFrameTiming(time.deltaTime());
        {
#if defined(__EMSCRIPTEN__)
            const float updateMs = static_cast<float>(emscripten_get_now() - updateStart);
#else
            const double inverse = 1.0 / static_cast<double>(SDL_GetPerformanceFrequency());
            const float updateMs = static_cast<float>(
                static_cast<double>(SDL_GetPerformanceCounter() - updateStart) * inverse * 1000.0);
#endif
            m_renderSystem->noteCpuUpdateMs(updateMs);
        }
        drawCaptureFrame();
        drawCameraScreens();
        m_renderSystem->beginFrame();
        drawScene();
        onDraw();
        m_renderSystem->endFrame();
        onOverlay();
        m_renderSystem->present();
        afterPresent();
        collectCapture();
        m_renderSystem->finishFrameStats();
}

void BaseGame::gameLoop()
{
#if defined(__EMSCRIPTEN__)
    emscripten_set_main_loop_arg(
        [](void* arg) {
            auto* game = static_cast<BaseGame*>(arg);
            if (!game->m_running)
            {
                game->shutDown();
                emscripten_cancel_main_loop();
                return;
            }
            game->runFrame();
            if (!game->m_running)
            {
                game->shutDown();
                emscripten_cancel_main_loop();
            }
        },
        this,
        0,
        1);
#else
    while (m_running)
    {
        runFrame();
    }
#endif
}

namespace
{

void placeSplashQuad(Mesh& mesh, int frameW, int frameH, int imageW, int imageH, float size, float alpha)
{
    const float frameWidth = static_cast<float>(std::max(frameW, 1));
    const float frameHeight = static_cast<float>(std::max(frameH, 1));
    float imageWidth = 1.f;
    float imageHeight = 1.f;
    splashDrawSize(frameW, frameH, imageW, imageH, size, imageWidth, imageHeight);
    const float x0 = (frameWidth - imageWidth) * 0.5f;
    const float y0 = (frameHeight - imageHeight) * 0.5f;
    const float x1 = x0 + imageWidth;
    const float y1 = y0 + imageHeight;

    std::vector<Vertex> vertices(4);
    auto set = [&](int index, float x, float y, float u, float v) {
        Vertex& vertex = vertices[static_cast<std::size_t>(index)];
        vertex.position = {x, y, 0.f};
        vertex.texCoord = {u, v};
        vertex.normal = {0.f, 0.f, 1.f};
        vertex.color = {1.f, 1.f, 1.f};
        vertex.alpha = alpha;
    };
    // drawUi samples an unflipped upload: v=0 is the top row of the file.
    // The quad is Y-up, so the top edge carries v=0. Same mapping as spriteUv.
    set(0, x0, y0, 0.f, 1.f);
    set(1, x1, y0, 1.f, 1.f);
    set(2, x1, y1, 1.f, 0.f);
    set(3, x0, y1, 0.f, 0.f);
    mesh.setVertices(std::move(vertices));
}

} // namespace

bool BaseGame::presentProjectSplash()
{
    m_splashClosed = false;
    if (!m_window || !m_renderSystem)
    {
        return true;
    }

    const ProjectSplash splash = loadProjectSplash(contentDir() / "project.json");
    if (!splash.present || splash.image.empty())
    {
        return true;
    }

    const std::filesystem::path path = contentDir() / pathFromUtf8(splash.image);
    Image image;
    if (!loadImage(path, image, ColorSpace::sRGB) || image.empty())
    {
        logError("Splash image '%s' was not loaded", splash.image.c_str());
        return true;
    }

    std::unique_ptr<Texture> texture = m_renderSystem->createTexture(image, GpuSamplerMode::ClampLinear);
    if (!texture)
    {
        logError("Splash image '%s' was not uploaded", splash.image.c_str());
        return true;
    }

    const int seconds = clampSplashSeconds(splash.seconds);
    logInfo(
        "Splash screen: %s (%d s, intro %s %.2f s, outro %s %.2f s, %dx%d, size %.2f)",
        splash.image.c_str(),
        seconds,
        splashTransitionJsonId(splash.intro.type),
        static_cast<double>(splash.intro.seconds),
        splashTransitionJsonId(splash.outro.type),
        static_cast<double>(splash.outro.seconds),
        image.width,
        image.height,
        static_cast<double>(splash.size));

    Mesh mesh;
    mesh.setIndices({0, 1, 2, 0, 2, 3});
    int frameW = m_window->width();
    int frameH = m_window->height();
    int placedW = -1;
    int placedH = -1;
    float shownAlpha = -1.f;

    const vector3 previousClear = m_renderSystem->clearColor();
    m_renderSystem->setClearColor(vector3{0.f, 0.f, 0.f});
    m_renderSystem->setLights(nullptr, 0);

#if defined(__EMSCRIPTEN__)
    const double opened = emscripten_get_now();
    double visibleSince = 0.0;
#else
    const Uint64 frequency = SDL_GetPerformanceFrequency();
    const Uint64 opened = SDL_GetPerformanceCounter();
    Uint64 visibleSince = 0;
#endif
    bool visible = false;
    bool closed = false;

    while (!closed)
    {
#if defined(__EMSCRIPTEN__)
        WebFrameEvent event;
        while (webPollEvent(event))
        {
            if (event.kind == WebFrameEvent::Kind::Quit)
            {
                closed = true;
            }
            else if (event.kind == WebFrameEvent::Kind::Resize)
            {
                m_window->setSize(event.width, event.height);
                frameW = event.width;
                frameH = event.height;
                m_renderSystem->resize(frameW, frameH);
            }
        }
#else
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            // A pad plugged in during the splash is still opened.
            if (m_gamepads && m_gamepads->handleEvent(&event, input))
            {
                continue;
            }
            if (event.type == SDL_QUIT)
            {
                closed = true;
            }
            else if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE)
            {
                closed = true;
            }
            else if (event.type == SDL_WINDOWEVENT &&
                     (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                      event.window.event == SDL_WINDOWEVENT_RESIZED))
            {
                const int width = event.window.data1;
                const int height = event.window.data2;
                m_window->setSize(width, height);
                frameW = width;
                frameH = height;
                if (std::strcmp(m_renderSystem->name(), "opengl") == 0 && m_window->native())
                {
                    int drawableW = 0;
                    int drawableH = 0;
                    SDL_GL_GetDrawableSize(m_window->native(), &drawableW, &drawableH);
                    if (drawableW > 0 && drawableH > 0)
                    {
                        frameW = drawableW;
                        frameH = drawableH;
                    }
                }
                m_renderSystem->resize(frameW, frameH);
            }
        }
#endif
        if (closed)
        {
            break;
        }

        if (frameW > 0 && frameH > 0)
        {
            float elapsed = 0.f;
#if defined(__EMSCRIPTEN__)
            if (visible)
            {
                elapsed = static_cast<float>((emscripten_get_now() - visibleSince) / 1000.0);
            }
#else
            if (visible && frequency > 0)
            {
                elapsed = static_cast<float>(SDL_GetPerformanceCounter() - visibleSince) /
                          static_cast<float>(frequency);
            }
#endif
            const float alpha = splashImageAlpha(splash, elapsed);
            if (frameW != placedW || frameH != placedH || std::fabs(alpha - shownAlpha) > 0.001f)
            {
                placeSplashQuad(mesh, frameW, frameH, image.width, image.height, splash.size, alpha);
                placedW = frameW;
                placedH = frameH;
                shownAlpha = alpha;
            }
            const Matrix4 projection = Matrix4::ortho(
                0.f,
                static_cast<float>(frameW),
                0.f,
                static_cast<float>(frameH),
                -1.f,
                1.f);
            m_renderSystem->setFrameTiming(0.f);
            m_renderSystem->beginFrame();
            m_renderSystem->drawUi(mesh, texture.get(), projection, nullptr);
            m_renderSystem->endFrame();
            m_renderSystem->present();
            m_renderSystem->finishFrameStats();
            if (!visible)
            {
                visible = true;
#if defined(__EMSCRIPTEN__)
                visibleSince = emscripten_get_now();
#else
                visibleSince = SDL_GetPerformanceCounter();
#endif
            }
            else if (elapsed >= splashDuration(splash))
            {
                break;
            }
        }
#if defined(__EMSCRIPTEN__)
        emscripten_sleep(16);
        if (!visible)
        {
            const float waited = static_cast<float>((emscripten_get_now() - opened) / 1000.0);
#else
        SDL_Delay(16);
        if (!visible && frequency > 0)
        {
            const float waited = static_cast<float>(SDL_GetPerformanceCounter() - opened) /
                                 static_cast<float>(frequency);
#endif
            if (waited >= splashDuration(splash))
            {
                break;
            }
        }
    }

    m_renderSystem->setClearColor(previousClear);
    // The splash image was sampled by the frame just presented.
    m_renderSystem->waitIdle();
    m_renderSystem->forgetTexture(texture.get());
    texture.reset();

    if (closed)
    {
        m_splashClosed = true;
        logInfo("Splash screen closed");
        return false;
    }
    return true;
}

bool BaseGame::shouldIgnoreMouseLook()
{
    if (m_suppressMouseLookFrames <= 0)
    {
        return false;
    }
    --m_suppressMouseLookFrames;
    return true;
}

void BaseGame::drawCaptureFrame()
{
    Scene* scene = captureScene();
    if (!scene || !m_renderSystem || !scene->beginCaptureDraw())
    {
        return;
    }
    if (!m_renderSystem->requestHiddenCapture())
    {
        scene->finishCapture(Image{});
        return;
    }
    // A whole frame from the capture's camera, with no UI over it, that is not presented.
    m_renderSystem->beginFrame();
    drawScene();
    m_renderSystem->endFrame();
    m_renderSystem->present();
    scene->endCaptureDraw();
    m_captureWait = 0;
    collectCapture();
}

void BaseGame::drawCameraScreens()
{
    Scene* scene = captureScene();
    if (!scene || !m_renderSystem)
    {
        m_screenAwaited = nullptr;
        return;
    }
    CameraScreenWait wait{m_screenAwaited, m_screenWait};
    mh::drawCameraScreens(*scene, *m_renderSystem, [this]() { drawScene(); }, wait);
    m_screenAwaited = wait.screen;
    m_screenWait = wait.frames;
}

void BaseGame::collectCapture()
{
    Scene* scene = captureScene();
    if (!scene || !m_renderSystem || !scene->captureAwaited())
    {
        return;
    }
    Image image;
    if (m_renderSystem->takePresentedCapture(image) && !image.empty())
    {
        scene->finishCapture(std::move(image));
        return;
    }
    // A renderer that reads the picture back later has a few frames to do it.
    if (++m_captureWait > 120)
    {
        scene->finishCapture(Image{});
    }
}

void BaseGame::drawScene()
{
    if (m_scene && m_renderSystem)
    {
        m_scene->draw(*m_renderSystem);
    }
}

void BaseGame::shutDown()
{
    m_running = false;

    audio::shutdown();

    if (m_scene && m_renderSystem)
    {
        m_scene->destroyGpu(*m_renderSystem);
    }

    if (m_started)
    {
        onShutDown();
        m_started = false;
    }

    if (m_renderSystem)
    {
        m_renderSystem->shutdown();
        m_renderSystem.reset();
    }

    m_scene.reset();

#if defined(__EMSCRIPTEN__)
    webSetRelativeMouse(false);
#else
    SDL_SetRelativeMouseMode(SDL_FALSE);
    if (m_gamepads)
    {
        m_gamepads->closeAll(input);
        m_gamepads.reset();
    }
#endif
    m_window.reset();
#if !defined(__EMSCRIPTEN__)
    SDL_Quit();
#endif
}

} // namespace mh
