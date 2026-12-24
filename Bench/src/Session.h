#pragma once

#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Types.h"

#include <functional>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace mh
{
class RenderSystem;
class Scene;
class Window;
}

namespace mh::ui
{
class Canvas;
}

namespace bench
{

struct FrameSample
{
    float wallMs = 0.f;
    float gpuMs = 0.f;
    float cpuRecordMs = 0.f;
    float cpuUpdateMs = 0.f;
    std::uint32_t drawCalls = 0;
    std::uint32_t drawsOpaque = 0;
    std::uint32_t drawsShadow = 0;
    std::uint32_t triangles = 0;
    std::uint32_t skinOverflows = 0;
    std::uint32_t culledFrustum = 0;
    std::uint32_t culledOcclusion = 0;
};

struct TimedRun
{
    std::vector<FrameSample> frames;
    float coldWallMs = 0.f;
    float medianWall = 0.f;
    float p99Wall = 0.f;
    float medianGpu = 0.f;
    float p99Gpu = 0.f;
    float medianRecord = 0.f;
    float medianUpdate = 0.f;
    std::uint32_t medianDraws = 0;
    std::uint32_t medianOpaque = 0;
    std::uint32_t maxOverflow = 0;
    bool gpuMeasured = false;
};

struct MeasureOptions
{
    int warmup = 60;
    int frames = 300;
    float dt = 1.f / 60.f;
    bool updateScene = true;
    mh::ui::Canvas* canvas = nullptr;
    // Called every frame after the scene has submitted, before endFrame: for a case that
    // draws something of its own.
    std::function<void()> onDraw;
};

class Session
{
public:
    Session();
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    bool open(mh::RendererType type, bool shown);
    void close();
    bool ready() const { return m_renderer != nullptr; }

    mh::RenderSystem& renderer();
    mh::RendererType type() const { return m_type; }
    const std::string& rendererName() const { return m_rendererName; }
    const std::filesystem::path& executableDir() const { return m_executableDir; }

    FrameSample frame(mh::Scene& scene, float dt, bool updateScene, mh::ui::Canvas* canvas);
    // What frame() calls after the scene has submitted. measure() sets it from its options.
    std::function<void()> onDraw;
    TimedRun measure(mh::Scene& scene, const MeasureOptions& options);

private:
    void pump();

    mh::RendererType m_type = mh::RendererType::Vulkan;
    std::string m_rendererName;
    std::filesystem::path m_executableDir;
    std::unique_ptr<mh::Window> m_window;
    std::unique_ptr<mh::RenderSystem> m_renderer;
    bool m_sdl = false;
    // The screen whose picture is still owed (mh::drawCameraScreens).
    mh::CameraScreenWait m_screens;
};

double seconds();
float medianOf(std::vector<float> values);
float percentile99(std::vector<float> values);
std::uint64_t hashMeshPositions(const mh::Mesh& mesh);

} // namespace bench
