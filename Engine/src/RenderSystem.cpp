#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/GpuCompute.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Texture.h"
#if !defined(__EMSCRIPTEN__)
#include "Render/OpenGL/OpenGLRenderSystem.h"
#include "Render/Vulkan/VulkanRenderSystem.h"

#include <SDL.h>
#else
#include <emscripten.h>
#endif
#include <algorithm>
#include <memory>
#include <unordered_map>
#include <cmath>

#if defined(__linux__)
#include <dlfcn.h>
#include <filesystem>
#endif
#if defined(__APPLE__)
#include "Platform.h"
#include <dlfcn.h>
#include <filesystem>
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace mh
{

struct RenderSystem::Internals
{
    FramePassList framePasses;
    std::unordered_map<unsigned int, std::unique_ptr<Texture>> scalarTextures;
};

RenderSystem::RenderSystem()
    : m_internals(std::make_unique<Internals>())
{
}

RenderSystem::~RenderSystem() = default;

GpuCompute::~GpuCompute() = default;

bool RenderSystem::takePresentedCapture(Image& out)
{
    out = Image{};
    int width = 0;
    int height = 0;
    const std::uint8_t* rgba = nullptr;
    if (!readPresentedCapture(width, height, rgba) || !rgba || width <= 0 || height <= 0)
    {
        return false;
    }
    out.width = width;
    out.height = height;
    out.format = PixelFormat::RGBA8Unorm;
    out.pixels.assign(rgba, rgba + static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
    return true;
}

const FramePassList& RenderSystem::framePasses() const
{
    return m_internals->framePasses;
}

FramePassList& RenderSystem::framePassList()
{
    return m_internals->framePasses;
}

std::unique_ptr<Texture> RenderSystem::createCompressedTexture(const CompressedImage& image)
{
    (void)image;
    return nullptr;
}

std::unique_ptr<Texture> RenderSystem::createCompressedTextureWith(const CompressedImage& image, GpuSamplerMode sampler)
{
    (void)image;
    (void)sampler;
    return nullptr;
}

std::unique_ptr<Texture> RenderSystem::createSkyCube(
    const SkyImageInfo& info,
    const std::uint8_t* pixels,
    std::size_t byteCount)
{
    (void)info;
    (void)pixels;
    (void)byteCount;
    return nullptr;
}

std::unique_ptr<Texture> RenderSystem::createDynamicTexture(int width, int height)
{
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192)
    {
        logError("createDynamicTexture: %dx%d is not a texture size", width, height);
        return nullptr;
    }
    Image image;
    image.width = width;
    image.height = height;
    image.format = PixelFormat::RGBA8Srgb;
    image.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0);
    for (std::size_t i = 3; i < image.pixels.size(); i += 4)
    {
        image.pixels[i] = 255;
    }
    return createTexture(image, GpuSamplerMode::ClampLinear);
}

bool RenderSystem::updateTexture(Texture* texture, const void* pixels)
{
    // A same-size ClampLinear allocate keeps the GPU image and writes into it (the UI font
    // atlas's path); renderers with a cheaper way override this.
    GpuTexture* gpu = texture ? texture->gpu() : nullptr;
    if (!gpu || !pixels || gpu->sampler() != GpuSamplerMode::ClampLinear ||
        gpu->format() != GpuTextureFormat::RGBA8Srgb)
    {
        return false;
    }
    return gpu->allocate(gpu->width(), gpu->height(), gpu->format(), pixels, GpuSamplerMode::ClampLinear);
}

std::size_t RenderSystem::engineLayoutSize()
{
    return sizeof(RenderSystem);
}

bool RenderSystem::isLowFrequency(const Matrix4& world, const Aabb& local) const
{
    (void)world;
    (void)local;
    return false;
}

void RenderSystem::makeUnitQuadMesh(Mesh& mesh) const
{
    std::vector<Vertex> vertices(4);
    vertices[0].position = {-0.5f, -0.5f, 0.f};
    vertices[0].texCoord = {0.f, 0.f};
    vertices[0].normal = {0.f, 0.f, 1.f};
    vertices[1].position = {0.5f, -0.5f, 0.f};
    vertices[1].texCoord = {1.f, 0.f};
    vertices[1].normal = {0.f, 0.f, 1.f};
    vertices[2].position = {0.5f, 0.5f, 0.f};
    vertices[2].texCoord = {1.f, 1.f};
    vertices[2].normal = {0.f, 0.f, 1.f};
    vertices[3].position = {-0.5f, 0.5f, 0.f};
    vertices[3].texCoord = {0.f, 1.f};
    vertices[3].normal = {0.f, 0.f, 1.f};
    mesh.setVertices(std::move(vertices));
    mesh.setIndices({0, 1, 2, 0, 2, 3});
}

void RenderSystem::makeSoftParticleImage(Image& image) const
{
    constexpr int kSize = 64;
    image.width = kSize;
    image.height = kSize;
    image.format = PixelFormat::RGBA8Unorm;
    image.pixels.resize(static_cast<std::size_t>(kSize * kSize * 4));
    for (int y = 0; y < kSize; ++y)
    {
        for (int x = 0; x < kSize; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize) * 2.f - 1.f;
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize) * 2.f - 1.f;
            const float r = std::sqrt(u * u + v * v);
            float alpha = std::max(0.f, 1.f - r);
            alpha *= alpha;
            const std::size_t i = static_cast<std::size_t>(y * kSize + x) * 4;
            image.pixels[i] = 80;
            image.pixels[i + 1] = 220;
            image.pixels[i + 2] = 255;
            image.pixels[i + 3] = static_cast<std::uint8_t>(alpha * 255.f + 0.5f);
        }
    }
}

Matrix4 RenderSystem::billboardInFrontOfCamera(
    const Matrix4& view,
    const vector3& cameraPos,
    float distance,
    float size) const
{
    const vector3 right{view.m[0], view.m[4], view.m[8]};
    const vector3 up{view.m[1], view.m[5], view.m[9]};
    const vector3 forward{-view.m[2], -view.m[6], -view.m[10]};
    const vector3 pos = cameraPos + forward * distance;
    Matrix4 world = Matrix4::identity();
    world.m[0] = right.x * size;
    world.m[1] = right.y * size;
    world.m[2] = right.z * size;
    world.m[4] = up.x * size;
    world.m[5] = up.y * size;
    world.m[6] = up.z * size;
    world.m[8] = -forward.x;
    world.m[9] = -forward.y;
    world.m[10] = -forward.z;
    world.m[12] = pos.x;
    world.m[13] = pos.y;
    world.m[14] = pos.z;
    return world;
}

void RenderSystem::tickTime()
{
#if defined(__EMSCRIPTEN__)
    const std::uint64_t now = static_cast<std::uint64_t>(emscripten_get_now());
#else
    const std::uint64_t now = SDL_GetTicks64();
#endif
    if (m_timeOriginMs == 0)
    {
        m_timeOriginMs = now;
    }
    m_time = static_cast<float>(now - m_timeOriginMs) / 1000.f;
}

void RenderSystem::setDebugGBuffer(bool enabled)
{
    if (m_debugGBuffer == enabled)
    {
        return;
    }
    m_debugGBuffer = enabled;
    if (enabled)
    {
        m_debugOverdraw = false;
    }
    m_internals->framePasses.rebuild(m_debugGBuffer, m_bloomEnabled, m_debugOverdraw);
}

void RenderSystem::setDebugOverdraw(bool enabled)
{
    if (m_debugOverdraw == enabled)
    {
        return;
    }
    m_debugOverdraw = enabled;
    if (enabled)
    {
        m_debugGBuffer = false;
    }
    m_internals->framePasses.rebuild(m_debugGBuffer, m_bloomEnabled, m_debugOverdraw);
}

void RenderSystem::setBloomEnabled(bool enabled)
{
    if (m_bloomEnabled == enabled)
    {
        return;
    }
    m_bloomEnabled = enabled;
    m_internals->framePasses.rebuild(m_debugGBuffer, m_bloomEnabled, m_debugOverdraw);
}

void RenderSystem::setBloomSettings(const BloomSettings& settings)
{
    m_bloomSettings = settings;
}

Texture* RenderSystem::scalarTexture(float value)
{
    const float clamped = std::min(1.f, std::max(0.f, value));
    const unsigned int key = static_cast<unsigned int>(clamped * 255.f + 0.5f);
    auto it = m_internals->scalarTextures.find(key);
    if (it != m_internals->scalarTextures.end())
    {
        return it->second.get();
    }
    Image image;
    image.width = 1;
    image.height = 1;
    image.format = PixelFormat::RGBA8Unorm;
    const std::uint8_t b = static_cast<std::uint8_t>(key);
    image.pixels = {b, b, b, 255};
    auto texture = createTexture(image);
    Texture* raw = texture.get();
    m_internals->scalarTextures.emplace(key, std::move(texture));
    return raw;
}

void RenderSystem::clearScalarTextures()
{
    for (auto& entry : m_internals->scalarTextures)
    {
        if (entry.second)
        {
            forgetTexture(entry.second.get());
        }
    }
    m_internals->scalarTextures.clear();
}


void RenderSystem::setFrameTiming(float dtSeconds)
{
    m_frameStats.dtSeconds = dtSeconds;
    if (dtSeconds > 1.0e-6f)
    {
        const float instant = 1.f / dtSeconds;
        if (m_frameStats.fpsSmoothed <= 0.f)
        {
            m_frameStats.fpsSmoothed = instant;
        }
        else
        {
            m_frameStats.fpsSmoothed = m_frameStats.fpsSmoothed * 0.9f + instant * 0.1f;
        }
    }
}

namespace
{

double realtimeSeconds()
{
#if defined(__EMSCRIPTEN__)
    return emscripten_get_now() / 1000.0;
#else
    static const double inverse = 1.0 / static_cast<double>(SDL_GetPerformanceFrequency());
    return static_cast<double>(SDL_GetPerformanceCounter()) * inverse;
#endif
}

} // namespace

void RenderSystem::noteCpuUpdateMs(float ms)
{
    m_cpuUpdateMs = ms;
}

void RenderSystem::noteCpuRecordStart()
{
    m_cpuRecordStartSec = realtimeSeconds();
}

void RenderSystem::noteCpuFenceBegin()
{
    m_cpuFenceStartSec = realtimeSeconds();
}

void RenderSystem::noteCpuFenceEnd()
{
    m_cpuFenceMs = static_cast<float>((realtimeSeconds() - m_cpuFenceStartSec) * 1000.0);
}

void RenderSystem::noteCpuRecordEnd()
{
    m_cpuRecordMs = static_cast<float>((realtimeSeconds() - m_cpuRecordStartSec) * 1000.0);
}

void RenderSystem::noteCpuPresentBegin()
{
    m_cpuPresentStartSec = realtimeSeconds();
}

void RenderSystem::noteCpuPresentEnd()
{
    m_cpuPresentMs += static_cast<float>((realtimeSeconds() - m_cpuPresentStartSec) * 1000.0);
}

void RenderSystem::noteSkinDrawOverflow()
{
    ++m_frameStats.skinDrawOverflows;
}

void RenderSystem::noteGpuMs(float geometry, float shadow, float light, float bloom, float post)
{
    m_frameStats.gpuGeometryMs = geometry;
    m_frameStats.gpuShadowMs = shadow;
    m_frameStats.gpuLightMs = light;
    m_frameStats.gpuBloomMs = bloom;
    m_frameStats.gpuPostMs = post;
}

void RenderSystem::resetFrameDrawStats()
{
    const float dt = m_frameStats.dtSeconds;
    const float fps = m_frameStats.fpsSmoothed;
    m_frameStats = {};
    m_frameStats.dtSeconds = dt;
    m_frameStats.fpsSmoothed = fps;
    m_cpuFenceMs = 0.f;
    m_cpuRecordMs = 0.f;
    m_cpuPresentMs = 0.f;
}

void RenderSystem::finishFrameStats()
{
    snapshotFrameStats();
}

void RenderSystem::snapshotFrameStats()
{
    m_frameStats.cpuUpdateMs = m_cpuUpdateMs;
    m_frameStats.cpuRecordMs = m_cpuRecordMs;
    m_frameStats.cpuFenceMs = m_cpuFenceMs;
    m_frameStats.cpuPresentMs = m_cpuPresentMs;
    m_lastFrameStats = m_frameStats;
}

void RenderSystem::recordIndexedDraw(std::uint32_t& bucket, std::uint32_t indexCount)
{
    ++bucket;
    ++m_frameStats.drawCalls;
    m_frameStats.triangles += indexCount / 3u;
}

void RenderSystem::recordDraw(DrawBucket bucket, std::uint32_t indexCount)
{
    switch (bucket)
    {
    case DrawBucket::Opaque:
        recordIndexedDraw(m_frameStats.drawsOpaque, indexCount);
        break;
    case DrawBucket::Transparent:
        recordIndexedDraw(m_frameStats.drawsTransparent, indexCount);
        break;
    case DrawBucket::Shadow:
        recordIndexedDraw(m_frameStats.drawsShadow, indexCount);
        break;
    case DrawBucket::Ui:
        recordIndexedDraw(m_frameStats.drawsUi, indexCount);
        break;
    case DrawBucket::Pass:
        recordIndexedDraw(m_frameStats.drawsPass, indexCount);
        break;
    }
}

void RenderSystem::recordPassDraw()
{
    ++m_frameStats.drawsPass;
    ++m_frameStats.drawCalls;
    ++m_frameStats.triangles; // fullscreen triangle
}

void RenderSystem::recordLightCount(std::uint32_t count)
{
    m_frameStats.lights = count;
}

void RenderSystem::recordFrustumCull()
{
    ++m_frameStats.culledFrustum;
}

void RenderSystem::recordOcclusionCull()
{
    ++m_frameStats.culledOcclusion;
}

#if defined(__EMSCRIPTEN__)
extern "C" RenderSystem* mhCreateWebGpuRenderSystem();
#endif

namespace
{

std::unique_ptr<RenderSystem> createWebGpuRenderSystem()
{
#if defined(__EMSCRIPTEN__)
    RenderSystem* system = mhCreateWebGpuRenderSystem();
    if (!system)
    {
        return nullptr;
    }
    return std::unique_ptr<RenderSystem>(system);
#elif defined(_WIN32)
    // Dawn stays in its own DLL. MostlyHarmless does not link the static library,
    // and the deleting destructor frees the renderer inside that DLL.
    const HMODULE module = LoadLibraryW(L"MostlyHarmlessWebGpu.dll");
    if (!module)
    {
        logError("MostlyHarmlessWebGpu.dll failed to load (%lu)", GetLastError());
        return nullptr;
    }

    using CreateFn = RenderSystem* (*)();
    const auto create = reinterpret_cast<CreateFn>(GetProcAddress(module, "mhCreateWebGpuRenderSystem"));
    if (!create)
    {
        logError("MostlyHarmlessWebGpu.dll has no mhCreateWebGpuRenderSystem");
        FreeLibrary(module);
        return nullptr;
    }

    RenderSystem* system = create();
    if (!system)
    {
        FreeLibrary(module);
        return nullptr;
    }
    return std::unique_ptr<RenderSystem>(system);
#elif defined(__linux__)
    // The same on Linux: Dawn stays in libMostlyHarmlessWebGpu.so, beside the program.
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    void* module = nullptr;
    if (!ec && !self.empty())
    {
        module = dlopen((self.parent_path() / "libMostlyHarmlessWebGpu.so").c_str(), RTLD_NOW | RTLD_GLOBAL);
    }
    if (!module)
    {
        module = dlopen("libMostlyHarmlessWebGpu.so", RTLD_NOW | RTLD_GLOBAL);
    }
    if (!module)
    {
        const char* why = dlerror();
        logError("libMostlyHarmlessWebGpu.so failed to load (%s)", why ? why : "unknown");
        return nullptr;
    }

    using CreateFn = RenderSystem* (*)();
    const auto create = reinterpret_cast<CreateFn>(dlsym(module, "mhCreateWebGpuRenderSystem"));
    if (!create)
    {
        logError("libMostlyHarmlessWebGpu.so has no mhCreateWebGpuRenderSystem");
        dlclose(module);
        return nullptr;
    }

    RenderSystem* system = create();
    if (!system)
    {
        dlclose(module);
        return nullptr;
    }
    return std::unique_ptr<RenderSystem>(system);
#elif defined(__APPLE__)
    // The same on macOS: Dawn stays in libMostlyHarmlessWebGpu.dylib, beside the program.
    void* module = dlopen((executableDir() / "libMostlyHarmlessWebGpu.dylib").c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!module)
    {
        module = dlopen("libMostlyHarmlessWebGpu.dylib", RTLD_NOW | RTLD_GLOBAL);
    }
    if (!module)
    {
        const char* why = dlerror();
        logError("libMostlyHarmlessWebGpu.dylib failed to load (%s)", why ? why : "unknown");
        return nullptr;
    }

    using CreateFn = RenderSystem* (*)();
    const auto create = reinterpret_cast<CreateFn>(dlsym(module, "mhCreateWebGpuRenderSystem"));
    if (!create)
    {
        logError("libMostlyHarmlessWebGpu.dylib has no mhCreateWebGpuRenderSystem");
        dlclose(module);
        return nullptr;
    }

    RenderSystem* system = create();
    if (!system)
    {
        dlclose(module);
        return nullptr;
    }
    return std::unique_ptr<RenderSystem>(system);
#else
    logError("WebGPU is built for Windows, Linux and macOS");
    return nullptr;
#endif
}

} // namespace

std::unique_ptr<RenderSystem> createRenderSystem(RendererType type)
{
    switch (type)
    {
#if defined(__EMSCRIPTEN__)
    case RendererType::OpenGL:
    case RendererType::Vulkan:
        logError("OpenGL and Vulkan are not in the web player");
        return nullptr;
#else
    case RendererType::OpenGL:
        return std::make_unique<OpenGLRenderSystem>();
    case RendererType::Vulkan:
        return std::make_unique<VulkanRenderSystem>();
#endif
    case RendererType::WebGPU:
        return createWebGpuRenderSystem();
    }

    logError("No render system available for the requested type");
    return nullptr;
}

} // namespace mh
