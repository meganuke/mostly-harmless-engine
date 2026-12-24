#include "Session.h"

#include "MostlyHarmless/FrameStats.h"
#include "MostlyHarmless/Lod.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/Window.h"

#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace bench
{

Session::Session() = default;

namespace
{

std::filesystem::path basePath()
{
    char* text = SDL_GetBasePath();
    std::filesystem::path path = text ? std::filesystem::path(text) : std::filesystem::path(".");
    SDL_free(text);
    return path;
}

float gpuMilliseconds(const mh::FrameStats& stats)
{
    return stats.gpuGeometryMs + stats.gpuShadowMs + stats.gpuLightMs + stats.gpuBloomMs + stats.gpuPostMs;
}

} // namespace

double seconds()
{
    using clock = std::chrono::steady_clock;
    static const clock::time_point origin = clock::now();
    return std::chrono::duration<double>(clock::now() - origin).count();
}

float medianOf(std::vector<float> values)
{
    if (values.empty())
    {
        return 0.f;
    }
    std::sort(values.begin(), values.end());
    const std::size_t mid = values.size() / 2;
    if ((values.size() % 2u) == 1u)
    {
        return values[mid];
    }
    return 0.5f * (values[mid - 1] + values[mid]);
}

float percentile99(std::vector<float> values)
{
    if (values.empty())
    {
        return 0.f;
    }
    std::sort(values.begin(), values.end());
    std::size_t index = (values.size() * 99u) / 100u;
    if (index >= values.size())
    {
        index = values.size() - 1;
    }
    return values[index];
}

std::uint64_t hashMeshPositions(const mh::Mesh& mesh)
{
    std::uint64_t hash = 14695981039346656037ull;
    const mh::Vertex* vertices = mesh.vertices();
    const std::uint32_t count = mesh.vertexCount();
    auto mix = [&hash](float value) {
        std::uint32_t bits = 0;
        static_assert(sizeof(bits) == sizeof(value), "float is 32 bits");
        std::memcpy(&bits, &value, sizeof(bits));
        hash ^= bits;
        hash *= 1099511628211ull;
    };
    for (std::uint32_t i = 0; i < count; ++i)
    {
        mix(vertices[i].position.x);
        mix(vertices[i].position.y);
        mix(vertices[i].position.z);
        mix(vertices[i].normal.x);
        mix(vertices[i].normal.y);
        mix(vertices[i].normal.z);
        mix(vertices[i].texCoord.x);
        mix(vertices[i].texCoord.y);
    }
    return hash;
}

Session::~Session()
{
    close();
}

bool Session::open(mh::RendererType type, bool shown)
{
    close();
    m_type = type;
    m_rendererName = type == mh::RendererType::OpenGL ? "opengl" : type == mh::RendererType::WebGPU ? "webgpu" : "vulkan";
    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        return false;
    }
    m_sdl = true;
    m_executableDir = basePath();

    mh::WindowConfig config;
    config.width = 1920;
    config.height = 1080;
    config.title = "Mostly Harmless Bench";
    config.shown = shown;

    m_window = std::make_unique<mh::Window>();
    if (!m_window->create(config, type))
    {
        close();
        return false;
    }

    m_renderer = mh::createRenderSystem(type);
    if (!m_renderer)
    {
        close();
        return false;
    }
    m_renderer->setVsync(false);
    if (!m_renderer->init(*m_window))
    {
        close();
        return false;
    }
    m_renderer->setVsync(false);
    // For A/B runs of the anti-aliasing: MH_BENCH_AA=taa, and with it
    // MH_BENCH_RENDER_SCALE=0.5 to 1. Unset, the bench measures SMAA at full size.
    if (const char* mode = std::getenv("MH_BENCH_AA"))
    {
        m_renderer->setAntiAliasing(
            std::strcmp(mode, "taa") == 0 ? mh::AntiAliasing::Taa : mh::AntiAliasing::Smaa);
    }
    if (const char* scale = std::getenv("MH_BENCH_RENDER_SCALE"))
    {
        m_renderer->setRenderScale(static_cast<float>(std::atof(scale)));
    }
    // For A/B runs of the level of detail (Lod.h): MH_BENCH_LOD_BIAS=0.25 to 4, and
    // MH_BENCH_LOD_ANIMATION=<metres>,<metres> turns the animation's on with its two
    // distances. Unset, the bench measures the engine as it is made.
    {
        mh::LodSettings lod;
        if (const char* bias = std::getenv("MH_BENCH_LOD_BIAS"))
        {
            lod.bias = static_cast<float>(std::atof(bias));
        }
        if (const char* distances = std::getenv("MH_BENCH_LOD_ANIMATION"))
        {
            lod.animation = std::sscanf(distances, "%f,%f", &lod.animationDistance, &lod.animationStopDistance) == 2;
        }
        mh::setLodSettings(lod);
    }
    m_renderer->resize(m_window->width(), m_window->height());
    pump();
    return true;
}

void Session::close()
{
    if (m_renderer)
    {
        m_renderer->shutdown();
        m_renderer.reset();
    }
    m_window.reset();
    if (m_sdl)
    {
        SDL_Quit();
        m_sdl = false;
    }
}

mh::RenderSystem& Session::renderer()
{
    return *m_renderer;
}

void Session::pump()
{
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
    }
}

FrameSample Session::frame(mh::Scene& scene, float dt, bool updateScene, mh::ui::Canvas* canvas)
{
    pump();
    m_renderer->setFrameTiming(dt);
    const double updateStart = seconds();
    if (updateScene)
    {
        scene.update(dt);
    }
    if (canvas)
    {
        canvas->update(dt);
    }
    const float updateMs = static_cast<float>((seconds() - updateStart) * 1000.0);
    m_renderer->noteCpuUpdateMs(updateMs);

    const double wallStart = seconds();
    // The frames of the scene's camera screens first, as the game draws them.
    mh::drawCameraScreens(
        scene, *m_renderer,
        [&]() {
            scene.draw(*m_renderer);
            if (onDraw)
            {
                onDraw();
            }
        },
        m_screens);
    m_renderer->beginFrame();
    scene.draw(*m_renderer);
    if (onDraw)
    {
        onDraw();
    }
    if (canvas)
    {
        canvas->submit(*m_renderer);
    }
    m_renderer->endFrame();
    m_renderer->present();
    m_renderer->finishFrameStats();
    const float wallMs = static_cast<float>((seconds() - wallStart) * 1000.0);

    const mh::FrameStats& stats = m_renderer->lastFrameStats();
    FrameSample sample;
    sample.wallMs = wallMs;
    sample.gpuMs = gpuMilliseconds(stats);
    sample.cpuRecordMs = stats.cpuRecordMs;
    sample.cpuUpdateMs = stats.cpuUpdateMs;
    sample.drawCalls = stats.drawCalls;
    sample.drawsOpaque = stats.drawsOpaque;
    sample.drawsShadow = stats.drawsShadow;
    sample.triangles = stats.triangles;
    sample.skinOverflows = stats.skinDrawOverflows;
    sample.culledFrustum = stats.culledFrustum;
    sample.culledOcclusion = stats.culledOcclusion;
    return sample;
}

TimedRun Session::measure(mh::Scene& scene, const MeasureOptions& options)
{
    TimedRun run;
    // For A/B runs of the camera's depth of field: MH_BENCH_DOF=<widest blur in pixels>
    // puts the pass on the scene's camera, focused 10 m away with 2 m either side sharp.
    // The scene hands the camera's passes to the renderer every frame, so the switch goes
    // on the camera and not on the renderer.
    if (const char* blur = std::getenv("MH_BENCH_DOF"))
    {
        if (mh::Camera* camera = scene.camera())
        {
            mh::DepthOfFieldSettings focus;
            focus.focusDistance = 10.f;
            focus.focusRange = 2.f;
            focus.blurRange = 6.f;
            focus.maxBlur = static_cast<float>(std::atof(blur));
            camera->setDepthOfField(focus);
            if (!camera->postProcess().isPassEnabled("depthOfField"))
            {
                camera->postProcess().add("depthOfField");
            }
        }
    }
    const int warmup = options.warmup < 0 ? 0 : options.warmup;
    const int frames = options.frames < 1 ? 1 : options.frames;
    onDraw = options.onDraw;
    struct ClearHook
    {
        std::function<void()>& hook;
        ~ClearHook() { hook = nullptr; }
    } clearHook{onDraw};
    for (int i = 0; i < warmup; ++i)
    {
        const FrameSample sample = frame(scene, options.dt, options.updateScene, options.canvas);
        if (i == 0)
        {
            run.coldWallMs = sample.wallMs;
        }
    }

    std::vector<float> wall;
    std::vector<float> gpu;
    std::vector<float> record;
    std::vector<float> update;
    std::vector<float> draws;
    std::vector<float> opaque;
    wall.reserve(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i)
    {
        FrameSample sample = frame(scene, options.dt, options.updateScene, options.canvas);
        wall.push_back(sample.wallMs);
        gpu.push_back(sample.gpuMs);
        record.push_back(sample.cpuRecordMs);
        update.push_back(sample.cpuUpdateMs);
        draws.push_back(static_cast<float>(sample.drawCalls));
        opaque.push_back(static_cast<float>(sample.drawsOpaque));
        if (sample.gpuMs > 0.f)
        {
            run.gpuMeasured = true;
        }
        if (sample.skinOverflows > run.maxOverflow)
        {
            run.maxOverflow = sample.skinOverflows;
        }
        run.frames.push_back(std::move(sample));
    }

    run.medianWall = medianOf(wall);
    run.p99Wall = percentile99(wall);
    run.medianGpu = medianOf(gpu);
    run.p99Gpu = percentile99(gpu);
    run.medianRecord = medianOf(record);
    run.medianUpdate = medianOf(update);
    run.medianDraws = static_cast<std::uint32_t>(medianOf(draws));
    run.medianOpaque = static_cast<std::uint32_t>(medianOf(opaque));
    return run;
}

} // namespace bench
