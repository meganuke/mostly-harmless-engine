#include "MostlyHarmless/Decal.h"
#include "MostlyHarmless/FarDepth.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/HalfRes.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/LightClusters.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Occlusion.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/SkyImage.h"
#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/Window.h"

#include "Render/BloomDefaults.h"
#include "Render/DepthOfField.h"
#include "Render/FogBlend.h"
#include "Render/MeshDrawPlan.h"
#include "Render/MotionKey.h"
#include "Render/MotionPose.h"
#include "Render/GradeLut.h"
#include "Render/SceneGrade.h"
#include "Render/ShadowAtlas.h"
#include "Render/ShadowMaps.h"
#include "Render/TemporalJitter.h"
#include "Render/TransparentSort.h"

#include <webgpu/webgpu_cpp.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif defined(_WIN32)
#include <SDL.h>
#include <SDL_syswm.h>
#elif defined(__APPLE__)
#include <SDL.h>
#include <SDL_metal.h>
#include <dlfcn.h>
#else
#include <SDL.h>
#include "Render/WebGpu/WebGpuLinuxWindow.h"
#include <dlfcn.h>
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

#include "Render/WebGpu/WebGpuCompute.h"
#include "Render/LiquidSurfacePass.h"
#include "VirtualGeometryPass.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

static_assert(sizeof(mh::DecalPush) == 128u, "decal uniform is the push block");
static_assert(offsetof(mh::DecalPush, colorOpacity) == 112u, "decal tint stays at byte 112");

namespace mh
{
namespace
{

constexpr std::uint64_t kWaitNs = 5000000000ull;

std::string dawnText(wgpu::StringView view)
{
    if (view.data == nullptr)
    {
        return {};
    }
    if (view.length == wgpu::kStrlen)
    {
        return std::string(view.data);
    }
    return std::string(view.data, view.length);
}

std::string adapterLabel(const wgpu::AdapterInfo& info)
{
    const std::string description = dawnText(info.description);
    if (!description.empty())
    {
        return description;
    }
    const std::string device = dawnText(info.device);
    if (!device.empty())
    {
        return device;
    }
    const std::string vendor = dawnText(info.vendor);
    if (!vendor.empty())
    {
        return vendor;
    }
    return "ready";
}

bool hasUsage(wgpu::TextureUsage usages, wgpu::TextureUsage bit)
{
    return (usages & bit) == bit;
}

std::filesystem::path moduleDirectory()
{
#if defined(__EMSCRIPTEN__)
    std::error_code ec;
    return std::filesystem::current_path(ec);
#elif !defined(_WIN32)
    // The folder of the library this function is in.
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void*>(&moduleDirectory), &info) || !info.dli_fname)
    {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path path = std::filesystem::absolute(info.dli_fname, ec);
    return ec ? std::filesystem::path() : path.parent_path();
#else
    const HMODULE module = GetModuleHandleW(L"MostlyHarmlessWebGpu.dll");
    if (!module)
    {
        return {};
    }
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
    {
        return {};
    }
    path.resize(length);
    return std::filesystem::path(path).parent_path();
#endif
}

// Through the engine's file layer (a loose file, or an entry of the game's pack), by the call
// that hands no standard container across: this DLL and the engine do not share a runtime
// in a Debug build.
std::string readText(const std::filesystem::path& path)
{
    std::string text;
    const auto wide = path.u8string();
            const std::string utf8(wide.begin(), wide.end());
    mh::files::readRaw(
        utf8.c_str(),
        [](void* user, const void* data, std::size_t size) {
            static_cast<std::string*>(user)->assign(static_cast<const char*>(data), size);
        },
        &text);
    return text;
}

int mipCountFor(int width, int height)
{
    int count = 1;
    while (width > 1 || height > 1)
    {
        width = std::max(1, width / 2);
        height = std::max(1, height / 2);
        ++count;
    }
    return count;
}

void downsampleBox(
    const std::uint8_t* src,
    int srcWidth,
    int srcHeight,
    std::vector<std::uint8_t>& dst,
    int& dstWidth,
    int& dstHeight)
{
    dstWidth = std::max(1, srcWidth / 2);
    dstHeight = std::max(1, srcHeight / 2);
    dst.resize(static_cast<std::size_t>(dstWidth) * static_cast<std::size_t>(dstHeight) * 4u);
    for (int y = 0; y < dstHeight; ++y)
    {
        for (int x = 0; x < dstWidth; ++x)
        {
            const int x0 = x * 2;
            const int y0 = y * 2;
            const int x1 = std::min(x0 + 1, srcWidth - 1);
            const int y1 = std::min(y0 + 1, srcHeight - 1);
            for (int channel = 0; channel < 4; ++channel)
            {
                const int sum = src[(y0 * srcWidth + x0) * 4 + channel] + src[(y0 * srcWidth + x1) * 4 + channel] +
                    src[(y1 * srcWidth + x0) * 4 + channel] + src[(y1 * srcWidth + x1) * 4 + channel];
                dst[(static_cast<std::size_t>(y) * static_cast<std::size_t>(dstWidth) + static_cast<std::size_t>(x)) * 4u +
                    static_cast<std::size_t>(channel)] = static_cast<std::uint8_t>((sum + 2) / 4);
            }
        }
    }
}

// Which faces the ink line's pipeline drops, so what is left is a mesh's back faces.
constexpr wgpu::CullMode kHullCull = wgpu::CullMode::Back;

Matrix4 vulkanClip(const Matrix4& projection)
{
    Matrix4 convert = Matrix4::identity();
    convert.m[10] = 0.5f;
    convert.m[14] = 0.5f;
    return convert * projection;
}

// The world a caster casts with into a light's maps when it is pushed back from the light: a
// face by a few millimetres, a caster with a push of its own by that much, whatever its size
// (casterShadowWorld). bounds are the caster's in the world.
Matrix4 pushedCasterWorld(const LightData& light, const Matrix4& world, const Aabb& bounds, float push)
{
    const vector3 center = bounds.empty ? vector3{world.m[12], world.m[13], world.m[14]} : (bounds.min + bounds.max) * 0.5f;
    const float radius = bounds.empty ? 0.f : (bounds.max - bounds.min).length() * 0.5f;
    return push > 0.f ? casterShadowWorld(light, world, center, radius, push) : faceShadowWorld(light, world, center, kFaceShadowPush);
}

Matrix4 screenClip(const Matrix4& projection)
{
    Matrix4 clip = vulkanClip(projection);
    // Vulkan turns camera +Y to the top with a negative viewport. The vertex
    // compile already negates clip Y, so this target would draw the world
    // upside down. One more flip restores that top. UI uses its own matrix.
    // Same WGSL in the browser and on the desktop, so the same flip on both: the
    // desktop target (read back for screenshots and tests) matches the canvas.
    Matrix4 flip = Matrix4::identity();
    flip.m[5] = -1.f;
    clip = flip * clip;
    return clip;
}

// Same 256-byte layout as Vulkan's TransparentPush. sweepHeight ends at 192,
// so the next float[4] is already the fx color. std140 does the same for vec4.
struct TransparentBlock
{
    float mvp[16];
    float model[16];
    float color[4];
    float invResolution[2];
    float pad[2];
    float camera[4];
    float dissolve;
    float dissolveStyle;
    float sweepMinY;
    float sweepHeight;
    float fxColor[4];
    float fx0[4];
    float fx1[4];
    float fx2[4];
    // After the push block: the scene's fog (Fog.h) and, in fogBlend[0], how the draw blends
    // (Render/FogBlend.h). transparent_block.glsl declares both.
    float fog[kFogBlockVectors][4];
    float fogBlend[4];
    // The way back from a depth to the world, for a soft particle (particle_view.frag).
    // Filled for a card that asks for the fade, zero for every other draw.
    float invViewProj[16];
};
static_assert(
    sizeof(TransparentBlock) == 256u + 16u * kFogBlockVectors + 16u + 64u,
    "transparent uniform is the push block, the fog and the soft particles' matrix");
static_assert(offsetof(TransparentBlock, fog) == 256u, "the fog follows the push block");
static_assert(offsetof(TransparentBlock, color) == 128u, "color follows the two matrices");
static_assert(offsetof(TransparentBlock, invResolution) == 144u, "invResolution follows color");
static_assert(offsetof(TransparentBlock, pad) == 152u, "time and multiply follow invResolution");
static_assert(offsetof(TransparentBlock, camera) == 160u, "camera follows the pad");
static_assert(offsetof(TransparentBlock, dissolve) == 176u, "dissolve follows the camera");
static_assert(offsetof(TransparentBlock, dissolveStyle) == 180u, "dissolve style follows dissolve");
static_assert(offsetof(TransparentBlock, sweepMinY) == 184u, "sweep min Y follows dissolve style");
static_assert(offsetof(TransparentBlock, sweepHeight) == 188u, "sweep height follows sweep min Y");
static_assert(offsetof(TransparentBlock, fxColor) == 192u, "sprite fx color follows the sweep block");
static_assert(offsetof(TransparentBlock, fx0) == 208u, "sprite fx op 0 follows the fx color");
static_assert(offsetof(TransparentBlock, fx1) == 224u, "sprite fx op 1 follows op 0");
static_assert(offsetof(TransparentBlock, fx2) == 240u, "sprite fx op 2 follows op 1");

// Same 160-byte layout as Vulkan's UiPush. Three floats after time land the
// fx color on byte 96. std140 does the same for the next vec4.
struct UiBlock
{
    float mvp[16];
    float color[4];
    float time;
    float pad[3];
    float fxColor[4];
    float fx0[4];
    float fx1[4];
    float fx2[4];
};
static_assert(sizeof(UiBlock) == 160u, "ui uniform is 160 bytes");
static_assert(offsetof(UiBlock, color) == 64u, "ui color follows the matrix");
static_assert(offsetof(UiBlock, time) == 80u, "ui time follows the color");
static_assert(offsetof(UiBlock, fxColor) == 96u, "ui fx color follows the time pad");
static_assert(offsetof(UiBlock, fx0) == 112u, "ui fx op 0 follows the fx color");
static_assert(offsetof(UiBlock, fx1) == 128u, "ui fx op 1 follows op 0");
static_assert(offsetof(UiBlock, fx2) == 144u, "ui fx op 2 follows op 1");

Matrix4 uiClip(const Matrix4& canvas)
{
    // The vertex compile negates clip Y. Canvas ortho is Y-up, so this row
    // flip is what that negate restores.
    Matrix4 flip = Matrix4::identity();
    flip.m[5] = -1.f;
    return flip * canvas;
}

} // namespace

// The light pass's group (scene_light_frame.glsl) as the WGSL compile numbers it: the frame
// block, the albedo, normal and depth with their samplers (1 to 6), then these.
constexpr std::uint32_t kShadowAtlasBinding = 7;
// The clustered light grid, read without a sampler.
constexpr std::uint32_t kLightClustersBinding = 8;
// The shadow atlas's compare sampler.
constexpr std::uint32_t kShadowCompareBinding = 9;
// The sky's picture and its sampler.
constexpr std::uint32_t kSkyCubeBinding = 10;
constexpr std::uint32_t kSkyCubeSamplerBinding = 11;
// The screen masks (screen_masks_view.frag): ambient occlusion and the sun's contact shadow.
constexpr std::uint32_t kScreenMasksBinding = 12;
constexpr std::uint32_t kLightBindings = 13;
// The passes that include scene_light_frame.glsl with MH_SCENE_FRAME_SEPARATE: the depth
// colour, the atlas and a nearest sampler at 1 to 3, the compare sampler at 10.
constexpr std::uint32_t kSeparateAtlasBinding = 2;
constexpr std::uint32_t kSeparateCompareBinding = 10;

// std140 prefix of the Vulkan frame block, then the shadow atlas's matrices and tiles as the
// Vulkan block has them (slot * 6 + face), so the light arrays keep their offsets.
struct SceneLightFrame
{
    float viewPos[4];
    float lightCount[4];
    float ambient[4];
    float background[4];
    float invViewProj[16];
    float lightPosType[kMaxLights][4];
    float lightColorIntensity[kMaxLights][4];
    float lightDirRange[kMaxLights][4];
    float lightSpot[kMaxLights][4];
    float lightShadow[kMaxLights][4];
    float shadowMatrix[kShadowAtlasMaps][16];
    float shadowTile[kShadowAtlasMaps][4];
    // x: the number of the frame that turns the shadow filter (shadowFilterPhase).
    float shadowParams[4];
    // The scene sky (Sky.h) after the shadows, its picture's slots included.
    float sky[kSkyBlockVectors][4];
    // The scene's settings for the Soft toon style (SoftToon.h), after the sky.
    float style[kStyleBlockVectors][4];
    // The scene's fog (Fog.h), after the style.
    float fog[kFogBlockVectors][4];
};

constexpr std::size_t kShadowFrameBytes = 80u * kShadowAtlasMaps + 16u;
static_assert(sizeof(SceneLightFrame) == 128u + 80u * kMaxLights + kShadowFrameBytes + 16u * kSkyBlockVectors +
                                             16u * kStyleBlockVectors + 16u * kFogBlockVectors,
              "scene light frame matches std140");
static_assert(offsetof(SceneLightFrame, style) == 128u + 80u * kMaxLights + kShadowFrameBytes + 16u * kSkyBlockVectors,
              "style follows the sky");
static_assert(offsetof(SceneLightFrame, invViewProj) == 64u, "mat4 follows four vec4s");
static_assert(offsetof(SceneLightFrame, lightPosType) == 128u, "lights follow the matrix");
static_assert(offsetof(SceneLightFrame, lightShadow) == 128u + 64u * kMaxLights, "shadow slot stays put");
static_assert(offsetof(SceneLightFrame, shadowMatrix) == 128u + 80u * kMaxLights, "shadow matrices follow the lights");
static_assert(offsetof(SceneLightFrame, shadowTile) == 128u + 80u * kMaxLights + 64u * kShadowAtlasMaps,
              "shadow tiles follow the matrices");
static_assert(offsetof(SceneLightFrame, sky) == 128u + 80u * kMaxLights + kShadowFrameBytes, "sky follows the shadows");
static_assert(offsetof(SceneLightFrame, fog) == offsetof(SceneLightFrame, style) + 16u * kStyleBlockVectors,
              "fog follows the style");
static_assert(sizeof(SceneLightFrame) <= 65536u, "scene light frame fits the default WebGPU uniform binding size");

// What a render pass has set, for a loop of draws: each setter calls the pass only when the
// value differs from the last one it set. Whole buffers only (no offset or size), and bind
// group 1; group 0 holds each draw's own uniforms and is always set by the caller. A pipeline
// change keeps the buffers and groups: WebGPU keeps them across SetPipeline, and a group set
// for a layout the new pipeline does not share is set again by the next draw, whose group
// differs.
struct PassState
{
    void pipeline(wgpu::RenderPassEncoder& pass, const wgpu::RenderPipeline& value)
    {
        if (value.Get() != m_pipeline)
        {
            m_pipeline = value.Get();
            pass.SetPipeline(value);
        }
    }
    void group1(wgpu::RenderPassEncoder& pass, const wgpu::BindGroup& value)
    {
        if (value.Get() != m_group1)
        {
            m_group1 = value.Get();
            pass.SetBindGroup(1, value);
        }
    }
    void vertices(wgpu::RenderPassEncoder& pass, std::uint32_t slot, const wgpu::Buffer& value)
    {
        if (slot >= 3 || value.Get() != m_vertices[slot])
        {
            if (slot < 3)
            {
                m_vertices[slot] = value.Get();
            }
            pass.SetVertexBuffer(slot, value);
        }
    }
    void indices(wgpu::RenderPassEncoder& pass, const wgpu::Buffer& value)
    {
        if (value.Get() != m_indices)
        {
            m_indices = value.Get();
            pass.SetIndexBuffer(value, wgpu::IndexFormat::Uint32);
        }
    }

private:
    WGPURenderPipeline m_pipeline = nullptr;
    WGPUBindGroup m_group1 = nullptr;
    WGPUBuffer m_vertices[3] = {nullptr, nullptr, nullptr};
    WGPUBuffer m_indices = nullptr;
};

class WebGpuTexture final : public GpuTexture
{
public:
    WebGpuTexture(wgpu::Device device, wgpu::Queue queue)
        : GpuTexture(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable)
        , m_device(std::move(device))
        , m_queue(std::move(queue))
    {
    }

    ~WebGpuTexture() override { destroy(); }

    bool allocate(
        int width,
        int height,
        GpuTextureFormat format,
        const void* pixels = nullptr,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) override
    {
        destroy();
        if (!m_device || !m_queue || !pixels || width <= 0 || height <= 0)
        {
            return false;
        }
        if (format != GpuTextureFormat::RGBA8Unorm && format != GpuTextureFormat::RGBA8Srgb)
        {
            return false;
        }

        const bool mips = sampler == GpuSamplerMode::RepeatMipLinear;
        const int levels = mips ? mipCountFor(width, height) : 1;
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
        if (!mips)
        {
            // One level: a frame can be drawn into it (requestHiddenFrameInto).
            desc.usage |= wgpu::TextureUsage::RenderAttachment;
        }
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        desc.format = format == GpuTextureFormat::RGBA8Srgb ? wgpu::TextureFormat::RGBA8UnormSrgb
                                                            : wgpu::TextureFormat::RGBA8Unorm;
        desc.mipLevelCount = static_cast<std::uint32_t>(levels);
        desc.sampleCount = 1;
        m_texture = m_device.CreateTexture(&desc);
        if (!m_texture)
        {
            return false;
        }
        m_view = m_texture.CreateView();

        const auto* bytes = static_cast<const std::uint8_t*>(pixels);
        std::vector<std::uint8_t> level(bytes, bytes + static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
        int levelWidth = width;
        int levelHeight = height;
        for (int mip = 0; mip < levels; ++mip)
        {
            if (!writeLevel(level.data(), levelWidth, levelHeight, static_cast<std::uint32_t>(mip)))
            {
                destroy();
                return false;
            }
            if (mip + 1 == levels)
            {
                break;
            }
            std::vector<std::uint8_t> next;
            downsampleBox(level.data(), levelWidth, levelHeight, next, levelWidth, levelHeight);
            level.swap(next);
        }

        setExtent(width, height, format);
        setSamplerMode(sampler);
        return true;
    }

    // A cube of six sRGB layers in GPU face order, with the levels already made: the
    // layout of SkyCube::pixels (SkyImage.h), level after level, six faces in each. WebGPU
    // picks a face and its texel as Vulkan does, so the faces go up as they are.
    bool allocateCube(int size, int levels, const void* pixels) override
    {
        destroy();
        if (!m_device || !m_queue || !pixels || size <= 0 || levels <= 0)
        {
            return false;
        }
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size), kCubeFaces};
        desc.format = wgpu::TextureFormat::RGBA8UnormSrgb;
        desc.mipLevelCount = static_cast<std::uint32_t>(levels);
        desc.sampleCount = 1;
        m_texture = m_device.CreateTexture(&desc);
        if (!m_texture)
        {
            return false;
        }
        wgpu::TextureViewDescriptor viewDesc;
        viewDesc.format = desc.format;
        viewDesc.dimension = wgpu::TextureViewDimension::Cube;
        viewDesc.baseMipLevel = 0;
        viewDesc.mipLevelCount = desc.mipLevelCount;
        viewDesc.baseArrayLayer = 0;
        viewDesc.arrayLayerCount = kCubeFaces;
        m_view = m_texture.CreateView(&viewDesc);

        const auto* bytes = static_cast<const std::uint8_t*>(pixels);
        std::size_t offset = 0;
        for (int level = 0; level < levels; ++level)
        {
            const int edge = std::max(1, size >> level);
            const std::size_t faceBytes = static_cast<std::size_t>(edge) * static_cast<std::size_t>(edge) * 4u;
            for (std::uint32_t face = 0; face < kCubeFaces; ++face)
            {
                writeLevel(bytes + offset, edge, edge, static_cast<std::uint32_t>(level), face);
                offset += faceBytes;
            }
        }
        setExtent(size, size, GpuTextureFormat::RGBA8Srgb);
        setSamplerMode(GpuSamplerMode::ClampLinear);
        setCube(true);
        return true;
    }

    void destroy() override
    {
        m_view = nullptr;
        m_texture = nullptr;
        setCube(false);
    }

    wgpu::TextureView view() const { return m_view; }

    // Every pixel of a plain one-level texture written again into the same texture, so its
    // view stays (RenderSystem::updateTexture). The queue orders it before the next submit.
    bool overwrite(const void* pixels)
    {
        if (!m_texture || isCube() || !pixels || sampler() == GpuSamplerMode::RepeatMipLinear)
        {
            return false;
        }
        return writeLevel(static_cast<const std::uint8_t*>(pixels), width(), height(), 0);
    }

private:
    static constexpr std::uint32_t kCubeFaces = 6;

    bool writeLevel(const std::uint8_t* pixels, int width, int height, std::uint32_t level, std::uint32_t layer = 0)
    {
        const auto rowBytes = static_cast<std::uint32_t>(width) * 4u;
        const std::uint32_t bytesPerRow = (rowBytes + 255u) & ~255u;
        std::vector<std::uint8_t> padded(static_cast<std::size_t>(bytesPerRow) * static_cast<std::size_t>(height), 0);
        for (int y = 0; y < height; ++y)
        {
            std::memcpy(
                padded.data() + static_cast<std::size_t>(y) * bytesPerRow,
                pixels + static_cast<std::size_t>(y) * rowBytes,
                rowBytes);
        }
        wgpu::TexelCopyTextureInfo dest;
        dest.texture = m_texture;
        dest.mipLevel = level;
        dest.origin = {0, 0, layer};
        dest.aspect = wgpu::TextureAspect::All;
        wgpu::TexelCopyBufferLayout layout;
        layout.bytesPerRow = bytesPerRow;
        layout.rowsPerImage = static_cast<std::uint32_t>(height);
        const wgpu::Extent3D size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        m_queue.WriteTexture(&dest, padded.data(), padded.size(), &layout, &size);
        return true;
    }

    wgpu::Device m_device;
    wgpu::Queue m_queue;
    wgpu::Texture m_texture;
    wgpu::TextureView m_view;
};

// The engine allocates Texture, so the engine frees it. delete here would hand the
// block to this DLL's CRT, which in a Debug engine is a different heap.
struct EngineTextureDelete
{
    void operator()(Texture* texture) const { mhDestroyTexture(texture); }
};

// What gbuffer_cube.frag packs for the G-buffer shader the planner chose.
// 0: default (alpha 0, extra 1). 1: the metallic and roughness maps as they are (Disney,
// Comic, Watercolor). 2: Toon (specular, 1 - rim). 3: Disney's skin, mode 1 with the skin mark
// the skin scatter keeps to, which the desktop puts in a stencil bit. readNormalMap is false
// for the styles whose shader uses the vertex normal.
int surfaceStyleMode(const char* shaderName, bool& readNormalMap)
{
    // The engine's rule (VisualStyle.h), which the other renderers' virtual geometry follows.
    return visualStyleSurfaceMode(shaderName, &readNormalMap);
}

// One entry of a bind group: a texture, a sampler, or a whole uniform buffer.
wgpu::BindGroupEntry viewEntry(std::uint32_t binding, const wgpu::TextureView& view)
{
    wgpu::BindGroupEntry entry;
    entry.binding = binding;
    entry.textureView = view;
    return entry;
}

wgpu::BindGroupEntry samplerEntry(std::uint32_t binding, const wgpu::Sampler& sampler)
{
    wgpu::BindGroupEntry entry;
    entry.binding = binding;
    entry.sampler = sampler;
    return entry;
}

wgpu::BindGroupEntry bufferEntry(std::uint32_t binding, const wgpu::Buffer& buffer, std::uint64_t size)
{
    wgpu::BindGroupEntry entry;
    entry.binding = binding;
    entry.buffer = buffer;
    entry.offset = 0;
    entry.size = size;
    return entry;
}

// The planner names the G-buffer shader the other backends would bind. Here one shader
// covers them: the name picks what goes into the albedo alpha and the normal extra.
void fillSurfaceParams(
    float surface0[4],
    float surface1[4],
    const char* shaderName,
    bool alphaTested,
    const MaterialDrawInfo& surface)
{
    bool readNormalMap = false;
    const int mode = surfaceStyleMode(shaderName, readNormalMap);
    // A map replaces the scalar, as on OpenGL and Vulkan. Without one the white texture is 1.
    surface0[0] = surface.metallicMap ? 1.f : surface.metallic;
    surface0[1] = surface.roughnessMap ? 1.f : surface.roughness;
    surface0[2] = alphaTested ? surface.alphaCutoff : 0.f;
    surface0[3] = static_cast<float>(mode);
    surface1[0] = (readNormalMap && surface.normal && surface.normal->gpu()) ? 1.f : 0.f;
    surface1[1] = 0.f;
    surface1[2] = 0.f;
    surface1[3] = 0.f;
}

// Index count through the engine. Mesh::indexCount reads a std::vector in place.
std::uint32_t meshIndexCount(const Mesh& mesh)
{
    std::uint32_t count = 0;
    mhMeshIndices(&mesh, &count);
    return count;
}

class WebGpuRenderSystem final : public RenderSystem
{
public:
    WebGpuRenderSystem();
    ~WebGpuRenderSystem() override;

    bool init(Window& window) override;
    void resize(int width, int height) override;
    void beginFrame() override;
    void setViewProjection(const Matrix4& view, const Matrix4& projection) override;
    void setCameraPosition(const vector3& position) override;
    void setLights(const LightData* lights, std::uint32_t count) override;
    // The lighting pass reads the lights of each pixel's cluster (LightClusters.h), so every style
    // takes the full frame.
    int maxFrameLights() const override { return kMaxLights; }
    // The sky occluder's map is the last layer of the directional shadow array.
    bool supportsSkyOcclusion() const override { return true; }
    std::unique_ptr<Texture> createTexture(
        const Image& image,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) override;
    void waitIdle() override;
    void forgetTexture(Texture* texture) override;
    void forgetMesh(const Mesh& mesh) override;
    // The sky's picture: the lighting passes read it for the background, the reflections
    // and (through its harmonics) the ambient light, as on Vulkan.
    bool supportsSkyImage() const override { return true; }
    std::unique_ptr<Texture> createSkyCube(
        const SkyImageInfo& info,
        const std::uint8_t* pixels,
        std::size_t byteCount) override;
    void drawMesh(
        const Mesh& mesh,
        const Material& material,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0,
        const void* motionObject = nullptr,
        std::uint32_t motionSlot = 0,
        float dissolve = 0.f,
        float dissolveStyle = 0.f,
        const vector3* dissolveEdge = nullptr,
        float highlight = 0.f,
        const vector3* highlightColor = nullptr,
        bool outline = false,
        const vector3* outlineColor = nullptr,
        bool water = false,
        const vector3* waterColor = nullptr) override;
    void drawReactiveFog(const ReactiveFogDraw& fog) override;
    GpuCompute* compute() override { return m_compute.ready() ? &m_compute : nullptr; }
    Matrix4 instanceViewProjection() const override { return m_projection * m_view; }
    void drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& run) override;
    void drawLiquidSurface(const LiquidSurfaceDraw& draw) override;
    bool virtualGeometryTarget(VirtualGeometryTarget& out) const override;
    void drawVirtualGeometry(const VirtualGeometryDraw& draw) override;
    void drawShadowCaster(
        const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount,
        float push, float dissolve, float dissolveStyle) override;
    void setMeshShadowCasting(bool cast) override { m_noShadowNext = !cast; }
    bool updateTexture(Texture* texture, const void* pixels) override;
    bool instancesCastShadows() const override { return m_shadowCopyPipeline != nullptr; }
    void drawTransparent(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        TransparentBlend blend = TransparentBlend::Alpha,
        const float* color = nullptr,
        const char* shader = nullptr,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0,
        bool halfRes = false,
        float dissolve = 0.f,
        float dissolveStyle = 0.f) override;
    // A particle or sprite at least kHalfResMinPixels across on screen draws at half
    // resolution (halfResPass), as on the desktop.
    bool isLowFrequency(const Matrix4& world, const Aabb& local) const override;
    bool boxInView(const Aabb& worldBox) const override
    {
        return !m_hasFrustum || frustumContains(m_frustum, worldBox);
    }
    void drawForward(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        const float* color = nullptr,
        const char* shader = nullptr,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0) override;
    void tagTransparentOrder(int order, float tie) override;
    void tagTransparentSorted() override;
    void tagSpriteFx(const SpriteFxBlock& fx) override;
    void tagSecondTexture(Texture* texture, const SpriteFxBlock& how) override;
    void drawUi(const Mesh& mesh, Texture* texture, const Matrix4& canvasProj, const UiScissor* scissor = nullptr)
        override;
    void tagUiFx(const SpriteFxBlock& fx) override;
    void setClearColor(const vector3& color) override;
    void noteAmbient(const vector3& ambient) override;
    void noteVisualStyle(VisualStyleId style) override;
    // The camera's ambient occlusion, cavity and contact shadow for this frame (screenMasksPass).
    void noteScreenOcclusion(int aoMode, bool cavity, bool contact) override;
    void noteSky(const SkySettings& sky) override;
    void endFrame() override;
    void present() override;
    void shutdown() override;
    const char* name() const override { return "webgpu"; }
    int framebufferWidth() const override { return m_width; }
    int framebufferHeight() const override { return m_height; }

    bool copyFrame(int* width, int* height, std::uint8_t* dst, int dstBytes) const;
    // Reads every frame back to the CPU (the tests). Off by default: it stalls the GPU.
    void setFrameReadback(bool enabled) { m_readbackEveryFrame = enabled; }
    bool requestPresentedCapture() override;
    bool requestHiddenCapture() override;
    bool presentedCaptureArmed() const override { return m_captureArmed; }
    bool presentedCapturePending() const override;
    bool requestHiddenFrameInto(Texture* target) override;
    bool readPresentedCapture(int& width, int& height, const std::uint8_t*& rgba) override;

private:
    bool configureSurface(int width, int height);
    bool recreateOffscreen(int width, int height);
    void createTrianglePipeline();
    void createSamplePipeline();
    void createGeometryPipeline();
    void createInstancedPipeline();
    void drawInstanced(wgpu::RenderPassEncoder& pass);
    void createTerrainPipeline();
    void createSkinPipeline();
    void createDecalPipelines();
    wgpu::RenderPipeline makeDecalPipeline(
        const wgpu::ShaderModule& fragment,
        bool blend,
        wgpu::TextureFormat format,
        const char* label);
    void ensureDecalWhite();
    Texture* whiteTexture();
    // Upload from plain bytes. A texture this DLL builds itself goes through here: an
    // Image it constructs has this CRT's std::vector, which the engine cannot read.
    std::unique_ptr<Texture> createTextureFromBytes(
        int width,
        int height,
        PixelFormat format,
        const std::uint8_t* pixels,
        GpuSamplerMode sampler);
    void decalPass(wgpu::CommandEncoder& encoder);
    void createDebugPipeline();
    void createLightPipeline();
    void createStylePipelines();
    void createShadowTargets();
    // The casters' pipelines, solid and point, plain and skinned, and the clear of a tile.
    void createShadowPipeline();
    bool ensureSkinBuffer(const Mesh& mesh, wgpu::Buffer& skin);
    // The ink line's normals of a mesh (mhMeshHullNormals), kept with its buffers.
    bool ensureHullBuffer(const Mesh& mesh, wgpu::Buffer& hull);
    // One uniform buffer with the bone palette of a draw.
    wgpu::Buffer makeSkinPalette(const Matrix4* skinPalette, std::uint32_t skinCount);
    bool createHdrPipeline(
        const std::string& fragmentWgsl,
        const char* label,
        wgpu::ShaderModule& fragmentModule,
        wgpu::RenderPipeline& pipeline);
    wgpu::RenderPipeline pipelineForStyle() const;
    void createTonemapPipeline();
    // The screen masks' pipeline (screen_masks_view.frag).
    void createScreenMasksPipeline();
    // Red the ambient occlusion and cavity, green the sun's contact shadow, into m_screenMasks
    // for the light pass; white, once, while every one of them is off. Its second target is
    // GTAO's bent normal (m_bentNormal), for Disney's indirect light.
    void screenMasksPass(wgpu::CommandEncoder& encoder);
    // Disney's passes after its light, in the desktop's order (drawSkinScatter, drawIndirect,
    // drawScreenReflection, drawDistanceFog): the skin scatter, the indirect light and the
    // screen reflection, each over a copy of the lit picture as it stands (m_sceneGrab), then
    // the distance fog, which the Disney light pass leaves out. lightPass runs them, with the
    // sky picture it bound.
    void createDisneyPipelines();
    void disneyAfterLight(wgpu::CommandEncoder& encoder, const wgpu::TextureView& skyView);
    // Copies the lit picture into m_sceneGrab. False without the two.
    bool grabLitPicture(wgpu::CommandEncoder& encoder);
    // One full-screen draw added onto (or, for the fog, blended into) the lit picture.
    void drawOntoLit(wgpu::CommandEncoder& encoder, const wgpu::RenderPipeline& pipeline, const wgpu::BindGroup& group);
    // A bind group for the full-screen pipeline's group 0. Null on a validation error.
    wgpu::BindGroup screenGroup(
        const wgpu::RenderPipeline& pipeline, const wgpu::BindGroupEntry* entries, std::size_t count, const char* step);
    // Only when a gbuffer_skin mesh is on screen (m_skinQueued).
    void skinScatterPass(wgpu::CommandEncoder& encoder);
    // The half-size irradiance and the copy of its previous bounce, at half the render size.
    bool ensureIndirectTargets();
    void indirectPass(wgpu::CommandEncoder& encoder);
    void reflectionPass(wgpu::CommandEncoder& encoder, const wgpu::TextureView& skyView);
    void distanceFogPass(wgpu::CommandEncoder& encoder);
    // The surfaces of the liquids (LiquidVolume.h) over the lit picture, before the reactive
    // fog and the transparent draws.
    void liquidPass(wgpu::CommandEncoder& encoder);
    // The sun's light shafts (LightShafts.h): the half-size march, then the upsample added to
    // the lit picture, after the fog (in the light pass, or Disney's own pass).
    void lightShaftsPass(wgpu::CommandEncoder& encoder);
    bool ensureShaftTargets();
    void createGradeLut();
    // The camera's depth of field: one pass from the lit picture into a target of its own,
    // which the tonemap then reads. False when the frame has none.
    void createDepthOfFieldPipeline();
    bool depthOfFieldPass(wgpu::CommandEncoder& encoder);
    void createBloomPipelines();
    bool makeBloomPipeline(
        const wgpu::ShaderModule& fragment,
        bool additive,
        const char* label,
        wgpu::RenderPipeline& pipeline);
    void bloomPass(wgpu::CommandEncoder& encoder);
    void createTransparentPipelines();
    void createEffectPipelines(const std::filesystem::path& dir);
    void createUiPipeline();
    wgpu::RenderPipeline makeTransparentPipeline(
        const wgpu::ShaderModule& vertex,
        const wgpu::ShaderModule& fragment,
        int blendMode,
        const char* label,
        bool coplanar = false,
        bool skinned = false,
        bool backFaces = false,
        // The ink line's normals on location 8, on the slot after the skin's.
        bool hullNormals = false);
    wgpu::RenderPipeline pipelineForTransparent(const char* shader, TransparentBlend blend, bool opaque, bool skinned = false) const;
    // The pipelines of makeTransparentPipeline whose fragment shader fogs its draw, so reads
    // the fog's own picture and has its binding (transparent_block.glsl): all but the heat
    // haze, the outline's mask and the ink line's depth. A bind group made for another must
    // not name the picture.
    std::vector<WGPURenderPipeline> m_foggedPipelines;
    bool fogsItsDraw(const wgpu::RenderPipeline& pipeline) const;
    void queueTransparent(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        TransparentBlend blend,
        const float* color,
        const char* shader,
        float dissolve,
        float dissolveStyle,
        bool opaque,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0,
        bool halfRes = false);
    void transparentPass(wgpu::CommandEncoder& encoder);
    // Half-resolution particles, as the desktop's drawHalfRes and downsampleHalf: the 2x2
    // depths' range and, for the heat haze, the lit picture at half size; then each half draw
    // into a half-size target, which the transparent pass composites first. True when some
    // draw went there (TransparentItem::halfConsumed); the rest stay full resolution.
    void createHalfPipelines();
    bool ensureHalfTargets();
    bool halfResPass(wgpu::CommandEncoder& encoder);
    // The ink line's depth into the G-buffer's depth colour, after transparentPass.
    void hullDepthPass(wgpu::CommandEncoder& encoder);
    bool createDepthMirrorPipeline();
    bool mirrorTransparentDepth(wgpu::CommandEncoder& encoder);
    // Set 1 of the G-buffer pipelines: albedo, normal, metallic and roughness, each with its sampler.
    wgpu::BindGroup makeSurfaceBindGroup(const wgpu::RenderPipeline& pipeline, const MaterialDrawInfo& surface);
    // The G-buffer draw of one index span of a mesh. drawMesh calls it once per LOD span.
    void queueSurfaceSpan(
        const Mesh& mesh,
        const MaterialDrawInfo& surface,
        const MeshDrawPlan& plan,
        const Matrix4& world,
        const MeshLodDraw& span,
        const Matrix4* skinPalette,
        std::uint32_t skinCount,
        bool onScreen,
        const wgpu::Buffer& vertices,
        const wgpu::Buffer& indices,
        float clipAmount,
        float clipStyle,
        float shadowAmount,
        float shadowStyle,
        const void* object,
        std::uint32_t motionSlot);
    // The tail of drawMesh for the Surface route: every LOD span, then the plan overlay passes.
    void queueSurfacePlan(
        const Mesh& mesh,
        const MaterialDrawInfo& surface,
        const MeshDrawPlan& plan,
        const MeshDrawInput& input,
        const Matrix4* skinPalette,
        std::uint32_t skinCount,
        bool onScreen);
    void queueUi(const Mesh& mesh, Texture* texture, const Matrix4& canvasProj, const UiScissor* scissor);
    void uiPass(wgpu::CommandEncoder& encoder);
    void recreateGBuffer(int width, int height);
    // The render scale in force: the project's under temporal anti-aliasing, else 1.
    float activeRenderScale() const;
    // Makes the scene's targets again when the size they should have changed: the
    // G-buffer and every target of its size, and what the tonemap writes for the
    // anti-aliasing (m_aaSource).
    void fitRenderSize();
    void geometryPass(wgpu::CommandEncoder& encoder);
    void debugPass(wgpu::CommandEncoder& encoder);
    // Every shadow map of the frame into its tile of the shadow atlas, as the desktop's
    // drawShadowPass: the cascades of each directional light (the sky occluder's 256 m one
    // alone), a spot's map, a point light's six faces. A tile that already holds what it
    // would be drawn from is left as it is.
    void shadowPass(wgpu::CommandEncoder& encoder);
    void lightPass(wgpu::CommandEncoder& encoder);
    // Reactive fog: column passes, half-res layers, composite over the HDR image.
    void fogPass(wgpu::CommandEncoder& encoder);
    void createFogPipelines();
    bool ensureFogHalf();
    void tonemapPass(wgpu::CommandEncoder& encoder);
    // The spatial anti-aliasing, m_aaSource into target: the offscreen picture, or the
    // one-frame resolve's history (tonemapPass).
    void smaaPass(wgpu::CommandEncoder& encoder, const wgpu::BindGroup& group, const wgpu::TextureView& target);
    // Motion vectors and the temporal resolves, as the desktop's. The motion pass
    // (motion_view.vert, motion_skin_view.vert, motion.frag) draws over the G-buffer's depth
    // after the decals: red and green the previous uv of each mesh whose world matrix or pose
    // changed since the last frame presented, blue and alpha that of each mesh whose world
    // matrix changed (the motion blur's), -1 elsewhere. There is one history, that frame,
    // which every reader shares.
    void createTemporalPipelines();
    void collectMotion();
    void motionPass(wgpu::CommandEncoder& encoder);
    // Motion blur, as the desktop always draws it: a quarter of the motion since the last
    // frame presented, of each mesh whose world matrix changed (velocity blue and alpha),
    // over the lit picture into m_blur, which the depth of field and the tonemap read.
    // False when nothing moved or it cannot run.
    bool motionBlurPass(wgpu::CommandEncoder& encoder);
    // The ink line's motion (motion_hull_view.vert): the hull of each mesh collectMotion found
    // moving, over the depth the line's depth pass wrote. At the end of the transparent pass.
    void hullMotionPass(wgpu::CommandEncoder& encoder);
    // Temporal anti-aliasing is on for this frame: the project asks for it and nothing it
    // needs is missing. setViewProjection decides it, with the jitter.
    bool taaActive() const;
    // The histories, the size of the picture. False when one cannot be made.
    bool ensureTemporalTargets();
    // Under temporal anti-aliasing: the tonemapped frame into the history, then the history
    // sharpened into the picture. False when it cannot run, and the frame stays on SMAA.
    bool taaResolvePass(wgpu::CommandEncoder& encoder);
    // After SMAA, which wrote m_temporalHistory[m_temporalWrite]: the one-frame resolve into
    // the picture. False when it cannot run.
    bool temporalPass(wgpu::CommandEncoder& encoder);
    void dropBloomTargets();
    void ensureSamplers();
    // The 1x1 black cube the lighting passes read when the sky has no picture, and the
    // sampler of the picture (linear between levels too). False when they cannot be made.
    bool ensureSkyCube();
    bool acceptShader(const char* step);
    // The per-frame twin of acceptShader, for the buffers and bind groups a frame makes
    // (hundreds of them): no error scope is pushed for those, so this only reads as the
    // place a failure would be checked and is always true. A failure still reaches the log
    // through the device's uncaptured error callback. Waiting on an error scope is a round
    // trip to the GPU process in a browser: too slow to do once per object.
    bool acceptFrameObject(const char*) { return true; }
    // What a frame would otherwise make anew for every draw, each with a call into the
    // browser.
    //
    // frameUniform: a uniform buffer of that size, the caller's alone until the next
    // beginFrame. The same draw gets the same buffer frame after frame, which is what lets
    // cachedGroup find its bind group again.
    wgpu::Buffer frameUniform(std::uint64_t size);
    // frameUniform filled with these bytes. The write is skipped when the buffer it hands
    // out already holds them, which it does for whatever a still frame repeats: the block
    // of a batch, a baked pose. size is a multiple of 8.
    wgpu::Buffer frameUniformWith(const void* data, std::uint64_t size);
    // The bind group of that descriptor, made once and kept while it is asked for.
    wgpu::BindGroup cachedGroup(const wgpu::BindGroupDescriptor& desc);
    // pipeline.GetBindGroupLayout(index), asked once per pipeline.
    wgpu::BindGroupLayout layoutOf(const wgpu::RenderPipeline& pipeline, std::uint32_t index);
    // Start of a frame: the pools hand out from the top again and what went unused is dropped.
    void beginFrameCaches();
    // Drops every cached bind group now: one holds its textures alive, so this follows a
    // render target made again or a texture the engine let go of.
    void dropCachedGroups();
    bool meshBuffers(
        const Mesh& mesh,
        wgpu::Buffer& vertices,
        wgpu::Buffer& indices,
        std::uint32_t& indexCount);
    wgpu::Sampler samplerFor(GpuSamplerMode mode) const;
    void clearPass(wgpu::CommandEncoder& encoder, wgpu::TextureView view) const;
    bool copyTexture(wgpu::CommandEncoder& encoder, wgpu::Texture texture, wgpu::TextureFormat format);
    void releaseFrame();
#if defined(__EMSCRIPTEN__)
    // emdawn aborts in wgpuSurfacePresent. The canvas shows the texture drawn
    // during this frame's requestAnimationFrame, so the blit has to land here.
    bool createCanvasBlit();
    void presentToCanvas();
#endif

    wgpu::Instance m_instance;
    wgpu::Adapter m_adapter;
    wgpu::Device m_device;
    wgpu::Queue m_queue;
    wgpu::Surface m_surface;
#if defined(__EMSCRIPTEN__)
    wgpu::ShaderModule m_canvasBlitShader;
    wgpu::RenderPipeline m_canvasBlitPipeline;
    wgpu::TextureFormat m_canvasBlitFormat = wgpu::TextureFormat::Undefined;
    bool m_canvasBlitLogged = false;
#endif
    wgpu::Texture m_frameTexture;
    wgpu::TextureView m_frameView;
    wgpu::Texture m_offscreen;
    wgpu::TextureView m_offscreenView;
    wgpu::ShaderModule m_triangleVert;
    wgpu::ShaderModule m_triangleFrag;
    wgpu::RenderPipeline m_trianglePipeline;
    wgpu::ShaderModule m_sampleVert;
    wgpu::ShaderModule m_sampleFrag;
    wgpu::RenderPipeline m_samplePipeline;
    wgpu::Sampler m_repeatSampler;
    wgpu::Sampler m_linearSampler;
    wgpu::Sampler m_nearestSampler;
    wgpu::Sampler m_uiSampler;
    struct CachedMesh
    {
        std::uint64_t id = 0;
        std::uint32_t version = 0;
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        wgpu::Buffer skin;
        // The ink line's normals (mhMeshHullNormals), made the first time the mesh draws one.
        wgpu::Buffer hull;
        std::uint32_t indexCount = 0;
        // The room in the two buffers, which can be more than the mesh fills.
        std::uint64_t vertexBytes = 0;
        std::uint64_t indexBytes = 0;
        // The last frame a draw asked for it (m_cacheFrame).
        std::uint64_t usedFrame = 0;
    };
    struct TexturedDraw
    {
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        std::uint32_t indexCount = 0;
        std::uint32_t firstIndex = 0;
        wgpu::BindGroup group;
    };
    std::unordered_map<std::uint64_t, CachedMesh> m_meshCache;
    struct UniformPool
    {
        std::vector<wgpu::Buffer> buffers;
        // What each buffer holds, as a hash of the bytes frameUniformWith wrote; 0 when
        // its last user wrote it without saying (frameUniform).
        std::vector<std::uint64_t> hashes;
        std::size_t next = 0;
        // The most a frame took since the last trim.
        std::size_t peak = 0;
    };
    std::unordered_map<std::uint64_t, UniformPool> m_uniformPools;
    struct CachedGroup
    {
        // The descriptor as words: the layout, then each entry's binding and handles.
        std::vector<std::uint64_t> key;
        // Held so that no handle in the key can be freed and handed to another object.
        wgpu::BindGroupLayout layout;
        std::vector<wgpu::Buffer> buffers;
        std::vector<wgpu::TextureView> views;
        std::vector<wgpu::Sampler> samplers;
        wgpu::BindGroup group;
        std::uint64_t usedFrame = 0;
    };
    std::unordered_map<std::uint64_t, std::vector<CachedGroup>> m_groupCache;
    std::vector<std::uint64_t> m_groupKey;
    struct CachedLayout
    {
        wgpu::RenderPipeline pipeline;
        wgpu::BindGroupLayout layout;
    };
    std::unordered_map<std::uint64_t, std::vector<CachedLayout>> m_layoutCache;
    // Counts beginFrame calls: what the caches age by.
    std::uint64_t m_cacheFrame = 0;
    std::vector<TexturedDraw> m_pending;
    struct TransparentItem
    {
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        wgpu::Buffer uniform;
        wgpu::BindGroup blockGroup;
        wgpu::BindGroup textureGroup;
        wgpu::RenderPipeline pipeline;
        // A skinned draw: joints and weights on vertex slot 1, and its bone palette kept alive.
        wgpu::Buffer skin;
        wgpu::Buffer skinPalette;
        // The ink line: its normals on the slot after the skin's (1, or 2 when skinned).
        wgpu::Buffer hull;
        // The ink line's depth pass (hullDepthPass): its pipeline, and the same uniform and
        // palette bound for that pipeline's layout.
        wgpu::RenderPipeline depthPipeline;
        wgpu::BindGroup depthGroup;
        std::uint32_t indexCount = 0;
        std::uint32_t firstIndex = 0;
        Matrix4 world = Matrix4::identity();
        TransparentBlock block{};
        std::string shader;
        TransparentBlend blend = TransparentBlend::Alpha;
        int sortOrder = 0;
        float sortTie = 0.f;
        bool manualOrder = false;
        // A draw that adds, sorted by distance with those that blend (tagTransparentSorted).
        bool sorted = false;
        bool opaque = false;
        // The ink line of a mesh: that mesh's motion key (hullMotionPass).
        const void* motionObject = nullptr;
        std::uint32_t motionSlot = 0;
        // Large enough on screen to draw at half resolution (isLowFrequency), with the albedo
        // the half draw binds again; halfConsumed once halfResPass drew it.
        bool halfRes = false;
        bool halfConsumed = false;
        wgpu::TextureView albedoView;
        wgpu::Sampler albedoSampler;
        // A particle card's second texture (tagSecondTexture); the white one without it,
        // since the card's pipeline has the binding either way.
        wgpu::TextureView secondView;
        wgpu::Sampler secondSampler;
    };
    std::vector<TransparentItem> m_transparent;
    // The texture group of a particle card: its texture and sampler, the depth colour, and
    // the second texture and its sampler (particle_view.frag).
    wgpu::BindGroup particleTextureGroup(
        const wgpu::RenderPipeline& pipeline,
        const wgpu::TextureView& albedo,
        const wgpu::Sampler& albedoSampler,
        const wgpu::TextureView& second,
        const wgpu::Sampler& secondSampler);
    // The half pipeline of a draw: alpha or added, by its shader. Null keeps it full.
    wgpu::RenderPipeline halfPipelineFor(const TransparentItem& draw) const;
    // Half-resolution particles (halfResPass). The targets are half the render size: the
    // half draws, the 2x2 depths' range (RG32Float, full depths), and the lit picture for the
    // heat haze. [0] alpha, [1] added: an added draw leaves the target's alpha, so the
    // premultiplied composite adds it, as the desktop's.
    wgpu::ShaderModule m_halfMinMaxFrag;
    wgpu::ShaderModule m_halfSceneFrag;
    wgpu::ShaderModule m_halfCompositeFrag;
    wgpu::ShaderModule m_halfParticleFrag;
    wgpu::ShaderModule m_halfTransFrag;
    wgpu::ShaderModule m_halfDistortionFrag;
    wgpu::RenderPipeline m_halfMinMaxPipeline;
    wgpu::RenderPipeline m_halfScenePipeline;
    wgpu::RenderPipeline m_halfCompositePipeline;
    wgpu::RenderPipeline m_halfParticlePipe[2];
    wgpu::RenderPipeline m_halfTransPipe[2];
    wgpu::RenderPipeline m_halfDistortionPipe[2];
    wgpu::Texture m_halfColor;
    wgpu::TextureView m_halfColorView;
    wgpu::Texture m_halfMinMax;
    wgpu::TextureView m_halfMinMaxView;
    wgpu::Texture m_halfScene;
    wgpu::TextureView m_halfSceneView;
    int m_halfWidth = 0;
    int m_halfHeight = 0;
    bool m_halfLogged = false;
    bool m_transparentPending = false;
    wgpu::ShaderModule m_transVert;
    wgpu::ShaderModule m_transFrag;
    wgpu::ShaderModule m_spriteVert;
    wgpu::ShaderModule m_spriteFrag;
    wgpu::ShaderModule m_particleFrag;
    wgpu::ShaderModule m_multiplyFrag;
    // 0 alpha, 1 additive, 2 opaque, 3 multiply.
    wgpu::RenderPipeline m_transPipe[4];
    wgpu::RenderPipeline m_spritePipe[4];
    wgpu::RenderPipeline m_particlePipe[4];
    // The particle card taken away from what is behind it (TransparentBlend::Subtract).
    wgpu::RenderPipeline m_subtractPipe;
    wgpu::RenderPipeline m_multiplyPipe;
    // Heat haze (particle_distortion_view.frag): alpha and additive. It reads m_sceneGrab,
    // the lit picture copied at the start of transparentPass. Null without its shader or
    // the copy: those draws are then left out, not drawn as plain textured quads.
    wgpu::ShaderModule m_distortionFrag;
    wgpu::RenderPipeline m_distortionPipe[2];
    wgpu::Texture m_sceneGrab;
    wgpu::TextureView m_sceneGrabView;
    // Mesh effect passes. They draw the same surface the G-buffer holds, so they pass on equal depth.
    wgpu::ShaderModule m_effectVert;
    wgpu::ShaderModule m_fresnelFrag;
    wgpu::ShaderModule m_ghostFrag;
    wgpu::ShaderModule m_edgeFrag;
    wgpu::RenderPipeline m_emissivePipe;
    wgpu::RenderPipeline m_fresnelPipe;
    wgpu::RenderPipeline m_ghostPipe;
    wgpu::RenderPipeline m_edgePipe;
    // The same passes for a skinned mesh. 0 alpha, 1 additive for a transparent material.
    wgpu::ShaderModule m_effectSkinVert;
    wgpu::ShaderModule m_transSkinVert;
    wgpu::RenderPipeline m_transSkinPipe[2];
    wgpu::RenderPipeline m_emissiveSkinPipe;
    wgpu::RenderPipeline m_fresnelSkinPipe;
    wgpu::RenderPipeline m_ghostSkinPipe;
    wgpu::RenderPipeline m_edgeSkinPipe;
    // The ink line of the Soft toon style (outline_hull.glsl): the back faces of a mesh,
    // pushed out past its silhouette.
    wgpu::ShaderModule m_hullVert;
    wgpu::ShaderModule m_hullSkinVert;
    wgpu::ShaderModule m_hullFrag;
    wgpu::RenderPipeline m_hullPipe;
    wgpu::RenderPipeline m_hullSkinPipe;
    // The ink line's depth into the G-buffer's depth colour, which the depth of field reads
    // (hullDepthPass): the line's vertex stages without the flip of Y, and a fragment that
    // writes the depth.
    wgpu::ShaderModule m_hullDepthVert;
    wgpu::ShaderModule m_hullDepthSkinVert;
    wgpu::ShaderModule m_hullDepthFrag;
    wgpu::RenderPipeline m_hullDepthPipe;
    wgpu::RenderPipeline m_hullDepthSkinPipe;
    // Outline: the masked meshes, then a ring around the mask on the tonemapped picture.
    void queueOutline(
        const Mesh& mesh,
        const MeshDrawPlan& plan,
        const MeshDrawInput& input,
        const Matrix4* skinPalette,
        std::uint32_t skinCount);
    bool ensureOutlineTargets();
    void outlinePass(wgpu::CommandEncoder& encoder);
    std::vector<TransparentItem> m_outlineItems;
    wgpu::ShaderModule m_outlineFrag;
    wgpu::ShaderModule m_outlineRingFrag;
    wgpu::RenderPipeline m_outlinePipe;
    wgpu::RenderPipeline m_outlineSkinPipe;
    wgpu::RenderPipeline m_outlineRingPipe;
    wgpu::Texture m_outlineMask;
    wgpu::TextureView m_outlineMaskView;
    std::uint32_t m_outlineW = 0;
    std::uint32_t m_outlineH = 0;
    struct UiItem
    {
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        wgpu::Buffer uniform;
        wgpu::BindGroup blockGroup;
        wgpu::BindGroup textureGroup;
        std::uint32_t indexCount = 0;
        UiBlock block{};
        bool scissor = false;
        int scissorX = 0;
        int scissorY = 0;
        int scissorW = 0;
        int scissorH = 0;
    };
    std::vector<UiItem> m_ui;
    bool m_uiFxPending = false;
    wgpu::ShaderModule m_uiVert;
    wgpu::ShaderModule m_uiFrag;
    wgpu::RenderPipeline m_uiPipeline;
    struct GeometryDraw
    {
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        wgpu::Buffer uniform;
        std::uint32_t indexCount = 0;
        std::uint32_t firstIndex = 0;
        wgpu::BindGroup group;
        wgpu::BindGroup albedoGroup;
        Matrix4 world = Matrix4::identity();
        bool skinned = false;
        bool terrain = false;
        // Off-screen draws stay in the list for the cascade shadows; the G-buffer skips them.
        bool visible = true;
        // World box, for the point and spot shadow passes. Empty means unknown.
        Aabb bounds;
        // The mesh dissolve for the shadow passes: amount, style, sweep min Y, sweep height.
        float dissolve[4]{};
        wgpu::Buffer skin;
        wgpu::Buffer skinPalette;
        // The pose it is drawn with (shadowPoseKey), for the content key of its shadow tiles.
        std::uint64_t poseKey = 0;
        // A face (FaceShadowCast Pushed or Masked): it casts pushed back along each light
        // (faceShadowWorld); a masked one clips its shadow by the mask (faceShade below).
        bool facePush = false;
        // Not 0: pushed back by this much instead (drawShadowCaster). facePush is set too.
        float push = 0.f;
        // False for a mesh told not to cast (setMeshShadowCasting): no shadow pass takes it.
        bool castsShadow = true;
        // The mesh, for the content key of the shadow tiles it reaches (ShadowKeyDraw), and
        // the LOD span's fade and invert, which its shadow dithers by too.
        const Mesh* mesh = nullptr;
        float lodFade = 0.f;
        float lodInvert = 0.f;
        // Its clipped shadow (shadow_clip_view.frag), as the desktop's: an alpha cutout drops
        // what its albedo drops, and a masked face (FaceShadowCast::Masked, faceShade its
        // amount) casts in two parts, the face pushed back along the light.
        bool cutout = false;
        float alphaCutoff = 0.f;
        Texture* albedoTex = nullptr;
        float faceShade = 0.f;
        Texture* faceMaskTex = nullptr;
        // For the motion pass: the instance (MotionKey), the clip the G-buffer drew it with,
        // and its palette in m_framePoses (poseCount 0: none).
        const void* motionObject = nullptr;
        std::uint32_t motionSlot = 0;
        Matrix4 clipMvp = Matrix4::identity();
        std::uint32_t poseFirst = 0;
        std::uint32_t poseCount = 0;
        // Drawn through the batches (geometryPass): it has no uniform or group of its own.
        // tail is its block after the two matrices: the color and the five surface vectors.
        bool batched = false;
        float tail[24]{};
    };
    std::vector<GeometryDraw> m_geometry;
    // Batches. Opaque draws that differ only in where they stand are one instanced draw:
    // the G-buffer through m_batchPipeline (gbuffer_cube_batched.vert), the shadow maps
    // through the instanced shadow pipelines drawMeshInstances made. Each pass sorts what it
    // draws, writes one InstanceMatrices a draw into a buffer of the frame in that order,
    // and draws each group of neighbours with one call. It is automatic: scenes and drawMesh
    // are unchanged. Skinned meshes, terrain, cutout and face shadows stay single.
    wgpu::ShaderModule m_batchVert;
    wgpu::RenderPipeline m_batchPipeline;
    struct RecordChunk
    {
        wgpu::Buffer buffer;
        std::size_t capacity = 0;
    };
    // The record buffers, kept from frame to frame and filled from the first again each frame.
    std::vector<RecordChunk> m_recordChunks;
    std::size_t m_recordChunk = 0;
    std::size_t m_recordCursor = 0;
    // Uploads the records as one run and says where it starts. False without memory.
    bool uploadRecords(const std::vector<InstanceMatrices>& records, wgpu::Buffer& buffer, std::uint32_t& first);
    void drawBatches(wgpu::RenderPassEncoder& pass);
    std::vector<std::uint32_t> m_batchOrder;
    std::vector<InstanceMatrices> m_batchRecords;
    // drawMeshInstances of the frame, drawn in the geometry pass after the meshes.
    struct InstancedDraw
    {
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        wgpu::Buffer uniform;
        wgpu::Buffer instances;
        wgpu::Buffer indirect;
        std::uint64_t indirectOffset = 0;
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t firstRecord = 1;
        std::uint32_t count = 0;
        wgpu::BindGroup group;
        wgpu::BindGroup albedoGroup;
        // With a pose: the mesh's joints and weights, and the palette the group binds.
        wgpu::Buffer skin;
        wgpu::Buffer palette;
        bool castShadows = false;
        // InstancedMeshDraw::stillKey.
        std::uint64_t stillKey = 0;
    };
    std::vector<InstancedDraw> m_instanced;
    // The same runs into the shadow maps: the instanced forms of the four shadow pipelines.
    wgpu::ShaderModule m_shadowCopyVert;
    wgpu::ShaderModule m_shadowSkinCopyVert;
    wgpu::RenderPipeline m_shadowCopyPipeline;
    wgpu::RenderPipeline m_shadowCopyPointPipeline;
    wgpu::RenderPipeline m_shadowSkinCopyPipeline;
    wgpu::RenderPipeline m_shadowSkinCopyPointPipeline;
    wgpu::RenderPipeline m_instancedPipeline;
    wgpu::ShaderModule m_instancedVert;
    wgpu::RenderPipeline m_instancedSkinPipeline;
    wgpu::ShaderModule m_instancedSkinVert;
    WebGpuCompute m_compute;
    struct ShadowDraw
    {
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        wgpu::Buffer uniform;
        wgpu::BindGroup group;
        std::uint32_t indexCount = 0;
        std::uint32_t firstIndex = 0;
        bool skinned = false;
        bool point = false;
        // Through the clipped pipeline, its albedo and face mask in group 1.
        bool clip = false;
        wgpu::BindGroup clipGroup;
        wgpu::Buffer skin;
    };
    struct ShadowKeyDraw;
    // One caster into one map: faceClip is the map's matrix, light the light it is drawn for,
    // which a face is pushed back along and a point light's distance is measured from. pushed:
    // the caster is pushed back along the light; clip: through the clipped pipeline.
    bool queueShadowDraw(
        const GeometryDraw& draw,
        const ShadowKeyDraw& key,
        const Matrix4& faceClip,
        const LightData& light,
        bool pushed,
        bool clip,
        ShadowDraw& item);
    // The maps shadowPass draws this frame: each tile and its casters.
    // A run of copies into one tile: its block for that map, and which run.
    struct ShadowCopies
    {
        wgpu::Buffer uniform;
        wgpu::BindGroup group;
        std::size_t source = 0;
    };
    // Casters of one tile drawn together: count records from firstInstance on.
    struct ShadowBatch
    {
        wgpu::BindGroup group;
        wgpu::Buffer vertices;
        wgpu::Buffer indices;
        std::uint32_t indexCount = 0;
        std::uint32_t firstIndex = 0;
        std::uint32_t firstInstance = 0;
        std::uint32_t count = 0;
    };
    // A granular liquid cast into a tile (liquid_shadow.glsl): its block and grid, and the
    // pixels of the atlas its box covers.
    struct ShadowHeap
    {
        wgpu::BindGroup group;
        LiquidShadowBlock block;
        LiquidShadowRect rect;
        std::size_t source = 0;
    };
    struct ShadowTileWork
    {
        ShadowTile tile;
        bool point = false;
        std::vector<ShadowDraw> draws;
        std::vector<ShadowCopies> copies;
        std::vector<ShadowBatch> batches;
        wgpu::Buffer batchRecords;
        std::vector<ShadowHeap> heaps;
    };
    std::vector<ShadowTileWork> m_shadowWork;
    // A caster of the frame and what it adds to the content key of a tile (shadowHashCaster):
    // one for each G-buffer draw, two for a masked face, as the desktop's shadow draws.
    // source is its draw in m_geometry.
    struct ShadowKeyDraw
    {
        std::uint32_t source = 0;
        const Mesh* mesh = nullptr;
        Matrix4 world = Matrix4::identity();
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        bool cutout = false;
        float alphaCutoff = 0.f;
        Texture* albedo = nullptr;
        float faceShade = 0.f;
        Texture* faceMask = nullptr;
        bool facePush = false;
        float push = 0.f;
        std::uint32_t skinOffset = 0;
        // The pose a skinned draw casts with (shadowPoseKey), for its content key.
        std::uint64_t poseKey = 0;
        Aabb bounds;
    };
    std::vector<ShadowKeyDraw> m_shadowKeyDraws;
    std::vector<std::uint64_t> m_shadowCasterKeys;
    Matrix4 m_view = Matrix4::identity();
    Matrix4 m_projection = Matrix4::identity();
    Frustum m_frustum;
    bool m_hasFrustum = false;
    wgpu::Texture m_albedo;
    wgpu::TextureView m_albedoView;
    wgpu::Texture m_normal;
    wgpu::TextureView m_normalView;
    wgpu::Texture m_depth;
    wgpu::TextureView m_depthView;
    // Transparent draws use vulkanClip, one Y from the screenClip G-buffer.
    // This copy stores that depth on the flipped row so the test matches the
    // pixel the tonemap shows. Browser and desktop alike (see screenClip).
    wgpu::Texture m_depthMirror;
    wgpu::TextureView m_depthMirrorView;
    wgpu::ShaderModule m_depthMirrorShader;
    wgpu::RenderPipeline m_depthMirrorPipeline;
    bool m_depthMirrorLogged = false;
    wgpu::Texture m_depthColor;
    wgpu::TextureView m_depthColorView;
    wgpu::ShaderModule m_geometryVert;
    wgpu::ShaderModule m_geometryFrag;
    wgpu::RenderPipeline m_geometryPipeline;
    wgpu::ShaderModule m_terrainVert;
    wgpu::ShaderModule m_terrainFrag;
    wgpu::RenderPipeline m_terrainPipeline;
    bool m_terrainMissingLogged = false;
    wgpu::ShaderModule m_skinVert;
    wgpu::RenderPipeline m_skinPipeline;
    struct DecalItem
    {
        Matrix4 world = Matrix4::identity();
        Aabb local;
        vector3 color{1.f, 1.f, 1.f};
        Texture* albedo = nullptr;
        Texture* normal = nullptr;
    };
    std::vector<DecalItem> m_decals;
    std::vector<wgpu::Buffer> m_decalBuffers;
    std::vector<wgpu::BindGroup> m_decalGroups;
    wgpu::Buffer m_decalFrame;
    wgpu::ShaderModule m_decalVert;
    wgpu::ShaderModule m_decalFrag;
    wgpu::ShaderModule m_decalNormalFrag;
    wgpu::RenderPipeline m_decalPipeline;
    wgpu::RenderPipeline m_decalNormalPipeline;
    wgpu::Texture m_decalWhite;
    wgpu::TextureView m_decalWhiteView;
    std::unique_ptr<Texture, EngineTextureDelete> m_white;
    std::unique_ptr<WebGpuTexture> m_skyBlankCube;
    wgpu::Sampler m_skyCubeSampler;
    wgpu::Texture m_decalNormalCopy;
    wgpu::TextureView m_decalNormalCopyView;
    bool m_decalMissingLogged = false;
    wgpu::ShaderModule m_debugVert;
    wgpu::ShaderModule m_debugFrag;
    wgpu::RenderPipeline m_debugPipeline;
    wgpu::BindGroup m_debugGroup;
    wgpu::Texture m_hdr;
    wgpu::TextureView m_hdrView;
    wgpu::ShaderModule m_lightVert;
    wgpu::ShaderModule m_lightFrag;
    wgpu::RenderPipeline m_lightPipeline;
    wgpu::ShaderModule m_styleFrag[kVisualStyleCount];
    wgpu::RenderPipeline m_stylePipeline[kVisualStyleCount];
    wgpu::BindGroup m_lightGroup;
    wgpu::Buffer m_lightUniform;
    wgpu::ShaderModule m_tonemapVert;
    wgpu::ShaderModule m_tonemapFrag;
    wgpu::RenderPipeline m_tonemapPipeline;
    wgpu::BindGroup m_tonemapGroup;
    // The spatial anti-aliasing of the desktop's SMAA (smaa_view.frag, smaa_blend.glsl):
    // the tonemap writes m_aaSource, this pass reads it into the offscreen picture, before
    // the outline ring and the UI. Without the pipeline the tonemap writes the picture.
    wgpu::ShaderModule m_smaaFrag;
    wgpu::RenderPipeline m_smaaPipeline;
    wgpu::Texture m_aaSource;
    wgpu::TextureView m_aaSourceView;
    // Motion vectors (motionPass): [0] writes red and green, [1] all four.
    wgpu::ShaderModule m_motionVert;
    wgpu::ShaderModule m_motionSkinVert;
    wgpu::ShaderModule m_motionFrag;
    wgpu::RenderPipeline m_motionPipe[2];
    wgpu::RenderPipeline m_motionSkinPipe[2];
    // RGBA16F, the size of the G-buffer and with its top row first.
    wgpu::Texture m_motion;
    wgpu::TextureView m_motionView;
    bool m_motionDrawn = false;
    // The motion blur (motionBlurPass). m_motionShutter: some mesh's world matrix changed.
    wgpu::ShaderModule m_motionBlurFrag;
    wgpu::RenderPipeline m_motionBlurPipeline;
    wgpu::Texture m_blur;
    wgpu::TextureView m_blurView;
    bool m_blurDrawn = false;
    bool m_motionShutter = false;
    // The picture the depth of field's bind group (m_dofGroup) reads.
    wgpu::TextureView m_dofSource;
    // The ink line's motion (hullMotionPass): [0] red and green, [1] all four. m_hullMotion
    // holds, for each instance that moved this frame, what its hull is drawn with.
    wgpu::ShaderModule m_motionHullVert;
    wgpu::ShaderModule m_motionHullSkinVert;
    wgpu::ShaderModule m_motionHullFrag;
    wgpu::RenderPipeline m_motionHullPipe[2];
    wgpu::RenderPipeline m_motionHullSkinPipe[2];
    struct HullMotion
    {
        Matrix4 prevMvp = Matrix4::identity();
        wgpu::Buffer prevPalette;
        bool shutter = false;
    };
    std::unordered_map<MotionKey, HullMotion, MotionKeyHash> m_hullMotion;
    // The mesh whose overlay passes are being queued (queueSurfacePlan): its ink line takes
    // its motion key.
    const void* m_overlayMotionObject = nullptr;
    // The plan whose overlay passes are being queued, for the LOD span a pass draws.
    const MeshDrawPlan* m_overlayPlan = nullptr;
    std::uint32_t m_overlayMotionSlot = 0;
    // One mesh the motion pass draws: its G-buffer draw, the clip it had a frame ago (with
    // this frame's jitter on it, so the two differ by the motion alone), the palette it had
    // then (null: this frame's), and whether blue and alpha take it too.
    struct MotionItem
    {
        std::size_t draw = 0;
        Matrix4 prevMvp = Matrix4::identity();
        wgpu::Buffer prevPalette;
        bool shutter = false;
    };
    std::vector<MotionItem> m_motionItems;
    // This frame's palettes, which the G-buffer draws index (GeometryDraw::poseFirst).
    std::vector<Matrix4> m_framePoses;
    // The last frame presented: each instance's world matrix and pose, and the camera.
    std::unordered_map<MotionKey, Matrix4, MotionKeyHash> m_presentedWorld;
    MotionPoses m_presentedPoses;
    Matrix4 m_presentedViewProj = Matrix4::identity();
    bool m_presentedValid = false;
    std::uint64_t m_motionStamp = 0;
    // The camera without the jitter, in the Vulkan clip the light pass rebuilds positions
    // with, and this frame's jitter in normalised device space.
    Matrix4 m_viewProjPlain = Matrix4::identity();
    Matrix4 m_invViewProjPlain = Matrix4::identity();
    float m_taaJitterNdc[2]{};
    std::uint32_t m_taaFrame = 0;
    bool m_taaBroken = false;
    bool m_taaDrewLast = false;
    // Temporal anti-aliasing's history, RGBA16F, written in turn.
    wgpu::Texture m_taaHistory[2];
    wgpu::TextureView m_taaHistoryView[2];
    int m_taaWrite = 0;
    bool m_taaValid = false;
    Matrix4 m_taaPrevViewProj = Matrix4::identity();
    // The one-frame resolve's: two SMAA frames, written in turn.
    wgpu::Texture m_temporalHistory[2];
    wgpu::TextureView m_temporalHistoryView[2];
    int m_temporalWrite = 0;
    bool m_temporalValid = false;
    Matrix4 m_temporalPrevViewProj = Matrix4::identity();
    int m_temporalWidth = 0;
    int m_temporalHeight = 0;
    wgpu::ShaderModule m_temporalFrag;
    wgpu::ShaderModule m_taaResolveFrag;
    wgpu::ShaderModule m_taaPresentFrag;
    wgpu::RenderPipeline m_temporalPipeline;
    wgpu::RenderPipeline m_taaResolvePipeline;
    wgpu::RenderPipeline m_taaPresentPipeline;
    wgpu::Buffer m_temporalUniform;
    wgpu::Texture m_gradeLut;
    wgpu::TextureView m_gradeView;
    // The neutral strip: the scene grade's first table when it has only a second one
    // (Render/SceneGrade.h).
    wgpu::Texture m_neutralGrade;
    wgpu::TextureView m_neutralGradeView;
    wgpu::Buffer m_gradeUniform;
    bool m_gradeMissingLogged = false;
    // 1 when the engine's own table was made.
    float m_gradeOn = 0.f;
    // The depth of field's target, the size of the lit picture, and whether this frame
    // drew into it.
    wgpu::Texture m_dof;
    wgpu::TextureView m_dofView;
    wgpu::ShaderModule m_dofFrag;
    wgpu::RenderPipeline m_dofPipeline;
    wgpu::BindGroup m_dofGroup;
    wgpu::Buffer m_dofUniform;
    bool m_dofDrawn = false;
    bool m_dofMissingLogged = false;
    wgpu::ShaderModule m_bloomVert;
    wgpu::ShaderModule m_bloomPreFrag;
    wgpu::ShaderModule m_bloomDownFrag;
    wgpu::ShaderModule m_bloomUpFrag;
    wgpu::ShaderModule m_bloomCombineFrag;
    wgpu::RenderPipeline m_bloomPrefilter;
    wgpu::RenderPipeline m_bloomDown;
    wgpu::RenderPipeline m_bloomUp;
    wgpu::RenderPipeline m_bloomCombine;
    wgpu::Texture m_bloomTex[bloom::kLevels];
    wgpu::TextureView m_bloomView[bloom::kLevels];
    int m_bloomW[bloom::kLevels]{};
    int m_bloomH[bloom::kLevels]{};
    std::vector<wgpu::Buffer> m_bloomUniforms;
    std::vector<wgpu::BindGroup> m_bloomGroups;
    bool m_bloomPipelineLogged = false;
    bool m_bloomTargetLogged = false;
    vector3 m_cameraPos{0.f, 0.f, 0.f};
    // m_ambient and m_visualStyle sit after FramePassList. noteAmbient and
    // noteVisualStyle write these copies. The base members stay unread here.
    vector3 m_lightAmbient{0.08f, 0.08f, 0.08f};
    VisualStyleId m_notedStyle = VisualStyleId::Default;
    // Same reason: noteSky writes this copy.
    SkySettings m_lightSky{};
    SceneLightFrame m_sceneLights{};
    // The scene's fog of this frame (Fog.h), made in setLights.
    FogBlock m_frameFog{};
    // The frame lights again, for the clusters and the local shadows, and the texture that
    // carries the clustered grid to the lighting pass.
    std::vector<LightData> m_tileLights;
    std::vector<std::uint32_t> m_clusterWords;
    LightClusterScratch m_clusterScratch;
    wgpu::Texture m_lightTiles;
    wgpu::TextureView m_lightTilesView;
    bool uploadLightClusters(const Matrix4& view, const Matrix4& proj);
    // The light of the sun's contact shadow (screenMasksPass): the first directional that casts.
    LightData m_cascadeLight{};
    bool m_cascadeLightValid = false;
    // The shadow slot of each frame light (assignShadowCubeSlots), -1 for none.
    int m_shadowSlot[kMaxLights]{};
    // The map of the scene sky's occluder (Sky.h): its index in the atlas and its matrix, -1
    // while it has no tile.
    int m_skyOccluderMap = -1;
    Matrix4 m_skyOccluderMatrix = Matrix4::identity();
    // noteScreenOcclusion: 0 off, 1 SSAO, 2 HBAO, 3 GTAO; cavity; contact.
    int m_screenAoMode = 0;
    bool m_screenCavity = false;
    bool m_screenContact = false;
    // The screen masks the light pass reads (kScreenMasksBinding), and whether they hold 1s.
    wgpu::Texture m_screenMasks;
    wgpu::TextureView m_screenMasksView;
    bool m_screenMasksWhite = false;
    wgpu::ShaderModule m_masksFrag;
    wgpu::RenderPipeline m_masksPipeline;
    wgpu::Buffer m_masksUniform;
    // GTAO's bent normal, encoded, 0 elsewhere (the masks pass's second target).
    wgpu::Texture m_bentNormal;
    wgpu::TextureView m_bentNormalView;
    // Disney's passes after its light (disneyAfterLight). m_skinQueued: a gbuffer_skin mesh is
    // on screen this frame. The indirect light's irradiance is half the render size; its
    // previous bounce is copied out (m_indirectHistory) before the next one is traced, and each
    // bounce has its block, since a buffer written twice in a frame holds the last write.
    wgpu::ShaderModule m_skinScatterFrag;
    wgpu::RenderPipeline m_skinScatterPipeline;
    wgpu::ShaderModule m_liquidFrag;
    wgpu::RenderPipeline m_liquidPipeline;
    std::vector<LiquidSurfaceDraw> m_liquidDraws;
    // Virtualized geometry (VirtualGeometry.h), drawn into the G-buffer after the meshes: the
    // clusters with large triangles by the rasterizer (virtual_hw_view), the others as pixels
    // of what the compute programs rasterized (virtual_resolve_view).
    wgpu::ShaderModule m_virtualVert;
    wgpu::ShaderModule m_virtualFrag;
    wgpu::ShaderModule m_virtualResolveFrag;
    wgpu::RenderPipeline m_virtualHardwarePipeline;
    wgpu::RenderPipeline m_virtualResolvePipeline;
    VirtualGeometryDraw m_virtualDraw;
    std::vector<VirtualGeometryMaterial> m_virtualMaterials;
    bool m_virtualPending = false;
    // This frame's geometryPass stops after its meshes to hand their depths to the virtual
    // geometry (VirtualGeometryDraw::sceneDepth).
    bool m_sceneDepthSplit = false;
    // Its motion vectors (virtual_motion_body.glsl), in the motion pass: the rasterizer's
    // clusters again, and the pixels of the others. m_virtualDrawn: this frame's G-buffer
    // has virtual geometry in it.
    wgpu::ShaderModule m_virtualMotionVert;
    wgpu::ShaderModule m_virtualMotionFrag;
    wgpu::ShaderModule m_virtualMotionPixelFrag;
    wgpu::RenderPipeline m_virtualMotionHardwarePipeline;
    wgpu::RenderPipeline m_virtualMotionPipeline;
    bool m_virtualDrawn = false;
    // The highlights and the dissolves' edges of the virtual geometry, added to the lit
    // picture in the transparent pass, and its outlines, into the outline's mask
    // (virtual_overlay_body.glsl): the rasterizer's clusters again.
    wgpu::ShaderModule m_virtualOverlayVert;
    wgpu::ShaderModule m_virtualOverlayFrag;
    wgpu::RenderPipeline m_virtualOverlayPipeline;
    wgpu::RenderPipeline m_virtualMaskPipeline;
    // The two pipelines that draw clusters into the G-buffer and the motion target, with no
    // side left out, for the materials with two sides (Material::doubleSided). Where one is
    // missing the far side is left out. The highlights and the outline's mask are drawn on
    // the side that faces the view alone, whatever the material, as a mesh's are.
    wgpu::RenderPipeline m_virtualHardwareTwoSidedPipeline;
    wgpu::RenderPipeline m_virtualMotionHardwareTwoSidedPipeline;
    // Some material of the frame's virtual geometry has two sides.
    bool m_virtualTwoSided = false;
    void drawVirtualOverlay(wgpu::RenderPassEncoder& pass, bool mask);
    // The drawMesh being made is drawShadowCaster's.
    bool m_shadowOnlyNext = false;
    float m_shadowPushNext = 0.f;
    // setMeshShadowCasting(false): the drawMesh being made is left out of the shadow maps.
    bool m_noShadowNext = false;
    void createVirtualPipelines();
    void drawVirtual(wgpu::RenderPassEncoder& pass);
    void drawVirtualMotion(wgpu::RenderPassEncoder& pass);
    // One block for each surface of a frame: a buffer written twice in a frame holds the last write.
    std::vector<wgpu::Buffer> m_liquidUniforms;
    bool m_skinQueued = false;
    wgpu::ShaderModule m_indirectTraceFrag;
    wgpu::ShaderModule m_indirectApplyFrag;
    wgpu::RenderPipeline m_indirectTracePipeline;
    wgpu::RenderPipeline m_indirectApplyPipeline;
    wgpu::Texture m_indirect;
    wgpu::TextureView m_indirectView;
    wgpu::Texture m_indirectHistory;
    wgpu::TextureView m_indirectHistoryView;
    int m_indirectWidth = 0;
    int m_indirectHeight = 0;
    wgpu::Buffer m_indirectUniform[kIndirectBounceMax];
    wgpu::ShaderModule m_reflectFrag;
    wgpu::RenderPipeline m_reflectPipeline;
    wgpu::Buffer m_reflectUniform;
    wgpu::ShaderModule m_distanceFogFrag;
    wgpu::RenderPipeline m_distanceFogPipeline;
    // The light shafts: the march into a half-size picture (rgb the light, a each ray's
    // length) and the upsample onto the lit picture, with the shafts block.
    wgpu::ShaderModule m_shaftsFrag;
    wgpu::ShaderModule m_shaftsApplyFrag;
    wgpu::RenderPipeline m_shaftsPipeline;
    wgpu::RenderPipeline m_shaftsApplyPipeline;
    wgpu::Texture m_shafts;
    wgpu::TextureView m_shaftsView;
    // The fog's own picture, the march's second (light_shafts.glsl): what the transparent
    // draws and the liquids read for their share of the fog's shade and of the lamps' light
    // in it. Asked: this frame's fog block says there is one, which the draws are queued
    // with before the march runs. Dirty: a march wrote it and nothing has cleared it since.
    wgpu::Texture m_shaftsFog;
    wgpu::TextureView m_shaftsFogView;
    bool m_fogPictureAsked = false;
    bool m_shaftsFogDirty = false;
    // The picture a draw binds: the fog's own, or with none the white texture's, never read.
    wgpu::TextureView fogPictureView();
    int m_shaftsWidth = 0;
    int m_shaftsHeight = 0;
    wgpu::Buffer m_shaftsUniform;
    bool m_shaftsLogged = false;
    bool m_disneyLogged = false;
    // The shadow atlas (Render/ShadowAtlas.h), the desktop's: every map of the frame is a tile
    // of one Depth32Float image of 8192 by 4096, which the light pass reads through a compare
    // sampler with a linear filter (m_shadowCompare). m_shadowAtlasDrawn: drawn into since it
    // was made, so a tile may hold what it had.
    wgpu::Texture m_shadowAtlasTexture;
    wgpu::TextureView m_shadowAtlasView;
    wgpu::Sampler m_shadowCompare;
    ShadowAtlas m_shadowAtlas;
    bool m_shadowAtlasDrawn = false;
    unsigned m_shadowFrame = 0;
    // shadowPass ran this frame and wrote the tiles of m_sceneLights.
    bool m_shadowsThisFrame = false;
    // The casters' pipelines, depth only with the desktop's raster bias, and a point light's,
    // which writes the distance to the light. The clear of a tile: a full-tile triangle at
    // depth 1, since a pass clears the whole image.
    wgpu::ShaderModule m_shadowVert;
    wgpu::ShaderModule m_shadowFrag;
    wgpu::ShaderModule m_shadowPointFrag;
    wgpu::ShaderModule m_shadowClearFrag;
    wgpu::RenderPipeline m_shadowPipeline;
    wgpu::RenderPipeline m_shadowPointPipeline;
    wgpu::RenderPipeline m_shadowClearPipeline;
    wgpu::ShaderModule m_shadowHeapFrag;
    wgpu::RenderPipeline m_shadowHeapPipeline;
    std::vector<ShadowHeap> m_shadowHeaps;
    wgpu::ShaderModule m_shadowSkinVert;
    wgpu::RenderPipeline m_shadowSkinPipeline;
    wgpu::RenderPipeline m_shadowSkinPointPipeline;
    // The clipped casters (shadow_clip_view.frag): cutouts and masked faces, not for a point
    // light, as on the desktop.
    wgpu::ShaderModule m_shadowClipFrag;
    wgpu::RenderPipeline m_shadowClipPipeline;
    wgpu::RenderPipeline m_shadowSkinClipPipeline;
    // Occlusion culling (Occlusion.h), as the desktop's. drawMesh asks for every opaque mesh in
    // view (m_occlusionRequests) and leaves out one a recent query found hidden (m_occlusion).
    // The geometry pass then draws each box against the scene's depth inside an occlusion
    // query (occlusion_box_view.vert, its box from a storage buffer by the instance index); the
    // counts are resolved into a buffer of a ring of three, mapped without a wait after the
    // frame is submitted, and read at the start of a later frame. The callback writes only the
    // slot's state, which it shares, so one that comes late finds nothing of the renderer.
    struct OcclusionRequest
    {
        OcclusionKey key;
        Aabb bounds;
    };
    struct OcclusionReadback
    {
        wgpu::Buffer buffer;
        std::vector<OcclusionKey> keys;
        std::vector<Aabb> boxes;
        vector3 cameraPos{};
        vector3 cameraAxis{};
        std::uint32_t count = 0;
        // Copied this frame, mapping not yet asked for; asked for; mapped; failed.
        bool copied = false;
        bool pending = false;
        bool mapped = false;
        bool failed = false;
    };
    std::vector<OcclusionRequest> m_occlusionRequests;
    std::vector<std::shared_ptr<OcclusionReadback>> m_occlusionRing;
    OcclusionResults m_occlusion;
    wgpu::QuerySet m_occlusionQueries;
    wgpu::Buffer m_occlusionResolve;
    wgpu::Buffer m_occlusionBoxes;
    wgpu::Buffer m_occlusionView;
    wgpu::BindGroup m_occlusionGroup;
    wgpu::ShaderModule m_occlusionVert;
    wgpu::ShaderModule m_occlusionFrag;
    wgpu::RenderPipeline m_occlusionPipeline;
    bool m_occlusionLogged = false;
    void createOcclusionPipeline();
    bool occlusionHides(const OcclusionKey& key, const Aabb& worldBounds) const;
    // At the start of a frame: the counts of every slot that has been mapped.
    void collectOcclusionResults();
    // The ring slot this frame's queries go into, or null; the geometry pass's draws of the
    // boxes, at its end; and after the submit, the slot's mapping.
    OcclusionReadback* m_occlusionSlot = nullptr;
    OcclusionReadback* beginOcclusionQueries();
    void issueOcclusionQueries(wgpu::RenderPassEncoder& renderPass);
    void resolveOcclusionQueries(wgpu::CommandEncoder& encoder);
    void requestOcclusionReadback();
    // GPU time of the frame by bucket (FrameStats). Each render pass of the frame encoder
    // writes a timestamp where it begins and where it ends, and the times come back mapped a
    // few frames later, as the occlusion counts do. Without timestamp-query on the adapter
    // the buckets stay at 0.
    enum class GpuBucket : std::uint8_t
    {
        Geometry,
        Shadow,
        Light,
        Bloom,
        Post,
        Count,
    };
    static constexpr std::uint32_t kGpuStampPasses = 128;
    struct GpuStampReadback
    {
        wgpu::Buffer buffer;
        GpuBucket buckets[kGpuStampPasses]{};
        std::uint32_t count = 0;
        // As OcclusionReadback.
        bool copied = false;
        bool pending = false;
        bool mapped = false;
        bool failed = false;
    };
    bool m_gpuStamps = false;
    bool m_gpuStampsTried = false;
    wgpu::QuerySet m_gpuStampQueries;
    wgpu::Buffer m_gpuStampResolve;
    std::vector<std::shared_ptr<GpuStampReadback>> m_gpuStampRing;
    GpuStampReadback* m_gpuStampSlot = nullptr;
    float m_gpuMs[static_cast<int>(GpuBucket::Count)]{};
    void createGpuStamps();
    // At the start of a frame: the times that came back, and the slot this frame writes.
    void collectGpuStampResults();
    wgpu::RenderPassEncoder beginPass(
        wgpu::CommandEncoder& encoder,
        const wgpu::RenderPassDescriptor& pass,
        GpuBucket bucket);
    void resolveGpuStamps(wgpu::CommandEncoder& encoder);
    void requestGpuStampReadback();
    bool m_packNormals = false;
    wgpu::Buffer m_readback;
    wgpu::TextureFormat m_format = wgpu::TextureFormat::Undefined;
    wgpu::PresentMode m_presentMode = wgpu::PresentMode::Fifo;
    std::uint64_t m_readbackSize = 0;
    std::vector<std::uint8_t> m_pixels;
    int m_width = 0;
    int m_height = 0;
    // The size the scene is drawn at (fitRenderSize): the picture's, or under temporal
    // anti-aliasing the project's render scale of it, which the resolve brings up.
    int m_renderWidth = 0;
    int m_renderHeight = 0;
    bool m_ready = false;
    bool m_copySwapchain = false;
    bool m_frameOpen = false;
    bool m_haveFrame = false;
    bool m_pixelsReady = false;
    bool m_readbackEveryFrame = false;
    struct FogResource
    {
        wgpu::Texture field;
        wgpu::TextureView fieldView;
        wgpu::Texture columnLight;
        wgpu::TextureView columnLightView;
        wgpu::Texture columnOpacity;
        wgpu::TextureView columnOpacityView;
        wgpu::Buffer uniform;
        int fieldWidth = 0;
        int fieldHeight = 0;
        int columnWidth = 0;
        int columnHeight = 0;
        std::uint32_t version = 0;
        bool written = false;
        std::uint64_t lastFrame = 0;
    };
    struct FogQueued
    {
        ReactiveFogDraw params;
        Matrix4 world;
        std::uint64_t fogId = 0;
    };
    std::unordered_map<std::uint64_t, FogResource> m_fogs;
    std::vector<FogQueued> m_fogDraws;
    std::vector<std::uint8_t> m_fogUpload;
    std::uint64_t m_fogFrame = 0;
    wgpu::BindGroupLayout m_fogSceneLayout;
    wgpu::BindGroupLayout m_fogColumnLayout;
    wgpu::BindGroupLayout m_fogLayerLayout;
    wgpu::BindGroupLayout m_fogCompositeLayout;
    wgpu::RenderPipeline m_fogColumnPipeline;
    wgpu::RenderPipeline m_fogLayerPipeline;
    wgpu::RenderPipeline m_fogCompositePipeline;
    wgpu::Buffer m_fogGridVertices;
    wgpu::Buffer m_fogGridIndices;
    std::uint32_t m_fogGridIndexCount = 0;
    wgpu::Texture m_fogHalf;
    wgpu::TextureView m_fogHalfView;
    int m_fogHalfWidth = 0;
    int m_fogHalfHeight = 0;
    // One frame read back for the debug screenshot: armed, then ready after endFrame.
    bool m_captureArmed = false;
    bool m_captureReady = false;
    // That frame as the canvas shows it: see readPresentedCapture.
    std::vector<std::uint8_t> m_capturePixels;
    // The frame being drawn is captured and not put on the canvas (requestHiddenCapture).
    bool m_hiddenFrame = false;
    // Or it goes into a texture (requestHiddenFrameInto): the texture, and the pass that
    // brings the offscreen picture to its size.
    Texture* m_frameTarget = nullptr;
    wgpu::ShaderModule m_frameTargetShader;
    wgpu::RenderPipeline m_frameTargetPipeline;
    bool m_frameTargetBroken = false;
    bool createFrameTargetPipeline();
    void drawOffscreenInto(wgpu::CommandEncoder& encoder, Texture& target);
#if defined(__EMSCRIPTEN__)
    // The browser cannot wait for the GPU: the frame is copied to a buffer that is mapped
    // some frames later, and readPresentedCapture takes it from there.
    struct CaptureReadback
    {
        wgpu::Buffer buffer;
        std::uint64_t size = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t bytesPerRow = 0;
        bool mapped = false;
        bool failed = false;
    };
    std::shared_ptr<CaptureReadback> m_captureReadback;
    void copyCaptureAsync(wgpu::CommandEncoder& encoder);
    void requestCaptureMap();
    void collectCaptureAsync();
#endif
};

std::vector<WebGpuRenderSystem*> g_live;

WebGpuRenderSystem* findLive(RenderSystem* system)
{
    for (WebGpuRenderSystem* live : g_live)
    {
        if (static_cast<RenderSystem*>(live) == system)
        {
            return live;
        }
    }
    return nullptr;
}

WebGpuRenderSystem::WebGpuRenderSystem()
{
    // This DLL builds with _ITERATOR_DEBUG_LEVEL=0 for Dawn; the engine may not. Engine code
    // writes the base members, so both must agree on the base layout.
    if (RenderSystem::engineLayoutSize() != sizeof(RenderSystem))
    {
        logError(
            "WebGPU renderer: RenderSystem layout differs from the engine (%zu vs %zu bytes). "
            "A base member changes size with the build settings; this renderer will corrupt memory.",
            RenderSystem::engineLayoutSize(),
            sizeof(RenderSystem));
    }
    g_live.push_back(this);
}

WebGpuRenderSystem::~WebGpuRenderSystem()
{
    shutdown();
    g_live.erase(std::remove(g_live.begin(), g_live.end(), this), g_live.end());
}

void WebGpuRenderSystem::releaseFrame()
{
    m_frameView = nullptr;
    m_frameTexture = nullptr;
    m_frameOpen = false;
}

bool WebGpuRenderSystem::configureSurface(int width, int height)
{
    if (!m_surface || !m_device || width <= 0 || height <= 0)
    {
        return false;
    }
    // GetCapabilities faults the second time on this Dawn build. The first
    // successful query is reused for later resizes.
    if (!m_ready)
    {
        wgpu::SurfaceCapabilities caps;
        if (m_surface.GetCapabilities(m_adapter, &caps) != wgpu::Status::Success || caps.formatCount == 0)
        {
            logError("WebGPU surface reported no formats");
            return false;
        }

        m_format = caps.formats[0];
        for (std::size_t i = 0; i < caps.formatCount; ++i)
        {
            const wgpu::TextureFormat candidate = caps.formats[i];
            if (candidate == wgpu::TextureFormat::BGRA8Unorm || candidate == wgpu::TextureFormat::RGBA8Unorm)
            {
                m_format = candidate;
                break;
            }
        }

        m_presentMode = wgpu::PresentMode::Fifo;
        bool fifo = false;
        for (std::size_t i = 0; i < caps.presentModeCount; ++i)
        {
            if (caps.presentModes[i] == wgpu::PresentMode::Fifo)
            {
                fifo = true;
            }
        }
        if (!fifo && caps.presentModeCount > 0)
        {
            m_presentMode = caps.presentModes[0];
        }
        m_copySwapchain = hasUsage(caps.usages, wgpu::TextureUsage::CopySrc);
    }

    wgpu::SurfaceConfiguration config;
    config.device = m_device;
    config.format = m_format;
    config.usage = wgpu::TextureUsage::RenderAttachment;
    if (m_copySwapchain)
    {
        config.usage = config.usage | wgpu::TextureUsage::CopySrc;
    }
    config.width = static_cast<std::uint32_t>(width);
    config.height = static_cast<std::uint32_t>(height);
    config.presentMode = m_presentMode;
    config.alphaMode = wgpu::CompositeAlphaMode::Auto;
    m_surface.Configure(&config);
    if (!recreateOffscreen(width, height))
    {
        return false;
    }
    m_ready = true;
    return true;
}

bool WebGpuRenderSystem::recreateOffscreen(int width, int height)
{
    // Readback always uses this target. A D3D12 swapchain copy can miss the clear.
    // Drop the view first so the texture is the last reference. The kept bind groups hold
    // views of the old targets: they go too.
    dropCachedGroups();
    m_offscreenView = nullptr;
    m_offscreen = nullptr;
    wgpu::TextureDescriptor offscreen;
    offscreen.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc |
                      wgpu::TextureUsage::TextureBinding;
    offscreen.dimension = wgpu::TextureDimension::e2D;
    offscreen.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    offscreen.format = wgpu::TextureFormat::RGBA8Unorm;
    offscreen.mipLevelCount = 1;
    offscreen.sampleCount = 1;
    m_offscreen = m_device.CreateTexture(&offscreen);
    if (!m_offscreen)
    {
        return false;
    }
    m_offscreenView = m_offscreen.CreateView();
    m_width = width;
    m_height = height;
    if (m_readback && m_readback.GetMapState() == wgpu::BufferMapState::Mapped)
    {
        m_readback.Unmap();
    }
    m_readback = nullptr;
    m_readbackSize = 0;
    m_pixelsReady = false;
    // The scene's targets, at the render size.
    m_renderWidth = 0;
    m_renderHeight = 0;
    fitRenderSize();
    return true;
}

float WebGpuRenderSystem::activeRenderScale() const
{
    // Only temporal anti-aliasing brings a smaller frame up to the picture.
    return antiAliasing() == AntiAliasing::Taa && !m_taaBroken && m_taaResolvePipeline && m_taaPresentPipeline
        ? renderScale()
        : 1.f;
}

void WebGpuRenderSystem::fitRenderSize()
{
    if (!m_device || m_width <= 0 || m_height <= 0)
    {
        return;
    }
    int width = m_width;
    int height = m_height;
    scaledRenderSize(m_width, m_height, activeRenderScale(), width, height);
    if (width == m_renderWidth && height == m_renderHeight)
    {
        return;
    }
    m_renderWidth = width;
    m_renderHeight = height;
    // What the tonemap writes when the anti-aliasing runs after it (smaaPass, the resolves).
    // Without it the tonemap writes the picture and the edges stay as drawn.
    m_aaSourceView = nullptr;
    m_aaSource = nullptr;
    wgpu::TextureDescriptor aaSource;
    aaSource.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    aaSource.dimension = wgpu::TextureDimension::e2D;
    aaSource.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    aaSource.format = wgpu::TextureFormat::RGBA8Unorm;
    aaSource.mipLevelCount = 1;
    aaSource.sampleCount = 1;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_aaSource = m_device.CreateTexture(&aaSource);
    if (!acceptShader("anti-aliasing source") || !m_aaSource)
    {
        m_aaSource = nullptr;
    }
    else
    {
        m_aaSourceView = m_aaSource.CreateView();
    }
    // The half-resolution fog and the outline mask follow on their next use.
    recreateGBuffer(width, height);
}

bool WebGpuRenderSystem::init(Window& window)
{
    shutdown();
    if (window.width() <= 0 || window.height() <= 0)
    {
        logError("WebGPU needs a window");
        return false;
    }

#if !defined(__EMSCRIPTEN__)
    if (!window.native())
    {
        logError("WebGPU needs a window");
        return false;
    }

#if defined(_WIN32)
    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    if (!SDL_GetWindowWMInfo(window.native(), &wmInfo) || wmInfo.subsystem != SDL_SYSWM_WINDOWS)
    {
        logError("WebGPU could not read the window handle");
        return false;
    }
#elif defined(__APPLE__)
    // macOS: Dawn draws through Metal, into a layer SDL puts on the window. The view that owns
    // the layer lives as long as the window does.
    static SDL_MetalView metalView = nullptr;
    if (!metalView)
    {
        metalView = SDL_Metal_CreateView(window.native());
    }
    void* metalLayer = metalView ? SDL_Metal_GetLayer(metalView) : nullptr;
    if (!metalLayer)
    {
        logError("WebGPU could not make a Metal layer on the window: %s", SDL_GetError());
        return false;
    }
#else
    LinuxWindowHandles handles;
    if (!linuxWindowHandles(window.native(), handles))
    {
        logError("WebGPU could not read the window handle");
        return false;
    }
#endif
#endif

    static constexpr auto kTimedWaitAny = wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceLimits limits;
    limits.timedWaitAnyMaxCount = 8;
    wgpu::InstanceDescriptor instanceDesc;
    instanceDesc.requiredFeatureCount = 1;
    instanceDesc.requiredFeatures = &kTimedWaitAny;
    instanceDesc.requiredLimits = &limits;
    m_instance = wgpu::CreateInstance(&instanceDesc);
    if (!m_instance)
    {
        logError("WebGPU CreateInstance failed");
        return false;
    }

#if defined(__EMSCRIPTEN__)
    wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector canvasSource;
    canvasSource.selector = "#canvas";
    wgpu::SurfaceDescriptor surfaceDesc;
    surfaceDesc.nextInChain = &canvasSource;
#elif defined(_WIN32)
    wgpu::SurfaceSourceWindowsHWND hwndSource;
    hwndSource.hwnd = wmInfo.info.win.window;
    hwndSource.hinstance = GetModuleHandle(nullptr);
    wgpu::SurfaceDescriptor surfaceDesc;
    surfaceDesc.nextInChain = &hwndSource;
#elif defined(__APPLE__)
    wgpu::SurfaceSourceMetalLayer metalSource;
    metalSource.layer = metalLayer;
    wgpu::SurfaceDescriptor surfaceDesc;
    surfaceDesc.nextInChain = &metalSource;
#else
    // An X11 window or a Wayland surface, whichever the window is.
    wgpu::SurfaceSourceXlibWindow xlibSource;
    wgpu::SurfaceSourceWaylandSurface waylandSource;
    wgpu::SurfaceDescriptor surfaceDesc;
    if (handles.x11Display)
    {
        xlibSource.display = handles.x11Display;
        xlibSource.window = handles.x11Window;
        surfaceDesc.nextInChain = &xlibSource;
    }
    else
    {
        waylandSource.display = handles.waylandDisplay;
        waylandSource.surface = handles.waylandSurface;
        surfaceDesc.nextInChain = &waylandSource;
    }
#endif
    m_surface = m_instance.CreateSurface(&surfaceDesc);
    if (!m_surface)
    {
        logError("WebGPU CreateSurface failed");
        shutdown();
        return false;
    }

    struct AdapterWait
    {
        wgpu::Adapter adapter;
        bool ok = false;
    } adapterWait;
    wgpu::RequestAdapterOptions adapterOptions;
    adapterOptions.compatibleSurface = m_surface;
#if !defined(__EMSCRIPTEN__)
    adapterOptions.powerPreference = wgpu::PowerPreference::HighPerformance;
#endif
    const wgpu::WaitStatus adapterWaitStatus = m_instance.WaitAny(
        m_instance.RequestAdapter(
            &adapterOptions,
            wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView message) {
                if (status != wgpu::RequestAdapterStatus::Success)
                {
                    logError("WebGPU adapter: %s", dawnText(message).c_str());
                    return;
                }
                adapterWait.adapter = std::move(adapter);
                adapterWait.ok = true;
            }),
        kWaitNs);
    if (adapterWaitStatus != wgpu::WaitStatus::Success || !adapterWait.ok)
    {
        logError("WebGPU adapter request did not finish");
        shutdown();
        return false;
    }
    m_adapter = std::move(adapterWait.adapter);

    {
        wgpu::AdapterInfo info;
        m_adapter.GetInfo(&info);
        logInfo("WebGPU adapter: %s", adapterLabel(info).c_str());
    }

    struct DeviceWait
    {
        wgpu::Device device;
        bool ok = false;
    } deviceWait;
    wgpu::FeatureName packNormals = wgpu::FeatureName::RG11B10UfloatRenderable;
    m_packNormals = m_adapter.HasFeature(packNormals);
    if (!m_packNormals)
    {
        logError("WebGPU adapter has no RG11B10UfloatRenderable");
    }
    wgpu::DeviceDescriptor deviceDesc;
    wgpu::FeatureName features[2];
    std::size_t featureCount = 0;
    if (m_packNormals)
    {
        features[featureCount++] = packNormals;
    }
    // The GPU times of the frame stats. An adapter without it leaves them at 0.
    m_gpuStamps = m_adapter.HasFeature(wgpu::FeatureName::TimestampQuery);
    if (m_gpuStamps)
    {
        features[featureCount++] = wgpu::FeatureName::TimestampQuery;
    }
    deviceDesc.requiredFeatureCount = featureCount;
    deviceDesc.requiredFeatures = featureCount > 0 ? features : nullptr;
#if !defined(__EMSCRIPTEN__)
    // Dawn rounds timestamps to 0.1 ms unless told not to. A browser always does.
    static const char* const kExactTimestamps[] = {"timestamp_quantization"};
    wgpu::DawnTogglesDescriptor toggles;
    toggles.disabledToggleCount = 1;
    toggles.disabledToggles = kExactTimestamps;
    deviceDesc.nextInChain = &toggles;
#endif
    deviceDesc.SetDeviceLostCallback(
        wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView message) {
            if (reason == wgpu::DeviceLostReason::Destroyed)
            {
                return;
            }
            logError("WebGPU device lost: %s", dawnText(message).c_str());
        });
    deviceDesc.SetUncapturedErrorCallback([](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message) {
        logError("WebGPU: %s", dawnText(message).c_str());
    });
    const wgpu::WaitStatus deviceStatus = m_instance.WaitAny(
        m_adapter.RequestDevice(
            &deviceDesc,
            wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView message) {
                if (status != wgpu::RequestDeviceStatus::Success)
                {
                    logError("WebGPU device: %s", dawnText(message).c_str());
                    return;
                }
                deviceWait.device = std::move(device);
                deviceWait.ok = true;
            }),
        kWaitNs);
    if (deviceStatus != wgpu::WaitStatus::Success || !deviceWait.ok)
    {
        logError("WebGPU device request did not finish");
        shutdown();
        return false;
    }
    m_device = std::move(deviceWait.device);
    m_queue = m_device.GetQueue();

    if (!configureSurface(window.width(), window.height()))
    {
        shutdown();
        return false;
    }
    ensureSamplers();
    createShadowTargets();
    createTrianglePipeline();
    createSamplePipeline();
    createGeometryPipeline();
    createInstancedPipeline();
    m_compute.create(m_device, m_queue, moduleDirectory() / "shaders" / "webgpu");
    createTerrainPipeline();
    createSkinPipeline();
    createDecalPipelines();
    createDebugPipeline();
    createLightPipeline();
    createStylePipelines();
    createTonemapPipeline();
    createScreenMasksPipeline();
    createDisneyPipelines();
    createTemporalPipelines();
    createGradeLut();
    createDepthOfFieldPipeline();
    createBloomPipelines();
    createTransparentPipelines();
    createHalfPipelines();
    createOcclusionPipeline();
    createVirtualPipelines();
    createFogPipelines();
    createUiPipeline();
    createShadowPipeline();
    createDepthMirrorPipeline();
#if defined(__EMSCRIPTEN__)
    createCanvasBlit();
#endif
    return true;
}

void WebGpuRenderSystem::setClearColor(const vector3& color)
{
    m_clearColor = color;
}

void WebGpuRenderSystem::noteAmbient(const vector3& ambient)
{
    m_lightAmbient = ambient;
}

void WebGpuRenderSystem::noteVisualStyle(VisualStyleId style)
{
    m_notedStyle = style;
}

void WebGpuRenderSystem::noteSky(const SkySettings& sky)
{
    m_lightSky = sky;
}

void WebGpuRenderSystem::resize(int width, int height)
{
    if (!m_device)
    {
        return;
    }
    if (m_ready && width == m_width && height == m_height)
    {
        return;
    }
    releaseFrame();
    m_haveFrame = false;
    if (!configureSurface(width, height))
    {
        m_ready = false;
    }
}

void WebGpuRenderSystem::beginFrame()
{
    fitRenderSize();
    // The global shadow quality changed: the atlas is made again at its size, and every map
    // drawn anew.
    if (m_shadowAtlas.quality() != shadowQuality())
    {
        m_shadowAtlas.setQuality(shadowQuality());
        createShadowTargets();
    }
    // The clock the shaders read (water, the sprite and UI effects, the Watercolor comic
    // redraw). The other backends tick it here too.
    tickTime();
    // The counters of the frame (FrameStats), as the other backends start them.
    resetFrameDrawStats();
    // The draw submission of the frame, for the CPU times: up to the end of endFrame.
    noteCpuRecordStart();
    beginFrameCaches();
    m_fogDraws.clear();
    m_pending.clear();
    m_transparent.clear();
    m_outlineItems.clear();
    m_transparentPending = false;
    m_ui.clear();
    m_uiFxPending = false;
    m_geometry.clear();
    m_instanced.clear();
    m_framePoses.clear();
    m_motionItems.clear();
    m_skinQueued = false;
    m_decals.clear();
    m_decalBuffers.clear();
    m_decalGroups.clear();
    m_decalFrame = nullptr;
    m_shadowWork.clear();
    m_shadowsThisFrame = false;
    // Occlusion culling: the results of the frames whose counts came back, before the draws ask.
    m_occlusionRequests.clear();
    m_occlusionSlot = nullptr;
    m_occlusion.beginFrame();
    collectOcclusionResults();
    collectGpuStampResults();
    m_debugGroup = nullptr;
    m_lightGroup = nullptr;
    m_lightUniform = nullptr;
    // The cluster texture stays: only its words change (uploadLightClusters).
    m_tonemapGroup = nullptr;
    m_bloomGroups.clear();
    m_bloomUniforms.clear();
    m_pixelsReady = false;
    releaseFrame();
    m_haveFrame = false;
    if (!m_ready)
    {
        return;
    }

    m_frameOpen = true;
}

bool WebGpuRenderSystem::acceptShader(const char* step)
{
    struct Result
    {
        bool clean = false;
        std::string message;
    } result;
    const wgpu::WaitStatus status = m_instance.WaitAny(
        m_device.PopErrorScope(
            wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::PopErrorScopeStatus pop, wgpu::ErrorType type, wgpu::StringView message) {
                result.clean = pop == wgpu::PopErrorScopeStatus::Success && type == wgpu::ErrorType::NoError;
                result.message = dawnText(message);
            }),
        kWaitNs);
    if (status == wgpu::WaitStatus::Success && result.clean)
    {
        return true;
    }
    logError("WebGPU %s: %s", step, result.message.c_str());
    return false;
}

wgpu::Buffer WebGpuRenderSystem::frameUniform(std::uint64_t size)
{
    UniformPool& pool = m_uniformPools[size];
    if (pool.next < pool.buffers.size())
    {
        pool.hashes[pool.next] = 0;
        return pool.buffers[pool.next++];
    }
    wgpu::BufferDescriptor desc;
    desc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    desc.size = size;
    wgpu::Buffer buffer = m_device.CreateBuffer(&desc);
    if (buffer)
    {
        pool.buffers.push_back(buffer);
        pool.hashes.push_back(0);
        ++pool.next;
    }
    return buffer;
}

wgpu::Buffer WebGpuRenderSystem::frameUniformWith(const void* data, std::uint64_t size)
{
    std::uint64_t hash = 0x9E3779B97F4A7C15ull ^ size;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::uint64_t at = 0; at + 8 <= size; at += 8)
    {
        std::uint64_t word;
        std::memcpy(&word, bytes + at, sizeof(word));
        hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 32;
    }
    // 0 is "unknown".
    hash |= 1u;
    // frameUniform forgets what the buffer holds: read that first.
    UniformPool& pool = m_uniformPools[size];
    const std::uint64_t before = pool.next < pool.hashes.size() ? pool.hashes[pool.next] : 0;
    wgpu::Buffer buffer = frameUniform(size);
    if (!buffer)
    {
        return nullptr;
    }
    if (before != hash)
    {
        m_queue.WriteBuffer(buffer, 0, data, size);
    }
    pool.hashes[pool.next - 1] = hash;
    return buffer;
}

wgpu::BindGroupLayout WebGpuRenderSystem::layoutOf(const wgpu::RenderPipeline& pipeline, std::uint32_t index)
{
    if (!pipeline)
    {
        return nullptr;
    }
    const std::uint64_t key = reinterpret_cast<std::uintptr_t>(pipeline.Get()) * 4u + index;
    std::vector<CachedLayout>& slot = m_layoutCache[key];
    // One per key, unless two keys collide (a pipeline address times four plus an index
    // cannot, but the check costs nothing).
    for (const CachedLayout& cached : slot)
    {
        if (cached.pipeline.Get() == pipeline.Get())
        {
            return cached.layout;
        }
    }
    CachedLayout made;
    // Holding the pipeline keeps its address from going to another one.
    made.pipeline = pipeline;
    made.layout = pipeline.GetBindGroupLayout(index);
    slot.push_back(made);
    return made.layout;
}

wgpu::BindGroup WebGpuRenderSystem::cachedGroup(const wgpu::BindGroupDescriptor& desc)
{
    std::vector<std::uint64_t>& key = m_groupKey;
    key.clear();
    key.push_back(reinterpret_cast<std::uintptr_t>(desc.layout.Get()));
    for (std::size_t i = 0; i < desc.entryCount; ++i)
    {
        const wgpu::BindGroupEntry& entry = desc.entries[i];
        if (entry.nextInChain)
        {
            // Nothing here chains one; a chained entry is not described by these words.
            return m_device.CreateBindGroup(&desc);
        }
        key.push_back(entry.binding);
        key.push_back(reinterpret_cast<std::uintptr_t>(entry.buffer.Get()));
        key.push_back(entry.offset);
        key.push_back(entry.size);
        key.push_back(reinterpret_cast<std::uintptr_t>(entry.sampler.Get()));
        key.push_back(reinterpret_cast<std::uintptr_t>(entry.textureView.Get()));
    }
    std::uint64_t hash = 1469598103934665603ull;
    for (const std::uint64_t word : key)
    {
        hash = (hash ^ word) * 1099511628211ull;
        hash ^= hash >> 29;
    }
    std::vector<CachedGroup>& slot = m_groupCache[hash];
    for (CachedGroup& cached : slot)
    {
        if (cached.key == key)
        {
            cached.usedFrame = m_cacheFrame;
            return cached.group;
        }
    }
    CachedGroup made;
    made.group = m_device.CreateBindGroup(&desc);
    if (!made.group)
    {
        return nullptr;
    }
    made.key = key;
    made.layout = desc.layout;
    for (std::size_t i = 0; i < desc.entryCount; ++i)
    {
        const wgpu::BindGroupEntry& entry = desc.entries[i];
        if (entry.buffer)
        {
            made.buffers.push_back(entry.buffer);
        }
        if (entry.textureView)
        {
            made.views.push_back(entry.textureView);
        }
        if (entry.sampler)
        {
            made.samplers.push_back(entry.sampler);
        }
    }
    made.usedFrame = m_cacheFrame;
    slot.push_back(std::move(made));
    return slot.back().group;
}

bool WebGpuRenderSystem::uploadRecords(
    const std::vector<InstanceMatrices>& records,
    wgpu::Buffer& buffer,
    std::uint32_t& first)
{
    if (records.empty())
    {
        return false;
    }
    // The first chunk with room for the whole run: a draw reads its records from one buffer.
    while (m_recordChunk < m_recordChunks.size() &&
           m_recordCursor + records.size() > m_recordChunks[m_recordChunk].capacity)
    {
        ++m_recordChunk;
        m_recordCursor = 0;
    }
    if (m_recordChunk == m_recordChunks.size())
    {
        RecordChunk chunk;
        chunk.capacity = std::max<std::size_t>(records.size(), 4096);
        wgpu::BufferDescriptor desc;
        desc.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
        desc.size = chunk.capacity * sizeof(InstanceMatrices);
        chunk.buffer = m_device.CreateBuffer(&desc);
        if (!chunk.buffer)
        {
            return false;
        }
        m_recordChunks.push_back(chunk);
        m_recordCursor = 0;
    }
    const RecordChunk& chunk = m_recordChunks[m_recordChunk];
    m_queue.WriteBuffer(
        chunk.buffer, m_recordCursor * sizeof(InstanceMatrices), records.data(), records.size() * sizeof(InstanceMatrices));
    buffer = chunk.buffer;
    first = static_cast<std::uint32_t>(m_recordCursor);
    m_recordCursor += records.size();
    return true;
}

void WebGpuRenderSystem::dropCachedGroups()
{
    m_groupCache.clear();
}

void WebGpuRenderSystem::beginFrameCaches()
{
    ++m_cacheFrame;
    for (auto& [size, pool] : m_uniformPools)
    {
        pool.peak = std::max(pool.peak, pool.next);
        pool.next = 0;
    }
    m_recordChunk = 0;
    m_recordCursor = 0;
    // A bind group nobody asked for in a few frames goes: it holds its buffers and textures
    // alive. Checked every few frames, which is often enough for what a resize leaves behind.
    constexpr std::uint64_t kGroupFrames = 8;
    if (m_cacheFrame % kGroupFrames == 0)
    {
        for (auto it = m_groupCache.begin(); it != m_groupCache.end();)
        {
            std::vector<CachedGroup>& slot = it->second;
            slot.erase(
                std::remove_if(
                    slot.begin(),
                    slot.end(),
                    [&](const CachedGroup& cached) { return cached.usedFrame + kGroupFrames < m_cacheFrame; }),
                slot.end());
            it = slot.empty() ? m_groupCache.erase(it) : std::next(it);
        }
    }
    // Rarely: the pools shrink to what the busiest recent frame took, and the meshes no draw
    // has asked for in that long (a scene that was unloaded) give their buffers back.
    constexpr std::uint64_t kTrimFrames = 1024;
    if (m_cacheFrame % kTrimFrames == 0)
    {
        for (auto it = m_uniformPools.begin(); it != m_uniformPools.end();)
        {
            UniformPool& pool = it->second;
            if (pool.buffers.size() > pool.peak)
            {
                pool.buffers.resize(pool.peak);
                pool.hashes.resize(pool.peak);
            }
            pool.peak = 0;
            it = pool.buffers.empty() ? m_uniformPools.erase(it) : std::next(it);
        }
        for (auto it = m_meshCache.begin(); it != m_meshCache.end();)
        {
            it = it->second.usedFrame + 2 * kTrimFrames < m_cacheFrame ? m_meshCache.erase(it) : std::next(it);
        }
        // Pipelines are made again on a style or quality change: do not keep the old ones.
        if (m_layoutCache.size() > 512)
        {
            m_layoutCache.clear();
            dropCachedGroups();
        }
    }
}

void WebGpuRenderSystem::createTrianglePipeline()
{
    m_trianglePipeline = nullptr;
    m_triangleFrag = nullptr;
    m_triangleVert = nullptr;
    if (!m_device)
    {
        return;
    }

    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "triangle.vert.wgsl");
    const std::string fragment = readText(dir / "triangle.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU triangle WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_triangleVert = moduleFrom(vertex);
    if (!acceptShader("vertex"))
    {
        m_triangleVert = nullptr;
        return;
    }
    m_triangleFrag = moduleFrom(fragment);
    if (!acceptShader("fragment"))
    {
        m_triangleVert = nullptr;
        m_triangleFrag = nullptr;
        return;
    }

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_triangleFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_triangleVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_trianglePipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("pipeline"))
    {
        m_trianglePipeline = nullptr;
        m_triangleFrag = nullptr;
        m_triangleVert = nullptr;
    }
}

void WebGpuRenderSystem::ensureSamplers()
{
    if (m_repeatSampler || !m_device)
    {
        return;
    }
    auto make = [&](wgpu::AddressMode address, wgpu::FilterMode filter, wgpu::MipmapFilterMode mip) {
        wgpu::SamplerDescriptor desc;
        desc.addressModeU = address;
        desc.addressModeV = address;
        desc.addressModeW = address;
        desc.magFilter = filter;
        desc.minFilter = filter;
        desc.mipmapFilter = mip;
        desc.lodMinClamp = 0.f;
        desc.lodMaxClamp = 32.f;
        // The materials' sampler, filtered on every axis, takes up to 16 samples along a
        // surface seen at a grazing angle, as the desktop's (VulkanDescriptors' m_sampler,
        // OpenGLGpuTexture). WebGPU allows it only with all three filters linear, and the
        // device holds it to what it supports.
        desc.maxAnisotropy =
            (filter == wgpu::FilterMode::Linear && mip == wgpu::MipmapFilterMode::Linear) ? 16 : 1;
        return m_device.CreateSampler(&desc);
    };
    m_repeatSampler = make(wgpu::AddressMode::Repeat, wgpu::FilterMode::Linear, wgpu::MipmapFilterMode::Linear);
    m_linearSampler = make(wgpu::AddressMode::ClampToEdge, wgpu::FilterMode::Linear, wgpu::MipmapFilterMode::Nearest);
    m_nearestSampler = make(wgpu::AddressMode::ClampToEdge, wgpu::FilterMode::Nearest, wgpu::MipmapFilterMode::Nearest);
    wgpu::SamplerDescriptor uiDesc;
    uiDesc.addressModeU = wgpu::AddressMode::ClampToEdge;
    uiDesc.addressModeV = wgpu::AddressMode::ClampToEdge;
    uiDesc.addressModeW = wgpu::AddressMode::ClampToEdge;
    uiDesc.magFilter = wgpu::FilterMode::Linear;
    uiDesc.minFilter = wgpu::FilterMode::Linear;
    uiDesc.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
    uiDesc.lodMinClamp = 0.f;
    uiDesc.lodMaxClamp = 0.f;
    uiDesc.maxAnisotropy = 1;
    m_uiSampler = m_device.CreateSampler(&uiDesc);
}

bool WebGpuRenderSystem::ensureSkyCube()
{
    if (!m_device)
    {
        return false;
    }
    if (!m_skyCubeSampler)
    {
        wgpu::SamplerDescriptor desc;
        desc.addressModeU = wgpu::AddressMode::ClampToEdge;
        desc.addressModeV = wgpu::AddressMode::ClampToEdge;
        desc.addressModeW = wgpu::AddressMode::ClampToEdge;
        desc.magFilter = wgpu::FilterMode::Linear;
        desc.minFilter = wgpu::FilterMode::Linear;
        desc.mipmapFilter = wgpu::MipmapFilterMode::Linear;
        desc.lodMinClamp = 0.f;
        desc.lodMaxClamp = 32.f;
        desc.maxAnisotropy = 1;
        m_skyCubeSampler = m_device.CreateSampler(&desc);
    }
    if (!m_skyBlankCube)
    {
        const std::uint8_t black[6 * 4] = {
            0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
        auto blank = std::make_unique<WebGpuTexture>(m_device, m_queue);
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        const bool made = blank->allocateCube(1, 1, black);
        if (acceptShader("sky blank cube") && made)
        {
            m_skyBlankCube = std::move(blank);
        }
    }
    return m_skyCubeSampler && m_skyBlankCube && m_skyBlankCube->view();
}

wgpu::Sampler WebGpuRenderSystem::samplerFor(GpuSamplerMode mode) const
{
    if (mode == GpuSamplerMode::ClampLinear)
    {
        return m_linearSampler;
    }
    if (mode == GpuSamplerMode::ClampNearest)
    {
        return m_nearestSampler;
    }
    return m_repeatSampler;
}

void WebGpuRenderSystem::createSamplePipeline()
{
    m_samplePipeline = nullptr;
    m_sampleFrag = nullptr;
    m_sampleVert = nullptr;
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "sample.vert.wgsl");
    const std::string fragment = readText(dir / "sample.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU sample WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_sampleVert = moduleFrom(vertex);
    if (!acceptShader("sample vertex"))
    {
        m_sampleVert = nullptr;
        return;
    }
    m_sampleFrag = moduleFrom(fragment);
    if (!acceptShader("sample fragment"))
    {
        m_sampleVert = nullptr;
        m_sampleFrag = nullptr;
        return;
    }

    static_assert(sizeof(Vertex) % 4u == 0u, "vertex buffer size must be a multiple of 4");
    wgpu::VertexAttribute attributes[2];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x2;
    attributes[1].offset = offsetof(Vertex, texCoord);
    attributes[1].shaderLocation = 1;
    wgpu::VertexBufferLayout bufferLayout;
    bufferLayout.stepMode = wgpu::VertexStepMode::Vertex;
    bufferLayout.arrayStride = sizeof(Vertex);
    bufferLayout.attributeCount = 2;
    bufferLayout.attributes = attributes;

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_sampleFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_sampleVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 1;
    pipeline.vertex.buffers = &bufferLayout;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_samplePipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("sample pipeline"))
    {
        m_samplePipeline = nullptr;
        m_sampleFrag = nullptr;
        m_sampleVert = nullptr;
    }
}

bool WebGpuRenderSystem::meshBuffers(
    const Mesh& mesh,
    wgpu::Buffer& vertices,
    wgpu::Buffer& indices,
    std::uint32_t& indexCount)
{
    std::uint32_t vertexCount = 0;
    std::uint32_t storedIndices = 0;
    const Vertex* vertexData = mhMeshVertices(&mesh, &vertexCount);
    const std::uint32_t* indexData = mhMeshIndices(&mesh, &storedIndices);
    if (!vertexData || !indexData || vertexCount == 0 || storedIndices == 0)
    {
        return false;
    }
    // The coarse LOD ranges follow the authored indices in the same buffer, as on the other backends.
    std::uint32_t coarseCount = 0;
    const std::uint32_t* coarseData = mhMeshCoarseIndices(&mesh, &coarseCount);
    const std::uint32_t authoredIndices = storedIndices;
    storedIndices += coarseData ? coarseCount : 0u;
    const std::uint64_t id = mesh.gpuId();
    const std::uint32_t version = mesh.contentVersion();
    const std::size_t vertexBytes = static_cast<std::size_t>(vertexCount) * sizeof(Vertex);
    const std::size_t indexBytes = static_cast<std::size_t>(storedIndices) * sizeof(std::uint32_t);
    const std::size_t authoredBytes = static_cast<std::size_t>(authoredIndices) * sizeof(std::uint32_t);
    const auto upload = [&](const wgpu::Buffer& vertexBuffer, const wgpu::Buffer& indexBuffer) {
        m_queue.WriteBuffer(vertexBuffer, 0, vertexData, vertexBytes);
        m_queue.WriteBuffer(indexBuffer, 0, indexData, authoredBytes);
        if (indexBytes > authoredBytes)
        {
            m_queue.WriteBuffer(indexBuffer, authoredBytes, coarseData, indexBytes - authoredBytes);
        }
    };
    // A mesh rewritten since its upload (particles, text, cloth) grows its buffers with room
    // to spare, so the next rewrite fits them.
    bool rewritten = false;
    const auto found = m_meshCache.find(id);
    if (found != m_meshCache.end())
    {
        CachedMesh& cached = found->second;
        if (cached.version == version)
        {
            cached.usedFrame = m_cacheFrame;
            vertices = cached.vertices;
            indices = cached.indices;
            indexCount = cached.indexCount;
            return true;
        }
        rewritten = true;
        // The buffers take the new content when it fits them and no draw of this frame reads
        // the old one: a queue write lands before the frame's commands, so it would change
        // that draw too. Otherwise new buffers; the draws holding the old ones keep them alive.
        if (cached.vertexBytes >= vertexBytes && cached.indexBytes >= indexBytes && cached.usedFrame != m_cacheFrame)
        {
            upload(cached.vertices, cached.indices);
            cached.version = version;
            cached.indexCount = storedIndices;
            // Made again from the new vertices when a draw asks.
            cached.skin = nullptr;
            cached.hull = nullptr;
            cached.usedFrame = m_cacheFrame;
            vertices = cached.vertices;
            indices = cached.indices;
            indexCount = cached.indexCount;
            return true;
        }
    }

    // No error scope: waiting on one is a round trip to the GPU process in a browser, and a
    // buffer of a size the mesh loader accepted does not fail validation. An error still
    // reaches the log through the device's uncaptured error callback.
    const auto roomFor = [&](std::size_t bytes) -> std::uint64_t {
        return rewritten ? (static_cast<std::uint64_t>(bytes) * 3u / 2u + 3u) & ~std::uint64_t{3} : bytes;
    };
    wgpu::BufferDescriptor vertexDesc;
    vertexDesc.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
    vertexDesc.size = roomFor(vertexBytes);
    wgpu::BufferDescriptor indexDesc;
    indexDesc.usage = wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst;
    indexDesc.size = roomFor(indexBytes);
    wgpu::Buffer vertexBuffer = m_device.CreateBuffer(&vertexDesc);
    wgpu::Buffer indexBuffer = m_device.CreateBuffer(&indexDesc);
    if (!vertexBuffer || !indexBuffer)
    {
        return false;
    }
    upload(vertexBuffer, indexBuffer);

    CachedMesh cached;
    cached.id = id;
    cached.version = version;
    cached.vertices = vertexBuffer;
    cached.indices = indexBuffer;
    cached.indexCount = storedIndices;
    cached.vertexBytes = vertexDesc.size;
    cached.indexBytes = indexDesc.size;
    cached.usedFrame = m_cacheFrame;
    m_meshCache[id] = cached;
    vertices = vertexBuffer;
    indices = indexBuffer;
    indexCount = storedIndices;
    return true;
}

bool WebGpuRenderSystem::ensureSkinBuffer(const Mesh& mesh, wgpu::Buffer& skin)
{
    std::uint32_t vertexCount = 0;
    if (!mhMeshVertices(&mesh, &vertexCount) || vertexCount == 0)
    {
        return false;
    }
    const std::uint64_t id = mesh.gpuId();
    const std::uint32_t version = mesh.contentVersion();
    const auto found = m_meshCache.find(id);
    CachedMesh* entry = found != m_meshCache.end() && found->second.version == version ? &found->second : nullptr;
    if (entry && entry->skin)
    {
        skin = entry->skin;
        return true;
    }
    std::vector<SkinInfluence> influences(vertexCount);
    packSkinInfluences(mesh, influences.data(), vertexCount);
    const std::size_t skinBytes = influences.size() * sizeof(SkinInfluence);
    wgpu::BufferDescriptor desc;
    desc.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
    desc.size = skinBytes;
    wgpu::Buffer buffer = m_device.CreateBuffer(&desc);
    if (buffer)
    {
        m_queue.WriteBuffer(buffer, 0, influences.data(), skinBytes);
    }
    if (!buffer)
    {
        return false;
    }
    if (entry)
    {
        entry->skin = buffer;
    }
    skin = buffer;
    return true;
}

bool WebGpuRenderSystem::ensureHullBuffer(const Mesh& mesh, wgpu::Buffer& hull)
{
    std::uint32_t vertexCount = 0;
    if (!mhMeshVertices(&mesh, &vertexCount) || vertexCount == 0)
    {
        return false;
    }
    const std::uint64_t id = mesh.gpuId();
    const std::uint32_t version = mesh.contentVersion();
    const auto found = m_meshCache.find(id);
    CachedMesh* entry = found != m_meshCache.end() && found->second.version == version ? &found->second : nullptr;
    if (entry && entry->hull)
    {
        hull = entry->hull;
        return true;
    }
    std::vector<std::int8_t> normals(static_cast<std::size_t>(vertexCount) * 4u);
    mhMeshHullNormals(&mesh, normals.data(), vertexCount);
    wgpu::BufferDescriptor desc;
    desc.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
    desc.size = normals.size();
    wgpu::Buffer buffer = m_device.CreateBuffer(&desc);
    if (buffer)
    {
        m_queue.WriteBuffer(buffer, 0, normals.data(), normals.size());
    }
    if (!buffer)
    {
        return false;
    }
    if (entry)
    {
        entry->hull = buffer;
    }
    hull = buffer;
    return true;
}

void WebGpuRenderSystem::clearPass(wgpu::CommandEncoder& encoder, wgpu::TextureView view) const
{
    wgpu::RenderPassColorAttachment color;
    color.view = view;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {m_clearColor.x, m_clearColor.y, m_clearColor.z, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = encoder.BeginRenderPass(&pass);
    if (m_trianglePipeline)
    {
        renderPass.SetPipeline(m_trianglePipeline);
        renderPass.Draw(3);
    }
    if (m_samplePipeline)
    {
        renderPass.SetPipeline(m_samplePipeline);
        for (const TexturedDraw& draw : m_pending)
        {
            if (!draw.group || draw.indexCount == 0)
            {
                continue;
            }
            renderPass.SetBindGroup(0, draw.group);
            renderPass.SetVertexBuffer(0, draw.vertices);
            renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
            renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        }
    }
    renderPass.End();
}

bool WebGpuRenderSystem::copyTexture(
    wgpu::CommandEncoder& encoder,
    wgpu::Texture texture,
    wgpu::TextureFormat format)
{
    if (m_width <= 0 || m_height <= 0)
    {
        return false;
    }
    const auto width = static_cast<std::uint32_t>(m_width);
    const auto height = static_cast<std::uint32_t>(m_height);
    const std::uint32_t bytesPerRow = (width * 4u + 255u) & ~255u;
    const std::uint64_t bufferSize = static_cast<std::uint64_t>(bytesPerRow) * height;
    if (!m_readback || m_readbackSize != bufferSize)
    {
        wgpu::BufferDescriptor bufferDesc;
        bufferDesc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
        bufferDesc.size = bufferSize;
        m_readback = m_device.CreateBuffer(&bufferDesc);
        m_readbackSize = bufferSize;
    }

    wgpu::TexelCopyTextureInfo source;
    source.texture = texture;
    source.aspect = wgpu::TextureAspect::All;
    wgpu::TexelCopyBufferInfo destination;
    destination.buffer = m_readback;
    destination.layout.bytesPerRow = bytesPerRow;
    destination.layout.rowsPerImage = height;
    const wgpu::Extent3D extent = {width, height, 1};
    encoder.CopyTextureToBuffer(&source, &destination, &extent);

    wgpu::CommandBuffer commands = encoder.Finish();
    m_queue.Submit(1, &commands);

    bool mapped = false;
    const wgpu::WaitStatus wait = m_instance.WaitAny(
        m_readback.MapAsync(
            wgpu::MapMode::Read,
            0,
            bufferSize,
            wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::MapAsyncStatus status, wgpu::StringView message) {
                mapped = status == wgpu::MapAsyncStatus::Success;
                if (!mapped)
                {
                    logError("WebGPU map: %s", dawnText(message).c_str());
                }
            }),
        kWaitNs);
    if (wait != wgpu::WaitStatus::Success || !mapped)
    {
        logError("WebGPU readback did not finish");
        return false;
    }

    const auto* bytes = static_cast<const std::uint8_t*>(m_readback.GetConstMappedRange(0, static_cast<std::size_t>(bufferSize)));
    if (!bytes)
    {
        m_readback.Unmap();
        return false;
    }

    const bool bgra = format == wgpu::TextureFormat::BGRA8Unorm || format == wgpu::TextureFormat::BGRA8UnormSrgb;
    m_pixels.resize(static_cast<std::size_t>(width) * height * 4u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::uint8_t* row = bytes + static_cast<std::size_t>(y) * bytesPerRow;
        std::uint8_t* dst = m_pixels.data() + static_cast<std::size_t>(y) * width * 4u;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint8_t* pixel = row + static_cast<std::size_t>(x) * 4u;
            std::uint8_t* out = dst + static_cast<std::size_t>(x) * 4u;
            if (bgra)
            {
                out[0] = pixel[2];
                out[1] = pixel[1];
                out[2] = pixel[0];
                out[3] = pixel[3];
            }
            else
            {
                out[0] = pixel[0];
                out[1] = pixel[1];
                out[2] = pixel[2];
                out[3] = pixel[3];
            }
        }
    }
    m_readback.Unmap();
    m_pixelsReady = true;
    return true;
}

void WebGpuRenderSystem::endFrame()
{
    if (!m_frameOpen)
    {
        return;
    }

    // The readback target is its own submit. A swapchain pass in the same
    // encoder can drop the clear that the test reads back.
    if (m_offscreenView)
    {
        wgpu::CommandEncoder readback = m_device.CreateCommandEncoder();
        // The simulation of the frame, before any pass reads what it wrote. What the virtual
        // geometry kept for after the frame's meshes runs in geometryPass when it asked for
        // their depths, and here, after the rest, when it did not.
        m_compute.execute(readback);
        m_sceneDepthSplit =
            m_virtualPending && m_virtualDraw.sceneDepth != 0 &&
            m_virtualDraw.sceneDepthPitch >= static_cast<std::uint32_t>(m_renderWidth) && m_compute.hasAfterScene() && m_depth &&
            m_compute.buffer(m_virtualDraw.sceneDepth);
        if (!m_sceneDepthSplit)
        {
            m_compute.executeAfterScene(readback);
        }
        if (m_debugGBuffer && m_debugPipeline && m_albedoView)
        {
            geometryPass(readback);
            decalPass(readback);
            debugPass(readback);
            if (!m_ui.empty())
            {
                uiPass(readback);
            }
        }
        else if ((!m_geometry.empty() || !m_instanced.empty() || m_virtualPending) && m_lightPipeline && m_tonemapPipeline &&
                 m_hdrView && m_albedoView)
        {
            shadowPass(readback);
            geometryPass(readback);
            decalPass(readback);
            collectMotion();
            motionPass(readback);
            lightPass(readback);
            if (m_lightGroup)
            {
                fogPass(readback);
                if (!m_transparent.empty() || (m_virtualDrawn && m_virtualDraw.overlays))
                {
                    transparentPass(readback);
                }
                bloomPass(readback);
                motionBlurPass(readback);
                depthOfFieldPass(readback);
                tonemapPass(readback);
                outlinePass(readback);
                if (!m_ui.empty())
                {
                    uiPass(readback);
                }
            }
        }
        else if (!m_transparent.empty() && m_lightPipeline && m_tonemapPipeline && m_hdrView && m_albedoView)
        {
            geometryPass(readback);
            decalPass(readback);
            collectMotion();
            motionPass(readback);
            lightPass(readback);
            if (m_lightGroup)
            {
                fogPass(readback);
                transparentPass(readback);
                bloomPass(readback);
                motionBlurPass(readback);
                depthOfFieldPass(readback);
                tonemapPass(readback);
                if (!m_ui.empty())
                {
                    uiPass(readback);
                }
            }
        }
        else if (!m_ui.empty() && m_lightPipeline && m_tonemapPipeline && m_hdrView && m_albedoView)
        {
            geometryPass(readback);
            decalPass(readback);
            collectMotion();
            motionPass(readback);
            lightPass(readback);
            if (m_lightGroup)
            {
                fogPass(readback);
                bloomPass(readback);
                motionBlurPass(readback);
                depthOfFieldPass(readback);
                tonemapPass(readback);
                uiPass(readback);
            }
            else
            {
                clearPass(readback, m_offscreenView);
                uiPass(readback);
            }
        }
        else
        {
            if (!m_geometry.empty() || !m_instanced.empty() || m_virtualPending)
            {
                geometryPass(readback);
            }
            clearPass(readback, m_offscreenView);
            if (!m_ui.empty())
            {
                uiPass(readback);
            }
        }
        if (m_frameTarget)
        {
            drawOffscreenInto(readback, *m_frameTarget);
            m_frameTarget = nullptr;
        }
        // Every timed pass is in this encoder: their times go out with it.
        resolveGpuStamps(readback);
#if defined(__EMSCRIPTEN__)
        // The Windows tests map this target on the CPU. Doing that from the
        // browser frame callback yields before the canvas can show the image.
        const bool captured = m_captureArmed;
        if (captured)
        {
            m_captureArmed = false;
            copyCaptureAsync(readback);
        }
        // A frame whose G-buffer pass did not stop for it still runs what the virtual
        // geometry kept for after its meshes.
        m_sceneDepthSplit = false;
        m_compute.executeAfterScene(readback);
        wgpu::CommandBuffer commands = readback.Finish();
        if (commands)
        {
            m_queue.Submit(1, &commands);
        }
        m_pixelsReady = false;
        if (captured)
        {
            requestCaptureMap();
        }
#else
        // Reading the frame back waits for the GPU, so it happens only when asked for: every
        // frame for the tests, or once for a screenshot.
        if (m_readbackEveryFrame || m_captureArmed)
        {
            const bool copied = copyTexture(readback, m_offscreen, wgpu::TextureFormat::RGBA8Unorm);
            if (!copied)
            {
                m_pixelsReady = false;
            }
            if (m_captureArmed)
            {
                m_captureArmed = false;
                m_captureReady = copied;
            }
        }
        else
        {
            // A frame whose G-buffer pass did not stop for it still runs what the virtual
            // geometry kept for after its meshes.
            m_sceneDepthSplit = false;
            m_compute.executeAfterScene(readback);
            wgpu::CommandBuffer commands = readback.Finish();
            if (commands)
            {
                m_queue.Submit(1, &commands);
            }
            m_pixelsReady = false;
        }
#endif
    }
    if (!m_offscreenView && m_compute.ready())
    {
        // No target to draw into: the simulation still runs.
        wgpu::CommandEncoder encoder = m_device.CreateCommandEncoder();
        m_compute.execute(encoder);
        m_compute.executeAfterScene(encoder);
        wgpu::CommandBuffer commands = encoder.Finish();
        if (commands)
        {
            m_queue.Submit(1, &commands);
        }
    }
    // What the simulation asked to read back was copied by those commands.
    m_compute.afterSubmit();
    // The occlusion counts this frame copied out: mapped once its commands are submitted.
    requestOcclusionReadback();
    requestGpuStampReadback();
    // The next frame that is shown takes the next jitter.
    if (!m_hiddenFrame)
    {
        ++m_taaFrame;
    }
    m_frameOpen = false;
    // A frame with no picture to give put nothing in it.
    m_frameTarget = nullptr;
    noteCpuRecordEnd();
}

void WebGpuRenderSystem::present()
{
    if (m_hiddenFrame)
    {
        // Captured and not shown: the canvas keeps the frame before it.
        m_hiddenFrame = false;
#if !defined(__EMSCRIPTEN__)
        m_frameOpen = false;
        m_haveFrame = false;
#endif
        return;
    }
#if defined(__EMSCRIPTEN__)
    noteCpuPresentBegin();
    presentToCanvas();
    noteCpuPresentEnd();
    return;
#else
    if (!m_haveFrame || !m_surface)
    {
        return;
    }
    // GetCurrentTexture on this Dawn D3D12 driver makes the next texture
    // allocation fault. The clear that the test reads is the offscreen target.
    // noteCpuPresentBegin stays in the engine DLL: its member offsets do not
    // match this DLL's runtime.
    m_frameOpen = false;
    m_haveFrame = false;
#endif
}

#if defined(__EMSCRIPTEN__)
bool WebGpuRenderSystem::createCanvasBlit()
{
    if (!m_device || m_format == wgpu::TextureFormat::Undefined)
    {
        return false;
    }
    if (m_canvasBlitPipeline && m_canvasBlitFormat == m_format)
    {
        return true;
    }
    m_canvasBlitPipeline = nullptr;
    m_canvasBlitShader = nullptr;
    m_canvasBlitFormat = wgpu::TextureFormat::Undefined;

    static constexpr char kBlitWgsl[] = R"(
struct VsOut {
    @builtin(position) pos : vec4f,
    @location(0) uv : vec2f,
};

@vertex
fn vs(@builtin(vertex_index) vertexIndex : u32) -> VsOut {
    var positions = array<vec2f, 3>(
        vec2f(-1.0, -1.0),
        vec2f( 3.0, -1.0),
        vec2f(-1.0,  3.0));
    var out : VsOut;
    let clip = positions[vertexIndex];
    out.pos = vec4f(clip, 0.0, 1.0);
    // Clip Y is up and the texture row 0 is the top of the frame.
    out.uv = vec2f(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5);
    return out;
}

@group(0) @binding(0) var frameSampler : sampler;
@group(0) @binding(1) var frameTexture : texture_2d<f32>;

fn encodeSrgb(channel : f32) -> f32 {
    let x = clamp(channel, 0.0, 1.0);
    let below = x * 12.92;
    let above = 1.055 * pow(x, 1.0 / 2.4) - 0.055;
    return select(above, below, x <= 0.0031308);
}

@fragment
fn fs(in : VsOut) -> @location(0) vec4f {
    // The offscreen target stores the shader output. Vulkan encodes that on
    // an sRGB swapchain. This canvas is unorm, so the encode happens here.
    let sampled = textureSample(frameTexture, frameSampler, in.uv);
    return vec4f(encodeSrgb(sampled.r), encodeSrgb(sampled.g), encodeSrgb(sampled.b), sampled.a);
}
)";

    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = kBlitWgsl;
    wgpu::ShaderModuleDescriptor moduleDesc;
    moduleDesc.nextInChain = &wgsl;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_canvasBlitShader = m_device.CreateShaderModule(&moduleDesc);
    if (!acceptShader("canvas blit shader") || !m_canvasBlitShader)
    {
        m_canvasBlitShader = nullptr;
        return false;
    }

    wgpu::ColorTargetState target;
    target.format = m_format;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_canvasBlitShader;
    fragmentState.entryPoint = "fs";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_canvasBlitShader;
    pipeline.vertex.entryPoint = "vs";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_canvasBlitPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("canvas blit pipeline") || !m_canvasBlitPipeline)
    {
        m_canvasBlitPipeline = nullptr;
        m_canvasBlitShader = nullptr;
        return false;
    }
    m_canvasBlitFormat = m_format;
    return true;
}

#endif

bool WebGpuRenderSystem::createFrameTargetPipeline()
{
    if (!m_device)
    {
        return false;
    }
    if (m_frameTargetPipeline)
    {
        return true;
    }
    static constexpr char kWgsl[] = R"(
struct VsOut {
    @builtin(position) pos : vec4f,
    @location(0) uv : vec2f,
};

@vertex
fn vs(@builtin(vertex_index) vertexIndex : u32) -> VsOut {
    var positions = array<vec2f, 3>(
        vec2f(-1.0, -1.0),
        vec2f( 3.0, -1.0),
        vec2f(-1.0,  3.0));
    var out : VsOut;
    let clip = positions[vertexIndex];
    out.pos = vec4f(clip, 0.0, 1.0);
    // Clip Y is up and the texture row 0 is the top of the frame.
    out.uv = vec2f(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5);
    return out;
}

@group(0) @binding(0) var frameSampler : sampler;
@group(0) @binding(1) var frameTexture : texture_2d<f32>;

@fragment
fn fs(in : VsOut) -> @location(0) vec4f {
    // Four taps a quarter of a pixel of the target from its middle, each the mean of four
    // pixels of the frame: a frame up to four times the target's size comes down whole.
    let step = vec2f(dpdx(in.uv.x), dpdy(in.uv.y)) * 0.25;
    var sum = textureSampleLevel(frameTexture, frameSampler, in.uv + vec2f(-step.x, -step.y), 0.0).rgb;
    sum += textureSampleLevel(frameTexture, frameSampler, in.uv + vec2f(step.x, -step.y), 0.0).rgb;
    sum += textureSampleLevel(frameTexture, frameSampler, in.uv + vec2f(-step.x, step.y), 0.0).rgb;
    sum += textureSampleLevel(frameTexture, frameSampler, in.uv + vec2f(step.x, step.y), 0.0).rgb;
    // The offscreen target holds the picture before the sRGB encode, which the target's
    // format does as it is written.
    return vec4f(sum * 0.25, 1.0);
}
)";
    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = kWgsl;
    wgpu::ShaderModuleDescriptor moduleDesc;
    moduleDesc.nextInChain = &wgsl;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_frameTargetShader = m_device.CreateShaderModule(&moduleDesc);
    if (!acceptShader("frame to texture shader") || !m_frameTargetShader)
    {
        m_frameTargetShader = nullptr;
        return false;
    }
    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8UnormSrgb;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_frameTargetShader;
    fragmentState.entryPoint = "fs";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;
    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_frameTargetShader;
    pipeline.vertex.entryPoint = "vs";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_frameTargetPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("frame to texture pipeline") || !m_frameTargetPipeline)
    {
        m_frameTargetPipeline = nullptr;
        m_frameTargetShader = nullptr;
        return false;
    }
    return true;
}

bool WebGpuRenderSystem::requestHiddenFrameInto(Texture* target)
{
    // Every GpuTexture this renderer makes is a WebGpuTexture.
    auto* gpu = target ? static_cast<WebGpuTexture*>(target->gpu()) : nullptr;
    if (!gpu || !gpu->view() || gpu->isCube() || gpu->format() != GpuTextureFormat::RGBA8Srgb ||
        gpu->sampler() != GpuSamplerMode::ClampLinear || m_captureArmed || m_frameTargetBroken || !m_ready || !m_offscreen ||
        m_width <= 0 || m_height <= 0)
    {
        return false;
    }
    if (!m_frameTargetPipeline && !createFrameTargetPipeline())
    {
        // Said by acceptShader; the caller reads the picture back from now on.
        m_frameTargetBroken = true;
        return false;
    }
    m_frameTarget = target;
    m_hiddenFrame = true;
    return true;
}

void WebGpuRenderSystem::drawOffscreenInto(wgpu::CommandEncoder& encoder, Texture& target)
{
    auto* gpu = static_cast<WebGpuTexture*>(target.gpu());
    if (!gpu || !gpu->view() || !m_offscreenView || !m_linearSampler || !m_frameTargetPipeline)
    {
        return;
    }
    wgpu::BindGroupEntry entries[2]{};
    entries[0].binding = 0;
    entries[0].sampler = m_linearSampler;
    entries[1].binding = 1;
    entries[1].textureView = m_offscreenView;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_frameTargetPipeline, 0);
    groupDesc.entryCount = 2;
    groupDesc.entries = entries;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!group)
    {
        return;
    }
    wgpu::RenderPassColorAttachment color;
    color.view = gpu->view();
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = encoder.BeginRenderPass(&pass);
    renderPass.SetPipeline(m_frameTargetPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    renderPass.End();
}

bool WebGpuRenderSystem::createDepthMirrorPipeline()
{
    if (!m_device)
    {
        return false;
    }
    if (m_depthMirrorPipeline)
    {
        return true;
    }

    // Hand-written so the vertex compile does not negate Y. Framebuffer row 0
    // is the top. The bottom pixel loads the top texel of the geometry depth.
    static constexpr char kMirrorWgsl[] = R"(
@vertex
fn vs(@builtin(vertex_index) vertexIndex : u32) -> @builtin(position) vec4f {
    var positions = array<vec2f, 3>(
        vec2f(-1.0, -1.0),
        vec2f( 3.0, -1.0),
        vec2f(-1.0,  3.0));
    return vec4f(positions[vertexIndex], 0.0, 1.0);
}

@group(0) @binding(0) var srcDepth : texture_depth_2d;

struct FragOut {
    @builtin(frag_depth) depth : f32,
}

@fragment
fn fs(@builtin(position) pos : vec4f) -> FragOut {
    let size = textureDimensions(srcDepth);
    let y = u32(pos.y);
    let srcY = size.y - 1u - y;
    var out : FragOut;
    out.depth = textureLoad(srcDepth, vec2u(u32(pos.x), srcY), 0);
    return out;
}
)";

    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = kMirrorWgsl;
    wgpu::ShaderModuleDescriptor moduleDesc;
    moduleDesc.nextInChain = &wgsl;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_depthMirrorShader = m_device.CreateShaderModule(&moduleDesc);
    if (!acceptShader("depth mirror shader") || !m_depthMirrorShader)
    {
        m_depthMirrorShader = nullptr;
        return false;
    }

    wgpu::FragmentState fragmentState;
    fragmentState.module = m_depthMirrorShader;
    fragmentState.entryPoint = "fs";
    fragmentState.targetCount = 0;

    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::True;
    depth.depthCompare = wgpu::CompareFunction::Always;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_depthMirrorShader;
    pipeline.vertex.entryPoint = "vs";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_depthMirrorPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("depth mirror pipeline") || !m_depthMirrorPipeline)
    {
        m_depthMirrorPipeline = nullptr;
        m_depthMirrorShader = nullptr;
        return false;
    }
    return true;
}

#if defined(__EMSCRIPTEN__)
void WebGpuRenderSystem::presentToCanvas()
{
    if (!m_surface || !m_device || !m_queue || !m_offscreenView || !m_nearestSampler || m_width <= 0 || m_height <= 0)
    {
        return;
    }
    if (!m_canvasBlitPipeline && !createCanvasBlit())
    {
        return;
    }

    wgpu::SurfaceTexture current;
    m_surface.GetCurrentTexture(&current);
    const bool readable = current.texture &&
                          (current.status == wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal ||
                           current.status == wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal);
    if (!readable)
    {
        return;
    }

    wgpu::TextureView view = current.texture.CreateView();
    if (!view)
    {
        return;
    }
    wgpu::BindGroupEntry entries[2]{};
    entries[0].binding = 0;
    entries[0].sampler = m_nearestSampler;
    entries[1].binding = 1;
    entries[1].textureView = m_offscreenView;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_canvasBlitPipeline, 0);
    groupDesc.entryCount = 2;
    groupDesc.entries = entries;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!group)
    {
        return;
    }

    wgpu::CommandEncoder encoder = m_device.CreateCommandEncoder();
    wgpu::RenderPassColorAttachment color;
    color.view = view;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = encoder.BeginRenderPass(&pass);
    renderPass.SetPipeline(m_canvasBlitPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    renderPass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    m_queue.Submit(1, &commands);
    if (!m_canvasBlitLogged)
    {
        m_canvasBlitLogged = true;
        logInfo("WebGPU frame on canvas (%dx%d)", m_width, m_height);
    }
}
#endif

void WebGpuRenderSystem::waitIdle()
{
    if (!m_device)
    {
        return;
    }
    if (!m_queue || !m_instance)
    {
        return;
    }
    wgpu::BufferDescriptor desc;
    desc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
    desc.size = 4;
    wgpu::Buffer fence = m_device.CreateBuffer(&desc);
    if (!fence)
    {
        return;
    }
    wgpu::CommandEncoder encoder = m_device.CreateCommandEncoder();
    encoder.ClearBuffer(fence, 0, 4);
    wgpu::CommandBuffer commands = encoder.Finish();
    m_queue.Submit(1, &commands);
    bool mapped = false;
    m_instance.WaitAny(
        fence.MapAsync(
            wgpu::MapMode::Read,
            0,
            4,
            wgpu::CallbackMode::WaitAnyOnly,
            [&mapped](wgpu::MapAsyncStatus status, wgpu::StringView) {
                mapped = status == wgpu::MapAsyncStatus::Success;
            }),
        kWaitNs);
    if (mapped)
    {
        fence.Unmap();
    }
}

void WebGpuRenderSystem::shutdown()
{
    releaseFrame();
    m_instanced.clear();
    m_instancedPipeline = nullptr;
    m_instancedVert = nullptr;
    m_instancedSkinPipeline = nullptr;
    m_instancedSkinVert = nullptr;
    m_compute.destroy();
    m_fogs.clear();
    m_fogDraws.clear();
    m_fogHalfView = nullptr;
    m_fogHalf = nullptr;
    m_fogGridVertices = nullptr;
    m_fogGridIndices = nullptr;
    m_fogColumnPipeline = nullptr;
    m_fogLayerPipeline = nullptr;
    m_fogCompositePipeline = nullptr;
    m_fogSceneLayout = nullptr;
    m_fogColumnLayout = nullptr;
    m_fogLayerLayout = nullptr;
    m_fogCompositeLayout = nullptr;
    m_haveFrame = false;
    m_pixelsReady = false;
    m_pixels.clear();
    m_readback = nullptr;
    m_readbackSize = 0;
    m_offscreenView = nullptr;
    m_offscreen = nullptr;
    m_pending.clear();
    m_transparent.clear();
    m_outlineItems.clear();
    m_transparentPending = false;
    m_ui.clear();
    m_uiFxPending = false;
    m_geometry.clear();
    m_framePoses.clear();
    m_motionItems.clear();
    m_decals.clear();
    m_decalBuffers.clear();
    m_decalGroups.clear();
    m_decalFrame = nullptr;
    m_shadowWork.clear();
    m_shadowSkinPipeline = nullptr;
    m_shadowSkinPointPipeline = nullptr;
    m_shadowSkinVert = nullptr;
    m_shadowPipeline = nullptr;
    m_shadowPointPipeline = nullptr;
    m_shadowClearPipeline = nullptr;
    m_shadowHeapPipeline = nullptr;
    m_shadowHeapFrag = nullptr;
    m_shadowHeaps.clear();
    m_shadowFrag = nullptr;
    m_shadowPointFrag = nullptr;
    m_shadowClearFrag = nullptr;
    m_shadowClipPipeline = nullptr;
    m_shadowSkinClipPipeline = nullptr;
    m_shadowClipFrag = nullptr;
    m_shadowVert = nullptr;
    m_shadowAtlasView = nullptr;
    m_shadowAtlasTexture = nullptr;
    m_shadowCompare = nullptr;
    m_shadowAtlasDrawn = false;
    m_debugGroup = nullptr;
    m_lightGroup = nullptr;
    m_lightUniform = nullptr;
    m_lightTilesView = nullptr;
    m_lightTiles = nullptr;
    m_tonemapGroup = nullptr;
    m_bloomGroups.clear();
    m_bloomUniforms.clear();
    m_meshCache.clear();
    m_groupCache.clear();
    m_layoutCache.clear();
    m_uniformPools.clear();
    m_recordChunks.clear();
    m_batchPipeline = nullptr;
    m_batchVert = nullptr;
    m_masksPipeline = nullptr;
    m_masksFrag = nullptr;
    m_masksUniform = nullptr;
    m_skinScatterPipeline = nullptr;
    m_skinScatterFrag = nullptr;
    m_liquidPipeline = nullptr;
    m_liquidFrag = nullptr;
    m_liquidUniforms.clear();
    m_indirectTracePipeline = nullptr;
    m_indirectApplyPipeline = nullptr;
    m_indirectTraceFrag = nullptr;
    m_indirectApplyFrag = nullptr;
    for (wgpu::Buffer& uniform : m_indirectUniform)
    {
        uniform = nullptr;
    }
    m_reflectPipeline = nullptr;
    m_reflectFrag = nullptr;
    m_reflectUniform = nullptr;
    m_distanceFogPipeline = nullptr;
    m_distanceFogFrag = nullptr;
    m_shaftsPipeline = nullptr;
    m_shaftsApplyPipeline = nullptr;
    m_shaftsFrag = nullptr;
    m_shaftsApplyFrag = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        m_motionPipe[i] = nullptr;
        m_motionSkinPipe[i] = nullptr;
        m_taaHistoryView[i] = nullptr;
        m_taaHistory[i] = nullptr;
        m_temporalHistoryView[i] = nullptr;
        m_temporalHistory[i] = nullptr;
    }
    m_motionVert = nullptr;
    m_motionSkinVert = nullptr;
    m_motionFrag = nullptr;
    m_motionBlurPipeline = nullptr;
    m_motionBlurFrag = nullptr;
    m_blurView = nullptr;
    m_blur = nullptr;
    m_dofSource = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        m_motionHullPipe[i] = nullptr;
        m_motionHullSkinPipe[i] = nullptr;
    }
    m_motionHullVert = nullptr;
    m_motionHullSkinVert = nullptr;
    m_motionHullFrag = nullptr;
    m_hullMotion.clear();
    m_motionView = nullptr;
    m_motion = nullptr;
    m_temporalPipeline = nullptr;
    m_taaResolvePipeline = nullptr;
    m_taaPresentPipeline = nullptr;
    m_temporalFrag = nullptr;
    m_taaResolveFrag = nullptr;
    m_taaPresentFrag = nullptr;
    m_temporalUniform = nullptr;
    m_temporalWidth = 0;
    m_temporalHeight = 0;
    m_taaValid = false;
    m_temporalValid = false;
    m_presentedValid = false;
    m_presentedWorld.clear();
    m_presentedPoses.clear();
    m_screenMasksView = nullptr;
    m_screenMasks = nullptr;
    m_bentNormalView = nullptr;
    m_bentNormal = nullptr;
    m_shaftsView = nullptr;
    m_shafts = nullptr;
    m_shaftsFogView = nullptr;
    m_shaftsFog = nullptr;
    m_shaftsFogDirty = false;
    m_shaftsUniform = nullptr;
    m_indirectView = nullptr;
    m_indirect = nullptr;
    m_indirectHistoryView = nullptr;
    m_indirectHistory = nullptr;
    m_tonemapPipeline = nullptr;
    m_tonemapFrag = nullptr;
    m_tonemapVert = nullptr;
    m_smaaPipeline = nullptr;
    m_smaaFrag = nullptr;
    m_aaSourceView = nullptr;
    m_aaSource = nullptr;
    m_gradeView = nullptr;
    m_gradeLut = nullptr;
    m_neutralGradeView = nullptr;
    m_neutralGrade = nullptr;
    m_gradeUniform = nullptr;
    m_bloomPrefilter = nullptr;
    m_bloomDown = nullptr;
    m_bloomUp = nullptr;
    m_bloomCombine = nullptr;
    m_bloomCombineFrag = nullptr;
    m_bloomUpFrag = nullptr;
    m_bloomDownFrag = nullptr;
    m_bloomPreFrag = nullptr;
    m_bloomVert = nullptr;
    dropBloomTargets();
    for (int style = 0; style < kVisualStyleCount; ++style)
    {
        m_stylePipeline[style] = nullptr;
        m_styleFrag[style] = nullptr;
    }
    m_lightPipeline = nullptr;
    m_lightFrag = nullptr;
    m_lightVert = nullptr;
    m_hdrView = nullptr;
    m_hdr = nullptr;
    m_dofGroup = nullptr;
    m_dofUniform = nullptr;
    m_dofView = nullptr;
    m_dof = nullptr;
    m_dofPipeline = nullptr;
    m_dofFrag = nullptr;
    m_debugPipeline = nullptr;
    m_debugFrag = nullptr;
    m_debugVert = nullptr;
    m_skinPipeline = nullptr;
    m_skinVert = nullptr;
    m_decalNormalPipeline = nullptr;
    m_decalPipeline = nullptr;
    m_decalNormalFrag = nullptr;
    m_decalFrag = nullptr;
    m_decalVert = nullptr;
    m_decalNormalCopyView = nullptr;
    m_decalNormalCopy = nullptr;
    m_decalWhiteView = nullptr;
    m_decalWhite = nullptr;
    m_white.reset();
    m_skyBlankCube.reset();
    m_skyCubeSampler = nullptr;
    setSkyImage(nullptr, SkyImageInfo{});
    m_terrainPipeline = nullptr;
    m_terrainFrag = nullptr;
    m_terrainVert = nullptr;
    m_geometryPipeline = nullptr;
    m_geometryFrag = nullptr;
    m_geometryVert = nullptr;
    m_depthView = nullptr;
    m_depth = nullptr;
    m_depthMirrorView = nullptr;
    m_depthMirror = nullptr;
    m_depthMirrorPipeline = nullptr;
    m_depthMirrorShader = nullptr;
    m_depthMirrorLogged = false;
    m_depthColorView = nullptr;
    m_depthColor = nullptr;
    m_normalView = nullptr;
    m_normal = nullptr;
    m_albedoView = nullptr;
    m_albedo = nullptr;
    m_emissivePipe = nullptr;
    m_fresnelPipe = nullptr;
    m_ghostPipe = nullptr;
    m_edgePipe = nullptr;
    m_transSkinPipe[0] = nullptr;
    m_transSkinPipe[1] = nullptr;
    m_emissiveSkinPipe = nullptr;
    m_fresnelSkinPipe = nullptr;
    m_ghostSkinPipe = nullptr;
    m_edgeSkinPipe = nullptr;
    m_outlineItems.clear();
    m_foggedPipelines.clear();
    m_outlinePipe = nullptr;
    m_outlineSkinPipe = nullptr;
    m_outlineRingPipe = nullptr;
    m_outlineFrag = nullptr;
    m_outlineRingFrag = nullptr;
    m_outlineMaskView = nullptr;
    m_outlineMask = nullptr;
    m_hullPipe = nullptr;
    m_hullSkinPipe = nullptr;
    m_hullVert = nullptr;
    m_hullSkinVert = nullptr;
    m_hullFrag = nullptr;
    m_hullDepthPipe = nullptr;
    m_hullDepthSkinPipe = nullptr;
    m_hullDepthVert = nullptr;
    m_hullDepthSkinVert = nullptr;
    m_hullDepthFrag = nullptr;
    m_effectSkinVert = nullptr;
    m_transSkinVert = nullptr;
    m_effectVert = nullptr;
    m_fresnelFrag = nullptr;
    m_ghostFrag = nullptr;
    m_edgeFrag = nullptr;
    m_multiplyPipe = nullptr;
    m_multiplyFrag = nullptr;
    m_particleFrag = nullptr;
    m_spriteFrag = nullptr;
    m_spriteVert = nullptr;
    m_transFrag = nullptr;
    m_transVert = nullptr;
    for (int blend = 0; blend < 4; ++blend)
    {
        m_transPipe[blend] = nullptr;
        m_spritePipe[blend] = nullptr;
        m_particlePipe[blend] = nullptr;
    }
    m_subtractPipe = nullptr;
    m_distortionPipe[0] = nullptr;
    m_distortionPipe[1] = nullptr;
    m_distortionFrag = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        m_halfParticlePipe[i] = nullptr;
        m_halfTransPipe[i] = nullptr;
        m_halfDistortionPipe[i] = nullptr;
    }
    m_occlusionPipeline = nullptr;
    m_occlusionVert = nullptr;
    m_occlusionFrag = nullptr;
    m_occlusionGroup = nullptr;
    m_occlusionQueries = nullptr;
    m_occlusionResolve = nullptr;
    m_occlusionBoxes = nullptr;
    m_occlusionView = nullptr;
    m_occlusionRing.clear();
    m_occlusionRequests.clear();
    m_occlusionSlot = nullptr;
    m_occlusion.clear();
    m_halfMinMaxPipeline = nullptr;
    m_halfScenePipeline = nullptr;
    m_halfCompositePipeline = nullptr;
    m_halfMinMaxFrag = nullptr;
    m_halfSceneFrag = nullptr;
    m_halfCompositeFrag = nullptr;
    m_halfParticleFrag = nullptr;
    m_halfTransFrag = nullptr;
    m_halfDistortionFrag = nullptr;
    m_halfColorView = nullptr;
    m_halfColor = nullptr;
    m_halfMinMaxView = nullptr;
    m_halfMinMax = nullptr;
    m_halfSceneView = nullptr;
    m_halfScene = nullptr;
    m_uiPipeline = nullptr;
    m_uiFrag = nullptr;
    m_uiVert = nullptr;
    m_samplePipeline = nullptr;
    m_sampleFrag = nullptr;
    m_sampleVert = nullptr;
    m_uiSampler = nullptr;
    m_repeatSampler = nullptr;
    m_linearSampler = nullptr;
    m_nearestSampler = nullptr;
    m_trianglePipeline = nullptr;
    m_triangleFrag = nullptr;
    m_triangleVert = nullptr;
    m_surface = nullptr;
#if defined(__EMSCRIPTEN__)
    m_canvasBlitPipeline = nullptr;
    m_canvasBlitShader = nullptr;
    m_canvasBlitFormat = wgpu::TextureFormat::Undefined;
    m_canvasBlitLogged = false;
#endif
    m_queue = nullptr;
    m_device = nullptr;
    m_adapter = nullptr;
    m_instance = nullptr;
    m_ready = false;
    m_width = 0;
    m_height = 0;
}

bool WebGpuRenderSystem::requestPresentedCapture()
{
#if defined(__EMSCRIPTEN__)
    // The browser frame cannot wait for a GPU readback.
    return false;
#else
    m_captureReady = false;
    if (!m_ready || !m_offscreen || m_width <= 0 || m_height <= 0)
    {
        m_captureArmed = false;
        return false;
    }
    m_captureArmed = true;
    return true;
#endif
}

bool WebGpuRenderSystem::presentedCapturePending() const
{
#if defined(__EMSCRIPTEN__)
    // Copied and asked for, and neither here nor failed yet.
    return m_captureReadback && !m_captureReadback->failed;
#else
    return false;
#endif
}

bool WebGpuRenderSystem::requestHiddenCapture()
{
#if defined(__EMSCRIPTEN__)
    if (!m_ready || !m_offscreen || m_width <= 0 || m_height <= 0)
    {
        return false;
    }
    m_captureReadback.reset();
    m_captureReady = false;
    m_captureArmed = true;
#else
    if (!requestPresentedCapture())
    {
        return false;
    }
#endif
    m_hiddenFrame = true;
    return true;
}

#if defined(__EMSCRIPTEN__)
void WebGpuRenderSystem::copyCaptureAsync(wgpu::CommandEncoder& encoder)
{
    const auto width = static_cast<std::uint32_t>(m_width);
    const auto height = static_cast<std::uint32_t>(m_height);
    auto capture = std::make_shared<CaptureReadback>();
    capture->width = width;
    capture->height = height;
    capture->bytesPerRow = (width * 4u + 255u) & ~255u;
    capture->size = static_cast<std::uint64_t>(capture->bytesPerRow) * height;
    wgpu::BufferDescriptor bufferDesc;
    bufferDesc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    bufferDesc.size = capture->size;
    capture->buffer = m_device.CreateBuffer(&bufferDesc);
    if (!capture->buffer)
    {
        capture->failed = true;
        m_captureReadback = capture;
        return;
    }
    wgpu::TexelCopyTextureInfo source;
    source.texture = m_offscreen;
    source.aspect = wgpu::TextureAspect::All;
    wgpu::TexelCopyBufferInfo destination;
    destination.buffer = capture->buffer;
    destination.layout.bytesPerRow = capture->bytesPerRow;
    destination.layout.rowsPerImage = height;
    const wgpu::Extent3D extent = {width, height, 1};
    encoder.CopyTextureToBuffer(&source, &destination, &extent);
    m_captureReadback = capture;
}

void WebGpuRenderSystem::requestCaptureMap()
{
    std::shared_ptr<CaptureReadback> held = m_captureReadback;
    if (!held || held->failed || !held->buffer)
    {
        return;
    }
    held->buffer.MapAsync(
        wgpu::MapMode::Read,
        0,
        static_cast<std::size_t>(held->size),
        wgpu::CallbackMode::AllowSpontaneous,
        [held](wgpu::MapAsyncStatus status, wgpu::StringView) {
            if (status == wgpu::MapAsyncStatus::Success)
            {
                held->mapped = true;
            }
            else
            {
                held->failed = true;
            }
        });
}

void WebGpuRenderSystem::collectCaptureAsync()
{
    std::shared_ptr<CaptureReadback> capture = m_captureReadback;
    if (!capture || (!capture->mapped && !capture->failed))
    {
        return;
    }
    m_captureReadback.reset();
    // The window may have changed its size since: the picture would not be this frame's.
    if (capture->failed || capture->width != static_cast<std::uint32_t>(m_width) ||
        capture->height != static_cast<std::uint32_t>(m_height))
    {
        if (capture->mapped)
        {
            capture->buffer.Unmap();
        }
        return;
    }
    const auto* bytes =
        static_cast<const std::uint8_t*>(capture->buffer.GetConstMappedRange(0, static_cast<std::size_t>(capture->size)));
    if (!bytes)
    {
        capture->buffer.Unmap();
        return;
    }
    m_pixels.resize(static_cast<std::size_t>(capture->width) * capture->height * 4u);
    for (std::uint32_t y = 0; y < capture->height; ++y)
    {
        std::memcpy(
            m_pixels.data() + static_cast<std::size_t>(y) * capture->width * 4u,
            bytes + static_cast<std::size_t>(y) * capture->bytesPerRow,
            static_cast<std::size_t>(capture->width) * 4u);
    }
    capture->buffer.Unmap();
    m_pixelsReady = true;
    m_captureReady = true;
}
#endif

bool WebGpuRenderSystem::readPresentedCapture(int& width, int& height, const std::uint8_t*& rgba)
{
#if defined(__EMSCRIPTEN__)
    collectCaptureAsync();
#endif
    m_captureArmed = false;
    if (!m_captureReady || !m_pixelsReady || m_width <= 0 || m_height <= 0 ||
        m_pixels.size() < static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height) * 4u)
    {
        m_captureReady = false;
        return false;
    }
    m_captureReady = false;
    width = m_width;
    height = m_height;
    // The offscreen target holds the tonemapped picture before the sRGB encode. In the browser
    // the blit to the canvas does that encode, and on the desktop nothing is presented. A
    // capture is the picture as shown, so it gets the same encode here: without it a
    // screenshot stores display-linear values and looks far darker than the other
    // renderers. copyFrame keeps the raw target, which is what the tests read.
    static std::uint8_t encoded[256];
    static bool encodedReady = false;
    if (!encodedReady)
    {
        for (int value = 0; value < 256; ++value)
        {
            const float x = static_cast<float>(value) / 255.f;
            const float y = x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.f / 2.4f) - 0.055f;
            encoded[value] = static_cast<std::uint8_t>(y * 255.f + 0.5f);
        }
        encodedReady = true;
    }
    const std::size_t count = static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height) * 4u;
    m_capturePixels.resize(count);
    for (std::size_t i = 0; i < count; i += 4u)
    {
        m_capturePixels[i] = encoded[m_pixels[i]];
        m_capturePixels[i + 1u] = encoded[m_pixels[i + 1u]];
        m_capturePixels[i + 2u] = encoded[m_pixels[i + 2u]];
        m_capturePixels[i + 3u] = m_pixels[i + 3u];
    }
    rgba = m_capturePixels.data();
    return true;
}

bool WebGpuRenderSystem::copyFrame(int* width, int* height, std::uint8_t* dst, int dstBytes) const
{
    if (!m_pixelsReady || !width || !height || !dst || m_width <= 0 || m_height <= 0)
    {
        return false;
    }
    const int need = m_width * m_height * 4;
    if (dstBytes < need)
    {
        return false;
    }
    *width = m_width;
    *height = m_height;
    std::memcpy(dst, m_pixels.data(), static_cast<std::size_t>(need));
    return true;
}

void WebGpuRenderSystem::recreateGBuffer(int width, int height)
{
    // The kept bind groups hold views of the targets made again here.
    dropCachedGroups();
    m_albedoView = nullptr;
    m_albedo = nullptr;
    m_normalView = nullptr;
    m_normal = nullptr;
    m_decalNormalCopyView = nullptr;
    m_decalNormalCopy = nullptr;
    m_depthView = nullptr;
    m_depth = nullptr;
    m_depthMirrorView = nullptr;
    m_depthMirror = nullptr;
    m_depthColorView = nullptr;
    m_depthColor = nullptr;
    m_hdrView = nullptr;
    m_hdr = nullptr;
    m_dofGroup = nullptr;
    m_dofView = nullptr;
    m_dof = nullptr;
    dropBloomTargets();
    if (!m_device || !m_packNormals || width <= 0 || height <= 0)
    {
        return;
    }

    auto makeColor = [&](wgpu::Texture& texture, wgpu::TextureView& view, wgpu::TextureFormat format, const char* step, bool copySource) {
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        if (copySource)
        {
            desc.usage = desc.usage | wgpu::TextureUsage::CopySrc;
        }
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        desc.format = format;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        texture = m_device.CreateTexture(&desc);
        if (!acceptShader(step) || !texture)
        {
            texture = nullptr;
            return false;
        }
        view = texture.CreateView();
        return static_cast<bool>(view);
    };

    if (!makeColor(m_albedo, m_albedoView, wgpu::TextureFormat::RGBA8UnormSrgb, "albedo", false) ||
        !makeColor(m_normal, m_normalView, wgpu::TextureFormat::RG11B10Ufloat, "normal", true) ||
        // R32Float is unfilterable, so the debug shader's sampler2D cannot bind it.
        // RG16Float is the sampleable copy, red the depth; the attachment stays Depth32Float.
        // Green is 1 on Disney's skin (gbuffer_cube.frag), the stencil bit of the desktop, which
        // the skin scatter keeps to: this G-buffer has no stencil.
        !makeColor(m_depthColor, m_depthColorView, wgpu::TextureFormat::RG16Float, "depth color", false))
    {
        m_albedoView = nullptr;
        m_albedo = nullptr;
        m_normalView = nullptr;
        m_normal = nullptr;
        m_depthColorView = nullptr;
        m_depthColor = nullptr;
        return;
    }

    wgpu::TextureDescriptor depthDesc;
    // CopySrc: its depths are copied to a buffer for the virtual geometry's compute programs,
    // when the scene's other meshes are to hide its clusters.
    depthDesc.usage =
        wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopySrc;
    depthDesc.dimension = wgpu::TextureDimension::e2D;
    depthDesc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    depthDesc.format = wgpu::TextureFormat::Depth32Float;
    depthDesc.mipLevelCount = 1;
    depthDesc.sampleCount = 1;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_depth = m_device.CreateTexture(&depthDesc);
    if (!acceptShader("depth") || !m_depth)
    {
        m_depth = nullptr;
        m_albedoView = nullptr;
        m_albedo = nullptr;
        m_normalView = nullptr;
        m_normal = nullptr;
        m_depthColorView = nullptr;
        m_depthColor = nullptr;
        return;
    }
    wgpu::TextureViewDescriptor depthView;
    depthView.aspect = wgpu::TextureAspect::DepthOnly;
    depthView.dimension = wgpu::TextureViewDimension::e2D;
    depthView.mipLevelCount = 1;
    depthView.arrayLayerCount = 1;
    m_depthView = m_depth.CreateView(&depthView);

    // The transparent pass reads this copy. The geometry pass keeps m_depth.
    wgpu::TextureDescriptor mirrorDesc = depthDesc;
    mirrorDesc.usage = wgpu::TextureUsage::RenderAttachment;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_depthMirror = m_device.CreateTexture(&mirrorDesc);
    if (!acceptShader("depth mirror") || !m_depthMirror)
    {
        m_depthMirror = nullptr;
        m_depthMirrorView = nullptr;
    }
    else
    {
        m_depthMirrorView = m_depthMirror.CreateView(&depthView);
        if (!m_depthMirrorView)
        {
            m_depthMirror = nullptr;
        }
    }

    // RGBA16Float is the filterable HDR target the tonemap samples. A failed
    // HDR target leaves the G-buffer in place, so the debug view still runs. It is a copy
    // source for the heat haze's picture (m_sceneGrab).
    if (!makeColor(m_hdr, m_hdrView, wgpu::TextureFormat::RGBA16Float, "hdr", true))
    {
        m_hdrView = nullptr;
        m_hdr = nullptr;
    }
    // The motion pass's velocity (motionPass), and the histories it was read against.
    m_motionView = nullptr;
    m_motion = nullptr;
    m_motionDrawn = false;
    m_taaValid = false;
    m_temporalValid = false;
    {
        wgpu::TextureDescriptor motion;
        motion.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        motion.dimension = wgpu::TextureDimension::e2D;
        motion.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        motion.format = wgpu::TextureFormat::RGBA16Float;
        motion.mipLevelCount = 1;
        motion.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_motion = m_device.CreateTexture(&motion);
        if (!acceptShader("motion target") || !m_motion)
        {
            m_motion = nullptr;
        }
        else
        {
            m_motionView = m_motion.CreateView();
        }
    }
    m_blurView = nullptr;
    m_blur = nullptr;
    m_blurDrawn = false;
    m_dofSource = nullptr;
    {
        wgpu::TextureDescriptor blur;
        blur.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        blur.dimension = wgpu::TextureDimension::e2D;
        blur.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        blur.format = wgpu::TextureFormat::RGBA16Float;
        blur.mipLevelCount = 1;
        blur.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_blur = m_device.CreateTexture(&blur);
        if (!acceptShader("motion blur target") || !m_blur)
        {
            m_blur = nullptr;
        }
        else
        {
            m_blurView = m_blur.CreateView();
        }
    }
    // The screen masks the light pass reads (screenMasksPass): written before it is first read.
    m_screenMasksView = nullptr;
    m_screenMasks = nullptr;
    m_screenMasksWhite = false;
    {
        wgpu::TextureDescriptor masks;
        masks.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        masks.dimension = wgpu::TextureDimension::e2D;
        masks.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        masks.format = wgpu::TextureFormat::RG8Unorm;
        masks.mipLevelCount = 1;
        masks.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_screenMasks = m_device.CreateTexture(&masks);
        if (!acceptShader("screen masks") || !m_screenMasks)
        {
            m_screenMasks = nullptr;
        }
        else
        {
            m_screenMasksView = m_screenMasks.CreateView();
        }
        // GTAO's bent normal, the masks pass's second target, as the desktop's RGBA8.
        m_bentNormalView = nullptr;
        m_bentNormal = nullptr;
        masks.format = wgpu::TextureFormat::RGBA8Unorm;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_bentNormal = m_device.CreateTexture(&masks);
        if (!acceptShader("bent normal") || !m_bentNormal)
        {
            m_bentNormal = nullptr;
        }
        else
        {
            m_bentNormalView = m_bentNormal.CreateView();
        }
    }
    // The indirect light's, the light shafts' and the half-resolution particles' targets follow
    // the render size (ensureIndirectTargets, ensureShaftTargets, ensureHalfTargets).
    m_shaftsView = nullptr;
    m_shafts = nullptr;
    m_shaftsFogView = nullptr;
    m_shaftsFog = nullptr;
    m_shaftsFogDirty = false;
    m_shaftsWidth = 0;
    m_shaftsHeight = 0;
    m_indirectView = nullptr;
    m_indirect = nullptr;
    m_indirectHistoryView = nullptr;
    m_indirectHistory = nullptr;
    m_indirectWidth = 0;
    m_indirectHeight = 0;
    m_halfColorView = nullptr;
    m_halfColor = nullptr;
    m_halfMinMaxView = nullptr;
    m_halfMinMax = nullptr;
    m_halfSceneView = nullptr;
    m_halfScene = nullptr;
    m_halfWidth = 0;
    m_halfHeight = 0;
    // The lit picture as it stands before the transparent pass, for the heat haze to bend
    // (transparentPass copies it there). Without it those particles are left out.
    m_sceneGrabView = nullptr;
    m_sceneGrab = nullptr;
    if (m_hdr)
    {
        wgpu::TextureDescriptor grab;
        grab.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
        grab.dimension = wgpu::TextureDimension::e2D;
        grab.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        grab.format = wgpu::TextureFormat::RGBA16Float;
        grab.mipLevelCount = 1;
        grab.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_sceneGrab = m_device.CreateTexture(&grab);
        if (!acceptShader("scene copy") || !m_sceneGrab)
        {
            m_sceneGrab = nullptr;
        }
        else
        {
            m_sceneGrabView = m_sceneGrab.CreateView();
        }
    }
    // The depth of field writes the lit picture here. Without it the picture stays sharp.
    m_dofGroup = nullptr;
    if (!m_hdrView || !makeColor(m_dof, m_dofView, wgpu::TextureFormat::RGBA16Float, "depth of field", false))
    {
        m_dofView = nullptr;
        m_dof = nullptr;
    }
    else
    {
        int levelW = width;
        int levelH = height;
        for (int level = 0; level < bloom::kLevels; ++level)
        {
            levelW = std::max(1, levelW / 2);
            levelH = std::max(1, levelH / 2);
            wgpu::TextureDescriptor bloomDesc;
            bloomDesc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
            bloomDesc.dimension = wgpu::TextureDimension::e2D;
            bloomDesc.size = {static_cast<std::uint32_t>(levelW), static_cast<std::uint32_t>(levelH), 1};
            bloomDesc.format = wgpu::TextureFormat::RGBA16Float;
            bloomDesc.mipLevelCount = 1;
            bloomDesc.sampleCount = 1;
            m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
            m_bloomTex[level] = m_device.CreateTexture(&bloomDesc);
            if (!acceptShader("bloom target") || !m_bloomTex[level])
            {
                dropBloomTargets();
                break;
            }
            m_bloomView[level] = m_bloomTex[level].CreateView();
            if (!m_bloomView[level])
            {
                dropBloomTargets();
                break;
            }
            m_bloomW[level] = levelW;
            m_bloomH[level] = levelH;
        }
    }

    // The normal pass writes the live normal, so it samples this copy.
    wgpu::TextureDescriptor copyDesc;
    copyDesc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    copyDesc.dimension = wgpu::TextureDimension::e2D;
    copyDesc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    copyDesc.format = wgpu::TextureFormat::RG11B10Ufloat;
    copyDesc.mipLevelCount = 1;
    copyDesc.sampleCount = 1;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_decalNormalCopy = m_device.CreateTexture(&copyDesc);
    if (!acceptShader("decal normal copy") || !m_decalNormalCopy)
    {
        m_decalNormalCopy = nullptr;
        m_decalNormalCopyView = nullptr;
        return;
    }
    m_decalNormalCopyView = m_decalNormalCopy.CreateView();
}

void WebGpuRenderSystem::createGeometryPipeline()
{
    m_geometryPipeline = nullptr;
    m_geometryFrag = nullptr;
    m_geometryVert = nullptr;
    if (!m_device || !m_packNormals)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "gbuffer_cube.vert.wgsl");
    const std::string fragment = readText(dir / "gbuffer_cube.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU cube WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_geometryVert = moduleFrom(vertex);
    if (!acceptShader("cube vertex"))
    {
        m_geometryVert = nullptr;
        return;
    }
    m_geometryFrag = moduleFrom(fragment);
    if (!acceptShader("cube fragment"))
    {
        m_geometryVert = nullptr;
        m_geometryFrag = nullptr;
        return;
    }

    static_assert(sizeof(Vertex) % 4u == 0u, "vertex buffer size must be a multiple of 4");
    wgpu::VertexAttribute attributes[6];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x3;
    attributes[1].offset = offsetof(Vertex, normal);
    attributes[1].shaderLocation = 1;
    attributes[2].format = wgpu::VertexFormat::Float32x3;
    attributes[2].offset = offsetof(Vertex, color);
    attributes[2].shaderLocation = 2;
    attributes[3].format = wgpu::VertexFormat::Float32x2;
    attributes[3].offset = offsetof(Vertex, texCoord);
    attributes[3].shaderLocation = 3;
    attributes[4].format = wgpu::VertexFormat::Float32x3;
    attributes[4].offset = offsetof(Vertex, tangent);
    attributes[4].shaderLocation = 4;
    attributes[5].format = wgpu::VertexFormat::Float32;
    attributes[5].offset = offsetof(Vertex, bitangentSign);
    attributes[5].shaderLocation = 5;
    wgpu::VertexBufferLayout bufferLayout;
    bufferLayout.stepMode = wgpu::VertexStepMode::Vertex;
    bufferLayout.arrayStride = sizeof(Vertex);
    bufferLayout.attributeCount = 6;
    bufferLayout.attributes = attributes;

    wgpu::ColorTargetState targets[3];
    targets[0].format = wgpu::TextureFormat::RGBA8UnormSrgb;
    targets[1].format = wgpu::TextureFormat::RG11B10Ufloat;
    targets[2].format = wgpu::TextureFormat::RG16Float;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_geometryFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 3;
    fragmentState.targets = targets;

    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::True;
    depth.depthCompare = wgpu::CompareFunction::Greater;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_geometryVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 1;
    pipeline.vertex.buffers = &bufferLayout;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_geometryPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("cube pipeline"))
    {
        m_geometryPipeline = nullptr;
        m_geometryFrag = nullptr;
        m_geometryVert = nullptr;
    }
}

void WebGpuRenderSystem::createInstancedPipeline()
{
    // The geometry pipeline with one more vertex buffer, read once an instance: the world
    // matrix of each copy (InstanceMatrices::world). The same fragment shader.
    m_instancedPipeline = nullptr;
    m_instancedVert = nullptr;
    m_instancedSkinPipeline = nullptr;
    m_instancedSkinVert = nullptr;
    if (!m_device || !m_geometryFrag)
    {
        return;
    }
    const auto moduleFrom = [this](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(moduleDirectory() / "shaders" / "webgpu" / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL; drawMeshInstances draws less", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor moduleDesc;
        moduleDesc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&moduleDesc);
        return acceptShader(step) ? module : nullptr;
    };
    m_instancedVert = moduleFrom("gbuffer_cube_instanced.vert.wgsl", "instanced vertex");
    m_instancedSkinVert = moduleFrom("gbuffer_skin_instanced.vert.wgsl", "instanced skin vertex");
    if (!m_instancedVert)
    {
        return;
    }

    wgpu::VertexAttribute attributes[6];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x3;
    attributes[1].offset = offsetof(Vertex, normal);
    attributes[1].shaderLocation = 1;
    attributes[2].format = wgpu::VertexFormat::Float32x3;
    attributes[2].offset = offsetof(Vertex, color);
    attributes[2].shaderLocation = 2;
    attributes[3].format = wgpu::VertexFormat::Float32x2;
    attributes[3].offset = offsetof(Vertex, texCoord);
    attributes[3].shaderLocation = 3;
    attributes[4].format = wgpu::VertexFormat::Float32x3;
    attributes[4].offset = offsetof(Vertex, tangent);
    attributes[4].shaderLocation = 4;
    attributes[5].format = wgpu::VertexFormat::Float32;
    attributes[5].offset = offsetof(Vertex, bitangentSign);
    attributes[5].shaderLocation = 5;
    wgpu::VertexAttribute columns[4];
    for (std::uint32_t column = 0; column < 4; ++column)
    {
        columns[column].format = wgpu::VertexFormat::Float32x4;
        columns[column].offset = offsetof(InstanceMatrices, world) + column * 4 * sizeof(float);
        columns[column].shaderLocation = 6 + column;
    }
    wgpu::VertexBufferLayout layouts[2];
    layouts[0].stepMode = wgpu::VertexStepMode::Vertex;
    layouts[0].arrayStride = sizeof(Vertex);
    layouts[0].attributeCount = 6;
    layouts[0].attributes = attributes;
    layouts[1].stepMode = wgpu::VertexStepMode::Instance;
    layouts[1].arrayStride = sizeof(InstanceMatrices);
    layouts[1].attributeCount = 4;
    layouts[1].attributes = columns;

    wgpu::ColorTargetState targets[3];
    targets[0].format = wgpu::TextureFormat::RGBA8UnormSrgb;
    targets[1].format = wgpu::TextureFormat::RG11B10Ufloat;
    targets[2].format = wgpu::TextureFormat::RG16Float;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_geometryFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 3;
    fragmentState.targets = targets;
    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::True;
    depth.depthCompare = wgpu::CompareFunction::Greater;
    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_instancedVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 2;
    pipeline.vertex.buffers = layouts;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_instancedPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("instanced pipeline"))
    {
        m_instancedPipeline = nullptr;
        m_instancedVert = nullptr;
    }
    // The batches: the same pipeline, with the clip matrix of each instance read too
    // (gbuffer_cube_batched.vert). Without it every mesh is a draw of its own.
    m_batchPipeline = nullptr;
    m_batchVert = moduleFrom("gbuffer_cube_batched.vert.wgsl", "batched vertex");
    if (m_batchVert)
    {
        wgpu::VertexAttribute both[8];
        for (std::uint32_t column = 0; column < 4; ++column)
        {
            both[column] = columns[column];
            both[4 + column].format = wgpu::VertexFormat::Float32x4;
            both[4 + column].offset = offsetof(InstanceMatrices, clip) + column * 4 * sizeof(float);
            both[4 + column].shaderLocation = 10 + column;
        }
        wgpu::VertexBufferLayout batchLayouts[2];
        batchLayouts[0] = layouts[0];
        batchLayouts[1] = layouts[1];
        batchLayouts[1].attributeCount = 8;
        batchLayouts[1].attributes = both;
        pipeline.vertex.module = m_batchVert;
        pipeline.vertex.buffers = batchLayouts;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_batchPipeline = m_device.CreateRenderPipeline(&pipeline);
        if (!acceptShader("batched pipeline"))
        {
            m_batchPipeline = nullptr;
            m_batchVert = nullptr;
        }
        pipeline.vertex.module = m_instancedVert;
        pipeline.vertex.buffers = layouts;
    }
    if (!m_instancedSkinVert)
    {
        return;
    }
    // The same with the skin's joints and weights between: the instance's columns move to
    // 8 to 11, where the skin leaves room (gbuffer_skin_instanced.vert).
    wgpu::VertexAttribute skinAttributes[2];
    skinAttributes[0].format = wgpu::VertexFormat::Uint16x4;
    skinAttributes[0].offset = offsetof(SkinInfluence, joints);
    skinAttributes[0].shaderLocation = 6;
    skinAttributes[1].format = wgpu::VertexFormat::Float32x4;
    skinAttributes[1].offset = offsetof(SkinInfluence, weights);
    skinAttributes[1].shaderLocation = 7;
    wgpu::VertexAttribute skinColumns[4];
    for (std::uint32_t column = 0; column < 4; ++column)
    {
        skinColumns[column] = columns[column];
        skinColumns[column].shaderLocation = 8 + column;
    }
    wgpu::VertexBufferLayout skinLayouts[3];
    skinLayouts[0] = layouts[0];
    skinLayouts[1].stepMode = wgpu::VertexStepMode::Vertex;
    skinLayouts[1].arrayStride = sizeof(SkinInfluence);
    skinLayouts[1].attributeCount = 2;
    skinLayouts[1].attributes = skinAttributes;
    skinLayouts[2] = layouts[1];
    skinLayouts[2].attributes = skinColumns;
    pipeline.vertex.module = m_instancedSkinVert;
    pipeline.vertex.bufferCount = 3;
    pipeline.vertex.buffers = skinLayouts;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_instancedSkinPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("instanced skin pipeline"))
    {
        m_instancedSkinPipeline = nullptr;
        m_instancedSkinVert = nullptr;
    }
}

void WebGpuRenderSystem::drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& run)
{
    const std::uint32_t count = run.count;
    if (!m_frameOpen || count == 0 || run.firstRecord == 0 || !m_instancedPipeline)
    {
        return;
    }
    InstancedDraw draw;
    draw.instances = m_compute.buffer(run.instances);
    // The run has to be inside the buffer.
    if (!draw.instances || m_compute.bufferBytes(run.instances) <
                               (static_cast<std::size_t>(run.firstRecord) + count) * sizeof(InstanceMatrices))
    {
        return;
    }
    if (run.indirect != 0 && (run.indirectOffset & 3) == 0 && run.indirectOffset + 20 <= m_compute.bufferBytes(run.indirect))
    {
        draw.indirect = m_compute.buffer(run.indirect);
        draw.indirectOffset = run.indirectOffset;
    }
    std::uint32_t stored = 0;
    if (!meshBuffers(mesh, draw.vertices, draw.indices, stored))
    {
        return;
    }
    // stored counts the coarse ranges after the authored indices: a run may draw those.
    std::uint32_t authored = 0;
    mhMeshIndices(&mesh, &authored);
    draw.indexOffset = run.indexCount > 0 ? run.indexOffset : 0;
    draw.indexCount = run.indexCount > 0 ? run.indexCount : authored;
    if (draw.indexOffset > stored || draw.indexCount > stored - draw.indexOffset)
    {
        return;
    }
    draw.firstRecord = run.firstRecord;
    // One pose for the run: the skinned pipeline, when the mesh has a skin.
    const bool posed = run.skinPalette && run.skinCount > 0 && m_instancedSkinPipeline && ensureSkinBuffer(mesh, draw.skin);
    const wgpu::RenderPipeline& pipeline = posed ? m_instancedSkinPipeline : m_instancedPipeline;
    MaterialDrawInfo surface;
    mhMaterialDrawInfo(&material, &surface);
    // The shader drawMesh would pick for this material under this style.
    MeshDrawInput planInput;
    planInput.mesh = &mesh;
    planInput.material = &material;
    planInput.indexCount = stored;
    MeshDrawView planView;
    planView.viewProj = m_projection * m_view;
    planView.cameraPos = m_cameraPos;
    planView.style = m_notedStyle;
    planView.softToon = &softToon();
    const MeshDrawPlan plan = planMeshDraw(planInput, planView);
    if (plan.route != MeshRoute::Surface)
    {
        return;
    }
    // The block of gbuffer_cube.vert. Here mvp is the view-projection alone.
    struct CubeBlock
    {
        float mvp[16];
        float model[16];
        float color[4];
        float surface0[4];
        float surface1[4];
        float surface2[4];
        float surface3[4];
        float surface4[4];
    };
    CubeBlock cube{};
    const Matrix4 viewProj = screenClip(m_projection) * m_view;
    const Matrix4 identity = Matrix4::identity();
    std::memcpy(cube.mvp, viewProj.m, sizeof(cube.mvp));
    std::memcpy(cube.model, identity.m, sizeof(cube.model));
    cube.color[0] = surface.albedoColor.x;
    cube.color[1] = surface.albedoColor.y;
    cube.color[2] = surface.albedoColor.z;
    cube.color[3] = 1.f;
    fillSurfaceParams(cube.surface0, cube.surface1, plan.shaderName, plan.alphaTested, surface);
    if (visualStyleIsPainted(m_notedStyle))
    {
        cube.surface1[3] =
            1.f + paintedSurfaceCode(m_notedStyle, watercolorObjectKey(&mesh, identity), watercolor(), pencil());
    }
    draw.uniform = frameUniformWith(&cube, sizeof(cube));
    wgpu::BindGroupEntry entries[2];
    entries[0].binding = 0;
    entries[0].buffer = draw.uniform;
    entries[0].offset = 0;
    entries[0].size = sizeof(cube);
    if (posed)
    {
        SkinPaletteBlock block;
        fillSkinPaletteBlock(block, run.skinPalette, std::min(run.skinCount, static_cast<std::uint32_t>(kMaxSkinBones)));
        // A horde's poses are baked: the same bytes every frame, so no write after the first.
        draw.palette = frameUniformWith(&block, sizeof(block));
        entries[1].binding = 1;
        entries[1].buffer = draw.palette;
        entries[1].offset = 0;
        entries[1].size = sizeof(block);
    }
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(pipeline, 0);
    groupDesc.entryCount = posed ? 2 : 1;
    groupDesc.entries = entries;
    draw.group = draw.uniform && (!posed || draw.palette) ? cachedGroup(groupDesc) : nullptr;
    draw.albedoGroup = makeSurfaceBindGroup(pipeline, surface);
    if (!acceptFrameObject("instanced bind") || !draw.uniform || !draw.group || !draw.albedoGroup)
    {
        return;
    }
    if (!posed)
    {
        draw.skin = nullptr;
    }
    draw.count = count;
    draw.castShadows = run.castShadows;
    draw.stillKey = run.stillKey;
    m_instanced.push_back(draw);
}

void WebGpuRenderSystem::drawInstanced(wgpu::RenderPassEncoder& pass)
{
    if (!m_instancedPipeline)
    {
        return;
    }
    for (const InstancedDraw& draw : m_instanced)
    {
        pass.SetPipeline(draw.skin ? m_instancedSkinPipeline : m_instancedPipeline);
        pass.SetBindGroup(0, draw.group);
        pass.SetBindGroup(1, draw.albedoGroup);
        pass.SetVertexBuffer(0, draw.vertices);
        if (draw.skin)
        {
            pass.SetVertexBuffer(1, draw.skin);
        }
        // The instances start at the run's first record: the first instance is always 0.
        pass.SetVertexBuffer(
            draw.skin ? 2 : 1,
            draw.instances,
            static_cast<std::uint64_t>(draw.firstRecord) * sizeof(InstanceMatrices),
            static_cast<std::uint64_t>(draw.count) * sizeof(InstanceMatrices));
        pass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
        if (draw.indirect)
        {
            pass.DrawIndexedIndirect(draw.indirect, draw.indirectOffset);
            recordDraw(DrawBucket::Opaque, draw.indexCount * draw.count);
        }
        else
        {
            pass.DrawIndexed(draw.indexCount, draw.count, draw.indexOffset, 0, 0);
            recordDraw(DrawBucket::Opaque, draw.indexCount * draw.count);
        }
    }
}

void WebGpuRenderSystem::createTerrainPipeline()
{
    m_terrainPipeline = nullptr;
    m_terrainFrag = nullptr;
    m_terrainVert = nullptr;
    if (!m_device || !m_packNormals)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "gbuffer_terrain_view.vert.wgsl");
    const std::string fragment = readText(dir / "gbuffer_terrain_view.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU terrain WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_terrainVert = moduleFrom(vertex);
    if (!acceptShader("terrain vertex"))
    {
        m_terrainVert = nullptr;
        return;
    }
    m_terrainFrag = moduleFrom(fragment);
    if (!acceptShader("terrain fragment"))
    {
        m_terrainVert = nullptr;
        m_terrainFrag = nullptr;
        return;
    }

    wgpu::VertexAttribute attributes[3];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x3;
    attributes[1].offset = offsetof(Vertex, normal);
    attributes[1].shaderLocation = 2;
    // The paint: the vertex colour and, right after it, its alpha.
    attributes[2].format = wgpu::VertexFormat::Float32x4;
    attributes[2].offset = offsetof(Vertex, color);
    attributes[2].shaderLocation = 5;
    wgpu::VertexBufferLayout bufferLayout;
    bufferLayout.stepMode = wgpu::VertexStepMode::Vertex;
    bufferLayout.arrayStride = sizeof(Vertex);
    bufferLayout.attributeCount = 3;
    bufferLayout.attributes = attributes;

    wgpu::ColorTargetState targets[3];
    targets[0].format = wgpu::TextureFormat::RGBA8UnormSrgb;
    targets[1].format = wgpu::TextureFormat::RG11B10Ufloat;
    targets[2].format = wgpu::TextureFormat::RG16Float;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_terrainFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 3;
    fragmentState.targets = targets;

    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::True;
    depth.depthCompare = wgpu::CompareFunction::Greater;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_terrainVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 1;
    pipeline.vertex.buffers = &bufferLayout;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_terrainPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("terrain pipeline"))
    {
        m_terrainPipeline = nullptr;
        m_terrainFrag = nullptr;
        m_terrainVert = nullptr;
    }
}

void WebGpuRenderSystem::createSkinPipeline()
{
    m_skinPipeline = nullptr;
    m_skinVert = nullptr;
    if (!m_device || !m_geometryFrag)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "gbuffer_skin_view.vert.wgsl");
    if (vertex.empty())
    {
        logError("WebGPU skin WGSL missing beside the DLL");
        return;
    }
    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = vertex.c_str();
    wgpu::ShaderModuleDescriptor desc;
    desc.nextInChain = &wgsl;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_skinVert = m_device.CreateShaderModule(&desc);
    if (!acceptShader("skin vertex"))
    {
        m_skinVert = nullptr;
        return;
    }

    static_assert(offsetof(SkinInfluence, weights) == 8u, "skin weights stay at byte 8");
    wgpu::VertexAttribute attributes[6];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x3;
    attributes[1].offset = offsetof(Vertex, normal);
    attributes[1].shaderLocation = 1;
    attributes[2].format = wgpu::VertexFormat::Float32x3;
    attributes[2].offset = offsetof(Vertex, color);
    attributes[2].shaderLocation = 2;
    attributes[3].format = wgpu::VertexFormat::Float32x2;
    attributes[3].offset = offsetof(Vertex, texCoord);
    attributes[3].shaderLocation = 3;
    attributes[4].format = wgpu::VertexFormat::Float32x3;
    attributes[4].offset = offsetof(Vertex, tangent);
    attributes[4].shaderLocation = 4;
    attributes[5].format = wgpu::VertexFormat::Float32;
    attributes[5].offset = offsetof(Vertex, bitangentSign);
    attributes[5].shaderLocation = 5;
    wgpu::VertexAttribute skinAttributes[2];
    skinAttributes[0].format = wgpu::VertexFormat::Uint16x4;
    skinAttributes[0].offset = offsetof(SkinInfluence, joints);
    skinAttributes[0].shaderLocation = 6;
    skinAttributes[1].format = wgpu::VertexFormat::Float32x4;
    skinAttributes[1].offset = offsetof(SkinInfluence, weights);
    skinAttributes[1].shaderLocation = 7;
    wgpu::VertexBufferLayout layouts[2];
    layouts[0].stepMode = wgpu::VertexStepMode::Vertex;
    layouts[0].arrayStride = sizeof(Vertex);
    layouts[0].attributeCount = 6;
    layouts[0].attributes = attributes;
    layouts[1].stepMode = wgpu::VertexStepMode::Vertex;
    layouts[1].arrayStride = sizeof(SkinInfluence);
    layouts[1].attributeCount = 2;
    layouts[1].attributes = skinAttributes;

    wgpu::ColorTargetState targets[3];
    targets[0].format = wgpu::TextureFormat::RGBA8UnormSrgb;
    targets[1].format = wgpu::TextureFormat::RG11B10Ufloat;
    targets[2].format = wgpu::TextureFormat::RG16Float;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_geometryFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 3;
    fragmentState.targets = targets;

    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::True;
    depth.depthCompare = wgpu::CompareFunction::Greater;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_skinVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 2;
    pipeline.vertex.buffers = layouts;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_skinPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("skin pipeline"))
    {
        m_skinPipeline = nullptr;
        m_skinVert = nullptr;
    }
}

void WebGpuRenderSystem::createDebugPipeline()
{
    m_debugPipeline = nullptr;
    m_debugFrag = nullptr;
    m_debugVert = nullptr;
    if (!m_device || !m_packNormals)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "gbuffer_debug.vert.wgsl");
    const std::string fragment = readText(dir / "gbuffer_debug_view.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU debug WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_debugVert = moduleFrom(vertex);
    if (!acceptShader("debug vertex"))
    {
        m_debugVert = nullptr;
        return;
    }
    m_debugFrag = moduleFrom(fragment);
    if (!acceptShader("debug fragment"))
    {
        m_debugVert = nullptr;
        m_debugFrag = nullptr;
        return;
    }

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_debugFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_debugVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_debugPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("debug pipeline"))
    {
        m_debugPipeline = nullptr;
        m_debugFrag = nullptr;
        m_debugVert = nullptr;
    }
}

wgpu::RenderPipeline WebGpuRenderSystem::makeDecalPipeline(
    const wgpu::ShaderModule& fragment,
    bool blend,
    wgpu::TextureFormat format,
    const char* label)
{
    if (!m_decalVert || !fragment)
    {
        return nullptr;
    }

    wgpu::BlendState blendState;
    blendState.color.operation = wgpu::BlendOperation::Add;
    blendState.color.srcFactor = wgpu::BlendFactor::SrcAlpha;
    blendState.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    blendState.alpha.operation = wgpu::BlendOperation::Add;
    blendState.alpha.srcFactor = wgpu::BlendFactor::Zero;
    blendState.alpha.dstFactor = wgpu::BlendFactor::One;

    wgpu::ColorTargetState target;
    target.format = format;
    if (blend)
    {
        target.blend = &blendState;
        target.writeMask = static_cast<wgpu::ColorWriteMask>(
            static_cast<std::uint64_t>(wgpu::ColorWriteMask::Red) |
            static_cast<std::uint64_t>(wgpu::ColorWriteMask::Green) |
            static_cast<std::uint64_t>(wgpu::ColorWriteMask::Blue));
    }
    wgpu::FragmentState fragmentState;
    fragmentState.module = fragment;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_decalVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 0;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    // The vertex compile negates clip Y, which reverses winding, and screenClip flips
    // camera Y once more (browser and desktop alike), so the winding matches Vulkan,
    // which culls front faces.
    pipeline.primitive.cullMode = wgpu::CullMode::Front;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    wgpu::RenderPipeline created = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader(label) || !created)
    {
        return nullptr;
    }
    return created;
}

void WebGpuRenderSystem::createDecalPipelines()
{
    m_decalPipeline = nullptr;
    m_decalNormalPipeline = nullptr;
    m_decalVert = nullptr;
    m_decalFrag = nullptr;
    m_decalNormalFrag = nullptr;
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "decal_view.vert.wgsl");
    const std::string fragment = readText(dir / "decal_view.frag.wgsl");
    const std::string normal = readText(dir / "decal_normal_view.frag.wgsl");
    if (vertex.empty() || fragment.empty() || normal.empty())
    {
        logError("WebGPU decal WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code, const char* step) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        if (!acceptShader(step) || !module)
        {
            return wgpu::ShaderModule{};
        }
        return module;
    };

    m_decalVert = moduleFrom(vertex, "decal vertex");
    m_decalFrag = moduleFrom(fragment, "decal fragment");
    m_decalNormalFrag = moduleFrom(normal, "decal normal fragment");
    if (!m_decalVert || !m_decalFrag || !m_decalNormalFrag)
    {
        m_decalVert = nullptr;
        m_decalFrag = nullptr;
        m_decalNormalFrag = nullptr;
        return;
    }
    m_decalPipeline = makeDecalPipeline(m_decalFrag, true, wgpu::TextureFormat::RGBA8UnormSrgb, "decal pipeline");
    m_decalNormalPipeline =
        makeDecalPipeline(m_decalNormalFrag, false, wgpu::TextureFormat::RG11B10Ufloat, "decal normal pipeline");
}

void WebGpuRenderSystem::ensureDecalWhite()
{
    if (m_decalWhiteView || !m_device)
    {
        return;
    }
    wgpu::TextureDescriptor desc;
    desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.size = {1, 1, 1};
    desc.format = wgpu::TextureFormat::RGBA8Unorm;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_decalWhite = m_device.CreateTexture(&desc);
    if (!acceptShader("decal white") || !m_decalWhite)
    {
        m_decalWhite = nullptr;
        return;
    }
    m_decalWhiteView = m_decalWhite.CreateView();
    std::uint8_t padded[256] = {};
    padded[0] = 255;
    padded[1] = 255;
    padded[2] = 255;
    padded[3] = 255;
    wgpu::TexelCopyTextureInfo dest;
    dest.texture = m_decalWhite;
    dest.mipLevel = 0;
    dest.aspect = wgpu::TextureAspect::All;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = 256;
    layout.rowsPerImage = 1;
    const wgpu::Extent3D size = {1, 1, 1};
    m_queue.WriteTexture(&dest, padded, sizeof(padded), &layout, &size);
}

Texture* WebGpuRenderSystem::whiteTexture()
{
    if (m_white)
    {
        return m_white.get();
    }
    const std::uint8_t white[4] = {255, 255, 255, 255};
    m_white.reset(
        createTextureFromBytes(1, 1, PixelFormat::RGBA8Unorm, white, GpuSamplerMode::ClampNearest).release());
    return m_white ? m_white.get() : nullptr;
}

void WebGpuRenderSystem::decalPass(wgpu::CommandEncoder& encoder)
{
    if (m_decals.empty())
    {
        return;
    }
    if (!m_decalPipeline || !m_albedoView || !m_normalView || !m_depthColorView || !m_nearestSampler)
    {
        if (!m_decalMissingLogged)
        {
            m_decalMissingLogged = true;
            logError("WebGPU decal pipeline is missing");
        }
        m_decals.clear();
        return;
    }

    const Matrix4 viewProj = screenClip(m_projection) * m_view;
    // The boxes draw into the G-buffer with screenClip. The fragment rebuilds the world
    // position with mhWorldFromDepthVk from its own G-buffer row, and that pairs with
    // vulkanClip: see lightPass.
    const Matrix4 invViewProj = (vulkanClip(m_projection) * m_view).inverse();
    struct Stamp
    {
        DecalPush push{};
        wgpu::TextureView albedo;
        wgpu::Sampler albedoSampler;
        wgpu::TextureView normal;
        wgpu::Sampler normalSampler;
        bool hasNormal = false;
    };
    std::vector<Stamp> stamps;
    stamps.reserve(m_decals.size());
    bool anyNormal = false;
    for (const DecalItem& item : m_decals)
    {
        Stamp stamp;
        if (!fillDecalPush(stamp.push, viewProj, item.world, item.local, item.color))
        {
            continue;
        }
        if (item.albedo && item.albedo->gpu())
        {
            auto* gpu = static_cast<WebGpuTexture*>(item.albedo->gpu());
            stamp.albedo = gpu->view();
            stamp.albedoSampler = samplerFor(gpu->sampler());
        }
        if (!stamp.albedo)
        {
            ensureDecalWhite();
            stamp.albedo = m_decalWhiteView;
            stamp.albedoSampler = m_nearestSampler;
        }
        if (!stamp.albedo || !stamp.albedoSampler)
        {
            continue;
        }
        if (item.normal && item.normal->gpu())
        {
            auto* gpu = static_cast<WebGpuTexture*>(item.normal->gpu());
            stamp.normal = gpu->view();
            stamp.normalSampler = samplerFor(gpu->sampler());
            stamp.hasNormal = static_cast<bool>(stamp.normal) && static_cast<bool>(stamp.normalSampler);
            anyNormal = anyNormal || stamp.hasNormal;
        }
        stamps.push_back(stamp);
    }
    m_decals.clear();
    if (stamps.empty())
    {
        return;
    }

    float frame[16];
    std::memcpy(frame, invViewProj.m, sizeof(frame));
    wgpu::BufferDescriptor frameDesc;
    frameDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    frameDesc.size = sizeof(frame);
    m_decalFrame = frameUniform(frameDesc.size);
    if (m_decalFrame)
    {
        m_queue.WriteBuffer(m_decalFrame, 0, frame, sizeof(frame));
    }
    m_decalBuffers.clear();
    m_decalGroups.clear();

    const bool drawNormals = anyNormal && m_decalNormalPipeline && m_decalNormalCopyView;
    std::vector<wgpu::BindGroup> albedoGroups(stamps.size());
    std::vector<wgpu::BindGroup> normalGroups(stamps.size());
    for (std::size_t i = 0; i < stamps.size(); ++i)
    {
        const Stamp& stamp = stamps[i];
        wgpu::BufferDescriptor pushDesc;
        pushDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        pushDesc.size = sizeof(stamp.push);
        wgpu::Buffer push = frameUniform(pushDesc.size);
        if (push)
        {
            m_queue.WriteBuffer(push, 0, &stamp.push, sizeof(stamp.push));
            m_decalBuffers.push_back(push);
        }
        auto makeGroup = [&](wgpu::RenderPipeline pipeline, wgpu::TextureView sceneNormal, bool withNormal) {
            wgpu::BindGroupEntry entries[10]{};
            int count = 0;
            auto addBuffer = [&](std::uint32_t binding, wgpu::Buffer buffer, std::uint64_t size) {
                entries[count].binding = binding;
                entries[count].buffer = buffer;
                entries[count].offset = 0;
                entries[count].size = size;
                ++count;
            };
            auto addView = [&](std::uint32_t binding, wgpu::TextureView view) {
                entries[count].binding = binding;
                entries[count].textureView = view;
                ++count;
            };
            auto addSampler = [&](std::uint32_t binding, wgpu::Sampler sampler) {
                entries[count].binding = binding;
                entries[count].sampler = sampler;
                ++count;
            };
            // Tint keeps the uniforms, then splits each sampler2D into a
            // texture and a sampler and shifts the later bindings by one.
            addBuffer(0, push, sizeof(stamp.push));
            addBuffer(1, m_decalFrame, sizeof(frame));
            addView(2, sceneNormal);
            addSampler(3, m_nearestSampler);
            addView(4, m_depthColorView);
            addSampler(5, m_nearestSampler);
            addView(6, stamp.albedo);
            addSampler(7, stamp.albedoSampler);
            if (withNormal)
            {
                addView(8, stamp.normal);
                addSampler(9, stamp.normalSampler);
            }
            wgpu::BindGroupDescriptor groupDesc;
            groupDesc.layout = layoutOf(pipeline, 0);
            groupDesc.entryCount = static_cast<std::uint32_t>(count);
            groupDesc.entries = entries;
            wgpu::BindGroup group = push && m_decalFrame ? cachedGroup(groupDesc) : nullptr;
            if (group)
            {
                m_decalGroups.push_back(group);
            }
            return group;
        };
        albedoGroups[i] = makeGroup(m_decalPipeline, m_normalView, false);
        if (drawNormals && stamp.hasNormal)
        {
            normalGroups[i] = makeGroup(m_decalNormalPipeline, m_decalNormalCopyView, true);
        }
    }
    if (!acceptFrameObject("decal bind") || !m_decalFrame)
    {
        return;
    }

    wgpu::RenderPassColorAttachment albedo;
    albedo.view = m_albedoView;
    albedo.loadOp = wgpu::LoadOp::Load;
    albedo.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor albedoPass;
    albedoPass.colorAttachmentCount = 1;
    albedoPass.colorAttachments = &albedo;
    wgpu::RenderPassEncoder albedoDraw = beginPass(encoder, albedoPass, GpuBucket::Geometry);
    albedoDraw.SetPipeline(m_decalPipeline);
    for (std::size_t i = 0; i < stamps.size(); ++i)
    {
        if (!albedoGroups[i])
        {
            continue;
        }
        albedoDraw.SetBindGroup(0, albedoGroups[i]);
        albedoDraw.Draw(static_cast<std::uint32_t>(kDecalBoxVertexCount));
    }
    albedoDraw.End();

    if (!drawNormals)
    {
        return;
    }
    wgpu::TexelCopyTextureInfo source;
    source.texture = m_normal;
    source.mipLevel = 0;
    source.aspect = wgpu::TextureAspect::All;
    wgpu::TexelCopyTextureInfo destination;
    destination.texture = m_decalNormalCopy;
    destination.mipLevel = 0;
    destination.aspect = wgpu::TextureAspect::All;
    const wgpu::Extent3D extent = {
        static_cast<std::uint32_t>(m_renderWidth), static_cast<std::uint32_t>(m_renderHeight), 1};
    encoder.CopyTextureToTexture(&source, &destination, &extent);

    wgpu::RenderPassColorAttachment normal;
    normal.view = m_normalView;
    normal.loadOp = wgpu::LoadOp::Load;
    normal.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor normalPass;
    normalPass.colorAttachmentCount = 1;
    normalPass.colorAttachments = &normal;
    wgpu::RenderPassEncoder normalDraw = beginPass(encoder, normalPass, GpuBucket::Geometry);
    normalDraw.SetPipeline(m_decalNormalPipeline);
    for (std::size_t i = 0; i < stamps.size(); ++i)
    {
        if (!normalGroups[i])
        {
            continue;
        }
        normalDraw.SetBindGroup(0, normalGroups[i]);
        normalDraw.Draw(static_cast<std::uint32_t>(kDecalBoxVertexCount));
    }
    normalDraw.End();
}

void WebGpuRenderSystem::geometryPass(wgpu::CommandEncoder& encoder)
{
    if (!m_geometryPipeline || !m_albedoView || !m_normalView || !m_depthColorView || !m_depthView)
    {
        return;
    }
    wgpu::RenderPassColorAttachment colors[3];
    colors[0].view = m_albedoView;
    colors[0].loadOp = wgpu::LoadOp::Clear;
    colors[0].storeOp = wgpu::StoreOp::Store;
    colors[0].clearValue = {0.0, 0.0, 0.0, 0.0};
    colors[1].view = m_normalView;
    colors[1].loadOp = wgpu::LoadOp::Clear;
    colors[1].storeOp = wgpu::StoreOp::Store;
    colors[1].clearValue = {0.0, 0.0, 0.0, 1.0};
    // A camera that draws to its far plane leaves out what is past it by the depth test
    // (kDrawnClearDepth): the depths and the copy of them the shaders read start there.
    const float nothingDrawn = sceneClearDepth(drawToFarPlane());
    colors[2].view = m_depthColorView;
    colors[2].loadOp = wgpu::LoadOp::Clear;
    colors[2].storeOp = wgpu::StoreOp::Store;
    colors[2].clearValue = {static_cast<double>(nothingDrawn), 0.0, 0.0, 1.0};
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view = m_depthView;
    depth.depthLoadOp = wgpu::LoadOp::Clear;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    depth.depthClearValue = nothingDrawn;
    depth.depthReadOnly = false;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 3;
    pass.colorAttachments = colors;
    pass.depthStencilAttachment = &depth;
    // The boxes of the meshes that asked are tested at the end of this pass (Occlusion.h).
    m_occlusionSlot = beginOcclusionQueries();
    if (m_occlusionSlot)
    {
        pass.occlusionQuerySet = m_occlusionQueries;
    }
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    // What the pass has set: a call that would set the same again is skipped, since each is a
    // call into the browser and neighbouring draws share most of this.
    PassState state;
    for (const GeometryDraw& draw : m_geometry)
    {
        if (!draw.group || draw.indexCount == 0 || !draw.visible)
        {
            continue;
        }
        const wgpu::RenderPipeline& pipeline = draw.skinned ? m_skinPipeline
            : (draw.terrain ? m_terrainPipeline : m_geometryPipeline);
        if (!pipeline || (!draw.terrain && !draw.albedoGroup))
        {
            continue;
        }
        state.pipeline(renderPass, pipeline);
        renderPass.SetBindGroup(0, draw.group);
        if (!draw.terrain)
        {
            state.group1(renderPass, draw.albedoGroup);
        }
        state.vertices(renderPass, 0, draw.vertices);
        if (draw.skinned)
        {
            state.vertices(renderPass, 1, draw.skin);
        }
        state.indices(renderPass, draw.indices);
        renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        recordDraw(DrawBucket::Opaque, draw.indexCount);
    }
    drawBatches(renderPass);
    drawInstanced(renderPass);
    if (m_sceneDepthSplit)
    {
        // The meshes are in the G-buffer: the pass ends, their depths go to the buffer the
        // virtual geometry asked for (a float a pixel, in rows as long as the buffer has
        // them), its compute programs run, and the pass begins again over what it holds.
        m_sceneDepthSplit = false;
        renderPass.End();
        wgpu::TexelCopyTextureInfo source;
        source.texture = m_depth;
        source.aspect = wgpu::TextureAspect::DepthOnly;
        wgpu::TexelCopyBufferInfo destination;
        destination.buffer = m_compute.buffer(m_virtualDraw.sceneDepth);
        destination.layout.bytesPerRow = m_virtualDraw.sceneDepthPitch * 4u;
        destination.layout.rowsPerImage = static_cast<std::uint32_t>(m_renderHeight);
        const wgpu::Extent3D extent = {static_cast<std::uint32_t>(m_renderWidth), static_cast<std::uint32_t>(m_renderHeight), 1};
        encoder.CopyTextureToBuffer(&source, &destination, &extent);
        m_compute.executeAfterScene(encoder);
        for (wgpu::RenderPassColorAttachment& color : colors)
        {
            color.loadOp = wgpu::LoadOp::Load;
        }
        depth.depthLoadOp = wgpu::LoadOp::Load;
        renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    }
    drawVirtual(renderPass);
    if (m_occlusionSlot)
    {
        issueOcclusionQueries(renderPass);
    }
    renderPass.End();
    if (m_occlusionSlot)
    {
        resolveOcclusionQueries(encoder);
    }
}

void WebGpuRenderSystem::drawBatches(wgpu::RenderPassEncoder& pass)
{
    if (!m_batchPipeline)
    {
        return;
    }
    std::vector<std::uint32_t>& order = m_batchOrder;
    order.clear();
    for (std::size_t i = 0; i < m_geometry.size(); ++i)
    {
        const GeometryDraw& draw = m_geometry[i];
        if (draw.batched && draw.visible && draw.indexCount > 0 && draw.albedoGroup)
        {
            order.push_back(static_cast<std::uint32_t>(i));
        }
    }
    if (order.empty())
    {
        return;
    }
    // Neighbours after the sort share the most: the block first, then the material, the
    // mesh and its range. Draws equal in all of it are one instanced draw. The order among
    // opaque draws does not show: the depth test decides.
    const auto sameBlock = [](const GeometryDraw& a, const GeometryDraw& b) {
        return std::memcmp(a.tail, b.tail, sizeof(a.tail)) == 0;
    };
    const auto sameRun = [&](const GeometryDraw& a, const GeometryDraw& b) {
        return sameBlock(a, b) && a.albedoGroup.Get() == b.albedoGroup.Get() && a.vertices.Get() == b.vertices.Get() &&
               a.indices.Get() == b.indices.Get() && a.firstIndex == b.firstIndex && a.indexCount == b.indexCount;
    };
    std::sort(order.begin(), order.end(), [&](std::uint32_t ia, std::uint32_t ib) {
        const GeometryDraw& a = m_geometry[ia];
        const GeometryDraw& b = m_geometry[ib];
        if (const int block = std::memcmp(a.tail, b.tail, sizeof(a.tail)))
        {
            return block < 0;
        }
        if (a.albedoGroup.Get() != b.albedoGroup.Get())
        {
            return std::less<>()(a.albedoGroup.Get(), b.albedoGroup.Get());
        }
        if (a.vertices.Get() != b.vertices.Get())
        {
            return std::less<>()(a.vertices.Get(), b.vertices.Get());
        }
        if (a.indices.Get() != b.indices.Get())
        {
            return std::less<>()(a.indices.Get(), b.indices.Get());
        }
        if (a.firstIndex != b.firstIndex)
        {
            return a.firstIndex < b.firstIndex;
        }
        if (a.indexCount != b.indexCount)
        {
            return a.indexCount < b.indexCount;
        }
        return ia < ib;
    });
    std::vector<InstanceMatrices>& records = m_batchRecords;
    records.resize(order.size());
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        const GeometryDraw& draw = m_geometry[order[i]];
        std::memcpy(records[i].world, draw.world.m, sizeof(records[i].world));
        std::memcpy(records[i].clip, draw.clipMvp.m, sizeof(records[i].clip));
    }
    wgpu::Buffer recordBuffer;
    std::uint32_t firstRecord = 0;
    if (!uploadRecords(records, recordBuffer, firstRecord))
    {
        return;
    }
    // The block of gbuffer_cube_batched.vert: its two matrices are not read.
    struct BatchBlock
    {
        float mvp[16];
        float model[16];
        float tail[24];
    };
    static_assert(sizeof(BatchBlock) == 224u, "the cube block");
    pass.SetPipeline(m_batchPipeline);
    pass.SetVertexBuffer(1, recordBuffer);
    PassState state;
    const GeometryDraw* blockOf = nullptr;
    for (std::size_t i = 0; i < order.size();)
    {
        const GeometryDraw& draw = m_geometry[order[i]];
        std::size_t end = i + 1;
        while (end < order.size() && sameRun(draw, m_geometry[order[end]]))
        {
            ++end;
        }
        if (!blockOf || !sameBlock(*blockOf, draw))
        {
            BatchBlock block{};
            const Matrix4 identity = Matrix4::identity();
            std::memcpy(block.mvp, identity.m, sizeof(block.mvp));
            std::memcpy(block.model, identity.m, sizeof(block.model));
            std::memcpy(block.tail, draw.tail, sizeof(block.tail));
            wgpu::Buffer uniform = frameUniformWith(&block, sizeof(block));
            if (!uniform)
            {
                return;
            }
            wgpu::BindGroupEntry entry;
            entry.binding = 0;
            entry.buffer = uniform;
            entry.offset = 0;
            entry.size = sizeof(block);
            wgpu::BindGroupDescriptor groupDesc;
            groupDesc.layout = layoutOf(m_batchPipeline, 0);
            groupDesc.entryCount = 1;
            groupDesc.entries = &entry;
            const wgpu::BindGroup group = cachedGroup(groupDesc);
            if (!group)
            {
                return;
            }
            pass.SetBindGroup(0, group);
            blockOf = &draw;
        }
        const std::uint32_t count = static_cast<std::uint32_t>(end - i);
        state.group1(pass, draw.albedoGroup);
        state.vertices(pass, 0, draw.vertices);
        state.indices(pass, draw.indices);
        pass.DrawIndexed(draw.indexCount, count, draw.firstIndex, 0, firstRecord + static_cast<std::uint32_t>(i));
        recordDraw(DrawBucket::Opaque, draw.indexCount * count);
        i = end;
    }
}

void WebGpuRenderSystem::drawShadowCaster(
    const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount, float push,
    float dissolve, float dissolveStyle)
{
    m_shadowOnlyNext = true;
    m_shadowPushNext = push > 0.f ? push : 0.f;
    drawMesh(mesh, material, world, indexOffset, indexCount, nullptr, 0, nullptr, 0, dissolve, dissolveStyle);
    m_shadowOnlyNext = false;
    m_shadowPushNext = 0.f;
}

void WebGpuRenderSystem::createVirtualPipelines()
{
    m_virtualHardwareTwoSidedPipeline = nullptr;
    m_virtualMotionHardwareTwoSidedPipeline = nullptr;
    m_virtualMotionHardwarePipeline = nullptr;
    m_virtualMotionPipeline = nullptr;
    m_virtualMotionVert = nullptr;
    m_virtualMotionFrag = nullptr;
    m_virtualMotionPixelFrag = nullptr;
    m_virtualHardwarePipeline = nullptr;
    m_virtualResolvePipeline = nullptr;
    m_virtualVert = nullptr;
    m_virtualFrag = nullptr;
    m_virtualResolveFrag = nullptr;
    if (!m_device || !m_tonemapVert)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const auto moduleFrom = [&](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(step) ? module : nullptr;
    };
    m_virtualVert = moduleFrom("virtual_hw_view.vert.wgsl", "virtual geometry vertex");
    m_virtualFrag = moduleFrom("virtual_hw_view.frag.wgsl", "virtual geometry fragment");
    m_virtualResolveFrag = moduleFrom("virtual_resolve_view.frag.wgsl", "virtual geometry resolve fragment");
    if (!m_virtualVert || !m_virtualFrag || !m_virtualResolveFrag)
    {
        logError("WebGPU virtual geometry is missing; virtual meshes draw the usual way");
        return;
    }
    // In the geometry pass: its three targets and its depth, tested and written, the nearer
    // kept (reverse-Z).
    wgpu::ColorTargetState targets[3];
    targets[0].format = wgpu::TextureFormat::RGBA8UnormSrgb;
    targets[1].format = wgpu::TextureFormat::RG11B10Ufloat;
    targets[2].format = wgpu::TextureFormat::RG16Float;
    wgpu::FragmentState fragmentState;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 3;
    fragmentState.targets = targets;
    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::True;
    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.entryPoint = "main";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;

    // The clusters the rasterizer draws: the side that faces the view.
    pipeline.vertex.module = m_virtualVert;
    fragmentState.module = m_virtualFrag;
    pipeline.primitive.cullMode = wgpu::CullMode::Back;
    depth.depthCompare = wgpu::CompareFunction::GreaterEqual;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_virtualHardwarePipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("virtual geometry pipeline"))
    {
        m_virtualHardwarePipeline = nullptr;
    }
    // And with no side left out, for the materials with two sides.
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_virtualHardwareTwoSidedPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("virtual geometry pipeline, two sides"))
    {
        m_virtualHardwareTwoSidedPipeline = nullptr;
    }
    // The pixels of the others: a triangle over the picture that writes the depth kept.
    pipeline.vertex.module = m_tonemapVert;
    fragmentState.module = m_virtualResolveFrag;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    depth.depthCompare = wgpu::CompareFunction::Greater;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_virtualResolvePipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("virtual geometry resolve pipeline"))
    {
        m_virtualResolvePipeline = nullptr;
    }
    if (!m_virtualHardwarePipeline || !m_virtualResolvePipeline)
    {
        m_virtualHardwarePipeline = nullptr;
        m_virtualResolvePipeline = nullptr;
        logError("WebGPU virtual geometry is missing; virtual meshes draw the usual way");
        return;
    }

    // Its motion vectors, in the motion pass: the velocity target over the G-buffer's depth,
    // tested and not written. The clusters pass as the meshes' motion does, at or in front
    // of the depth with a few steps of bias, since these shaders are not invariant; the
    // pixels write the very depth the resolve wrote.
    m_virtualMotionVert = moduleFrom("virtual_hw_motion_view.vert.wgsl", "virtual geometry motion vertex");
    m_virtualMotionFrag = moduleFrom("virtual_hw_motion.frag.wgsl", "virtual geometry motion fragment");
    m_virtualMotionPixelFrag = moduleFrom("virtual_motion_view.frag.wgsl", "virtual geometry motion pixels");
    if (m_virtualMotionVert && m_virtualMotionFrag && m_virtualMotionPixelFrag)
    {
        wgpu::ColorTargetState velocity;
        velocity.format = wgpu::TextureFormat::RGBA16Float;
        wgpu::FragmentState motionFragment;
        motionFragment.entryPoint = "main";
        motionFragment.targetCount = 1;
        motionFragment.targets = &velocity;
        wgpu::DepthStencilState motionDepth;
        motionDepth.format = wgpu::TextureFormat::Depth32Float;
        motionDepth.depthWriteEnabled = wgpu::OptionalBool::False;
        motionDepth.depthCompare = wgpu::CompareFunction::GreaterEqual;
        wgpu::RenderPipelineDescriptor motion;
        motion.vertex.entryPoint = "main";
        motion.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        motion.primitive.frontFace = wgpu::FrontFace::CCW;
        motion.depthStencil = &motionDepth;
        motion.fragment = &motionFragment;

        motion.vertex.module = m_tonemapVert;
        motionFragment.module = m_virtualMotionPixelFrag;
        motion.primitive.cullMode = wgpu::CullMode::None;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_virtualMotionPipeline = m_device.CreateRenderPipeline(&motion);
        if (!acceptShader("virtual geometry motion pixels pipeline"))
        {
            m_virtualMotionPipeline = nullptr;
        }
        motion.vertex.module = m_virtualMotionVert;
        motionFragment.module = m_virtualMotionFrag;
        motion.primitive.cullMode = wgpu::CullMode::Back;
        motionDepth.depthBias = 4;
        motionDepth.depthBiasSlopeScale = 1.f;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_virtualMotionHardwarePipeline = m_device.CreateRenderPipeline(&motion);
        if (!acceptShader("virtual geometry motion pipeline"))
        {
            m_virtualMotionHardwarePipeline = nullptr;
        }
        motion.primitive.cullMode = wgpu::CullMode::None;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_virtualMotionHardwareTwoSidedPipeline = m_device.CreateRenderPipeline(&motion);
        if (!acceptShader("virtual geometry motion pipeline, two sides"))
        {
            m_virtualMotionHardwareTwoSidedPipeline = nullptr;
        }
    }
    if (!m_virtualMotionPipeline || !m_virtualMotionHardwarePipeline)
    {
        m_virtualMotionPipeline = nullptr;
        m_virtualMotionHardwarePipeline = nullptr;
        logError("WebGPU virtual geometry has no motion vectors; a virtual mesh that moves smears under temporal anti-aliasing");
    }

    // Its highlights, dissolve edges and outlines: the rasterizer's clusters again, in the
    // passes a mesh's are drawn in, whose rows are the other way up (the shader turns them,
    // so the side that faces the view winds the other way). At or in front of the depth with
    // a few steps of bias, as those passes draw a mesh over its own depth.
    m_virtualOverlayPipeline = nullptr;
    m_virtualMaskPipeline = nullptr;
    m_virtualOverlayVert = moduleFrom("virtual_overlay_view.vert.wgsl", "virtual geometry overlay vertex");
    m_virtualOverlayFrag = moduleFrom("virtual_overlay.frag.wgsl", "virtual geometry overlay fragment");
    if (m_virtualOverlayVert && m_virtualOverlayFrag)
    {
        wgpu::BlendState add;
        add.color.operation = wgpu::BlendOperation::Add;
        add.color.srcFactor = wgpu::BlendFactor::One;
        add.color.dstFactor = wgpu::BlendFactor::One;
        add.alpha.operation = wgpu::BlendOperation::Add;
        add.alpha.srcFactor = wgpu::BlendFactor::Zero;
        add.alpha.dstFactor = wgpu::BlendFactor::One;
        wgpu::ColorTargetState target;
        target.format = wgpu::TextureFormat::RGBA16Float;
        wgpu::FragmentState overlayFragment;
        overlayFragment.module = m_virtualOverlayFrag;
        overlayFragment.entryPoint = "main";
        overlayFragment.targetCount = 1;
        overlayFragment.targets = &target;
        wgpu::DepthStencilState overlayDepth;
        overlayDepth.format = wgpu::TextureFormat::Depth32Float;
        overlayDepth.depthWriteEnabled = wgpu::OptionalBool::False;
        overlayDepth.depthCompare = wgpu::CompareFunction::GreaterEqual;
        overlayDepth.depthBias = 4;
        overlayDepth.depthBiasSlopeScale = 1.f;
        wgpu::RenderPipelineDescriptor overlay;
        overlay.vertex.module = m_virtualOverlayVert;
        overlay.vertex.entryPoint = "main";
        overlay.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        overlay.primitive.frontFace = wgpu::FrontFace::CCW;
        overlay.primitive.cullMode = wgpu::CullMode::Front;
        overlay.depthStencil = &overlayDepth;
        overlay.fragment = &overlayFragment;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_virtualMaskPipeline = m_device.CreateRenderPipeline(&overlay);
        if (!acceptShader("virtual geometry outline mask pipeline"))
        {
            m_virtualMaskPipeline = nullptr;
        }
        target.blend = &add;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_virtualOverlayPipeline = m_device.CreateRenderPipeline(&overlay);
        if (!acceptShader("virtual geometry overlay pipeline"))
        {
            m_virtualOverlayPipeline = nullptr;
        }
    }
    if (!m_virtualOverlayPipeline || !m_virtualMaskPipeline)
    {
        logError("WebGPU virtual geometry draws no highlight, dissolve edge or outline");
    }
}

void WebGpuRenderSystem::drawVirtualOverlay(wgpu::RenderPassEncoder& pass, bool mask)
{
    const wgpu::RenderPipeline& pipeline = mask ? m_virtualMaskPipeline : m_virtualOverlayPipeline;
    if (!m_virtualDrawn || !pipeline)
    {
        return;
    }
    const std::uint32_t ids[5] = {m_virtualDraw.vertices, m_virtualDraw.clusters, m_virtualDraw.links, m_virtualDraw.instances,
                                  m_virtualDraw.visible};
    // virtual_resolve_view.frag's block: the shader reads which instances the draw is of
    // and where the rasterizer's part starts.
    struct VirtualBlock
    {
        float color[4];
        float params[4];
        float size[4];
    };
    VirtualBlock block{};
    block.params[0] = mask ? 4.f : 10.f;
    block.params[3] = -1.f;
    block.size[0] = static_cast<float>(m_virtualDraw.width);
    block.size[1] = static_cast<float>(m_virtualDraw.height);
    block.size[2] = 1.f;
    block.size[3] = static_cast<float>(m_virtualDraw.hardwareFirst);
    const wgpu::Buffer uniform = frameUniformWith(&block, sizeof(block));
    if (!uniform)
    {
        return;
    }
    wgpu::BindGroupEntry entries[6];
    entries[0] = bufferEntry(0, uniform, sizeof(block));
    for (int i = 0; i < 5; ++i)
    {
        const wgpu::Buffer buffer = m_compute.buffer(ids[i]);
        if (!buffer)
        {
            return;
        }
        entries[i + 1] = bufferEntry(static_cast<std::uint32_t>(i + 1), buffer, m_compute.bufferBytes(ids[i]));
    }
    wgpu::BindGroupDescriptor desc;
    desc.layout = layoutOf(pipeline, 0);
    desc.entryCount = 6;
    desc.entries = entries;
    if (const wgpu::BindGroup group = cachedGroup(desc))
    {
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, group);
        pass.DrawIndirect(m_compute.buffer(m_virtualDraw.visible), m_virtualDraw.hardwareArgs);
        recordDraw(DrawBucket::Pass, 3);
    }
}

bool WebGpuRenderSystem::virtualGeometryTarget(VirtualGeometryTarget& out) const
{
    if (!m_compute.ready() || !m_virtualHardwarePipeline || !m_virtualResolvePipeline || m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return false;
    }
    out.width = m_renderWidth;
    out.height = m_renderHeight;
    // The G-buffer's own matrix. The vertex stage negates clip Y, so in that matrix's space
    // row 0 is the bottom, and a triangle that faces the view winds clockwise in pixels.
    const Matrix4 clip = screenClip(m_projection) * m_view;
    std::memcpy(out.clip, clip.m, sizeof(out.clip));
    out.rowsUp = -1.f;
    out.frontSign = -1.f;
    out.nearestIsLargest = true;
    out.nearW = virtualGeometryNearW(clip, 1.f);
    out.pixelScale = 0.5f * static_cast<float>(m_renderHeight) * std::fabs(m_projection.m[5]);
    // MH_VIRTUAL_SPLIT=<pixels> moves where the rasterizer takes over; 0 leaves every
    // cluster to compute.
    static const int split = []() {
        const char* asked = std::getenv("MH_VIRTUAL_SPLIT");
        return asked ? std::clamp(std::atoi(asked), 0, 4096) : 12;
    }();
    out.hardwareSide = split;
    out.subpixelSteps = 256;
    // The frame can stop after its meshes and hand their depths over (geometryPass).
    out.sceneDepth = static_cast<bool>(m_depth);
    // One history, the frame shown last (collectMotion), through the clip that pass gives a
    // previous position. None for a frame that is not shown: it is another camera's.
    out.side = m_hiddenFrame;
    if (m_virtualMotionPipeline && m_virtualMotionHardwarePipeline && m_motionView && m_presentedValid && !m_hiddenFrame)
    {
        const Matrix4 previous = jitteredClip(m_presentedViewProj, m_taaJitterNdc[0], m_taaJitterNdc[1]);
        out.history = true;
        out.historyAge = 1;
        std::memcpy(out.historyClip, previous.m, sizeof(out.historyClip));
        out.shutter = true;
        std::memcpy(out.shutterClip, previous.m, sizeof(out.shutterClip));
    }
    return true;
}

void WebGpuRenderSystem::drawVirtualGeometry(const VirtualGeometryDraw& draw)
{
    if (!m_frameOpen || !m_virtualResolvePipeline || draw.materialCount == 0 || !draw.materials || draw.width != m_renderWidth ||
        draw.height != m_renderHeight)
    {
        return;
    }
    m_virtualDraw = draw;
    m_virtualMaterials.assign(draw.materials, draw.materials + draw.materialCount);
    m_virtualDraw.materials = nullptr;
    m_virtualTwoSided = false;
    for (const VirtualGeometryMaterial& entry : m_virtualMaterials)
    {
        m_virtualTwoSided = m_virtualTwoSided || entry.doubleSided;
    }
    m_virtualPending = true;
}

void WebGpuRenderSystem::drawVirtualMotion(wgpu::RenderPassEncoder& pass)
{
    if (!m_virtualDrawn || !m_virtualDraw.motion || !m_virtualMotionPipeline || !m_virtualMotionHardwarePipeline)
    {
        return;
    }
    const std::uint32_t ids[7] = {m_virtualDraw.vertices, m_virtualDraw.clusters, m_virtualDraw.links, m_virtualDraw.instances,
                                  m_virtualDraw.visible,  m_virtualDraw.depth,    m_virtualDraw.ids};
    // virtual_resolve_view.frag's block: the motion shaders read its rows and its size.
    struct VirtualBlock
    {
        float color[4];
        float params[4];
        float size[4];
    };
    VirtualBlock block{};
    block.params[3] = -1.f;
    block.size[0] = static_cast<float>(m_virtualDraw.width);
    block.size[1] = static_cast<float>(m_virtualDraw.height);
    block.size[2] = 1.f;
    block.size[3] = static_cast<float>(m_virtualDraw.hardwareFirst);
    const wgpu::Buffer uniform = frameUniformWith(&block, sizeof(block));
    if (!uniform)
    {
        return;
    }
    wgpu::BindGroupEntry entries[8];
    entries[0] = bufferEntry(0, uniform, sizeof(block));
    for (int i = 0; i < 7; ++i)
    {
        const wgpu::Buffer buffer = m_compute.buffer(ids[i]);
        if (!buffer)
        {
            return;
        }
        entries[i + 1] = bufferEntry(static_cast<std::uint32_t>(i + 1), buffer, m_compute.bufferBytes(ids[i]));
    }
    // The clusters once, the far side left out; in a frame with a material of two sides,
    // once for each kind of material, the second with no side left out.
    for (const bool twoSided : {false, true})
    {
        if (twoSided && !m_virtualTwoSided)
        {
            break;
        }
        const wgpu::RenderPipeline& hardware =
            twoSided && m_virtualMotionHardwareTwoSidedPipeline ? m_virtualMotionHardwareTwoSidedPipeline : m_virtualMotionHardwarePipeline;
        VirtualBlock kind = block;
        kind.params[0] = !m_virtualTwoSided ? 0.f : (twoSided ? 32.f : 16.f);
        const wgpu::Buffer kindUniform = m_virtualTwoSided ? frameUniformWith(&kind, sizeof(kind)) : uniform;
        if (!kindUniform)
        {
            continue;
        }
        wgpu::BindGroupEntry kindEntries[6];
        for (int i = 1; i < 6; ++i)
        {
            kindEntries[i] = entries[i];
        }
        kindEntries[0] = bufferEntry(0, kindUniform, sizeof(kind));
        wgpu::BindGroupDescriptor hardwareDesc;
        hardwareDesc.layout = layoutOf(hardware, 0);
        hardwareDesc.entryCount = 6;
        hardwareDesc.entries = kindEntries;
        if (const wgpu::BindGroup group = cachedGroup(hardwareDesc))
        {
            pass.SetPipeline(hardware);
            pass.SetBindGroup(0, group);
            pass.DrawIndirect(m_compute.buffer(m_virtualDraw.visible), m_virtualDraw.hardwareArgs);
            recordDraw(DrawBucket::Pass, 3);
        }
    }
    wgpu::BindGroupDescriptor pixelDesc;
    pixelDesc.layout = layoutOf(m_virtualMotionPipeline, 0);
    pixelDesc.entryCount = 8;
    pixelDesc.entries = entries;
    if (const wgpu::BindGroup group = cachedGroup(pixelDesc))
    {
        pass.SetPipeline(m_virtualMotionPipeline);
        pass.SetBindGroup(0, group);
        pass.Draw(3);
        recordDraw(DrawBucket::Pass, 3);
    }
}

void WebGpuRenderSystem::drawVirtual(wgpu::RenderPassEncoder& pass)
{
    m_virtualDrawn = false;
    if (!m_virtualPending)
    {
        return;
    }
    m_virtualPending = false;
    const std::uint32_t ids[7] = {m_virtualDraw.vertices, m_virtualDraw.clusters, m_virtualDraw.links, m_virtualDraw.instances,
                                  m_virtualDraw.visible,  m_virtualDraw.depth,    m_virtualDraw.ids};
    wgpu::Buffer buffers[7];
    for (int i = 0; i < 7; ++i)
    {
        buffers[i] = m_compute.buffer(ids[i]);
        if (!buffers[i])
        {
            m_virtualMaterials.clear();
            return;
        }
    }
    m_virtualDrawn = true;
    // virtual_resolve_view.frag's block, which virtual_hw_view shares.
    struct VirtualBlock
    {
        float color[4];
        float params[4];
        float size[4];
        float surface[4];
    };
    const char* styled = visualStyleGeometryShader(m_notedStyle);
    for (const VirtualGeometryMaterial& entry : m_virtualMaterials)
    {
        if (!entry.material)
        {
            continue;
        }
        MaterialDrawInfo surface;
        mhMaterialDrawInfo(entry.material, &surface);
        // What the G-buffer shader of this style, or the material's own under a style that
        // has none, puts beside the albedo and the normal.
        bool readNormalMap = true;
        const int mode = surfaceStyleMode(styled ? styled : entry.shader, readNormalMap);
        VirtualBlock block{};
        block.color[0] = surface.albedoColor.x;
        block.color[1] = surface.albedoColor.y;
        block.color[2] = surface.albedoColor.z;
        // The alpha under which a pixel is cut out, for the rasterizer's clusters; under 0
        // for a material that cuts nothing out (virtual_surface_body.glsl).
        block.color[3] = entry.cutout ? std::max(surface.alphaCutoff, 0.f) : -1.f;
        block.params[0] = static_cast<float>(mode == 3 ? 1 : mode);
        block.params[1] = readNormalMap && surface.normal && surface.normal->gpu() ? 1.f : 0.f;
        block.params[2] = static_cast<float>(entry.id);
        block.params[3] = -1.f;
        block.size[0] = static_cast<float>(m_virtualDraw.width);
        block.size[1] = static_cast<float>(m_virtualDraw.height);
        block.size[2] = 1.f;
        block.size[3] = static_cast<float>(m_virtualDraw.hardwareFirst);
        // A map replaces the scalar; without one the white texture is 1 (fillSurfaceParams).
        block.surface[0] = surface.metallicMap ? 1.f : surface.metallic;
        block.surface[1] = surface.roughnessMap ? 1.f : surface.roughness;
        const wgpu::Buffer uniform = frameUniformWith(&block, sizeof(block));
        if (!uniform)
        {
            continue;
        }
        wgpu::BindGroupEntry entries[8];
        entries[0] = bufferEntry(0, uniform, sizeof(block));
        for (int i = 0; i < 7; ++i)
        {
            entries[i + 1] = bufferEntry(static_cast<std::uint32_t>(i + 1), buffers[i], m_compute.bufferBytes(ids[i]));
        }
        // The rasterizer's part reads five of the buffers; the resolve reads the seven.
        // With no side left out for a material that has two.
        const wgpu::RenderPipeline& hardware =
            entry.doubleSided && m_virtualHardwareTwoSidedPipeline ? m_virtualHardwareTwoSidedPipeline : m_virtualHardwarePipeline;
        wgpu::BindGroupDescriptor hardwareDesc;
        hardwareDesc.layout = layoutOf(hardware, 0);
        hardwareDesc.entryCount = 6;
        hardwareDesc.entries = entries;
        const wgpu::BindGroup hardwareGroup = cachedGroup(hardwareDesc);
        const wgpu::BindGroup hardwareTextures = makeSurfaceBindGroup(hardware, surface);
        if (hardwareGroup && hardwareTextures)
        {
            pass.SetPipeline(hardware);
            pass.SetBindGroup(0, hardwareGroup);
            pass.SetBindGroup(1, hardwareTextures);
            pass.DrawIndirect(buffers[4], m_virtualDraw.hardwareArgs);
            recordDraw(DrawBucket::Opaque, 3);
        }
        wgpu::BindGroupDescriptor resolveDesc;
        resolveDesc.layout = layoutOf(m_virtualResolvePipeline, 0);
        resolveDesc.entryCount = 8;
        resolveDesc.entries = entries;
        const wgpu::BindGroup resolveGroup = cachedGroup(resolveDesc);
        const wgpu::BindGroup resolveTextures = makeSurfaceBindGroup(m_virtualResolvePipeline, surface);
        if (resolveGroup && resolveTextures)
        {
            pass.SetPipeline(m_virtualResolvePipeline);
            pass.SetBindGroup(0, resolveGroup);
            pass.SetBindGroup(1, resolveTextures);
            pass.Draw(3);
            recordDraw(DrawBucket::Opaque, 3);
        }
    }
    m_virtualMaterials.clear();
}

void WebGpuRenderSystem::createOcclusionPipeline()
{
    m_occlusionPipeline = nullptr;
    m_occlusionVert = nullptr;
    m_occlusionFrag = nullptr;
    m_occlusionQueries = nullptr;
    m_occlusionResolve = nullptr;
    m_occlusionBoxes = nullptr;
    m_occlusionView = nullptr;
    m_occlusionGroup = nullptr;
    m_occlusionRing.clear();
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const auto moduleFrom = [&](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(step) ? module : nullptr;
    };
    m_occlusionVert = moduleFrom("occlusion_box_view.vert.wgsl", "occlusion box vertex");
    m_occlusionFrag = moduleFrom("occlusion_box_view.frag.wgsl", "occlusion box fragment");
    if (!m_occlusionVert || !m_occlusionFrag)
    {
        logError("WebGPU occlusion culling is missing; meshes behind others are drawn");
        return;
    }
    // In the geometry pass: its three targets, none written, and its depth, tested and not
    // written. A box passes where any of it is at or in front of the scene (reverse-Z), with a
    // few steps of bias toward the camera, as the coplanar effect pipelines: a box is often the
    // mesh's own faces, which this vertex stage and the G-buffer's need not put at the same
    // depth, and a box a hair behind its own mesh would count no sample and hide it.
    // The bias only lets more boxes pass.
    wgpu::ColorTargetState targets[3];
    targets[0].format = wgpu::TextureFormat::RGBA8UnormSrgb;
    targets[1].format = wgpu::TextureFormat::RG11B10Ufloat;
    targets[2].format = wgpu::TextureFormat::RG16Float;
    for (wgpu::ColorTargetState& target : targets)
    {
        target.writeMask = wgpu::ColorWriteMask::None;
    }
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_occlusionFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 3;
    fragmentState.targets = targets;
    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = wgpu::OptionalBool::False;
    depth.depthCompare = wgpu::CompareFunction::GreaterEqual;
    depth.depthBias = 4;
    depth.depthBiasSlopeScale = 1.f;
    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_occlusionVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_occlusionPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("occlusion box pipeline"))
    {
        m_occlusionPipeline = nullptr;
    }

    wgpu::QuerySetDescriptor queries;
    queries.type = wgpu::QueryType::Occlusion;
    queries.count = kMaxOcclusionQueries;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_occlusionQueries = m_device.CreateQuerySet(&queries);
    const auto buffer = [&](wgpu::BufferUsage usage, std::uint64_t size, const char* step) {
        wgpu::BufferDescriptor desc;
        desc.usage = usage;
        desc.size = size;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::Buffer made = m_device.CreateBuffer(&desc);
        return acceptShader(step) ? made : wgpu::Buffer();
    };
    const std::uint64_t countBytes = static_cast<std::uint64_t>(kMaxOcclusionQueries) * sizeof(std::uint64_t);
    const bool queriesMade = acceptShader("occlusion queries") && m_occlusionQueries;
    m_occlusionResolve =
        buffer(wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc, countBytes, "occlusion resolve");
    // Each box is two vec4 (min, max).
    m_occlusionBoxes = buffer(
        wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst,
        static_cast<std::uint64_t>(kMaxOcclusionQueries) * 32u,
        "occlusion boxes");
    m_occlusionView = buffer(wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst, sizeof(Matrix4), "occlusion view");
    for (int slot = 0; slot < 3; ++slot)
    {
        auto readback = std::make_shared<OcclusionReadback>();
        readback->buffer = buffer(wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst, countBytes, "occlusion readback");
        if (readback->buffer)
        {
            m_occlusionRing.push_back(readback);
        }
    }
    if (m_occlusionPipeline && m_occlusionBoxes && m_occlusionView)
    {
        const wgpu::BindGroupEntry entries[] = {
            bufferEntry(0, m_occlusionView, sizeof(Matrix4)),
            bufferEntry(1, m_occlusionBoxes, static_cast<std::uint64_t>(kMaxOcclusionQueries) * 32u),
        };
        m_occlusionGroup = screenGroup(m_occlusionPipeline, entries, 2, "occlusion box bind");
    }
    if (!queriesMade || !m_occlusionPipeline || !m_occlusionResolve || !m_occlusionGroup || m_occlusionRing.empty())
    {
        logError("WebGPU occlusion culling is missing; meshes behind others are drawn");
        m_occlusionPipeline = nullptr;
        m_occlusionGroup = nullptr;
        m_occlusionRing.clear();
    }
}

bool WebGpuRenderSystem::occlusionHides(const OcclusionKey& key, const Aabb& worldBounds) const
{
    if (!m_occlusionPipeline)
    {
        return false;
    }
    const vector3 axis{m_view.m[2], m_view.m[6], m_view.m[10]};
    return m_occlusion.hides(key, worldBounds, m_cameraPos, axis);
}

void WebGpuRenderSystem::collectOcclusionResults()
{
#if !defined(__EMSCRIPTEN__)
    // The mapping callbacks of the slots run here on the desktop; the browser runs them between
    // frames by itself.
    if (m_instance)
    {
        m_instance.ProcessEvents();
    }
#endif
    for (const std::shared_ptr<OcclusionReadback>& slot : m_occlusionRing)
    {
        if (slot->failed)
        {
            slot->failed = false;
            slot->pending = false;
            slot->count = 0;
            continue;
        }
        if (!slot->mapped)
        {
            continue;
        }
        const auto* samples = static_cast<const std::uint64_t*>(
            slot->buffer.GetConstMappedRange(0, static_cast<std::size_t>(slot->count) * sizeof(std::uint64_t)));
        if (samples)
        {
            for (std::uint32_t i = 0; i < slot->count && i < slot->keys.size(); ++i)
            {
                m_occlusion.store(slot->keys[i], samples[i] == 0, slot->boxes[i], slot->cameraPos, slot->cameraAxis);
            }
        }
        slot->buffer.Unmap();
        slot->mapped = false;
        slot->pending = false;
        slot->count = 0;
    }
}

void WebGpuRenderSystem::createGpuStamps()
{
    if (m_gpuStampsTried)
    {
        return;
    }
    m_gpuStampsTried = true;
    if (!m_gpuStamps)
    {
        return;
    }
    m_gpuStamps = false;
    const std::uint32_t queryCount = kGpuStampPasses * 2u;
    const std::uint64_t bytes = static_cast<std::uint64_t>(queryCount) * sizeof(std::uint64_t);
    wgpu::QuerySetDescriptor queries;
    queries.type = wgpu::QueryType::Timestamp;
    queries.count = queryCount;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_gpuStampQueries = m_device.CreateQuerySet(&queries);
    if (!acceptShader("timestamp queries") || !m_gpuStampQueries)
    {
        m_gpuStampQueries = nullptr;
        return;
    }
    const auto buffer = [&](wgpu::BufferUsage usage, const char* step) {
        wgpu::BufferDescriptor desc;
        desc.usage = usage;
        desc.size = bytes;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::Buffer made = m_device.CreateBuffer(&desc);
        return acceptShader(step) ? made : wgpu::Buffer();
    };
    m_gpuStampResolve = buffer(wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc, "timestamp resolve");
    if (!m_gpuStampResolve)
    {
        return;
    }
    for (int slot = 0; slot < 3; ++slot)
    {
        auto readback = std::make_shared<GpuStampReadback>();
        readback->buffer = buffer(wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst, "timestamp readback");
        if (readback->buffer)
        {
            m_gpuStampRing.push_back(std::move(readback));
        }
    }
    m_gpuStamps = !m_gpuStampRing.empty();
}

void WebGpuRenderSystem::collectGpuStampResults()
{
    createGpuStamps();
    m_gpuStampSlot = nullptr;
    // collectOcclusionResults has run the mapping callbacks.
    for (const std::shared_ptr<GpuStampReadback>& slot : m_gpuStampRing)
    {
        if (slot->failed)
        {
            slot->failed = false;
            slot->pending = false;
            slot->count = 0;
            continue;
        }
        if (!slot->mapped)
        {
            continue;
        }
        const std::size_t bytes = static_cast<std::size_t>(slot->count) * 2u * sizeof(std::uint64_t);
        const auto* ticks = static_cast<const std::uint64_t*>(slot->buffer.GetConstMappedRange(0, bytes));
        if (ticks)
        {
            // Nanoseconds. A pass that ends before it begins is a counter that was reset.
            double sums[static_cast<int>(GpuBucket::Count)]{};
            for (std::uint32_t i = 0; i < slot->count; ++i)
            {
                const std::uint64_t begin = ticks[i * 2u];
                const std::uint64_t end = ticks[i * 2u + 1u];
                if (end > begin)
                {
                    sums[static_cast<int>(slot->buckets[i])] += static_cast<double>(end - begin);
                }
            }
            for (int bucket = 0; bucket < static_cast<int>(GpuBucket::Count); ++bucket)
            {
                m_gpuMs[bucket] = static_cast<float>(sums[bucket] / 1.0e6);
            }
        }
        slot->buffer.Unmap();
        slot->mapped = false;
        slot->pending = false;
        slot->count = 0;
    }
    // The last times that came back stand until the next ones do.
    noteGpuMs(
        m_gpuMs[static_cast<int>(GpuBucket::Geometry)],
        m_gpuMs[static_cast<int>(GpuBucket::Shadow)],
        m_gpuMs[static_cast<int>(GpuBucket::Light)],
        m_gpuMs[static_cast<int>(GpuBucket::Bloom)],
        m_gpuMs[static_cast<int>(GpuBucket::Post)]);
    if (!m_gpuStamps)
    {
        return;
    }
    // With no slot free this frame is not timed.
    for (const std::shared_ptr<GpuStampReadback>& slot : m_gpuStampRing)
    {
        if (!slot->pending && !slot->copied && !slot->mapped)
        {
            slot->count = 0;
            m_gpuStampSlot = slot.get();
            break;
        }
    }
}

wgpu::RenderPassEncoder WebGpuRenderSystem::beginPass(
    wgpu::CommandEncoder& encoder,
    const wgpu::RenderPassDescriptor& pass,
    GpuBucket bucket)
{
    GpuStampReadback* slot = m_gpuStampSlot;
    if (!slot || slot->count >= kGpuStampPasses)
    {
        return encoder.BeginRenderPass(&pass);
    }
    wgpu::PassTimestampWrites writes;
    writes.querySet = m_gpuStampQueries;
    writes.beginningOfPassWriteIndex = slot->count * 2u;
    writes.endOfPassWriteIndex = slot->count * 2u + 1u;
    wgpu::RenderPassDescriptor timed = pass;
    timed.timestampWrites = &writes;
    slot->buckets[slot->count] = bucket;
    ++slot->count;
    return encoder.BeginRenderPass(&timed);
}

void WebGpuRenderSystem::resolveGpuStamps(wgpu::CommandEncoder& encoder)
{
    GpuStampReadback* slot = m_gpuStampSlot;
    // A pass begun after this one (the copy to the canvas) is not timed.
    m_gpuStampSlot = nullptr;
    if (!slot || slot->count == 0)
    {
        return;
    }
    const std::uint32_t queries = slot->count * 2u;
    const std::uint64_t bytes = static_cast<std::uint64_t>(queries) * sizeof(std::uint64_t);
    encoder.ResolveQuerySet(m_gpuStampQueries, 0, queries, m_gpuStampResolve, 0);
    encoder.CopyBufferToBuffer(m_gpuStampResolve, 0, slot->buffer, 0, bytes);
    slot->copied = true;
}

void WebGpuRenderSystem::requestGpuStampReadback()
{
    // A frame that ended without the frame encoder leaves its slot free.
    m_gpuStampSlot = nullptr;
    for (const std::shared_ptr<GpuStampReadback>& slot : m_gpuStampRing)
    {
        if (!slot->copied)
        {
            continue;
        }
        slot->copied = false;
        slot->pending = true;
        std::shared_ptr<GpuStampReadback> held = slot;
        slot->buffer.MapAsync(
            wgpu::MapMode::Read,
            0,
            static_cast<std::size_t>(slot->count) * 2u * sizeof(std::uint64_t),
            wgpu::CallbackMode::AllowSpontaneous,
            [held](wgpu::MapAsyncStatus status, wgpu::StringView) {
                if (status == wgpu::MapAsyncStatus::Success)
                {
                    held->mapped = true;
                }
                else
                {
                    held->failed = true;
                }
            });
    }
}

WebGpuRenderSystem::OcclusionReadback* WebGpuRenderSystem::beginOcclusionQueries()
{
    if (!m_occlusionPipeline || !m_occlusionGroup || m_occlusionRequests.empty())
    {
        m_occlusionRequests.clear();
        return nullptr;
    }
    // A slot whose last counts have been read. With none free this frame asks nothing, and
    // the results it has keep their age.
    for (const std::shared_ptr<OcclusionReadback>& slot : m_occlusionRing)
    {
        if (!slot->pending && !slot->copied && !slot->mapped)
        {
            return slot.get();
        }
    }
    m_occlusionRequests.clear();
    return nullptr;
}

void WebGpuRenderSystem::issueOcclusionQueries(wgpu::RenderPassEncoder& renderPass)
{
    OcclusionReadback& slot = *m_occlusionSlot;
    const std::uint32_t tested = std::min(static_cast<std::uint32_t>(m_occlusionRequests.size()), kMaxOcclusionQueries);
    if (m_occlusionRequests.size() > tested)
    {
        // Past the cap the farthest boxes are tested, as on the desktop.
        const vector3 camera = m_cameraPos;
        std::nth_element(
            m_occlusionRequests.begin(),
            m_occlusionRequests.begin() + static_cast<std::ptrdiff_t>(tested),
            m_occlusionRequests.end(),
            [&](const OcclusionRequest& a, const OcclusionRequest& b) {
                return occlusionCenterDistanceSquared(camera, a.bounds) > occlusionCenterDistanceSquared(camera, b.bounds);
            });
    }
    std::vector<float> boxes(static_cast<std::size_t>(tested) * 8u, 0.f);
    slot.keys.clear();
    slot.boxes.clear();
    slot.keys.reserve(tested);
    slot.boxes.reserve(tested);
    for (std::uint32_t i = 0; i < tested; ++i)
    {
        Aabb box = m_occlusionRequests[i].bounds;
        padOcclusionAabb(box, m_cameraPos);
        float* out = boxes.data() + static_cast<std::size_t>(i) * 8u;
        out[0] = box.min.x;
        out[1] = box.min.y;
        out[2] = box.min.z;
        out[4] = box.max.x;
        out[5] = box.max.y;
        out[6] = box.max.z;
        slot.keys.push_back(m_occlusionRequests[i].key);
        slot.boxes.push_back(box);
    }
    m_queue.WriteBuffer(m_occlusionBoxes, 0, boxes.data(), boxes.size() * sizeof(float));
    // The G-buffer's own matrix (screenClip): the box lands on the pixels its mesh would.
    const Matrix4 viewProj = screenClip(m_projection) * m_view;
    m_queue.WriteBuffer(m_occlusionView, 0, viewProj.m, sizeof(viewProj.m));
    renderPass.SetPipeline(m_occlusionPipeline);
    renderPass.SetBindGroup(0, m_occlusionGroup);
    for (std::uint32_t i = 0; i < tested; ++i)
    {
        renderPass.BeginOcclusionQuery(i);
        renderPass.Draw(36, 1, 0, i);
        renderPass.EndOcclusionQuery();
    }
    slot.count = tested;
    slot.cameraPos = m_cameraPos;
    slot.cameraAxis = vector3{m_view.m[2], m_view.m[6], m_view.m[10]};
    m_occlusionRequests.clear();
}

void WebGpuRenderSystem::resolveOcclusionQueries(wgpu::CommandEncoder& encoder)
{
    OcclusionReadback& slot = *m_occlusionSlot;
    m_occlusionSlot = nullptr;
    if (slot.count == 0)
    {
        return;
    }
    const std::uint64_t bytes = static_cast<std::uint64_t>(slot.count) * sizeof(std::uint64_t);
    encoder.ResolveQuerySet(m_occlusionQueries, 0, slot.count, m_occlusionResolve, 0);
    encoder.CopyBufferToBuffer(m_occlusionResolve, 0, slot.buffer, 0, bytes);
    slot.copied = true;
}

void WebGpuRenderSystem::requestOcclusionReadback()
{
    for (const std::shared_ptr<OcclusionReadback>& slot : m_occlusionRing)
    {
        if (!slot->copied)
        {
            continue;
        }
        slot->copied = false;
        slot->pending = true;
        std::shared_ptr<OcclusionReadback> held = slot;
        slot->buffer.MapAsync(
            wgpu::MapMode::Read,
            0,
            static_cast<std::size_t>(slot->count) * sizeof(std::uint64_t),
            wgpu::CallbackMode::AllowSpontaneous,
            [held](wgpu::MapAsyncStatus status, wgpu::StringView) {
                if (status == wgpu::MapAsyncStatus::Success)
                {
                    held->mapped = true;
                }
                else
                {
                    held->failed = true;
                }
            });
    }
}

void WebGpuRenderSystem::debugPass(wgpu::CommandEncoder& encoder)
{
    if (!m_debugPipeline || !m_offscreenView || !m_albedoView || !m_normalView || !m_depthColorView || !m_linearSampler ||
        !m_nearestSampler)
    {
        return;
    }
    wgpu::BindGroupEntry entries[6];
    entries[0].binding = 0;
    entries[0].textureView = m_albedoView;
    entries[1].binding = 1;
    entries[1].sampler = m_linearSampler;
    entries[2].binding = 2;
    entries[2].textureView = m_normalView;
    entries[3].binding = 3;
    entries[3].sampler = m_linearSampler;
    entries[4].binding = 4;
    entries[4].textureView = m_depthColorView;
    entries[5].binding = 5;
    entries[5].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_debugPipeline, 0);
    groupDesc.entryCount = 6;
    groupDesc.entries = entries;
    m_debugGroup = cachedGroup(groupDesc);
    if (!acceptFrameObject("debug bind") || !m_debugGroup)
    {
        m_debugGroup = nullptr;
        return;
    }

    wgpu::RenderPassColorAttachment color;
    color.view = m_offscreenView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_debugPipeline);
    renderPass.SetBindGroup(0, m_debugGroup);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
}

void WebGpuRenderSystem::createLightPipeline()
{
    m_lightPipeline = nullptr;
    m_lightFrag = nullptr;
    m_lightVert = nullptr;
    if (!m_device || !m_packNormals)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "deferred_light.vert.wgsl");
    const std::string fragment = readText(dir / "deferred_light_view.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU light WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_lightVert = moduleFrom(vertex);
    if (!acceptShader("light vertex"))
    {
        m_lightVert = nullptr;
        return;
    }
    createHdrPipeline(fragment, "light", m_lightFrag, m_lightPipeline);
    m_stylePipeline[static_cast<int>(VisualStyleId::Default)] = m_lightPipeline;
}

bool WebGpuRenderSystem::createHdrPipeline(
    const std::string& fragmentWgsl,
    const char* label,
    wgpu::ShaderModule& fragmentModule,
    wgpu::RenderPipeline& pipeline)
{
    fragmentModule = nullptr;
    pipeline = nullptr;
    if (!m_device || !m_lightVert || fragmentWgsl.empty() || !label)
    {
        return false;
    }
    const std::string fragmentLabel = std::string(label) + " fragment";
    const std::string pipelineLabel = std::string(label) + " pipeline";
    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = fragmentWgsl.c_str();
    wgpu::ShaderModuleDescriptor desc;
    desc.nextInChain = &wgsl;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    fragmentModule = m_device.CreateShaderModule(&desc);
    if (!acceptShader(fragmentLabel.c_str()) || !fragmentModule)
    {
        fragmentModule = nullptr;
        return false;
    }

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA16Float;
    wgpu::FragmentState fragmentState;
    fragmentState.module = fragmentModule;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipelineDesc;
    pipelineDesc.vertex.module = m_lightVert;
    pipelineDesc.vertex.entryPoint = "main";
    pipelineDesc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipelineDesc.primitive.frontFace = wgpu::FrontFace::CCW;
    pipelineDesc.primitive.cullMode = wgpu::CullMode::None;
    pipelineDesc.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    pipeline = m_device.CreateRenderPipeline(&pipelineDesc);
    if (!acceptShader(pipelineLabel.c_str()) || !pipeline)
    {
        pipeline = nullptr;
        fragmentModule = nullptr;
        return false;
    }
    return true;
}

void WebGpuRenderSystem::createStylePipelines()
{
    for (int style = 1; style < kVisualStyleCount; ++style)
    {
        m_stylePipeline[style] = nullptr;
        m_styleFrag[style] = nullptr;
    }
    if (!m_lightVert)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const char* files[kVisualStyleCount] = {
        nullptr,
        "lighting_disney_view.frag.wgsl",
        "lighting_toon_view.frag.wgsl",
        "lighting_comic_view.frag.wgsl",
        "lighting_comic_view.frag.wgsl",
        "lighting_watercolor_view.frag.wgsl",
        "lighting_soft_toon_view.frag.wgsl",
        "lighting_watercolor_view.frag.wgsl",
    };
    const char* labels[kVisualStyleCount] = {
        nullptr, "disney", "toon", "comic", "comic", "watercolor", "soft_toon", "watercolor",
    };
    for (int style = 1; style < kVisualStyleCount; ++style)
    {
        if (style == static_cast<int>(VisualStyleId::ComicNoNormal))
        {
            m_stylePipeline[style] = m_stylePipeline[static_cast<int>(VisualStyleId::Comic)];
            m_styleFrag[style] = m_styleFrag[static_cast<int>(VisualStyleId::Comic)];
            continue;
        }
        if (style == static_cast<int>(VisualStyleId::PencilComic))
        {
            // The Watercolor comic shader paints it, from the settings in the style block.
            m_stylePipeline[style] = m_stylePipeline[static_cast<int>(VisualStyleId::WatercolorComic)];
            m_styleFrag[style] = m_styleFrag[static_cast<int>(VisualStyleId::WatercolorComic)];
            continue;
        }
        const std::string code = readText(dir / files[style]);
        if (code.empty())
        {
            logError("WebGPU %s WGSL missing beside the DLL", labels[style]);
            continue;
        }
        createHdrPipeline(code, labels[style], m_styleFrag[style], m_stylePipeline[style]);
    }
}

wgpu::RenderPipeline WebGpuRenderSystem::pipelineForStyle() const
{
    const int index = static_cast<int>(m_notedStyle);
    if (index < 0 || index >= kVisualStyleCount)
    {
        return nullptr;
    }
    return m_stylePipeline[index];
}

void WebGpuRenderSystem::createTonemapPipeline()
{
    m_tonemapPipeline = nullptr;
    m_tonemapFrag = nullptr;
    m_tonemapVert = nullptr;
    if (!m_device || !m_packNormals)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "deferred_light.vert.wgsl");
    const std::string fragment = readText(dir / "tonemap_view.frag.wgsl");
    if (vertex.empty() || fragment.empty())
    {
        logError("WebGPU tonemap WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        return m_device.CreateShaderModule(&desc);
    };

    m_tonemapVert = moduleFrom(vertex);
    if (!acceptShader("tonemap vertex"))
    {
        m_tonemapVert = nullptr;
        return;
    }
    m_tonemapFrag = moduleFrom(fragment);
    if (!acceptShader("tonemap fragment"))
    {
        m_tonemapVert = nullptr;
        m_tonemapFrag = nullptr;
        return;
    }

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_tonemapFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_tonemapVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_tonemapPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("tonemap pipeline"))
    {
        m_tonemapPipeline = nullptr;
        m_tonemapFrag = nullptr;
        m_tonemapVert = nullptr;
        return;
    }

    // The anti-aliasing on the same full-screen triangle and into the same format.
    m_smaaPipeline = nullptr;
    m_smaaFrag = nullptr;
    const std::string smaa = readText(dir / "smaa_view.frag.wgsl");
    if (smaa.empty())
    {
        logError("WebGPU SMAA WGSL missing beside the DLL; edges stay aliased");
        return;
    }
    m_smaaFrag = moduleFrom(smaa);
    if (!acceptShader("smaa fragment"))
    {
        m_smaaFrag = nullptr;
        return;
    }
    fragmentState.module = m_smaaFrag;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_smaaPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("smaa pipeline"))
    {
        m_smaaPipeline = nullptr;
        m_smaaFrag = nullptr;
    }
}

void WebGpuRenderSystem::dropBloomTargets()
{
    for (int level = 0; level < bloom::kLevels; ++level)
    {
        m_bloomView[level] = nullptr;
        m_bloomTex[level] = nullptr;
        m_bloomW[level] = 0;
        m_bloomH[level] = 0;
    }
}

bool WebGpuRenderSystem::makeBloomPipeline(
    const wgpu::ShaderModule& fragment,
    bool additive,
    const char* label,
    wgpu::RenderPipeline& pipeline)
{
    pipeline = nullptr;
    if (!m_bloomVert || !fragment)
    {
        return false;
    }

    wgpu::BlendState blendState;
    blendState.color.operation = wgpu::BlendOperation::Add;
    blendState.color.srcFactor = wgpu::BlendFactor::One;
    blendState.color.dstFactor = wgpu::BlendFactor::One;
    blendState.alpha.operation = wgpu::BlendOperation::Add;
    blendState.alpha.srcFactor = wgpu::BlendFactor::One;
    blendState.alpha.dstFactor = wgpu::BlendFactor::One;

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA16Float;
    if (additive)
    {
        target.blend = &blendState;
    }
    wgpu::FragmentState fragmentState;
    fragmentState.module = fragment;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor desc;
    desc.vertex.module = m_bloomVert;
    desc.vertex.entryPoint = "main";
    desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    desc.primitive.frontFace = wgpu::FrontFace::CCW;
    desc.primitive.cullMode = wgpu::CullMode::None;
    desc.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    pipeline = m_device.CreateRenderPipeline(&desc);
    if (!acceptShader(label) || !pipeline)
    {
        pipeline = nullptr;
        return false;
    }
    return true;
}

void WebGpuRenderSystem::createBloomPipelines()
{
    m_bloomPrefilter = nullptr;
    m_bloomDown = nullptr;
    m_bloomUp = nullptr;
    m_bloomCombine = nullptr;
    m_bloomCombineFrag = nullptr;
    m_bloomUpFrag = nullptr;
    m_bloomDownFrag = nullptr;
    m_bloomPreFrag = nullptr;
    m_bloomVert = nullptr;
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertex = readText(dir / "bloom_view.vert.wgsl");
    const std::string prefilter = readText(dir / "bloom_prefilter_view.frag.wgsl");
    const std::string down = readText(dir / "bloom_downsample_view.frag.wgsl");
    const std::string up = readText(dir / "bloom_upsample_view.frag.wgsl");
    const std::string combine = readText(dir / "bloom_combine_view.frag.wgsl");
    if (vertex.empty() || prefilter.empty() || down.empty() || up.empty() || combine.empty())
    {
        logError("WebGPU bloom WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code, const char* step) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor moduleDesc;
        moduleDesc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&moduleDesc);
        if (!acceptShader(step) || !module)
        {
            return wgpu::ShaderModule();
        }
        return module;
    };

    m_bloomVert = moduleFrom(vertex, "bloom vertex");
    if (!m_bloomVert)
    {
        return;
    }
    m_bloomPreFrag = moduleFrom(prefilter, "bloom prefilter");
    m_bloomDownFrag = moduleFrom(down, "bloom downsample");
    m_bloomUpFrag = moduleFrom(up, "bloom upsample");
    m_bloomCombineFrag = moduleFrom(combine, "bloom combine");
    if (!m_bloomPreFrag || !m_bloomDownFrag || !m_bloomUpFrag || !m_bloomCombineFrag)
    {
        m_bloomVert = nullptr;
        m_bloomPreFrag = nullptr;
        m_bloomDownFrag = nullptr;
        m_bloomUpFrag = nullptr;
        m_bloomCombineFrag = nullptr;
        return;
    }
    makeBloomPipeline(m_bloomPreFrag, false, "bloom prefilter pipeline", m_bloomPrefilter);
    makeBloomPipeline(m_bloomDownFrag, false, "bloom downsample pipeline", m_bloomDown);
    makeBloomPipeline(m_bloomUpFrag, true, "bloom upsample pipeline", m_bloomUp);
    makeBloomPipeline(m_bloomCombineFrag, true, "bloom combine pipeline", m_bloomCombine);
}

void WebGpuRenderSystem::bloomPass(wgpu::CommandEncoder& encoder)
{
    if (!bloomEnabled())
    {
        return;
    }
    if (!m_bloomPrefilter || !m_bloomDown || !m_bloomUp || !m_bloomCombine || !m_linearSampler)
    {
        if (!m_bloomPipelineLogged)
        {
            m_bloomPipelineLogged = true;
            logError("WebGPU bloom pipeline is missing");
        }
        return;
    }
    bool targets = m_renderWidth > 0 && m_renderHeight > 0;
    if (!m_hdrView)
    {
        targets = false;
    }
    for (int level = 0; level < bloom::kLevels; ++level)
    {
        if (!m_bloomView[level] || m_bloomW[level] <= 0 || m_bloomH[level] <= 0)
        {
            targets = false;
        }
    }
    if (!targets)
    {
        if (!m_bloomTargetLogged)
        {
            m_bloomTargetLogged = true;
            logError("WebGPU bloom target is missing");
        }
        return;
    }

    struct BloomUniform
    {
        float params0[4];
        float params1[4];
    };
    static_assert(sizeof(BloomUniform) == 32u, "bloom uniform is two vec4s");

    auto draw = [&](wgpu::RenderPipeline pipeline, wgpu::TextureView source, wgpu::TextureView target, int sourceW, int sourceH, bool load) {
        BloomUniform block{};
        const BloomSettings settings = bloomSettings();
        block.params0[0] = 1.f / static_cast<float>(sourceW);
        block.params0[1] = 1.f / static_cast<float>(sourceH);
        block.params0[2] = settings.threshold;
        block.params0[3] = settings.knee;
        block.params1[0] = settings.clamp;
        block.params1[1] = settings.strength;
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(BloomUniform);
        wgpu::Buffer uniform = frameUniform(uniformDesc.size);
        if (!acceptFrameObject("bloom uniform") || !uniform)
        {
            return false;
        }
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(BloomUniform));
        wgpu::BindGroupEntry entries[3]{};
        entries[0].binding = 0;
        entries[0].buffer = uniform;
        entries[0].offset = 0;
        entries[0].size = sizeof(BloomUniform);
        entries[1].binding = 1;
        entries[1].textureView = source;
        entries[2].binding = 2;
        entries[2].sampler = m_linearSampler;
        wgpu::BindGroupDescriptor groupDesc;
        groupDesc.layout = layoutOf(pipeline, 0);
        groupDesc.entryCount = 3;
        groupDesc.entries = entries;
        wgpu::BindGroup group = cachedGroup(groupDesc);
        if (!acceptFrameObject("bloom bind") || !group)
        {
            return false;
        }
        m_bloomUniforms.push_back(std::move(uniform));
        m_bloomGroups.push_back(std::move(group));

        wgpu::RenderPassColorAttachment color;
        color.view = target;
        color.loadOp = load ? wgpu::LoadOp::Load : wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &color;
        wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Bloom);
        renderPass.SetPipeline(pipeline);
        renderPass.SetBindGroup(0, m_bloomGroups.back());
        renderPass.Draw(3);
        recordPassDraw();
        renderPass.End();
        return true;
    };

    if (!draw(m_bloomPrefilter, m_hdrView, m_bloomView[0], m_renderWidth, m_renderHeight, false))
    {
        return;
    }
    for (int level = 1; level < bloom::kLevels; ++level)
    {
        if (!draw(m_bloomDown, m_bloomView[level - 1], m_bloomView[level], m_bloomW[level - 1], m_bloomH[level - 1], false))
        {
            return;
        }
    }
    for (int level = bloom::kLevels - 2; level >= 0; --level)
    {
        if (!draw(m_bloomUp, m_bloomView[level + 1], m_bloomView[level], m_bloomW[level + 1], m_bloomH[level + 1], true))
        {
            return;
        }
    }
    draw(m_bloomCombine, m_bloomView[0], m_hdrView, m_bloomW[0], m_bloomH[0], true);
}

void WebGpuRenderSystem::createShadowTargets()
{
    dropCachedGroups();
    m_shadowAtlasView = nullptr;
    m_shadowAtlasTexture = nullptr;
    m_shadowCompare = nullptr;
    m_shadowAtlasDrawn = false;
    m_shadowAtlas.invalidate();
    if (!m_device)
    {
        return;
    }
    // The desktop's atlas: 8192 by 4096, 128 MB, a grid of 256-texel cells, or half that on
    // each side under a lower global shadow quality (ShadowAtlasLayout).
    wgpu::TextureDescriptor desc;
    desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.size = {static_cast<std::uint32_t>(m_shadowAtlas.layout().width), static_cast<std::uint32_t>(m_shadowAtlas.layout().height), 1};
    desc.format = wgpu::TextureFormat::Depth32Float;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_shadowAtlasTexture = m_device.CreateTexture(&desc);
    if (!acceptShader("shadow atlas") || !m_shadowAtlasTexture)
    {
        m_shadowAtlasTexture = nullptr;
        logError("WebGPU shadow atlas could not be made; nothing casts a shadow");
        return;
    }
    wgpu::TextureViewDescriptor view;
    view.format = wgpu::TextureFormat::Depth32Float;
    view.dimension = wgpu::TextureViewDimension::e2D;
    view.baseMipLevel = 0;
    view.mipLevelCount = 1;
    view.baseArrayLayer = 0;
    view.arrayLayerCount = 1;
    view.aspect = wgpu::TextureAspect::DepthOnly;
    m_shadowAtlasView = m_shadowAtlasTexture.CreateView(&view);
    // The compare: lit where the receiver is at or in front of what the map holds, the four
    // texels around a tap weighted, as the desktop's hardware PCF.
    wgpu::SamplerDescriptor sampler;
    sampler.addressModeU = wgpu::AddressMode::ClampToEdge;
    sampler.addressModeV = wgpu::AddressMode::ClampToEdge;
    sampler.addressModeW = wgpu::AddressMode::ClampToEdge;
    sampler.magFilter = wgpu::FilterMode::Linear;
    sampler.minFilter = wgpu::FilterMode::Linear;
    sampler.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
    sampler.lodMinClamp = 0.f;
    sampler.lodMaxClamp = 0.f;
    sampler.compare = wgpu::CompareFunction::LessEqual;
    sampler.maxAnisotropy = 1;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_shadowCompare = m_device.CreateSampler(&sampler);
    if (!acceptShader("shadow compare sampler") || !m_shadowAtlasView || !m_shadowCompare)
    {
        m_shadowAtlasView = nullptr;
        m_shadowAtlasTexture = nullptr;
        m_shadowCompare = nullptr;
    }
}

void WebGpuRenderSystem::createShadowPipeline()
{
    m_shadowPipeline = nullptr;
    m_shadowPointPipeline = nullptr;
    m_shadowSkinPipeline = nullptr;
    m_shadowSkinPointPipeline = nullptr;
    m_shadowClearPipeline = nullptr;
    m_shadowClipPipeline = nullptr;
    m_shadowSkinClipPipeline = nullptr;
    m_shadowVert = nullptr;
    m_shadowFrag = nullptr;
    m_shadowPointFrag = nullptr;
    m_shadowClearFrag = nullptr;
    m_shadowClipFrag = nullptr;
    m_shadowSkinVert = nullptr;
    m_shadowHeapPipeline = nullptr;
    m_shadowHeapFrag = nullptr;
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const auto moduleFrom = [&](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(step) ? module : nullptr;
    };
    m_shadowVert = moduleFrom("shadow_view.vert.wgsl", "shadow vertex");
    m_shadowSkinVert = moduleFrom("shadow_skin_view.vert.wgsl", "skin shadow vertex");
    m_shadowFrag = moduleFrom("shadow_view.frag.wgsl", "shadow fragment");
    m_shadowPointFrag = moduleFrom("shadow_point_view.frag.wgsl", "point shadow fragment");
    m_shadowClearFrag = moduleFrom("shadow_clear_view.frag.wgsl", "shadow clear fragment");
    m_shadowClipFrag = moduleFrom("shadow_clip_view.frag.wgsl", "clipped shadow fragment");

    // The position, and the texture coordinate the clipped shadow reads its albedo and mask by.
    wgpu::VertexAttribute vertexAttributes[2];
    vertexAttributes[0].format = wgpu::VertexFormat::Float32x3;
    vertexAttributes[0].offset = offsetof(Vertex, position);
    vertexAttributes[0].shaderLocation = 0;
    vertexAttributes[1].format = wgpu::VertexFormat::Float32x2;
    vertexAttributes[1].offset = offsetof(Vertex, texCoord);
    vertexAttributes[1].shaderLocation = 1;
    wgpu::VertexAttribute skinAttributes[2];
    skinAttributes[0].format = wgpu::VertexFormat::Uint16x4;
    skinAttributes[0].offset = offsetof(SkinInfluence, joints);
    skinAttributes[0].shaderLocation = 6;
    skinAttributes[1].format = wgpu::VertexFormat::Float32x4;
    skinAttributes[1].offset = offsetof(SkinInfluence, weights);
    skinAttributes[1].shaderLocation = 7;
    wgpu::VertexBufferLayout layouts[2];
    layouts[0].stepMode = wgpu::VertexStepMode::Vertex;
    layouts[0].arrayStride = sizeof(Vertex);
    layouts[0].attributeCount = 2;
    layouts[0].attributes = vertexAttributes;
    layouts[1].stepMode = wgpu::VertexStepMode::Vertex;
    layouts[1].arrayStride = sizeof(SkinInfluence);
    layouts[1].attributeCount = 2;
    layouts[1].attributes = skinAttributes;

    // Depth only. A caster carries the desktop's raster bias (ShadowMaps.h; WebGPU keeps the
    // constant as an integer, 3 for 2.5). A point light's fragment writes its depth, the
    // distance to the light, which no raster bias reaches, as on the desktop.
    const auto make = [&](const wgpu::ShaderModule& vertex, const wgpu::ShaderModule& fragment, bool skinned, bool point,
                          const char* step) {
        if (!vertex || !fragment)
        {
            return wgpu::RenderPipeline();
        }
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::True;
        depth.depthCompare = wgpu::CompareFunction::Less;
        if (!point)
        {
            depth.depthBias = static_cast<std::int32_t>(std::lround(kShadowBiasConstant));
            depth.depthBiasSlopeScale = kShadowBiasSlope;
            depth.depthBiasClamp = 0.f;
        }
        wgpu::FragmentState fragmentState;
        fragmentState.module = fragment;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 0;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = vertex;
        pipeline.vertex.entryPoint = "main";
        pipeline.vertex.bufferCount = skinned ? 2 : 1;
        pipeline.vertex.buffers = layouts;
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.depthStencil = &depth;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
        return acceptShader(step) ? made : wgpu::RenderPipeline();
    };
    m_shadowPipeline = make(m_shadowVert, m_shadowFrag, false, false, "shadow pipeline");
    m_shadowPointPipeline = make(m_shadowVert, m_shadowPointFrag, false, true, "point shadow pipeline");
    m_shadowSkinPipeline = make(m_shadowSkinVert, m_shadowFrag, true, false, "skin shadow pipeline");
    m_shadowSkinPointPipeline = make(m_shadowSkinVert, m_shadowPointFrag, true, true, "skin point shadow pipeline");
    m_shadowClipPipeline = make(m_shadowVert, m_shadowClipFrag, false, false, "clipped shadow pipeline");
    m_shadowSkinClipPipeline = make(m_shadowSkinVert, m_shadowClipFrag, true, false, "skin clipped shadow pipeline");

    // The runs of drawMeshInstances: the same four with one more buffer, read once a copy.
    m_shadowCopyVert = moduleFrom("shadow_instanced_view.vert.wgsl", "instanced shadow vertex");
    m_shadowSkinCopyVert = moduleFrom("shadow_skin_instanced_view.vert.wgsl", "instanced skin shadow vertex");
    wgpu::VertexAttribute copyColumns[4];
    for (std::uint32_t column = 0; column < 4; ++column)
    {
        copyColumns[column].format = wgpu::VertexFormat::Float32x4;
        copyColumns[column].offset = offsetof(InstanceMatrices, world) + column * 4 * sizeof(float);
        copyColumns[column].shaderLocation = 8 + column;
    }
    wgpu::VertexBufferLayout copyLayout;
    copyLayout.stepMode = wgpu::VertexStepMode::Instance;
    copyLayout.arrayStride = sizeof(InstanceMatrices);
    copyLayout.attributeCount = 4;
    copyLayout.attributes = copyColumns;
    const wgpu::VertexBufferLayout plainCopies[2] = {layouts[0], copyLayout};
    const wgpu::VertexBufferLayout skinCopies[3] = {layouts[0], layouts[1], copyLayout};
    const auto makeCopies = [&](const wgpu::ShaderModule& vertex, const wgpu::ShaderModule& fragment, bool skinned, bool point,
                                const char* step) {
        if (!vertex || !fragment)
        {
            return wgpu::RenderPipeline();
        }
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::True;
        depth.depthCompare = wgpu::CompareFunction::Less;
        if (!point)
        {
            depth.depthBias = static_cast<std::int32_t>(std::lround(kShadowBiasConstant));
            depth.depthBiasSlopeScale = kShadowBiasSlope;
            depth.depthBiasClamp = 0.f;
        }
        wgpu::FragmentState fragmentState;
        fragmentState.module = fragment;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 0;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = vertex;
        pipeline.vertex.entryPoint = "main";
        pipeline.vertex.bufferCount = skinned ? 3 : 2;
        pipeline.vertex.buffers = skinned ? skinCopies : plainCopies;
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.depthStencil = &depth;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
        return acceptShader(step) ? made : wgpu::RenderPipeline();
    };
    m_shadowCopyPipeline = makeCopies(m_shadowCopyVert, m_shadowFrag, false, false, "instanced shadow pipeline");
    m_shadowCopyPointPipeline = makeCopies(m_shadowCopyVert, m_shadowPointFrag, false, true, "instanced point shadow pipeline");
    m_shadowSkinCopyPipeline = makeCopies(m_shadowSkinCopyVert, m_shadowFrag, true, false, "instanced skin shadow pipeline");
    m_shadowSkinCopyPointPipeline =
        makeCopies(m_shadowSkinCopyVert, m_shadowPointFrag, true, true, "instanced skin point shadow pipeline");

    // The clear of one tile: the light pass's full-screen triangle through the tile's viewport,
    // its depth 1 written whatever was there.
    if (m_tonemapVert && m_shadowClearFrag)
    {
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::True;
        depth.depthCompare = wgpu::CompareFunction::Always;
        wgpu::FragmentState fragmentState;
        fragmentState.module = m_shadowClearFrag;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 0;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_tonemapVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.depthStencil = &depth;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_shadowClearPipeline = m_device.CreateRenderPipeline(&pipeline);
        if (!acceptShader("shadow clear pipeline"))
        {
            m_shadowClearPipeline = nullptr;
        }
    }
    // The shadow of a granular liquid: the same triangle through the tile, the nearer kept,
    // its depth written by the shader (Vulkan's liquid_shadow.frag).
    m_shadowHeapFrag = moduleFrom("liquid_shadow_view.frag.wgsl", "liquid shadow fragment");
    if (m_tonemapVert && m_shadowHeapFrag)
    {
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::True;
        depth.depthCompare = wgpu::CompareFunction::Less;
        wgpu::FragmentState fragmentState;
        fragmentState.module = m_shadowHeapFrag;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 0;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_tonemapVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.depthStencil = &depth;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_shadowHeapPipeline = m_device.CreateRenderPipeline(&pipeline);
        if (!acceptShader("liquid shadow pipeline"))
        {
            m_shadowHeapPipeline = nullptr;
        }
    }
    if (!m_shadowPipeline || !m_shadowClearPipeline)
    {
        logError("WebGPU shadow pipelines are missing; nothing casts a shadow");
    }
}

void WebGpuRenderSystem::shadowPass(wgpu::CommandEncoder& encoder)
{
    m_shadowWork.clear();
    m_skyOccluderMap = -1;
    m_shadowsThisFrame = true;
    // Every map's matrix and tile; a map with no tile keeps a tile of size 0, which the shaders
    // leave unshadowed.
    std::memset(m_sceneLights.shadowTile, 0, sizeof(m_sceneLights.shadowTile));
    const Matrix4 identity = Matrix4::identity();
    for (int map = 0; map < kShadowAtlasMaps; ++map)
    {
        std::memcpy(m_sceneLights.shadowMatrix[map], identity.m, sizeof(identity.m));
    }
    m_sceneLights.shadowParams[0] = shadowFilterPhase(taaActive(), m_taaFrame);
    if (!m_shadowAtlasView || !m_shadowPipeline || !m_shadowClearPipeline)
    {
        return;
    }
    ++m_shadowFrame;
    const int lightCount = static_cast<int>(m_tileLights.size());
    // Every map gets its tile. One that keeps its tile may keep what is drawn in it, unless
    // nothing has been drawn into the atlas since it was made.
    m_shadowAtlas.assign(m_tileLights.data(), m_shadowSlot, lightCount);
    if (!m_shadowAtlasDrawn)
    {
        m_shadowAtlas.invalidate();
    }
    // The casters of the frame and what each adds to the key of a tile it reaches: one for each
    // G-buffer draw, and a masked face twice, the parts that are not the face, then the face, as
    // the desktop queues them.
    m_shadowKeyDraws.clear();
    m_shadowKeyDraws.reserve(m_geometry.size());
    for (std::size_t index = 0; index < m_geometry.size(); ++index)
    {
        const GeometryDraw& draw = m_geometry[index];
        if (!draw.castsShadow)
        {
            continue;
        }
        ShadowKeyDraw key;
        key.source = static_cast<std::uint32_t>(index);
        key.mesh = draw.indexCount > 0 ? draw.mesh : nullptr;
        key.world = draw.world;
        key.indexOffset = draw.firstIndex;
        key.indexCount = draw.indexCount;
        key.lodFade = draw.lodFade;
        key.lodInvert = draw.lodInvert;
        key.dissolve = draw.dissolve[0];
        key.dissolveStyle = draw.dissolve[1];
        key.cutout = draw.cutout;
        key.alphaCutoff = draw.alphaCutoff;
        key.albedo = draw.albedoTex;
        key.facePush = draw.facePush;
        key.push = draw.push;
        // A skeleton: its pose is in the key, so a tile it reaches is drawn again when it moves.
        key.skinOffset = draw.skinned ? 1u : 0u;
        key.poseKey = draw.poseKey;
        key.bounds = draw.bounds;
        if (draw.faceShade != 0.f)
        {
            key.faceShade = draw.faceShade;
            key.faceMask = draw.faceMaskTex;
            m_shadowKeyDraws.push_back(key);
            key.faceShade = -draw.faceShade;
        }
        m_shadowKeyDraws.push_back(key);
    }
    shadowCasterKeys(m_shadowKeyDraws, m_shadowCasterKeys);

    for (int lightIndex = 0; lightIndex < lightCount && lightIndex < kMaxShadowLights; ++lightIndex)
    {
        const LightData& light = m_tileLights[static_cast<std::size_t>(lightIndex)];
        if (!light.castShadows || light.shadowStrength <= 0.f)
        {
            continue;
        }
        const int slot = m_shadowSlot[lightIndex];
        if (slot < 0)
        {
            continue;
        }
        const bool point = light.type == LightType::Point;
        const int faces = shadowFaceCount(light.type);
        for (int face = 0; face < faces; ++face)
        {
            // The sky occluder is read through its 256 m cascade only.
            if (light.skyOccluder && face != kDirectionalCascades - 1)
            {
                continue;
            }
            const int map = slot * kShadowFaces + face;
            const ShadowTile& tile = m_shadowAtlas.tile(slot, face);
            if (map >= kShadowAtlasMaps || !tile.valid())
            {
                // The atlas had no room for this map: the shaders leave the light unshadowed.
                continue;
            }
            const vector3 focus = shadowFocus(light, face, m_cameraPos, m_view);
            const Matrix4 glViewProj = shadowViewProjection(light, face, focus, tile.size, kShadowAtlasCubeFovDegrees);
            const Frustum faceFrustum = extractFrustum(glViewProj);
            const Matrix4 viewProj = vulkanClip(glViewProj);
            std::memcpy(m_sceneLights.shadowMatrix[map], viewProj.m, sizeof(viewProj.m));
            shadowTileRect(tile, m_shadowAtlas.layout(), m_sceneLights.shadowTile[map]);
            if (light.skyOccluder)
            {
                m_skyOccluderMap = map;
                m_skyOccluderMatrix = viewProj;
            }

            // What this map is drawn from: its matrix, and every caster that reaches it. A tile
            // that already holds exactly that is left as it is.
            std::uint64_t viewKey = shadowHash(kShadowHashSeed, glViewProj.m, sizeof(glViewProj.m));
            if (point)
            {
                const float farPlane = shadowFarPlane(light);
                viewKey = shadowHash(viewKey, &farPlane, sizeof(farPlane));
            }
            std::uint64_t contentKey = shadowContentKey(viewKey, faceFrustum, m_shadowKeyDraws, m_shadowCasterKeys);
            // Instanced runs that cast: where each copy is only the GPU knows, so they are
            // taken to reach every map and to have moved since the last frame, unless the
            // run says it stands still (InstancedMeshDraw::stillKey).
            bool copiesCast = false;
            for (const InstancedDraw& run : m_instanced)
            {
                if (!run.castShadows)
                {
                    continue;
                }
                copiesCast = true;
                const std::uint64_t moved = run.stillKey != 0 ? run.stillKey : m_shadowFrame;
                contentKey = shadowHash(contentKey, &moved, sizeof(moved));
            }
            // The granular liquids that cast into this map: a heap is never taken to stand
            // still, so a map one reaches is drawn again. The casters' vertex shaders are
            // compiled with their clip's y turned over, so a map is laid out as Vulkan's.
            m_shadowHeaps.clear();
            for (std::size_t source = 0; m_shadowHeapPipeline && !point && source < m_liquidDraws.size(); ++source)
            {
                const LiquidSurfaceDraw& liquid = m_liquidDraws[source];
                ShadowHeap heap;
                heap.source = source;
                if (liquidCastsShadow(liquid) && m_compute.buffer(liquid.cells) &&
                    fillLiquidShadowBlock(
                        liquid, glViewProj, light.type == LightType::Directional, tile.x, tile.y, tile.size, 1.f, heap.block, heap.rect))
                {
                    m_shadowHeaps.push_back(heap);
                }
            }
            if (!m_shadowHeaps.empty())
            {
                contentKey = shadowHash(contentKey, &m_shadowFrame, sizeof(m_shadowFrame));
            }
            if (m_shadowAtlas.holds(slot, face, contentKey))
            {
                continue;
            }
            // The 256 m cascade lets casters that moved wait: it is drawn again when its texel
            // snap moves, and otherwise every fourth frame.
            if (light.type == LightType::Directional && face == kDirectionalCascades - 1 &&
                !redrawFarCascade(true, m_shadowAtlas.holdsView(slot, face, viewKey), m_shadowFrame))
            {
                continue;
            }
            m_shadowAtlas.drawn(slot, face, contentKey, viewKey);

            ShadowTileWork work;
            work.tile = tile;
            work.point = point;
            const bool clipReady = m_shadowClipPipeline != nullptr;
            // The casters that go in together (ShadowBatch): through the instanced pipeline,
            // which reads the world of each from its record.
            const wgpu::RenderPipeline& batchPipeline = point ? m_shadowCopyPointPipeline : m_shadowCopyPipeline;
            std::vector<std::uint32_t>& order = m_batchOrder;
            order.clear();
            for (const ShadowKeyDraw& key : m_shadowKeyDraws)
            {
                const GeometryDraw& draw = m_geometry[key.source];
                if (draw.indexCount == 0 || !frustumContains(faceFrustum, draw.bounds))
                {
                    continue;
                }
                // As the desktop's drawShadowPass: a masked face splits into its two draws
                // through the clipped shader; a point light has none, so its first draw casts
                // the whole range pushed and its second none. A cutout clips except for a point
                // light.
                const bool faceClip = key.faceShade != 0.f && !point && clipReady;
                if (key.faceShade < 0.f && !faceClip)
                {
                    continue;
                }
                const bool pushed = key.facePush && !(key.faceShade > 0.f && faceClip);
                const bool clip = (key.cutout || key.faceShade != 0.f) && !point && clipReady;
                // A pushed one goes in too, with the world it casts with: the coarse form of
                // every node of a virtual mesh is then one draw a map, as a mesh's copies are.
                if (batchPipeline && m_batchPipeline && !draw.skinned && !clip && key.faceShade == 0.f)
                {
                    order.push_back(key.source);
                    continue;
                }
                ShadowDraw item;
                if (queueShadowDraw(draw, key, viewProj, light, pushed, clip, item))
                {
                    work.draws.push_back(item);
                }
            }
            if (!order.empty())
            {
                // Casters that do not dissolve compare equal: the shader reads nothing of it
                // then (mhDissolveClip), and the sweep in it is each mesh's own height.
                const auto dissolveOrder = [](const GeometryDraw& a, const GeometryDraw& b) {
                    if (a.dissolve[0] <= 0.f && b.dissolve[0] <= 0.f)
                    {
                        return 0;
                    }
                    if (a.dissolve[0] <= 0.f || b.dissolve[0] <= 0.f)
                    {
                        return a.dissolve[0] <= 0.f ? -1 : 1;
                    }
                    return std::memcmp(a.dissolve, b.dissolve, sizeof(a.dissolve));
                };
                const auto sameBlock = [&](const GeometryDraw& a, const GeometryDraw& b) {
                    return dissolveOrder(a, b) == 0 && a.lodFade == b.lodFade && a.lodInvert == b.lodInvert;
                };
                std::sort(order.begin(), order.end(), [&](std::uint32_t ia, std::uint32_t ib) {
                    const GeometryDraw& a = m_geometry[ia];
                    const GeometryDraw& b = m_geometry[ib];
                    if (const int block = dissolveOrder(a, b))
                    {
                        return block < 0;
                    }
                    if (a.lodFade != b.lodFade)
                    {
                        return a.lodFade < b.lodFade;
                    }
                    if (a.lodInvert != b.lodInvert)
                    {
                        return a.lodInvert < b.lodInvert;
                    }
                    if (a.vertices.Get() != b.vertices.Get())
                    {
                        return std::less<>()(a.vertices.Get(), b.vertices.Get());
                    }
                    if (a.indices.Get() != b.indices.Get())
                    {
                        return std::less<>()(a.indices.Get(), b.indices.Get());
                    }
                    if (a.firstIndex != b.firstIndex)
                    {
                        return a.firstIndex < b.firstIndex;
                    }
                    if (a.indexCount != b.indexCount)
                    {
                        return a.indexCount < b.indexCount;
                    }
                    return ia < ib;
                });
                std::vector<InstanceMatrices>& records = m_batchRecords;
                records.assign(order.size(), InstanceMatrices{});
                for (std::size_t i = 0; i < order.size(); ++i)
                {
                    // None of these is a masked face, so one that is pushed is pushed whole.
                    const GeometryDraw& caster = m_geometry[order[i]];
                    const Matrix4 world =
                        caster.facePush ? pushedCasterWorld(light, caster.world, caster.bounds, caster.push) : caster.world;
                    std::memcpy(records[i].world, world.m, sizeof(records[i].world));
                }
                std::uint32_t firstRecord = 0;
                if (uploadRecords(records, work.batchRecords, firstRecord))
                {
                    // shadow_view_block.glsl, as the instanced runs below fill it.
                    struct BatchBlock
                    {
                        float mvp[16];
                        float model[16];
                        float dissolve[4];
                        float light[4];
                        float lod[4];
                        float clip[4];
                    };
                    wgpu::BindGroup group;
                    const GeometryDraw* blockOf = nullptr;
                    for (std::size_t i = 0; i < order.size();)
                    {
                        const GeometryDraw& draw = m_geometry[order[i]];
                        std::size_t end = i + 1;
                        while (end < order.size())
                        {
                            const GeometryDraw& next = m_geometry[order[end]];
                            if (!sameBlock(draw, next) || draw.vertices.Get() != next.vertices.Get() ||
                                draw.indices.Get() != next.indices.Get() || draw.firstIndex != next.firstIndex ||
                                draw.indexCount != next.indexCount)
                            {
                                break;
                            }
                            ++end;
                        }
                        if (!blockOf || !sameBlock(*blockOf, draw))
                        {
                            BatchBlock block{};
                            std::memcpy(block.mvp, viewProj.m, sizeof(block.mvp));
                            std::memcpy(block.model, identity.m, sizeof(block.model));
                            if (draw.dissolve[0] > 0.f)
                            {
                                std::memcpy(block.dissolve, draw.dissolve, sizeof(block.dissolve));
                            }
                            else
                            {
                                block.dissolve[3] = 1.f;
                            }
                            if (point)
                            {
                                block.light[0] = light.position.x;
                                block.light[1] = light.position.y;
                                block.light[2] = light.position.z;
                                block.light[3] = shadowFarPlane(light);
                            }
                            block.lod[0] = draw.lodFade;
                            block.lod[1] = draw.lodInvert;
                            block.clip[0] = -1.f;
                            wgpu::Buffer uniform = frameUniformWith(&block, sizeof(block));
                            group = nullptr;
                            if (uniform)
                            {
                                wgpu::BindGroupEntry entry;
                                entry.binding = 0;
                                entry.buffer = uniform;
                                entry.offset = 0;
                                entry.size = sizeof(block);
                                wgpu::BindGroupDescriptor groupDesc;
                                groupDesc.layout = layoutOf(batchPipeline, 0);
                                groupDesc.entryCount = 1;
                                groupDesc.entries = &entry;
                                group = cachedGroup(groupDesc);
                            }
                            blockOf = &draw;
                        }
                        if (group)
                        {
                            ShadowBatch batch;
                            batch.group = group;
                            batch.vertices = draw.vertices;
                            batch.indices = draw.indices;
                            batch.indexCount = draw.indexCount;
                            batch.firstIndex = draw.firstIndex;
                            batch.firstInstance = firstRecord + static_cast<std::uint32_t>(i);
                            batch.count = static_cast<std::uint32_t>(end - i);
                            work.batches.push_back(batch);
                        }
                        i = end;
                    }
                }
            }
            // The block of every instanced run into this tile is the same: made at the first.
            wgpu::Buffer copyBlock;
            for (std::size_t source = 0; copiesCast && source < m_instanced.size(); ++source)
            {
                const InstancedDraw& run = m_instanced[source];
                const bool posed = run.skin && run.palette;
                const wgpu::RenderPipeline pipeline = posed ? (point ? m_shadowSkinCopyPointPipeline : m_shadowSkinCopyPipeline)
                                                            : (point ? m_shadowCopyPointPipeline : m_shadowCopyPipeline);
                if (!run.castShadows || !pipeline)
                {
                    continue;
                }
                // shadow_view_block.glsl: the map's matrix alone, each copy's world comes with it.
                struct CopyBlock
                {
                    float mvp[16];
                    float model[16];
                    float dissolve[4];
                    float light[4];
                    float lod[4];
                    float clip[4];
                };
                CopyBlock block{};
                std::memcpy(block.mvp, viewProj.m, sizeof(block.mvp));
                std::memcpy(block.model, identity.m, sizeof(block.model));
                block.dissolve[3] = 1.f;
                if (point)
                {
                    block.light[0] = light.position.x;
                    block.light[1] = light.position.y;
                    block.light[2] = light.position.z;
                    block.light[3] = shadowFarPlane(light);
                }
                block.clip[0] = -1.f;
                ShadowCopies copies;
                copies.source = source;
                if (!copyBlock)
                {
                    copyBlock = frameUniformWith(&block, sizeof(block));
                }
                copies.uniform = copyBlock;
                wgpu::BindGroupEntry entries[2];
                entries[0].binding = 0;
                entries[0].buffer = copies.uniform;
                entries[0].offset = 0;
                entries[0].size = sizeof(block);
                if (posed)
                {
                    entries[1].binding = 1;
                    entries[1].buffer = run.palette;
                    entries[1].offset = 0;
                    entries[1].size = sizeof(SkinPaletteBlock);
                }
                wgpu::BindGroupDescriptor groupDesc;
                groupDesc.layout = layoutOf(pipeline, 0);
                groupDesc.entryCount = posed ? 2 : 1;
                groupDesc.entries = entries;
                copies.group = copies.uniform ? cachedGroup(groupDesc) : nullptr;
                if (acceptFrameObject("instanced shadow bind") && copies.group)
                {
                    work.copies.push_back(copies);
                }
            }
            for (ShadowHeap& heap : m_shadowHeaps)
            {
                const LiquidSurfaceDraw& liquid = m_liquidDraws[heap.source];
                const wgpu::Buffer uniform = frameUniformWith(&heap.block, sizeof(heap.block));
                const wgpu::BindGroupEntry entries[2] = {
                    bufferEntry(0, uniform, sizeof(heap.block)),
                    bufferEntry(1, m_compute.buffer(liquid.cells), m_compute.bufferBytes(liquid.cells)),
                };
                wgpu::BindGroupDescriptor groupDesc;
                groupDesc.layout = layoutOf(m_shadowHeapPipeline, 0);
                groupDesc.entryCount = 2;
                groupDesc.entries = entries;
                heap.group = uniform ? cachedGroup(groupDesc) : nullptr;
                if (acceptFrameObject("liquid shadow bind") && heap.group)
                {
                    work.heaps.push_back(heap);
                }
            }
            m_shadowWork.push_back(std::move(work));
        }
    }

    // One pass over the atlas: each tile drawn this frame is cleared to the far plane by a
    // triangle through its viewport (a pass would clear the whole image), then its casters go
    // in. The other tiles keep what they hold.
    if (!m_shadowWork.empty())
    {
        wgpu::RenderPassDepthStencilAttachment depth;
        depth.view = m_shadowAtlasView;
        depth.depthLoadOp = wgpu::LoadOp::Load;
        depth.depthStoreOp = wgpu::StoreOp::Store;
        // Not read with Load, but the browser rejects a non-finite clear (transparentPass).
        depth.depthClearValue = 0.f;
        depth.depthReadOnly = false;
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 0;
        pass.depthStencilAttachment = &depth;
        wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Shadow);
        for (const ShadowTileWork& work : m_shadowWork)
        {
            const float x = static_cast<float>(work.tile.x);
            const float y = static_cast<float>(work.tile.y);
            const float size = static_cast<float>(work.tile.size);
            renderPass.SetViewport(x, y, size, size, 0.f, 1.f);
            renderPass.SetScissorRect(
                static_cast<std::uint32_t>(work.tile.x),
                static_cast<std::uint32_t>(work.tile.y),
                static_cast<std::uint32_t>(work.tile.size),
                static_cast<std::uint32_t>(work.tile.size));
            renderPass.SetPipeline(m_shadowClearPipeline);
            renderPass.Draw(3);
            recordPassDraw();
            // As in geometryPass: only what changes from one caster to the next is set.
            PassState state;
            for (const ShadowDraw& draw : work.draws)
            {
                const wgpu::RenderPipeline& pipeline = draw.clip
                    ? (draw.skinned ? m_shadowSkinClipPipeline : m_shadowClipPipeline)
                    : (draw.skinned ? (draw.point ? m_shadowSkinPointPipeline : m_shadowSkinPipeline)
                                    : (draw.point ? m_shadowPointPipeline : m_shadowPipeline));
                if (!pipeline || !draw.group || draw.indexCount == 0 || (draw.clip && !draw.clipGroup))
                {
                    continue;
                }
                state.pipeline(renderPass, pipeline);
                renderPass.SetBindGroup(0, draw.group);
                if (draw.clip)
                {
                    state.group1(renderPass, draw.clipGroup);
                }
                state.vertices(renderPass, 0, draw.vertices);
                if (draw.skinned)
                {
                    state.vertices(renderPass, 1, draw.skin);
                }
                state.indices(renderPass, draw.indices);
                renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
                recordDraw(DrawBucket::Shadow, draw.indexCount);
            }
            if (!work.batches.empty())
            {
                renderPass.SetPipeline(work.point ? m_shadowCopyPointPipeline : m_shadowCopyPipeline);
                renderPass.SetVertexBuffer(1, work.batchRecords);
                PassState batchState;
                WGPUBindGroup bound = nullptr;
                for (const ShadowBatch& batch : work.batches)
                {
                    if (batch.group.Get() != bound)
                    {
                        bound = batch.group.Get();
                        renderPass.SetBindGroup(0, batch.group);
                    }
                    batchState.vertices(renderPass, 0, batch.vertices);
                    batchState.indices(renderPass, batch.indices);
                    renderPass.DrawIndexed(batch.indexCount, batch.count, batch.firstIndex, 0, batch.firstInstance);
                    recordDraw(DrawBucket::Shadow, batch.indexCount * batch.count);
                }
            }
            for (const ShadowCopies& copies : work.copies)
            {
                const InstancedDraw& run = m_instanced[copies.source];
                const bool posed = run.skin && run.palette;
                renderPass.SetPipeline(
                    posed ? (work.point ? m_shadowSkinCopyPointPipeline : m_shadowSkinCopyPipeline)
                          : (work.point ? m_shadowCopyPointPipeline : m_shadowCopyPipeline));
                renderPass.SetBindGroup(0, copies.group);
                renderPass.SetVertexBuffer(0, run.vertices);
                if (posed)
                {
                    renderPass.SetVertexBuffer(1, run.skin);
                }
                renderPass.SetVertexBuffer(
                    posed ? 2 : 1,
                    run.instances,
                    static_cast<std::uint64_t>(run.firstRecord) * sizeof(InstanceMatrices),
                    static_cast<std::uint64_t>(run.count) * sizeof(InstanceMatrices));
                renderPass.SetIndexBuffer(run.indices, wgpu::IndexFormat::Uint32);
                if (run.indirect)
                {
                    renderPass.DrawIndexedIndirect(run.indirect, run.indirectOffset);
                    recordDraw(DrawBucket::Shadow, run.indexCount * run.count);
                }
                else
                {
                    renderPass.DrawIndexed(run.indexCount, run.count, run.indexOffset, 0, 0);
                    recordDraw(DrawBucket::Shadow, run.indexCount * run.count);
                }
            }
            // The heaps of sand, each through the pixels its box covers.
            for (const ShadowHeap& heap : work.heaps)
            {
                renderPass.SetPipeline(m_shadowHeapPipeline);
                renderPass.SetBindGroup(0, heap.group);
                renderPass.SetScissorRect(
                    static_cast<std::uint32_t>(heap.rect.x),
                    static_cast<std::uint32_t>(heap.rect.y),
                    static_cast<std::uint32_t>(heap.rect.width),
                    static_cast<std::uint32_t>(heap.rect.height));
                renderPass.Draw(3);
                recordPassDraw();
            }
        }
        renderPass.End();
    }
    m_shadowAtlasDrawn = true;
}

bool WebGpuRenderSystem::queueShadowDraw(
    const GeometryDraw& draw,
    const ShadowKeyDraw& key,
    const Matrix4& faceClip,
    const LightData& light,
    bool pushed,
    bool clip,
    ShadowDraw& item)
{
    const bool point = light.type == LightType::Point;
    clip = clip && !point;
    const wgpu::RenderPipeline skinPipeline =
        clip ? m_shadowSkinClipPipeline : (point ? m_shadowSkinPointPipeline : m_shadowSkinPipeline);
    const bool skinned = draw.skinned && draw.skin && draw.skinPalette && skinPipeline;
    const wgpu::RenderPipeline pipeline =
        skinned ? skinPipeline : (clip ? m_shadowClipPipeline : (point ? m_shadowPointPipeline : m_shadowPipeline));
    if (!pipeline)
    {
        return false;
    }
    // shadow_view_block.glsl.
    struct ShadowBlock
    {
        float mvp[16];
        float model[16];
        float dissolve[4];
        float light[4];
        float lod[4];
        float clip[4];
    };
    static_assert(sizeof(ShadowBlock) == 192u, "shadow_view_block.glsl");
    ShadowBlock block{};
    // A clipped caster: the cutoff of a cutout (-1 keeps every texel) and the face shade of
    // one part of a masked face.
    block.clip[0] = clip && key.cutout ? key.alphaCutoff : -1.f;
    block.clip[1] = clip ? key.faceShade : 0.f;
    // A face casts pushed back along the light (FaceShade.h): it does not shade itself.
    const Matrix4 world = pushed ? pushedCasterWorld(light, draw.world, draw.bounds, draw.push) : draw.world;
    const Matrix4 mvp = faceClip * world;
    std::memcpy(block.mvp, mvp.m, sizeof(block.mvp));
    std::memcpy(block.model, world.m, sizeof(block.model));
    std::memcpy(block.dissolve, draw.dissolve, sizeof(block.dissolve));
    if (point)
    {
        block.light[0] = light.position.x;
        block.light[1] = light.position.y;
        block.light[2] = light.position.z;
        block.light[3] = shadowFarPlane(light);
    }
    block.lod[0] = draw.lodFade;
    block.lod[1] = draw.lodInvert;
    wgpu::BufferDescriptor uniformDesc;
    uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    uniformDesc.size = sizeof(block);
    wgpu::Buffer uniform = frameUniform(uniformDesc.size);
    if (uniform)
    {
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
    }
    wgpu::BindGroupEntry entries[2] = {
        bufferEntry(0, uniform, sizeof(block)),
        bufferEntry(1, draw.skinPalette, sizeof(SkinPaletteBlock)),
    };
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(pipeline, 0);
    groupDesc.entryCount = skinned ? 2 : 1;
    groupDesc.entries = entries;
    wgpu::BindGroup group = uniform ? cachedGroup(groupDesc) : nullptr;
    // The clipped shader's albedo and face mask, each a texture then its sampler, white for
    // one the material does not have.
    wgpu::BindGroup clipGroup;
    if (clip)
    {
        Texture* maps[2] = {key.albedo, key.faceMask};
        wgpu::BindGroupEntry textureEntries[4];
        bool ready = true;
        for (int i = 0; i < 2; ++i)
        {
            Texture* texture = (maps[i] && maps[i]->gpu()) ? maps[i] : whiteTexture();
            auto* gpu = texture && texture->gpu() ? static_cast<WebGpuTexture*>(texture->gpu()) : nullptr;
            const wgpu::Sampler sampler = gpu ? samplerFor(gpu->sampler()) : wgpu::Sampler();
            if (!gpu || !gpu->view() || !sampler)
            {
                ready = false;
                break;
            }
            textureEntries[i * 2] = viewEntry(static_cast<std::uint32_t>(i * 2), gpu->view());
            textureEntries[i * 2 + 1] = samplerEntry(static_cast<std::uint32_t>(i * 2 + 1), sampler);
        }
        if (ready)
        {
            wgpu::BindGroupDescriptor clipDesc;
            clipDesc.layout = layoutOf(pipeline, 1);
            clipDesc.entryCount = 4;
            clipDesc.entries = textureEntries;
            clipGroup = cachedGroup(clipDesc);
        }
    }
    if (!acceptFrameObject("shadow bind") || !uniform || !group || (clip && !clipGroup))
    {
        return false;
    }
    item.vertices = draw.vertices;
    item.indices = draw.indices;
    item.uniform = uniform;
    item.group = group;
    item.indexCount = draw.indexCount;
    item.firstIndex = draw.firstIndex;
    item.skinned = skinned;
    item.point = point;
    item.clip = clip;
    item.clipGroup = clipGroup;
    item.skin = draw.skin;
    return true;
}

// The cluster build is a large inline function. Kept out of line so it does not land inside a
// function that calls the GPU queue: the web link (wasm-opt) crashes on those when they grow.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
static void buildClusterWords(
    const std::vector<LightData>& lights,
    const Matrix4& view,
    const Matrix4& proj,
    std::vector<std::uint32_t>& words,
    LightClusterScratch& scratch)
{
    buildLightClusters(lights.data(), static_cast<int>(lights.size()), view, proj, words, scratch);
}

bool WebGpuRenderSystem::uploadLightClusters(const Matrix4& view, const Matrix4& proj)
{
    // 1024 words per row, as MH_CLUSTER_WORD in scene_light_frame.glsl reads them.
    constexpr std::uint32_t kRowWords = 1024;
    constexpr std::uint32_t kRows = (static_cast<std::uint32_t>(kClusterMaxWords) + kRowWords - 1u) / kRowWords;
    if (!m_lightTiles)
    {
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {kRowWords, kRows, 1};
        desc.format = wgpu::TextureFormat::R32Uint;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        m_lightTiles = m_device.CreateTexture(&desc);
        if (!acceptFrameObject("light clusters") || !m_lightTiles)
        {
            m_lightTiles = nullptr;
            return false;
        }
        m_lightTilesView = m_lightTiles.CreateView();
    }
    buildClusterWords(m_tileLights, view, proj, m_clusterWords, m_clusterScratch);
    // Whole rows only: the rest of the last row is padding the lists never point at.
    const std::uint32_t rows =
        (static_cast<std::uint32_t>(m_clusterWords.size()) + kRowWords - 1u) / kRowWords;
    m_clusterWords.resize(static_cast<std::size_t>(rows) * kRowWords, 0u);
    wgpu::TexelCopyTextureInfo target;
    target.texture = m_lightTiles;
    wgpu::TexelCopyBufferLayout layout;
    layout.bytesPerRow = kRowWords * 4u;
    layout.rowsPerImage = rows;
    const wgpu::Extent3D extent{kRowWords, rows, 1};
    m_queue.WriteTexture(
        &target, m_clusterWords.data(), m_clusterWords.size() * sizeof(std::uint32_t), &layout, &extent);
    return m_lightTilesView != nullptr;
}

void WebGpuRenderSystem::noteScreenOcclusion(int aoMode, bool cavity, bool contact)
{
    m_screenAoMode = aoMode;
    m_screenCavity = cavity;
    m_screenContact = contact;
}

void WebGpuRenderSystem::createScreenMasksPipeline()
{
    m_masksPipeline = nullptr;
    m_masksFrag = nullptr;
    if (!m_device || !m_tonemapVert)
    {
        return;
    }
    const std::string code = readText(moduleDirectory() / "shaders" / "webgpu" / "screen_masks_view.frag.wgsl");
    if (code.empty())
    {
        logError("WebGPU screen masks WGSL missing beside the DLL; no ambient occlusion or contact shadow");
        return;
    }
    wgpu::ShaderSourceWGSL wgsl;
    wgsl.code = code.c_str();
    wgpu::ShaderModuleDescriptor desc;
    desc.nextInChain = &wgsl;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_masksFrag = m_device.CreateShaderModule(&desc);
    if (!acceptShader("screen masks fragment") || !m_masksFrag)
    {
        m_masksFrag = nullptr;
        return;
    }
    // The masks, and GTAO's bent normal (m_bentNormal).
    wgpu::ColorTargetState targets[2];
    targets[0].format = wgpu::TextureFormat::RG8Unorm;
    targets[1].format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_masksFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 2;
    fragmentState.targets = targets;
    // The light pass's full-screen triangle (deferred_light.vert), so a pixel here is the same
    // pixel there.
    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_tonemapVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_masksPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("screen masks pipeline"))
    {
        m_masksPipeline = nullptr;
    }
}

void WebGpuRenderSystem::screenMasksPass(wgpu::CommandEncoder& encoder)
{
    if (!m_screenMasksView || !m_bentNormalView)
    {
        return;
    }
    const bool occlusion = m_screenAoMode != 0 || m_screenCavity;
    const bool contact = m_screenContact && m_cascadeLightValid;
    wgpu::RenderPassColorAttachment colors[2];
    colors[0].view = m_screenMasksView;
    colors[0].loadOp = wgpu::LoadOp::Clear;
    colors[0].storeOp = wgpu::StoreOp::Store;
    colors[0].clearValue = {1.0, 1.0, 0.0, 1.0};
    // No bent normal: the indirect light keeps the G-buffer's.
    colors[1].view = m_bentNormalView;
    colors[1].loadOp = wgpu::LoadOp::Clear;
    colors[1].storeOp = wgpu::StoreOp::Store;
    colors[1].clearValue = {0.0, 0.0, 0.0, 0.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 2;
    pass.colorAttachments = colors;
    if ((!occlusion && !contact) || !m_masksPipeline || !m_normalView || !m_depthColorView)
    {
        // Every mask off: 1s, and no bent normal, written once until the targets are made again.
        if (!m_screenMasksWhite)
        {
            wgpu::RenderPassEncoder clear = beginPass(encoder, pass, GpuBucket::Light);
            clear.End();
            m_screenMasksWhite = true;
        }
        return;
    }

    // screen_masks_view.frag's MaskBlock. The inverse is of the vulkanClip view-projection,
    // as the light pass has it (lightPass).
    struct MaskBlock
    {
        float invViewProj[16];
        std::int32_t params[4];
        float towardLight[4];
    };
    static_assert(sizeof(MaskBlock) == 96u, "screen_masks_view.frag block");
    MaskBlock block{};
    const Matrix4 invViewProj = (vulkanClip(m_projection) * m_view).inverse();
    std::memcpy(block.invViewProj, invViewProj.m, sizeof(block.invViewProj));
    block.params[0] = occlusion ? m_screenAoMode : 0;
    block.params[1] = m_screenCavity ? 1 : 0;
    if (contact)
    {
        vector3 toward = m_cascadeLight.direction * -1.f;
        if (toward.lengthSquared() > 0.000001f)
        {
            toward = toward.normalized();
            block.towardLight[0] = toward.x;
            block.towardLight[1] = toward.y;
            block.towardLight[2] = toward.z;
            block.towardLight[3] = 1.f;
        }
    }
    if (!m_masksUniform)
    {
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(MaskBlock);
        m_masksUniform = m_device.CreateBuffer(&uniformDesc);
        if (!acceptFrameObject("screen masks uniform") || !m_masksUniform)
        {
            m_masksUniform = nullptr;
            return;
        }
    }
    m_queue.WriteBuffer(m_masksUniform, 0, &block, sizeof(block));
    // tint splits each sampled texture into a texture and a sampler: 1 and 2, 3 and 4.
    wgpu::BindGroupEntry entries[5];
    entries[0].binding = 0;
    entries[0].buffer = m_masksUniform;
    entries[0].offset = 0;
    entries[0].size = sizeof(MaskBlock);
    entries[1].binding = 1;
    entries[1].textureView = m_normalView;
    entries[2].binding = 2;
    entries[2].sampler = m_nearestSampler;
    entries[3].binding = 3;
    entries[3].textureView = m_depthColorView;
    entries[4].binding = 4;
    entries[4].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_masksPipeline, 0);
    groupDesc.entryCount = 5;
    groupDesc.entries = entries;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!acceptFrameObject("screen masks bind") || !group)
    {
        m_masksPipeline = nullptr;
        return;
    }
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Light);
    renderPass.SetPipeline(m_masksPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    m_screenMasksWhite = false;
}

void WebGpuRenderSystem::lightPass(wgpu::CommandEncoder& encoder)
{
    m_lightGroup = nullptr;
    // The masks the light pass reads: drawn, or 1s.
    screenMasksPass(encoder);
    const wgpu::RenderPipeline pipeline = pipelineForStyle();
    if (!pipeline || !m_hdrView || !m_albedoView || !m_normalView || !m_depthColorView || !m_shadowAtlasView ||
        !m_shadowCompare || !m_screenMasksView || !m_linearSampler || !m_nearestSampler)
    {
        if (!pipeline)
        {
            logError("WebGPU style pipeline missing");
        }
        else if (!m_shadowAtlasView)
        {
            logError("WebGPU shadow atlas missing");
        }
        return;
    }

    // The lighting shaders rebuild the world position with mhWorldFromDepthVk, which turns
    // G-buffer row v into clip y = 1 - 2v. The G-buffer is drawn with screenClip and the
    // vertex compile negates clip Y once more, so row v holds screenClip y = 2v - 1: the
    // shader's y is the vulkanClip one. The inverse has to be of that matrix. With
    // screenClip here every pixel would get the position of its mirror across the middle row,
    // which a sun alone does not show, but cascades, point lights, and the sky do.
    const Matrix4 viewProj = vulkanClip(m_projection) * m_view;
    const Matrix4 invViewProj = viewProj.inverse();
    SceneLightFrame frame = m_sceneLights;
    // A frame that drew no shadow maps (no geometry) has no tiles: the last frame's are stale.
    if (!m_shadowsThisFrame)
    {
        std::memset(frame.shadowTile, 0, sizeof(frame.shadowTile));
        m_skyOccluderMap = -1;
    }
    frame.viewPos[0] = m_cameraPos.x;
    frame.viewPos[1] = m_cameraPos.y;
    frame.viewPos[2] = m_cameraPos.z;
    frame.viewPos[3] = 1.f;
    frame.ambient[0] = m_lightAmbient.x;
    frame.ambient[1] = m_lightAmbient.y;
    frame.ambient[2] = m_lightAmbient.z;
    frame.ambient[3] = 0.f;
    // The time, as on Vulkan: the Watercolor comic style draws its picture again with it.
    frame.lightCount[1] = time();
    frame.background[0] = m_clearColor.x;
    frame.background[1] = m_clearColor.y;
    frame.background[2] = m_clearColor.z;
    frame.background[3] = 0.f;
    std::memcpy(frame.invViewProj, invViewProj.m, sizeof(invViewProj.m));
    // One block for the style in use: Watercolor comic, Pencil comic, the two Comic
    // styles and Toon have their own settings.
    const StyleBlock styleBlock = visualStyleIsPainted(m_notedStyle)
        ? paintedStyleBlock(m_notedStyle, watercolor(), pencil())
        : (visualStyleIsComic(m_notedStyle)
               ? buildStyleBlock(comic())
               : (m_notedStyle == VisualStyleId::Toon ? buildStyleBlock(toon()) : buildStyleBlock(softToon())));
    std::memcpy(frame.style, styleBlock.v, sizeof(frame.style));
    std::memcpy(frame.fog, m_frameFog.v, sizeof(frame.fog));
    // The sky's picture, when the scene gave one: its slots of the sky block for this
    // frame's camera, and the cube itself. Without one the black 1x1 cube is bound and
    // the slots stay zero, so the shaders keep the three colours.
    if (!ensureSkyCube())
    {
        logError("WebGPU sky cube missing");
        return;
    }
    wgpu::TextureView skyView = m_skyBlankCube->view();
    const SkyImageInfo* picture = nullptr;
    if (Texture* cube = skyCube())
    {
        auto* gpu = cube->gpu() ? static_cast<WebGpuTexture*>(cube->gpu()) : nullptr;
        if (gpu && gpu->isCube() && gpu->view())
        {
            skyView = gpu->view();
            picture = &skyImage();
        }
    }
    {
        SkyBlock skyBlock;
        std::memcpy(skyBlock.v, frame.sky, sizeof(frame.sky));
        fillSkyImage(skyBlock, m_lightSky, picture, picture ? skyViewLevel(picture->size, m_projection.m, m_renderHeight) : 0.f);
        // Where the lighting finds the sky occluder's map: its index in the atlas and its
        // matrix, while it has a tile (sky_visibility.glsl).
        setSkyOccluder(skyBlock, m_skyOccluderMap, m_skyOccluderMap >= 0 ? m_skyOccluderMatrix.m : nullptr);
        std::memcpy(frame.sky, skyBlock.v, sizeof(frame.sky));
    }

    wgpu::BufferDescriptor uniformDesc;
    uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    uniformDesc.size = sizeof(frame);
    m_lightUniform = frameUniform(uniformDesc.size);
    if (!acceptFrameObject("light uniform") || !m_lightUniform)
    {
        m_lightUniform = nullptr;
        return;
    }
    m_queue.WriteBuffer(m_lightUniform, 0, &frame, sizeof(frame));
    if (!uploadLightClusters(m_view, screenClip(m_projection)))
    {
        return;
    }

    wgpu::BindGroupEntry entries[kLightBindings];
    entries[12].binding = kScreenMasksBinding;
    entries[12].textureView = m_screenMasksView;
    entries[10].binding = kSkyCubeBinding;
    entries[10].textureView = skyView;
    entries[11].binding = kSkyCubeSamplerBinding;
    entries[11].sampler = m_skyCubeSampler;
    entries[8].binding = kLightClustersBinding;
    entries[8].textureView = m_lightTilesView;
    entries[9].binding = kShadowCompareBinding;
    entries[9].sampler = m_shadowCompare;
    entries[0].binding = 0;
    entries[0].buffer = m_lightUniform;
    entries[0].offset = 0;
    entries[0].size = sizeof(frame);
    entries[1].binding = 1;
    entries[1].textureView = m_albedoView;
    entries[2].binding = 2;
    entries[2].sampler = m_linearSampler;
    entries[3].binding = 3;
    entries[3].textureView = m_normalView;
    entries[4].binding = 4;
    entries[4].sampler = m_linearSampler;
    entries[5].binding = 5;
    entries[5].textureView = m_depthColorView;
    entries[6].binding = 6;
    entries[6].sampler = m_nearestSampler;
    entries[7].binding = kShadowAtlasBinding;
    entries[7].textureView = m_shadowAtlasView;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(pipeline, 0);
    groupDesc.entryCount = kLightBindings;
    groupDesc.entries = entries;
    m_lightGroup = cachedGroup(groupDesc);
    if (!acceptFrameObject("light bind") || !m_lightGroup)
    {
        m_lightGroup = nullptr;
        return;
    }

    wgpu::RenderPassColorAttachment color;
    color.view = m_hdrView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Light);
    renderPass.SetPipeline(pipeline);
    renderPass.SetBindGroup(0, m_lightGroup);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    if (m_notedStyle == VisualStyleId::Disney)
    {
        disneyAfterLight(encoder, skyView);
    }
    // After the fog, which the light pass or Disney's own pass drew; the shafts hide behind it
    // by themselves (light_shafts.glsl).
    lightShaftsPass(encoder);
}

void WebGpuRenderSystem::createDisneyPipelines()
{
    m_skinScatterPipeline = nullptr;
    m_skinScatterFrag = nullptr;
    m_liquidPipeline = nullptr;
    m_liquidFrag = nullptr;
    m_liquidUniforms.clear();
    m_indirectTracePipeline = nullptr;
    m_indirectApplyPipeline = nullptr;
    m_indirectTraceFrag = nullptr;
    m_indirectApplyFrag = nullptr;
    m_reflectPipeline = nullptr;
    m_reflectFrag = nullptr;
    m_distanceFogPipeline = nullptr;
    m_distanceFogFrag = nullptr;
    m_shaftsPipeline = nullptr;
    m_shaftsApplyPipeline = nullptr;
    m_shaftsFrag = nullptr;
    m_shaftsApplyFrag = nullptr;
    if (!m_device || !m_tonemapVert)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const auto moduleFrom = [&](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(step) ? module : nullptr;
    };
    // The light pass's full-screen triangle (deferred_light.vert), so a pixel here is the
    // pixel there. blend 0 writes, 1 adds colour and alpha (the passes add an alpha of 0, as
    // the desktop's do), 2 is the fog's: its colour in by its alpha, the target's alpha left.
    const auto fullScreen = [&](const wgpu::ShaderModule& fragment, int blend, const char* step, std::uint32_t pictures = 1) {
        if (!fragment)
        {
            return wgpu::RenderPipeline();
        }
        wgpu::BlendState state;
        if (blend == 1)
        {
            state.color.srcFactor = wgpu::BlendFactor::One;
            state.color.dstFactor = wgpu::BlendFactor::One;
            state.alpha.srcFactor = wgpu::BlendFactor::One;
            state.alpha.dstFactor = wgpu::BlendFactor::One;
        }
        else if (blend == 2)
        {
            state.color.srcFactor = wgpu::BlendFactor::SrcAlpha;
            state.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
            state.alpha.srcFactor = wgpu::BlendFactor::Zero;
            state.alpha.dstFactor = wgpu::BlendFactor::One;
        }
        wgpu::ColorTargetState target;
        target.format = wgpu::TextureFormat::RGBA16Float;
        if (blend != 0)
        {
            target.blend = &state;
        }
        if (blend == 2)
        {
            target.writeMask = wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue;
        }
        // More than one picture: the same target for each.
        const wgpu::ColorTargetState targets[2] = {target, target};
        wgpu::FragmentState fragmentState;
        fragmentState.module = fragment;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = pictures;
        fragmentState.targets = targets;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_tonemapVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
        return acceptShader(step) ? made : wgpu::RenderPipeline();
    };
    m_liquidFrag = moduleFrom("liquid_surface_view.frag.wgsl", "liquid surface fragment");
    // Opaque where it draws; the target's alpha is left alone.
    m_liquidPipeline = fullScreen(m_liquidFrag, 2, "liquid surface pipeline");
    m_skinScatterFrag = moduleFrom("skin_scatter_view.frag.wgsl", "skin scatter fragment");
    m_skinScatterPipeline = fullScreen(m_skinScatterFrag, 1, "skin scatter pipeline");
    // The trace writes the half-size irradiance; the apply adds it onto the lit picture.
    m_indirectTraceFrag = moduleFrom("indirect_trace_view.frag.wgsl", "indirect trace fragment");
    m_indirectApplyFrag = moduleFrom("indirect_apply_view.frag.wgsl", "indirect apply fragment");
    m_indirectTracePipeline = fullScreen(m_indirectTraceFrag, 0, "indirect trace pipeline");
    m_indirectApplyPipeline = fullScreen(m_indirectApplyFrag, 1, "indirect apply pipeline");
    m_reflectFrag = moduleFrom("reflection_screen_view.frag.wgsl", "screen reflection fragment");
    m_reflectPipeline = fullScreen(m_reflectFrag, 1, "screen reflection pipeline");
    m_distanceFogFrag = moduleFrom("distance_fog_view.frag.wgsl", "distance fog fragment");
    m_distanceFogPipeline = fullScreen(m_distanceFogFrag, 2, "distance fog pipeline");
    m_shaftsFrag = moduleFrom("light_shafts_view.frag.wgsl", "light shafts fragment");
    m_shaftsApplyFrag = moduleFrom("light_shafts_apply_view.frag.wgsl", "light shafts apply fragment");
    // The march writes the light and, beside it, the fog's own picture.
    m_shaftsPipeline = fullScreen(m_shaftsFrag, 0, "light shafts pipeline", 2);
    m_shaftsApplyPipeline = fullScreen(m_shaftsApplyFrag, 1, "light shafts apply pipeline");
    if (!m_shaftsPipeline || !m_shaftsApplyPipeline)
    {
        m_shaftsPipeline = nullptr;
        m_shaftsApplyPipeline = nullptr;
        logError("WebGPU light shafts are missing; the scene draws without them");
    }
    if (!m_skinScatterPipeline)
    {
        logError("WebGPU skin scatter is missing; Disney's skin stays sharp");
    }
    if (!m_indirectTracePipeline || !m_indirectApplyPipeline)
    {
        m_indirectTracePipeline = nullptr;
        m_indirectApplyPipeline = nullptr;
        logError("WebGPU indirect light is missing; Disney stays on the direct lights");
    }
    if (!m_reflectPipeline)
    {
        logError("WebGPU screen reflection is missing; Disney keeps the sky's reflection");
    }
    if (!m_distanceFogPipeline)
    {
        logError("WebGPU distance fog pass is missing; Disney draws without the scene's fog");
    }
}

void WebGpuRenderSystem::disneyAfterLight(wgpu::CommandEncoder& encoder, const wgpu::TextureView& skyView)
{
    skinScatterPass(encoder);
    indirectPass(encoder);
    reflectionPass(encoder, skyView);
    distanceFogPass(encoder);
}

bool WebGpuRenderSystem::grabLitPicture(wgpu::CommandEncoder& encoder)
{
    if (!m_hdr || !m_sceneGrab || !m_sceneGrabView || m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return false;
    }
    wgpu::TexelCopyTextureInfo source;
    source.texture = m_hdr;
    wgpu::TexelCopyTextureInfo destination;
    destination.texture = m_sceneGrab;
    const wgpu::Extent3D size = {static_cast<std::uint32_t>(m_renderWidth), static_cast<std::uint32_t>(m_renderHeight), 1};
    encoder.CopyTextureToTexture(&source, &destination, &size);
    return true;
}

void WebGpuRenderSystem::drawOntoLit(
    wgpu::CommandEncoder& encoder, const wgpu::RenderPipeline& pipeline, const wgpu::BindGroup& group)
{
    wgpu::RenderPassColorAttachment color;
    color.view = m_hdrView;
    color.loadOp = wgpu::LoadOp::Load;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    renderPass.SetPipeline(pipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
}

wgpu::BindGroup WebGpuRenderSystem::screenGroup(
    const wgpu::RenderPipeline& pipeline, const wgpu::BindGroupEntry* entries, std::size_t count, const char* step)
{
    wgpu::BindGroupDescriptor desc;
    desc.layout = layoutOf(pipeline, 0);
    desc.entryCount = count;
    desc.entries = entries;
    wgpu::BindGroup group = cachedGroup(desc);
    return acceptFrameObject(step) ? group : nullptr;
}

void WebGpuRenderSystem::skinScatterPass(wgpu::CommandEncoder& encoder)
{
    if (!m_skinQueued || !m_skinScatterPipeline || !m_depthColorView || !m_nearestSampler || !grabLitPicture(encoder))
    {
        return;
    }
    // skin_scatter_view.frag: the depth colour (its green the skin mark) and the lit picture,
    // each a texture then its sampler. Nearest, as the desktop reads both.
    const wgpu::BindGroupEntry entries[] = {
        viewEntry(0, m_depthColorView),
        samplerEntry(1, m_nearestSampler),
        viewEntry(2, m_sceneGrabView),
        samplerEntry(3, m_nearestSampler),
    };
    const wgpu::BindGroup group = screenGroup(m_skinScatterPipeline, entries, 4, "skin scatter bind");
    if (group)
    {
        drawOntoLit(encoder, m_skinScatterPipeline, group);
    }
}

bool WebGpuRenderSystem::ensureIndirectTargets()
{
    const int width = halfExtent(m_renderWidth);
    const int height = halfExtent(m_renderHeight);
    if (m_indirectView && m_indirectHistoryView && m_indirectWidth == width && m_indirectHeight == height)
    {
        return true;
    }
    m_indirectView = nullptr;
    m_indirect = nullptr;
    m_indirectHistoryView = nullptr;
    m_indirectHistory = nullptr;
    m_indirectWidth = 0;
    m_indirectHeight = 0;
    if (!m_device || m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return false;
    }
    // A new texture starts at zero, and the first bounce does not read the history: it needs
    // no clear of its own as the desktop's does.
    wgpu::TextureDescriptor desc;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    desc.format = wgpu::TextureFormat::RGBA16Float;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopySrc;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_indirect = m_device.CreateTexture(&desc);
    if (!acceptShader("indirect irradiance") || !m_indirect)
    {
        m_indirect = nullptr;
        return false;
    }
    desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_indirectHistory = m_device.CreateTexture(&desc);
    if (!acceptShader("indirect history") || !m_indirectHistory)
    {
        m_indirectHistory = nullptr;
        m_indirect = nullptr;
        return false;
    }
    m_indirectView = m_indirect.CreateView();
    m_indirectHistoryView = m_indirectHistory.CreateView();
    if (!m_indirectView || !m_indirectHistoryView)
    {
        m_indirectView = nullptr;
        m_indirectHistoryView = nullptr;
        m_indirect = nullptr;
        m_indirectHistory = nullptr;
        return false;
    }
    m_indirectWidth = width;
    m_indirectHeight = height;
    return true;
}

void WebGpuRenderSystem::indirectPass(wgpu::CommandEncoder& encoder)
{
    if (!visualStyleHasIndirect(m_notedStyle) || indirectBounces() <= 0)
    {
        return;
    }
    if (!m_indirectTracePipeline || !m_indirectApplyPipeline || !m_albedoView || !m_normalView || !m_depthColorView ||
        !m_bentNormalView || !m_nearestSampler || !m_linearSampler || !ensureIndirectTargets() ||
        !grabLitPicture(encoder))
    {
        if (!m_disneyLogged && m_indirectTracePipeline)
        {
            m_disneyLogged = true;
            logError("WebGPU indirect light targets are missing; Disney stays on the direct lights");
        }
        return;
    }

    // indirect_trace_view.frag's TraceBlock: the inverse of the vulkanClip view-projection, as
    // the light pass has it, and for each bounce whether it adds the one before.
    struct TraceBlock
    {
        float invViewProj[16];
        float params[4];
    };
    static_assert(sizeof(TraceBlock) == 80u, "indirect_trace_view.frag block");
    const Matrix4 invViewProj = (vulkanClip(m_projection) * m_view).inverse();
    const float metallic = visualStyleIndirectUsesMetallic(m_notedStyle) ? 1.f : 0.f;
    const int bounces = std::clamp(indirectBounces(), 1, kIndirectBounceMax);
    for (int bounce = 0; bounce < bounces; ++bounce)
    {
        wgpu::Buffer& uniform = m_indirectUniform[bounce];
        if (!uniform)
        {
            wgpu::BufferDescriptor uniformDesc;
            uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
            uniformDesc.size = sizeof(TraceBlock);
            uniform = m_device.CreateBuffer(&uniformDesc);
            if (!acceptFrameObject("indirect uniform") || !uniform)
            {
                uniform = nullptr;
                return;
            }
        }
        TraceBlock block{};
        std::memcpy(block.invViewProj, invViewProj.m, sizeof(block.invViewProj));
        block.params[0] = bounce == 0 ? 0.f : 1.f;
        block.params[1] = metallic;
        block.params[2] = kIndirectDistance;
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
        // Each texture, then its sampler. Nearest, as the desktop reads the G-buffer and both
        // pictures.
        const wgpu::BindGroupEntry entries[] = {
            bufferEntry(0, uniform, sizeof(TraceBlock)),
            viewEntry(1, m_albedoView),
            samplerEntry(2, m_nearestSampler),
            viewEntry(3, m_normalView),
            samplerEntry(4, m_nearestSampler),
            viewEntry(5, m_depthColorView),
            samplerEntry(6, m_nearestSampler),
            viewEntry(7, m_bentNormalView),
            samplerEntry(8, m_nearestSampler),
            viewEntry(9, m_sceneGrabView),
            samplerEntry(10, m_nearestSampler),
            viewEntry(11, m_indirectHistoryView),
            samplerEntry(12, m_nearestSampler),
        };
        const wgpu::BindGroup group = screenGroup(m_indirectTracePipeline, entries, 13, "indirect trace bind");
        if (!group)
        {
            return;
        }
        wgpu::RenderPassColorAttachment color;
        color.view = m_indirectView;
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &color;
        wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Light);
        renderPass.SetPipeline(m_indirectTracePipeline);
        renderPass.SetBindGroup(0, group);
        renderPass.Draw(3);
        recordPassDraw();
        renderPass.End();
        if (bounce + 1 < bounces)
        {
            // The next bounce reads this one.
            wgpu::TexelCopyTextureInfo source;
            source.texture = m_indirect;
            wgpu::TexelCopyTextureInfo destination;
            destination.texture = m_indirectHistory;
            const wgpu::Extent3D size = {
                static_cast<std::uint32_t>(m_indirectWidth), static_cast<std::uint32_t>(m_indirectHeight), 1};
            encoder.CopyTextureToTexture(&source, &destination, &size);
        }
    }

    // The first bounce's block: params.y is the metallic flag the apply reads. The irradiance
    // is read linear, as the desktop's, up from half size.
    const wgpu::BindGroupEntry entries[] = {
        bufferEntry(0, m_indirectUniform[0], sizeof(TraceBlock)),
        viewEntry(1, m_albedoView),
        samplerEntry(2, m_nearestSampler),
        viewEntry(3, m_depthColorView),
        samplerEntry(4, m_nearestSampler),
        viewEntry(5, m_indirectView),
        samplerEntry(6, m_linearSampler),
    };
    const wgpu::BindGroup group = screenGroup(m_indirectApplyPipeline, entries, 7, "indirect apply bind");
    if (group)
    {
        drawOntoLit(encoder, m_indirectApplyPipeline, group);
    }
}

void WebGpuRenderSystem::reflectionPass(wgpu::CommandEncoder& encoder, const wgpu::TextureView& skyView)
{
    if (!m_reflectPipeline || !m_lightUniform || !m_albedoView || !m_normalView || !m_depthColorView ||
        !m_shadowAtlasView || !m_shadowCompare || !skyView || !m_skyCubeSampler || !m_nearestSampler ||
        !grabLitPicture(encoder))
    {
        return;
    }
    if (!m_reflectUniform)
    {
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(Matrix4);
        m_reflectUniform = m_device.CreateBuffer(&uniformDesc);
        if (!acceptFrameObject("screen reflection uniform") || !m_reflectUniform)
        {
            m_reflectUniform = nullptr;
            return;
        }
    }
    // The vulkanClip view-projection, whose inverse the frame block holds.
    const Matrix4 viewProj = vulkanClip(m_projection) * m_view;
    m_queue.WriteBuffer(m_reflectUniform, 0, viewProj.m, sizeof(viewProj.m));
    // reflection_screen_view.frag's bindings, which separate objects keep exact: the shadow
    // atlas and its compare sampler for the sky occluder.
    const wgpu::BindGroupEntry entries[] = {
        bufferEntry(0, m_lightUniform, sizeof(SceneLightFrame)),
        viewEntry(1, m_depthColorView),
        viewEntry(kSeparateAtlasBinding, m_shadowAtlasView),
        samplerEntry(3, m_nearestSampler),
        viewEntry(4, skyView),
        samplerEntry(5, m_skyCubeSampler),
        viewEntry(6, m_albedoView),
        viewEntry(7, m_normalView),
        viewEntry(8, m_sceneGrabView),
        bufferEntry(9, m_reflectUniform, sizeof(Matrix4)),
        samplerEntry(kSeparateCompareBinding, m_shadowCompare),
    };
    const wgpu::BindGroup group = screenGroup(m_reflectPipeline, entries, 11, "screen reflection bind");
    if (group)
    {
        drawOntoLit(encoder, m_reflectPipeline, group);
    }
}

void WebGpuRenderSystem::drawLiquidSurface(const LiquidSurfaceDraw& draw)
{
    if (m_liquidPipeline && m_compute.buffer(draw.cells) && draw.grid[0] > 0 && draw.grid[1] > 0 && draw.grid[2] > 0)
    {
        m_liquidDraws.push_back(draw);
    }
}

void WebGpuRenderSystem::liquidPass(wgpu::CommandEncoder& encoder)
{
    if (m_liquidDraws.empty())
    {
        return;
    }
    std::vector<LiquidSurfaceDraw> draws;
    draws.swap(m_liquidDraws);
    // The liquid reads the picture as it is behind it, so the picture is copied first.
    if (!m_liquidPipeline || !m_depthColorView || !m_nearestSampler || !m_linearSampler || !m_hdrView ||
        !m_shadowAtlasView || !m_shadowCompare || !grabLitPicture(encoder))
    {
        return;
    }
    const Matrix4 viewProj = vulkanClip(m_projection) * m_view;
    const Matrix4 invViewProj = viewProj.inverse();
    // The shadow maps: the sun's, and every light's for a liquid that takes its point and
    // spot lights one by one.
    LiquidSunShadow sunShadow;
    {
        const int sun = static_cast<int>(m_sceneLights.lightCount[2]);
        const int slot = sun >= 0 && sun < kMaxLights ? m_shadowSlot[sun] : -1;
        sunShadow.phase = m_sceneLights.shadowParams[0];
        if (slot >= 0)
        {
            sunShadow.matrices = m_sceneLights.shadowMatrix[slot * 6];
            sunShadow.tiles = m_sceneLights.shadowTile[slot * 6];
            sunShadow.light = sun;
        }
        sunShadow.allMatrices = m_sceneLights.shadowMatrix[0];
        sunShadow.allTiles = m_sceneLights.shadowTile[0];
        sunShadow.slots = m_shadowSlot;
        sunShadow.slotCount = static_cast<int>(m_tileLights.size());
    }
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        const LiquidSurfaceDraw& draw = draws[i];
        const wgpu::Buffer cells = m_compute.buffer(draw.cells);
        if (!cells)
        {
            continue;
        }
        // One for each draw of the frame, by its place in the list: a draw that was passed
        // over (no cells yet) still takes its place, or the next one would read past the end.
        while (m_liquidUniforms.size() <= i)
        {
            wgpu::BufferDescriptor desc;
            desc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
            desc.size = sizeof(LiquidSurfaceBlock);
            m_liquidUniforms.push_back(m_device.CreateBuffer(&desc));
        }
        const LiquidSurfaceBlock block = fillLiquidSurfaceBlock(
            draw,
            invViewProj,
            viewProj,
            m_cameraPos,
            m_tileLights.data(),
            static_cast<int>(m_tileLights.size()),
            ambient(),
            // The style as the scene noted it: this renderer's visualStyle() is always Default.
            m_notedStyle,
            m_frameFog,
            sunShadow);
        m_queue.WriteBuffer(m_liquidUniforms[i], 0, &block, sizeof(block));
        // liquid_surface_view.frag: its block, the lit picture and the depth colour, each a
        // texture then its sampler, and the liquid's grid.
        const wgpu::BindGroupEntry entries[] = {
            bufferEntry(0, m_liquidUniforms[i], sizeof(LiquidSurfaceBlock)),
            viewEntry(1, m_sceneGrabView),
            samplerEntry(2, m_linearSampler),
            viewEntry(3, m_depthColorView),
            samplerEntry(4, m_nearestSampler),
            bufferEntry(5, cells, m_compute.bufferBytes(draw.cells)),
            viewEntry(6, m_shadowAtlasView),
            samplerEntry(7, m_shadowCompare),
            // The fog's own picture, for the liquid's haze (fog.glsl, mhFogLit).
            viewEntry(8, fogPictureView()),
        };
        const wgpu::BindGroup group = screenGroup(m_liquidPipeline, entries, 9, "liquid surface bind");
        if (group)
        {
            drawOntoLit(encoder, m_liquidPipeline, group);
        }
    }
}

void WebGpuRenderSystem::distanceFogPass(wgpu::CommandEncoder& encoder)
{
    if (!fog().enabled || !m_distanceFogPipeline || !m_lightUniform || !m_depthColorView || !m_nearestSampler)
    {
        return;
    }
    // distance_fog_view.frag: the frame block (its fog), the depth colour and the scene frame's
    // nearest sampler. The cascade array it also declares is not read.
    const wgpu::BindGroupEntry entries[] = {
        bufferEntry(0, m_lightUniform, sizeof(SceneLightFrame)),
        viewEntry(1, m_depthColorView),
        samplerEntry(3, m_nearestSampler),
    };
    const wgpu::BindGroup group = screenGroup(m_distanceFogPipeline, entries, 3, "distance fog bind");
    if (group)
    {
        drawOntoLit(encoder, m_distanceFogPipeline, group);
    }
}

bool WebGpuRenderSystem::ensureShaftTargets()
{
    const int width = halfExtent(m_renderWidth);
    const int height = halfExtent(m_renderHeight);
    if (m_shaftsView && m_shaftsFogView && m_shaftsWidth == width && m_shaftsHeight == height)
    {
        return true;
    }
    m_shaftsView = nullptr;
    m_shafts = nullptr;
    m_shaftsFogView = nullptr;
    m_shaftsFog = nullptr;
    m_shaftsFogDirty = false;
    m_shaftsWidth = 0;
    m_shaftsHeight = 0;
    if (!m_device || m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return false;
    }
    wgpu::TextureDescriptor desc;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    desc.format = wgpu::TextureFormat::RGBA16Float;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    // Two pictures: the light the pass adds, and the fog's own.
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_shafts = m_device.CreateTexture(&desc);
    m_shaftsFog = m_device.CreateTexture(&desc);
    if (!acceptShader("light shafts target") || !m_shafts || !m_shaftsFog)
    {
        m_shafts = nullptr;
        m_shaftsFog = nullptr;
        return false;
    }
    m_shaftsView = m_shafts.CreateView();
    m_shaftsFogView = m_shaftsFog.CreateView();
    if (!m_shaftsView || !m_shaftsFogView)
    {
        m_shaftsView = nullptr;
        m_shaftsFogView = nullptr;
        m_shafts = nullptr;
        m_shaftsFog = nullptr;
        return false;
    }
    m_shaftsWidth = width;
    m_shaftsHeight = height;
    return true;
}

wgpu::TextureView WebGpuRenderSystem::fogPictureView()
{
    if (m_shaftsFogView)
    {
        return m_shaftsFogView;
    }
    Texture* white = whiteTexture();
    auto* gpu = white ? static_cast<WebGpuTexture*>(white->gpu()) : nullptr;
    return gpu ? gpu->view() : wgpu::TextureView();
}

void WebGpuRenderSystem::lightShaftsPass(wgpu::CommandEncoder& encoder)
{
    // The draws in front were queued with a fog block that says the frame has the fog's own
    // picture: when the march does not come to write it, it has to hold nothing.
    const auto leaveFogPictureEmpty = [&]() {
        if (!m_fogPictureAsked || !m_shaftsFogDirty || !m_shaftsFogView)
        {
            return;
        }
        wgpu::RenderPassColorAttachment color;
        color.view = m_shaftsFogView;
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &color;
        beginPass(encoder, pass, GpuBucket::Light).End();
        m_shaftsFogDirty = false;
    };
    // The fog's shade and the lamps' light in it are this march's too: off or not, the block
    // says whether there is anything to walk.
    if (!lightShaftsWanted(lightShafts(), fog()))
    {
        leaveFogPictureEmpty();
        return;
    }
    const int lightCount = static_cast<int>(m_tileLights.size());
    const int sun = static_cast<int>(m_sceneLights.lightCount[2]);
    const int slot = sun >= 0 && sun < kMaxLights ? m_shadowSlot[sun] : -1;
    const LightShaftBlock block = buildLightShaftBlock(
        lightShafts(),
        fog(),
        m_tileLights.data(),
        lightCount,
        sun,
        slot,
        m_skyOccluderMap,
        m_cameraPos,
        shadowFilterPhase(taaActive(), m_taaFrame));
    if (!lightShaftsOn(block))
    {
        leaveFogPictureEmpty();
        return;
    }
    if (!m_shaftsPipeline || !m_shaftsApplyPipeline || !m_lightUniform || !m_depthColorView || !m_nearestSampler ||
        !m_shadowAtlasView || !m_shadowCompare || !ensureShaftTargets())
    {
        if (!m_shaftsLogged && m_shaftsPipeline)
        {
            m_shaftsLogged = true;
            logError("WebGPU light shafts targets are missing; the scene draws without them");
        }
        leaveFogPictureEmpty();
        return;
    }
    if (!m_shaftsUniform)
    {
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(block.v);
        m_shaftsUniform = m_device.CreateBuffer(&uniformDesc);
        if (!acceptFrameObject("light shafts uniform") || !m_shaftsUniform)
        {
            m_shaftsUniform = nullptr;
            leaveFogPictureEmpty();
            return;
        }
    }
    m_queue.WriteBuffer(m_shaftsUniform, 0, block.v, sizeof(block.v));

    // light_shafts_view.frag: the scene frame (shadow maps, fog), the depth colour, the atlas,
    // the nearest sampler, the shafts block, and the atlas's compare sampler.
    const wgpu::BindGroupEntry marchEntries[] = {
        bufferEntry(0, m_lightUniform, sizeof(SceneLightFrame)),
        viewEntry(1, m_depthColorView),
        viewEntry(2, m_shadowAtlasView),
        samplerEntry(3, m_nearestSampler),
        bufferEntry(4, m_shaftsUniform, sizeof(block.v)),
        samplerEntry(10, m_shadowCompare),
    };
    const wgpu::BindGroup marchGroup = screenGroup(m_shaftsPipeline, marchEntries, 6, "light shafts bind");
    if (!marchGroup)
    {
        leaveFogPictureEmpty();
        return;
    }
    // The light, and beside it the fog's own picture.
    wgpu::RenderPassColorAttachment colors[2];
    colors[0].view = m_shaftsView;
    colors[1].view = m_shaftsFogView;
    for (wgpu::RenderPassColorAttachment& color : colors)
    {
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
    }
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 2;
    pass.colorAttachments = colors;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Light);
    renderPass.SetPipeline(m_shaftsPipeline);
    renderPass.SetBindGroup(0, marchGroup);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    m_shaftsFogDirty = lightShaftsFogPicture(block);

    // light_shafts_apply_view.frag: the scene frame (the camera), the depth colour, the
    // nearest sampler and the march's picture, read texel by texel.
    const wgpu::BindGroupEntry applyEntries[] = {
        bufferEntry(0, m_lightUniform, sizeof(SceneLightFrame)),
        viewEntry(1, m_depthColorView),
        samplerEntry(3, m_nearestSampler),
        viewEntry(5, m_shaftsView),
    };
    const wgpu::BindGroup applyGroup = screenGroup(m_shaftsApplyPipeline, applyEntries, 4, "light shafts apply bind");
    if (applyGroup)
    {
        drawOntoLit(encoder, m_shaftsApplyPipeline, applyGroup);
    }
}

void WebGpuRenderSystem::createDepthOfFieldPipeline()
{
    m_dofPipeline = nullptr;
    m_dofFrag = nullptr;
    if (!m_device || !m_lightVert)
    {
        return;
    }
    const std::string fragment = readText(moduleDirectory() / "shaders" / "webgpu" / "depth_of_field_view.frag.wgsl");
    if (fragment.empty())
    {
        logError("WebGPU depth of field WGSL missing beside the DLL");
        return;
    }
    createHdrPipeline(fragment, "depth of field", m_dofFrag, m_dofPipeline);
}

bool WebGpuRenderSystem::depthOfFieldPass(wgpu::CommandEncoder& encoder)
{
    m_dofDrawn = false;
    // A perspective camera only: through an orthographic one everything is as far along
    // the view as it looks.
    if (!depthOfFieldEnabled() || depthOfField().maxBlur < 0.5f || m_projection.m[11] == 0.f || m_renderWidth <= 0 ||
        m_renderHeight <= 0)
    {
        return false;
    }
    if (!m_dofPipeline || !m_dofView || !m_hdrView || !m_depthColorView || !m_linearSampler || !m_nearestSampler)
    {
        if (!m_dofMissingLogged)
        {
            m_dofMissingLogged = true;
            logError("WebGPU depth of field is missing; the picture stays sharp");
        }
        return false;
    }

    struct FocusBlock
    {
        float focus[4];
        float invResolution[4];
        // x: DepthOfFieldSettings::nearBlurRange.
        float lens[4];
    };
    static_assert(sizeof(FocusBlock) == 48u, "depth_of_field_view.frag block");
    FocusBlock block{};
    // The third row of a view matrix is the camera's backward axis in world space.
    vector3 forward{-m_view.m[2], -m_view.m[6], -m_view.m[10]};
    if (forward.lengthSquared() > 0.f)
    {
        forward = forward.normalized();
    }
    // The matrix the lighting pass rebuilds a world position with, so the distances agree
    // with what it lit.
    const Matrix4 invViewProj = (vulkanClip(m_projection) * m_view).inverse();
    const DepthToDistance metres = depthToDistance(invViewProj, m_cameraPos, forward, true);
    const DepthOfFieldSettings& lens = depthOfField();
    block.focus[0] = lens.focusDistance;
    block.focus[1] = lens.focusRange;
    block.focus[2] = lens.blurRange;
    // The widest blur is given for a picture 1080 lines high.
    block.focus[3] = lens.maxBlur * static_cast<float>(m_renderHeight) / 1080.f;
    block.lens[0] = lens.nearBlurRange;
    block.invResolution[0] = 1.f / static_cast<float>(m_renderWidth);
    block.invResolution[1] = 1.f / static_cast<float>(m_renderHeight);
    block.invResolution[2] = metres.scale;
    block.invResolution[3] = metres.offset;

    if (!m_dofUniform)
    {
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(block);
        m_dofUniform = m_device.CreateBuffer(&uniformDesc);
        if (!acceptFrameObject("depth of field uniform") || !m_dofUniform)
        {
            m_dofUniform = nullptr;
            return false;
        }
        m_dofGroup = nullptr;
    }
    m_queue.WriteBuffer(m_dofUniform, 0, &block, sizeof(block));
    // The motion blur's picture when it ran, else the lit one.
    const wgpu::TextureView source = m_blurDrawn ? m_blurView : m_hdrView;
    if (source.Get() != m_dofSource.Get())
    {
        m_dofGroup = nullptr;
    }
    if (!m_dofGroup)
    {
        // The views change with the size of the picture: recreateGBuffer drops this group.
        wgpu::BindGroupEntry entries[5];
        entries[0].binding = 0;
        entries[0].buffer = m_dofUniform;
        entries[0].offset = 0;
        entries[0].size = sizeof(block);
        entries[1].binding = 1;
        entries[1].textureView = source;
        entries[2].binding = 2;
        entries[2].sampler = m_linearSampler;
        entries[3].binding = 3;
        entries[3].textureView = m_depthColorView;
        entries[4].binding = 4;
        entries[4].sampler = m_nearestSampler;
        wgpu::BindGroupDescriptor groupDesc;
        groupDesc.layout = layoutOf(m_dofPipeline, 0);
        groupDesc.entryCount = 5;
        groupDesc.entries = entries;
        m_dofGroup = cachedGroup(groupDesc);
        if (!acceptFrameObject("depth of field bind") || !m_dofGroup)
        {
            m_dofGroup = nullptr;
            return false;
        }
        m_dofSource = source;
    }

    wgpu::RenderPassColorAttachment color;
    color.view = m_dofView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_dofPipeline);
    renderPass.SetBindGroup(0, m_dofGroup);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    m_dofDrawn = true;
    return true;
}

void WebGpuRenderSystem::createGradeLut()
{
    m_gradeView = nullptr;
    m_gradeLut = nullptr;
    m_neutralGradeView = nullptr;
    m_neutralGrade = nullptr;
    m_gradeUniform = nullptr;
    if (!m_device)
    {
        return;
    }

    auto upload = [&](int width, int height, const std::uint8_t* rgba, wgpu::Texture& outTexture, wgpu::TextureView& outView) {
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        desc.format = wgpu::TextureFormat::RGBA8Unorm;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::Texture texture = m_device.CreateTexture(&desc);
        if (!acceptShader("grade lut") || !texture)
        {
            return false;
        }
        wgpu::TextureView view = texture.CreateView();
        if (!view)
        {
            return false;
        }
        const auto rowBytes = static_cast<std::uint32_t>(width) * 4u;
        const std::uint32_t bytesPerRow = (rowBytes + 255u) & ~255u;
        std::vector<std::uint8_t> padded(
            static_cast<std::size_t>(bytesPerRow) * static_cast<std::size_t>(height), 0);
        for (int y = 0; y < height; ++y)
        {
            std::memcpy(
                padded.data() + static_cast<std::size_t>(y) * bytesPerRow,
                rgba + static_cast<std::size_t>(y) * rowBytes,
                rowBytes);
        }
        wgpu::TexelCopyTextureInfo dest;
        dest.texture = texture;
        dest.mipLevel = 0;
        dest.aspect = wgpu::TextureAspect::All;
        wgpu::TexelCopyBufferLayout layout;
        layout.bytesPerRow = bytesPerRow;
        layout.rowsPerImage = static_cast<std::uint32_t>(height);
        const wgpu::Extent3D size = {
            static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        m_queue.WriteTexture(&dest, padded.data(), padded.size(), &layout, &size);
        outTexture = texture;
        outView = view;
        return true;
    };

    float enabled = 0.f;
    constexpr int n = kGradeLutSize;
    std::vector<std::uint8_t> lattice(static_cast<std::size_t>(n * n * n * 4), 0);
    writeGradeLutPixels(lattice.data(), n * n, n);
    if (upload(n * n, n, lattice.data(), m_gradeLut, m_gradeView))
    {
        enabled = 1.f;
    }
    else
    {
        if (!m_gradeMissingLogged)
        {
            m_gradeMissingLogged = true;
            logError("WebGPU grade LUT is missing");
        }
        const std::uint8_t white[4] = {255, 255, 255, 255};
        upload(1, 1, white, m_gradeLut, m_gradeView);
    }
    if (!m_gradeView)
    {
        return;
    }
    // The strip that changes nothing, for a scene grade with only a second table.
    const Image neutral = makeNeutralGradeLut(16);
    upload(neutral.width, neutral.height, neutral.pixels.data(), m_neutralGrade, m_neutralGradeView);

    wgpu::BufferDescriptor uniformDesc;
    uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    // tonemap_view.frag's GradeBlock: flags, then more (x: the scene grade's blend).
    uniformDesc.size = 32;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_gradeUniform = m_device.CreateBuffer(&uniformDesc);
    if (!acceptShader("grade uniform") || !m_gradeUniform)
    {
        m_gradeUniform = nullptr;
        m_gradeView = nullptr;
        m_gradeLut = nullptr;
        if (!m_gradeMissingLogged)
        {
            m_gradeMissingLogged = true;
            logError("WebGPU grade LUT is missing");
        }
        return;
    }
    m_gradeOn = enabled;
    const float flags[8] = {enabled, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    m_queue.WriteBuffer(m_gradeUniform, 0, flags, sizeof(flags));
}

void WebGpuRenderSystem::tonemapPass(wgpu::CommandEncoder& encoder)
{
    if (!m_tonemapPipeline || !m_offscreenView || !m_hdrView || !m_nearestSampler)
    {
        return;
    }
    if (!m_gradeView || !m_gradeUniform)
    {
        if (!m_gradeMissingLogged)
        {
            m_gradeMissingLogged = true;
            logError("WebGPU grade LUT is missing");
        }
        return;
    }
    // The scene's own table (ColorGrade.h) over the engine's, crossed to its second one
    // (Render/SceneGrade.h), and the camera's vignette. Without a scene table the engine's
    // is bound in its place and its strength is 0; with only a second, the neutral strip.
    const SceneGradeBind sceneGradeTables = sceneGradeBind(*this);
    const auto viewOf = [](Texture* texture) -> wgpu::TextureView {
        auto* gpu = texture && texture->gpu() ? static_cast<WebGpuTexture*>(texture->gpu()) : nullptr;
        return gpu ? gpu->view() : nullptr;
    };
    wgpu::TextureView sceneLut = m_gradeView;
    wgpu::TextureView sceneBlendLut = m_gradeView;
    float sceneGrade = 0.f;
    float sceneBlend = 0.f;
    const wgpu::TextureView first = sceneGradeTables.lut ? viewOf(sceneGradeTables.lut) : m_neutralGradeView;
    if (first && sceneGradeTables.strength > 0.f)
    {
        sceneLut = first;
        sceneGrade = sceneGradeTables.strength;
        if (const wgpu::TextureView second = viewOf(sceneGradeTables.blendLut))
        {
            sceneBlendLut = second;
            sceneBlend = sceneGradeTables.blend;
        }
    }
    const float flags[8] = {
        m_gradeOn,
        sceneGrade,
        vignette(),
        watercolorSheet(m_notedStyle == VisualStyleId::WatercolorComic, watercolor(), time()),
        sceneBlend,
        0.f,
        0.f,
        0.f};
    m_queue.WriteBuffer(m_gradeUniform, 0, flags, sizeof(flags));
    wgpu::BindGroupEntry entries[9];
    entries[0].binding = 0;
    entries[0].buffer = m_gradeUniform;
    entries[0].offset = 0;
    entries[0].size = 32;
    entries[1].binding = 1;
    // The lit picture, or what the depth of field or the motion blur made of it this frame.
    entries[1].textureView = (m_dofDrawn && m_dofView) ? m_dofView : (m_blurDrawn ? m_blurView : m_hdrView);
    entries[2].binding = 2;
    entries[2].sampler = m_nearestSampler;
    entries[3].binding = 3;
    entries[3].textureView = m_gradeView;
    entries[4].binding = 4;
    entries[4].sampler = m_nearestSampler;
    entries[5].binding = 5;
    entries[5].textureView = sceneLut;
    entries[6].binding = 6;
    entries[6].sampler = m_nearestSampler;
    entries[7].binding = 7;
    entries[7].textureView = sceneBlendLut;
    entries[8].binding = 8;
    entries[8].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_tonemapPipeline, 0);
    groupDesc.entryCount = 9;
    groupDesc.entries = entries;
    m_tonemapGroup = cachedGroup(groupDesc);
    if (!acceptFrameObject("tonemap bind") || !m_tonemapGroup)
    {
        m_tonemapGroup = nullptr;
        return;
    }

    // With the anti-aliasing the picture goes through it first, as on the desktop; the
    // outline ring and the UI draw over its result, not through it. Its bind group is made
    // first: without it the tonemap writes the picture itself.
    // Off (AntiAliasing::Off) is that same way: the tonemap writes the picture.
    wgpu::BindGroup smaaGroup;
    if (antiAliasing() != AntiAliasing::Off && m_smaaPipeline && m_aaSourceView)
    {
        wgpu::BindGroupEntry smaaEntries[2];
        smaaEntries[0].binding = 0;
        smaaEntries[0].textureView = m_aaSourceView;
        // tint splits the sampler off the texture onto the next binding.
        smaaEntries[1].binding = 1;
        smaaEntries[1].sampler = m_nearestSampler;
        wgpu::BindGroupDescriptor smaaDesc;
        smaaDesc.layout = layoutOf(m_smaaPipeline, 0);
        smaaDesc.entryCount = 2;
        smaaDesc.entries = smaaEntries;
        smaaGroup = cachedGroup(smaaDesc);
        if (!acceptFrameObject("smaa bind") || !smaaGroup)
        {
            logError("WebGPU SMAA bind failed; edges stay aliased");
            m_smaaPipeline = nullptr;
            smaaGroup = nullptr;
        }
    }
    const bool antiAliased = smaaGroup != nullptr;
    wgpu::RenderPassColorAttachment color;
    color.view = antiAliased ? m_aaSourceView : m_offscreenView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_tonemapPipeline);
    renderPass.SetBindGroup(0, m_tonemapGroup);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    if (!antiAliased)
    {
        // The frames kept from before are not the ones before the next anti-aliased frame.
        m_temporalValid = false;
        m_taaValid = false;
        m_taaDrewLast = false;
        return;
    }
    if (m_hiddenFrame)
    {
        // Another camera's frame: it stays spatial, and the histories of the frames that
        // are shown are left as they are.
        smaaPass(encoder, smaaGroup, m_offscreenView);
        return;
    }
    // Temporal anti-aliasing was decided in setViewProjection, with the jitter. Here it gets
    // its history and resolves, or gives up for good: a jittered frame resolved by SMAA
    // shakes, so that may happen once.
    const bool jittered = m_taaJitterNdc[0] != 0.f || m_taaJitterNdc[1] != 0.f;
    bool taa = false;
    if (taaActive())
    {
        taa = ensureTemporalTargets() && taaResolvePass(encoder);
        if (!taa)
        {
            m_taaBroken = true;
            logError("WebGPU temporal anti-aliasing is missing; the frame stays on SMAA");
        }
    }
    if (taa != m_taaDrewLast)
    {
        // The other resolve's history is a frame of a different kind.
        m_taaDrewLast = taa;
        if (!taa)
        {
            m_taaValid = false;
        }
        m_temporalValid = false;
    }
    if (taa)
    {
        return;
    }
    if (jittered)
    {
        m_temporalValid = false;
    }
    // SMAA, then the one-frame resolve against the last SMAA frame, as on the desktop: SMAA
    // writes its history, which the resolve reads into the picture.
    if (m_temporalPipeline && ensureTemporalTargets())
    {
        smaaPass(encoder, smaaGroup, m_temporalHistoryView[m_temporalWrite == 0 ? 0 : 1]);
        if (temporalPass(encoder))
        {
            return;
        }
        m_temporalPipeline = nullptr;
        m_temporalValid = false;
        logError("WebGPU temporal resolve is missing; the frame stays spatial");
    }
    smaaPass(encoder, smaaGroup, m_offscreenView);
}

void WebGpuRenderSystem::smaaPass(wgpu::CommandEncoder& encoder, const wgpu::BindGroup& group, const wgpu::TextureView& target)
{
    wgpu::RenderPassColorAttachment color;
    color.view = target;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_smaaPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
}

void WebGpuRenderSystem::setViewProjection(const Matrix4& view, const Matrix4& projection)
{
    m_view = view;
    m_frustum = extractFrustum(projection * view);
    m_hasFrustum = true;
    // A camera that draws to its far plane: the far plane takes a depth over the one the
    // passes take for nothing drawn. The frustum above keeps the far plane where it is.
    const Matrix4 drawn = drawToFarPlane() ? drawnToFarPlane(projection) : projection;
    m_projection = drawn;
    // The camera without the jitter, in the clip the light pass rebuilds positions with: the
    // resolves reproject with it, so under a still camera a pixel reads its own history.
    m_viewProjPlain = vulkanClip(drawn) * view;
    m_invViewProjPlain = m_viewProjPlain.inverse();
    m_taaJitterNdc[0] = 0.f;
    m_taaJitterNdc[1] = 0.f;
    if (taaActive() && m_renderWidth > 0 && m_renderHeight > 0)
    {
        // The whole frame takes the shifted projection, as on the desktop: the G-buffer, every
        // pass over it and every pass that rebuilds a position from its depth all derive
        // from m_projection. Only the resolve and the motion pass know the shift is there.
        float x = 0.f;
        float y = 0.f;
        // In pixels of the scene, which a render scale makes fewer than the picture's.
        taaJitterPixels(m_taaFrame, taaJitterCount(activeRenderScale()), x, y);
        m_taaJitterNdc[0] = 2.f * x / static_cast<float>(m_renderWidth);
        m_taaJitterNdc[1] = 2.f * y / static_cast<float>(m_renderHeight);
        m_projection = jitteredClip(drawn, m_taaJitterNdc[0], m_taaJitterNdc[1]);
    }
}

bool WebGpuRenderSystem::taaActive() const
{
    // The debug view skips the tonemap, and with it the resolve: a jittered frame would
    // only shake.
    // Nor does a frame that is not shown take part (requestHiddenCapture,
    // requestHiddenFrameInto): the history is the shown camera's.
    return antiAliasing() == AntiAliasing::Taa && !m_taaBroken && !m_hiddenFrame && !debugGBuffer() && m_taaResolvePipeline &&
           m_taaPresentPipeline && m_smaaPipeline && m_aaSourceView && m_motionPipe[0] && m_motionSkinPipe[0];
}

void WebGpuRenderSystem::createTemporalPipelines()
{
    for (int i = 0; i < 2; ++i)
    {
        m_motionPipe[i] = nullptr;
        m_motionSkinPipe[i] = nullptr;
    }
    m_motionVert = nullptr;
    m_motionSkinVert = nullptr;
    m_motionFrag = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        m_motionHullPipe[i] = nullptr;
        m_motionHullSkinPipe[i] = nullptr;
    }
    m_motionHullVert = nullptr;
    m_motionHullSkinVert = nullptr;
    m_motionHullFrag = nullptr;
    m_motionBlurPipeline = nullptr;
    m_motionBlurFrag = nullptr;
    m_temporalPipeline = nullptr;
    m_taaResolvePipeline = nullptr;
    m_taaPresentPipeline = nullptr;
    m_temporalFrag = nullptr;
    m_taaResolveFrag = nullptr;
    m_taaPresentFrag = nullptr;
    if (!m_device || !m_tonemapVert)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const auto moduleFrom = [&](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(step) ? module : nullptr;
    };

    // The motion pass: the G-buffer's vertex layout, position only, and its skin; no face
    // culled, as the G-buffer draws them. The depth test passes where this mesh is what the
    // G-buffer kept. GreaterEqual with a few steps of bias toward the camera (reverse-Z), and
    // not Equal as on the desktop, where both passes are invariant: these two shaders need
    // not round the position the same way.
    m_motionVert = moduleFrom("motion_view.vert.wgsl", "motion vertex");
    m_motionSkinVert = moduleFrom("motion_skin_view.vert.wgsl", "motion skin vertex");
    m_motionFrag = moduleFrom("motion.frag.wgsl", "motion fragment");
    if (m_motionVert && m_motionSkinVert && m_motionFrag)
    {
        wgpu::VertexAttribute position;
        position.format = wgpu::VertexFormat::Float32x3;
        position.offset = offsetof(Vertex, position);
        position.shaderLocation = 0;
        wgpu::VertexAttribute skinAttributes[2];
        skinAttributes[0].format = wgpu::VertexFormat::Uint16x4;
        skinAttributes[0].offset = offsetof(SkinInfluence, joints);
        skinAttributes[0].shaderLocation = 6;
        skinAttributes[1].format = wgpu::VertexFormat::Float32x4;
        skinAttributes[1].offset = offsetof(SkinInfluence, weights);
        skinAttributes[1].shaderLocation = 7;
        wgpu::VertexBufferLayout layouts[2];
        layouts[0].stepMode = wgpu::VertexStepMode::Vertex;
        layouts[0].arrayStride = sizeof(Vertex);
        layouts[0].attributeCount = 1;
        layouts[0].attributes = &position;
        layouts[1].stepMode = wgpu::VertexStepMode::Vertex;
        layouts[1].arrayStride = sizeof(SkinInfluence);
        layouts[1].attributeCount = 2;
        layouts[1].attributes = skinAttributes;
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::False;
        depth.depthCompare = wgpu::CompareFunction::GreaterEqual;
        depth.depthBias = 4;
        depth.depthBiasSlopeScale = 1.f;
        for (int mask = 0; mask < 2; ++mask)
        {
            wgpu::ColorTargetState target;
            target.format = wgpu::TextureFormat::RGBA16Float;
            target.writeMask = mask == 0 ? (wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green)
                                         : wgpu::ColorWriteMask::All;
            wgpu::FragmentState fragmentState;
            fragmentState.module = m_motionFrag;
            fragmentState.entryPoint = "main";
            fragmentState.targetCount = 1;
            fragmentState.targets = &target;
            for (int skinned = 0; skinned < 2; ++skinned)
            {
                wgpu::RenderPipelineDescriptor pipeline;
                pipeline.vertex.module = skinned ? m_motionSkinVert : m_motionVert;
                pipeline.vertex.entryPoint = "main";
                pipeline.vertex.bufferCount = skinned ? 2 : 1;
                pipeline.vertex.buffers = layouts;
                pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
                pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
                pipeline.primitive.cullMode = wgpu::CullMode::None;
                pipeline.depthStencil = &depth;
                pipeline.fragment = &fragmentState;
                m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
                wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
                (skinned ? m_motionSkinPipe : m_motionPipe)[mask] = acceptShader("motion pipeline") ? made : nullptr;
            }
        }
    }
    if (!m_motionPipe[0] || !m_motionPipe[1] || !m_motionSkinPipe[0] || !m_motionSkinPipe[1])
    {
        logError("WebGPU motion vectors are missing; moving edges stay on the current frame");
        for (int i = 0; i < 2; ++i)
        {
            m_motionPipe[i] = nullptr;
            m_motionSkinPipe[i] = nullptr;
        }
    }

    // The resolves: the light pass's full-screen triangle (deferred_light.vert).
    const auto fullScreen = [&](const wgpu::ShaderModule& fragment, wgpu::TextureFormat format, const char* step) {
        if (!fragment)
        {
            return wgpu::RenderPipeline();
        }
        wgpu::ColorTargetState target;
        target.format = format;
        wgpu::FragmentState fragmentState;
        fragmentState.module = fragment;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_tonemapVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
        return acceptShader(step) ? made : wgpu::RenderPipeline();
    };
    m_temporalFrag = moduleFrom("temporal_view.frag.wgsl", "temporal fragment");
    m_taaResolveFrag = moduleFrom("taa_resolve_view.frag.wgsl", "taa resolve fragment");
    m_taaPresentFrag = moduleFrom("taa_present_view.frag.wgsl", "taa present fragment");
    // The one-frame resolve and the present pass write the picture; the resolve writes the
    // history, which keeps more than eight bits so the blend keeps converging.
    m_temporalPipeline = fullScreen(m_temporalFrag, wgpu::TextureFormat::RGBA8Unorm, "temporal pipeline");
    m_taaResolvePipeline = fullScreen(m_taaResolveFrag, wgpu::TextureFormat::RGBA16Float, "taa resolve pipeline");
    m_taaPresentPipeline = fullScreen(m_taaPresentFrag, wgpu::TextureFormat::RGBA8Unorm, "taa present pipeline");
    // The ink line's motion: the line's vertex layout (makeTransparentPipeline) with its
    // normals on the slot after the skin's, drawn as its depth is, without the flip of Y, so
    // the other face is culled; tested as the meshes' motion is, over the depth the line's
    // depth pass wrote.
    m_motionHullVert = moduleFrom("motion_hull_view.vert.wgsl", "ink line motion vertex");
    m_motionHullSkinVert = moduleFrom("motion_hull_skin_view.vert.wgsl", "ink line motion skin vertex");
    m_motionHullFrag = moduleFrom("motion_hull_view.frag.wgsl", "ink line motion fragment");
    if (m_motionHullVert && m_motionHullSkinVert && m_motionHullFrag)
    {
        wgpu::VertexAttribute attributes[6];
        attributes[0].format = wgpu::VertexFormat::Float32x3;
        attributes[0].offset = offsetof(Vertex, position);
        attributes[0].shaderLocation = 0;
        attributes[1].format = wgpu::VertexFormat::Float32x2;
        attributes[1].offset = offsetof(Vertex, texCoord);
        attributes[1].shaderLocation = 1;
        attributes[2].format = wgpu::VertexFormat::Float32x3;
        attributes[2].offset = offsetof(Vertex, normal);
        attributes[2].shaderLocation = 2;
        attributes[3].format = wgpu::VertexFormat::Float32x3;
        attributes[3].offset = offsetof(Vertex, tangent);
        attributes[3].shaderLocation = 3;
        attributes[4].format = wgpu::VertexFormat::Float32;
        attributes[4].offset = offsetof(Vertex, bitangentSign);
        attributes[4].shaderLocation = 4;
        attributes[5].format = wgpu::VertexFormat::Float32x4;
        attributes[5].offset = offsetof(Vertex, color);
        attributes[5].shaderLocation = 5;
        wgpu::VertexAttribute skinAttributes[2];
        skinAttributes[0].format = wgpu::VertexFormat::Uint16x4;
        skinAttributes[0].offset = offsetof(SkinInfluence, joints);
        skinAttributes[0].shaderLocation = 6;
        skinAttributes[1].format = wgpu::VertexFormat::Float32x4;
        skinAttributes[1].offset = offsetof(SkinInfluence, weights);
        skinAttributes[1].shaderLocation = 7;
        wgpu::VertexAttribute hullAttribute;
        hullAttribute.format = wgpu::VertexFormat::Snorm8x4;
        hullAttribute.offset = 0;
        hullAttribute.shaderLocation = 8;
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::False;
        depth.depthCompare = wgpu::CompareFunction::GreaterEqual;
        depth.depthBias = 4;
        depth.depthBiasSlopeScale = 1.f;
        for (int skinned = 0; skinned < 2; ++skinned)
        {
            wgpu::VertexBufferLayout layouts[3];
            layouts[0].stepMode = wgpu::VertexStepMode::Vertex;
            layouts[0].arrayStride = sizeof(Vertex);
            layouts[0].attributeCount = 6;
            layouts[0].attributes = attributes;
            std::uint32_t bufferCount = 1;
            if (skinned)
            {
                layouts[1].stepMode = wgpu::VertexStepMode::Vertex;
                layouts[1].arrayStride = sizeof(SkinInfluence);
                layouts[1].attributeCount = 2;
                layouts[1].attributes = skinAttributes;
                bufferCount = 2;
            }
            layouts[bufferCount].stepMode = wgpu::VertexStepMode::Vertex;
            layouts[bufferCount].arrayStride = 4;
            layouts[bufferCount].attributeCount = 1;
            layouts[bufferCount].attributes = &hullAttribute;
            ++bufferCount;
            for (int mask = 0; mask < 2; ++mask)
            {
                wgpu::ColorTargetState target;
                target.format = wgpu::TextureFormat::RGBA16Float;
                target.writeMask = mask == 0 ? (wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green)
                                             : wgpu::ColorWriteMask::All;
                wgpu::FragmentState fragmentState;
                fragmentState.module = m_motionHullFrag;
                fragmentState.entryPoint = "main";
                fragmentState.targetCount = 1;
                fragmentState.targets = &target;
                wgpu::RenderPipelineDescriptor pipeline;
                pipeline.vertex.module = skinned ? m_motionHullSkinVert : m_motionHullVert;
                pipeline.vertex.entryPoint = "main";
                pipeline.vertex.bufferCount = bufferCount;
                pipeline.vertex.buffers = layouts;
                pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
                pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
                pipeline.primitive.cullMode =
                    kHullCull == wgpu::CullMode::Back ? wgpu::CullMode::Front : wgpu::CullMode::Back;
                pipeline.depthStencil = &depth;
                pipeline.fragment = &fragmentState;
                m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
                wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
                (skinned ? m_motionHullSkinPipe : m_motionHullPipe)[mask] =
                    acceptShader("ink line motion pipeline") ? made : nullptr;
            }
        }
    }
    if (!m_motionHullPipe[0] || !m_motionHullPipe[1] || !m_motionHullSkinPipe[0] || !m_motionHullSkinPipe[1])
    {
        logError("WebGPU ink line motion is missing; a moving line stays on the current frame under TAA");
        for (int i = 0; i < 2; ++i)
        {
            m_motionHullPipe[i] = nullptr;
            m_motionHullSkinPipe[i] = nullptr;
        }
    }
    m_motionBlurFrag = moduleFrom("motion_blur_view.frag.wgsl", "motion blur fragment");
    m_motionBlurPipeline = fullScreen(m_motionBlurFrag, wgpu::TextureFormat::RGBA16Float, "motion blur pipeline");
    if (!m_motionBlurPipeline)
    {
        logError("WebGPU motion blur is missing; moving meshes stay sharp");
    }
    if (!m_temporalPipeline)
    {
        logError("WebGPU temporal resolve is missing; the frame stays spatial");
    }
    if (!m_taaResolvePipeline || !m_taaPresentPipeline)
    {
        logError("WebGPU temporal anti-aliasing is missing; the frame stays on SMAA");
        m_taaResolvePipeline = nullptr;
        m_taaPresentPipeline = nullptr;
    }
}

void WebGpuRenderSystem::collectMotion()
{
    m_motionItems.clear();
    m_motionShutter = false;
    m_hullMotion.clear();
    // One history, the last frame presented, which temporal anti-aliasing, the one-frame
    // resolve and the motion blur all read against. A mesh is drawn when its world matrix or
    // its pose changed since then: its previous position is its bind vertex under the palette
    // and the world it had then, so a limb that moves while its node stands still has its own
    // motion. Blue and alpha take only a world matrix that changed: the blur gathers along
    // each pixel's own motion, so a limb crossing the body would stop at a hard edge.
    std::unordered_map<MotionKey, wgpu::Buffer, MotionKeyHash> prevPalettes;
    if (m_hiddenFrame)
    {
        // A frame that is not shown measures no motion, and what was presented last stays
        // what it was.
        return;
    }
    for (std::size_t i = 0; m_presentedValid && i < m_geometry.size(); ++i)
    {
        const GeometryDraw& draw = m_geometry[i];
        if (!draw.visible || !draw.motionObject || draw.terrain || draw.indexCount == 0)
        {
            continue;
        }
        const MotionKey key{draw.motionObject, draw.motionSlot};
        const auto found = m_presentedWorld.find(key);
        const bool known = found != m_presentedWorld.end();
        const bool moved = known && std::memcmp(found->second.m, draw.world.m, sizeof(draw.world.m)) != 0;
        const Matrix4* pose = draw.poseCount > 0 ? &m_framePoses[draw.poseFirst] : nullptr;
        const Matrix4* prevPose = pose ? m_presentedPoses.find(key, draw.poseCount) : nullptr;
        const bool posed = prevPose && !samePose(prevPose, pose, draw.poseCount);
        if (!moved && !posed)
        {
            continue;
        }
        MotionItem item;
        item.draw = i;
        // This frame's jitter on the previous position too: the two then differ by the
        // motion alone.
        const Matrix4& previousWorld = known ? found->second : draw.world;
        item.prevMvp = jitteredClip(m_presentedViewProj * previousWorld, m_taaJitterNdc[0], m_taaJitterNdc[1]);
        item.shutter = moved;
        m_motionShutter = m_motionShutter || moved;
        if (posed && draw.skinned)
        {
            // The previous palette, once per instance.
            const auto uploaded = prevPalettes.find(key);
            if (uploaded != prevPalettes.end())
            {
                item.prevPalette = uploaded->second;
            }
            else
            {
                SkinPaletteBlock block;
                fillSkinPaletteBlock(block, prevPose, draw.poseCount);
                wgpu::BufferDescriptor paletteDesc;
                paletteDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
                paletteDesc.size = sizeof(block);
                wgpu::Buffer palette = frameUniform(paletteDesc.size);
                if (acceptFrameObject("motion palette") && palette)
                {
                    m_queue.WriteBuffer(palette, 0, &block, sizeof(block));
                    item.prevPalette = palette;
                }
                // Without it the pose of this frame stands in: no motion of its own.
                prevPalettes[key] = item.prevPalette;
            }
        }
        // Its ink line moves with it (hullMotionPass).
        HullMotion& hull = m_hullMotion[key];
        hull.prevMvp = item.prevMvp;
        hull.prevPalette = item.prevPalette;
        hull.shutter = moved;
        m_motionItems.push_back(item);
    }
    m_presentedWorld.clear();
    ++m_motionStamp;
    for (const GeometryDraw& draw : m_geometry)
    {
        if (!draw.visible || !draw.motionObject)
        {
            continue;
        }
        const MotionKey key{draw.motionObject, draw.motionSlot};
        m_presentedWorld[key] = draw.world;
        if (draw.poseCount > 0)
        {
            m_presentedPoses.keep(key, &m_framePoses[draw.poseFirst], draw.poseCount, m_motionStamp);
        }
    }
    m_presentedPoses.sweep(m_motionStamp);
    // A virtual mesh that moved streaks too.
    m_motionShutter = m_motionShutter || (m_virtualDrawn && m_virtualDraw.motion);
    m_presentedViewProj = m_viewProjPlain;
    m_presentedValid = true;
}

void WebGpuRenderSystem::motionPass(wgpu::CommandEncoder& encoder)
{
    m_motionDrawn = false;
    if (!m_motionView || !m_depthView || !m_motionPipe[0] || !m_motionSkinPipe[0])
    {
        m_motionItems.clear();
        return;
    }
    // -1 where no mesh of its own moved: the resolves place those pixels by the camera.
    wgpu::RenderPassColorAttachment color;
    color.view = m_motionView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {-1.0, -1.0, -1.0, -1.0};
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view = m_depthView;
    depth.depthLoadOp = wgpu::LoadOp::Load;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    // Not read with Load, but the browser rejects a non-finite clear (hullDepthPass).
    depth.depthClearValue = 0.f;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    pass.depthStencilAttachment = &depth;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    struct MotionBlock
    {
        float mvp[16];
        float prevMvp[16];
    };
    static_assert(sizeof(MotionBlock) == 128u, "motion_view.vert block");
    for (const MotionItem& item : m_motionItems)
    {
        const GeometryDraw& draw = m_geometry[item.draw];
        const bool skinned = draw.skinned && draw.skin && draw.skinPalette;
        const wgpu::RenderPipeline& pipeline = (skinned ? m_motionSkinPipe : m_motionPipe)[item.shutter ? 1 : 0];
        MotionBlock block;
        std::memcpy(block.mvp, draw.clipMvp.m, sizeof(block.mvp));
        std::memcpy(block.prevMvp, item.prevMvp.m, sizeof(block.prevMvp));
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(block);
        wgpu::Buffer uniform = frameUniform(uniformDesc.size);
        if (!acceptFrameObject("motion uniform") || !uniform)
        {
            continue;
        }
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
        wgpu::BindGroupEntry entries[3];
        entries[0].binding = 0;
        entries[0].buffer = uniform;
        entries[0].size = sizeof(block);
        std::uint32_t entryCount = 1;
        if (skinned)
        {
            entries[1].binding = 1;
            entries[1].buffer = draw.skinPalette;
            entries[1].size = sizeof(SkinPaletteBlock);
            entries[2].binding = 2;
            entries[2].buffer = item.prevPalette ? item.prevPalette : draw.skinPalette;
            entries[2].size = sizeof(SkinPaletteBlock);
            entryCount = 3;
        }
        wgpu::BindGroupDescriptor groupDesc;
        groupDesc.layout = layoutOf(pipeline, 0);
        groupDesc.entryCount = entryCount;
        groupDesc.entries = entries;
        wgpu::BindGroup group = cachedGroup(groupDesc);
        if (!acceptFrameObject("motion bind") || !group)
        {
            continue;
        }
        renderPass.SetPipeline(pipeline);
        renderPass.SetBindGroup(0, group);
        renderPass.SetVertexBuffer(0, draw.vertices);
        if (skinned)
        {
            renderPass.SetVertexBuffer(1, draw.skin);
        }
        renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
        renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        recordDraw(DrawBucket::Pass, draw.indexCount);
    }
    drawVirtualMotion(renderPass);
    renderPass.End();
    m_motionItems.clear();
    m_motionDrawn = true;
}

bool WebGpuRenderSystem::motionBlurPass(wgpu::CommandEncoder& encoder)
{
    m_blurDrawn = false;
    // Only a mesh whose world matrix changed streaks; with none the pass would copy the
    // picture, as the desktop's does.
    if (!m_motionDrawn || !m_motionShutter || !m_motionBlurPipeline || !m_blurView || !m_hdrView || !m_motionView)
    {
        return false;
    }
    // tint puts each sampler right after its texture. The streak reads between texels.
    wgpu::BindGroupEntry entries[4];
    entries[0].binding = 0;
    entries[0].textureView = m_hdrView;
    entries[1].binding = 1;
    entries[1].sampler = m_linearSampler;
    entries[2].binding = 2;
    entries[2].textureView = m_motionView;
    entries[3].binding = 3;
    entries[3].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_motionBlurPipeline, 0);
    groupDesc.entryCount = 4;
    groupDesc.entries = entries;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!acceptFrameObject("motion blur bind") || !group)
    {
        m_motionBlurPipeline = nullptr;
        logError("WebGPU motion blur is missing; moving meshes stay sharp");
        return false;
    }
    wgpu::RenderPassColorAttachment color;
    color.view = m_blurView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_motionBlurPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    m_blurDrawn = true;
    return true;
}

void WebGpuRenderSystem::hullMotionPass(wgpu::CommandEncoder& encoder)
{
    if (m_hullMotion.empty() || !m_motionDrawn || !m_motionView || !m_depthView || !m_motionHullPipe[0] ||
        !m_motionHullSkinPipe[0])
    {
        m_hullMotion.clear();
        return;
    }
    bool any = false;
    for (const TransparentItem& draw : m_transparent)
    {
        any = any || (draw.hull && draw.motionObject &&
                      m_hullMotion.count(MotionKey{draw.motionObject, draw.motionSlot}) != 0);
    }
    if (!any)
    {
        m_hullMotion.clear();
        return;
    }
    // Over what the motion pass wrote, and the depth the line's depth pass wrote.
    wgpu::RenderPassColorAttachment color;
    color.view = m_motionView;
    color.loadOp = wgpu::LoadOp::Load;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view = m_depthView;
    depth.depthLoadOp = wgpu::LoadOp::Load;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    // Not read with Load, but the browser rejects a non-finite clear (hullDepthPass).
    depth.depthClearValue = 0.f;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    pass.depthStencilAttachment = &depth;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    for (const TransparentItem& draw : m_transparent)
    {
        if (!draw.hull || !draw.motionObject || !draw.uniform || draw.indexCount == 0)
        {
            continue;
        }
        const auto found = m_hullMotion.find(MotionKey{draw.motionObject, draw.motionSlot});
        if (found == m_hullMotion.end())
        {
            continue;
        }
        const HullMotion& motion = found->second;
        const bool skinned = draw.skin && draw.skinPalette;
        const wgpu::RenderPipeline& pipeline = (skinned ? m_motionHullSkinPipe : m_motionHullPipe)[motion.shutter ? 1 : 0];
        wgpu::BufferDescriptor prevDesc;
        prevDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        prevDesc.size = sizeof(motion.prevMvp.m);
        wgpu::Buffer prev = frameUniform(prevDesc.size);
        if (!acceptFrameObject("ink line motion uniform") || !prev)
        {
            continue;
        }
        m_queue.WriteBuffer(prev, 0, motion.prevMvp.m, sizeof(motion.prevMvp.m));
        // The line's own block and palette, the matrix of a frame ago, and the palette then.
        wgpu::BindGroupEntry entries[4];
        entries[0].binding = 0;
        entries[0].buffer = draw.uniform;
        entries[0].size = sizeof(TransparentBlock);
        entries[1].binding = 2;
        entries[1].buffer = prev;
        entries[1].size = sizeof(motion.prevMvp.m);
        std::uint32_t entryCount = 2;
        if (skinned)
        {
            entries[2].binding = 1;
            entries[2].buffer = draw.skinPalette;
            entries[2].size = sizeof(SkinPaletteBlock);
            entries[3].binding = 3;
            entries[3].buffer = motion.prevPalette ? motion.prevPalette : draw.skinPalette;
            entries[3].size = sizeof(SkinPaletteBlock);
            entryCount = 4;
        }
        wgpu::BindGroupDescriptor groupDesc;
        groupDesc.layout = layoutOf(pipeline, 0);
        groupDesc.entryCount = entryCount;
        groupDesc.entries = entries;
        wgpu::BindGroup group = cachedGroup(groupDesc);
        if (!acceptFrameObject("ink line motion bind") || !group)
        {
            continue;
        }
        renderPass.SetPipeline(pipeline);
        renderPass.SetBindGroup(0, group);
        renderPass.SetVertexBuffer(0, draw.vertices);
        if (skinned)
        {
            renderPass.SetVertexBuffer(1, draw.skin);
        }
        renderPass.SetVertexBuffer(skinned ? 2 : 1, draw.hull);
        renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
        renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        recordDraw(DrawBucket::Pass, draw.indexCount);
    }
    renderPass.End();
    m_hullMotion.clear();
}

bool WebGpuRenderSystem::ensureTemporalTargets()
{
    if (!m_device || m_width <= 0 || m_height <= 0)
    {
        return false;
    }
    if (m_temporalWidth == m_width && m_temporalHeight == m_height && m_taaHistoryView[0] && m_taaHistoryView[1] &&
        m_temporalHistoryView[0] && m_temporalHistoryView[1])
    {
        return true;
    }
    m_taaValid = false;
    m_temporalValid = false;
    const auto make = [&](wgpu::Texture& texture, wgpu::TextureView& view, wgpu::TextureFormat format) {
        view = nullptr;
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {static_cast<std::uint32_t>(m_width), static_cast<std::uint32_t>(m_height), 1};
        desc.format = format;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        texture = m_device.CreateTexture(&desc);
        if (!acceptShader("temporal history") || !texture)
        {
            texture = nullptr;
            return false;
        }
        view = texture.CreateView();
        return static_cast<bool>(view);
    };
    bool made = true;
    for (int i = 0; i < 2; ++i)
    {
        made = make(m_taaHistory[i], m_taaHistoryView[i], wgpu::TextureFormat::RGBA16Float) && made;
        made = make(m_temporalHistory[i], m_temporalHistoryView[i], wgpu::TextureFormat::RGBA8Unorm) && made;
    }
    if (!m_temporalUniform)
    {
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = 144;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_temporalUniform = m_device.CreateBuffer(&uniformDesc);
        if (!acceptShader("temporal uniform"))
        {
            m_temporalUniform = nullptr;
        }
    }
    if (!made || !m_temporalUniform)
    {
        return false;
    }
    m_temporalWidth = m_width;
    m_temporalHeight = m_height;
    return true;
}

namespace
{
// taa_resolve_view.frag's and temporal_view.frag's block.
struct TemporalBlock
{
    float invViewProj[16];
    float prevViewProj[16];
    float flags[4];
};
static_assert(sizeof(TemporalBlock) == 144u, "temporal block");
} // namespace

bool WebGpuRenderSystem::taaResolvePass(wgpu::CommandEncoder& encoder)
{
    const int write = m_taaWrite == 0 ? 0 : 1;
    if (!m_taaResolvePipeline || !m_taaPresentPipeline || !m_aaSourceView || !m_depthColorView ||
        !m_taaHistoryView[write] || !m_offscreenView || !m_temporalUniform)
    {
        return false;
    }
    // Without a history the frame stands in: the shader does not read it then.
    const wgpu::TextureView history = m_taaValid ? m_taaHistoryView[1 - write] : m_aaSourceView;
    const bool velocity = m_motionDrawn && m_motionView;
    // No jitter in either matrix: a still camera then reads each history texel in place.
    TemporalBlock block{};
    std::memcpy(block.invViewProj, m_invViewProjPlain.m, sizeof(block.invViewProj));
    const Matrix4 prev = m_taaValid ? m_taaPrevViewProj : m_viewProjPlain;
    std::memcpy(block.prevViewProj, prev.m, sizeof(block.prevViewProj));
    // 2: the camera has not moved since the history was written.
    const bool cameraStill =
        m_taaValid && std::memcmp(m_taaPrevViewProj.m, m_viewProjPlain.m, sizeof(m_viewProjPlain.m)) == 0;
    block.flags[0] = m_taaValid ? (cameraStill ? 2.f : 1.f) : 0.f;
    block.flags[1] = velocity ? 1.f : 0.f;
    // The jitter as a shift of uv, which runs down against normalised device space.
    block.flags[2] = 0.5f * m_taaJitterNdc[0];
    block.flags[3] = -0.5f * m_taaJitterNdc[1];
    m_queue.WriteBuffer(m_temporalUniform, 0, &block, sizeof(block));
    // tint splits each sampled texture into a texture and its sampler. The history is read
    // between texels (Catmull-Rom over bilinear taps), so its sampler is linear.
    wgpu::BindGroupEntry entries[9];
    entries[0].binding = 0;
    entries[0].buffer = m_temporalUniform;
    entries[0].size = sizeof(block);
    entries[1].binding = 1;
    entries[1].textureView = m_aaSourceView;
    entries[2].binding = 2;
    entries[2].sampler = m_linearSampler;
    entries[3].binding = 3;
    entries[3].textureView = history;
    entries[4].binding = 4;
    entries[4].sampler = m_linearSampler;
    entries[5].binding = 5;
    entries[5].textureView = m_depthColorView;
    entries[6].binding = 6;
    entries[6].sampler = m_nearestSampler;
    entries[7].binding = 7;
    entries[7].textureView = velocity ? m_motionView : m_aaSourceView;
    entries[8].binding = 8;
    entries[8].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_taaResolvePipeline, 0);
    groupDesc.entryCount = 9;
    groupDesc.entries = entries;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    wgpu::BindGroupEntry presentEntries[2];
    presentEntries[0].binding = 0;
    presentEntries[0].textureView = m_taaHistoryView[write];
    presentEntries[1].binding = 1;
    presentEntries[1].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor presentDesc;
    presentDesc.layout = layoutOf(m_taaPresentPipeline, 0);
    presentDesc.entryCount = 2;
    presentDesc.entries = presentEntries;
    wgpu::BindGroup presentGroup = group ? cachedGroup(presentDesc) : nullptr;
    if (!acceptFrameObject("taa bind") || !group || !presentGroup)
    {
        return false;
    }
    const auto draw = [&](const wgpu::TextureView& target, const wgpu::RenderPipeline& pipeline, const wgpu::BindGroup& bind) {
        wgpu::RenderPassColorAttachment color;
        color.view = target;
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 1.0};
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &color;
        wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
        renderPass.SetPipeline(pipeline);
        renderPass.SetBindGroup(0, bind);
        renderPass.Draw(3);
        recordPassDraw();
        renderPass.End();
    };
    draw(m_taaHistoryView[write], m_taaResolvePipeline, group);
    // The new history, sharpened. The outline ring and the UI draw next and never enter it.
    draw(m_offscreenView, m_taaPresentPipeline, presentGroup);
    m_taaPrevViewProj = m_viewProjPlain;
    m_taaValid = true;
    m_taaWrite = 1 - write;
    return true;
}

bool WebGpuRenderSystem::temporalPass(wgpu::CommandEncoder& encoder)
{
    const int write = m_temporalWrite == 0 ? 0 : 1;
    if (!m_temporalPipeline || !m_temporalHistoryView[write] || !m_depthColorView || !m_offscreenView ||
        !m_temporalUniform)
    {
        return false;
    }
    const wgpu::TextureView current = m_temporalHistoryView[write];
    const wgpu::TextureView history = m_temporalValid ? m_temporalHistoryView[1 - write] : current;
    const bool velocity = m_motionDrawn && m_motionView;
    TemporalBlock block{};
    std::memcpy(block.invViewProj, m_invViewProjPlain.m, sizeof(block.invViewProj));
    const Matrix4 prev = m_temporalValid ? m_temporalPrevViewProj : Matrix4::identity();
    std::memcpy(block.prevViewProj, prev.m, sizeof(block.prevViewProj));
    block.flags[0] = m_temporalValid ? 1.f : 0.f;
    block.flags[1] = velocity ? 1.f : 0.f;
    m_queue.WriteBuffer(m_temporalUniform, 0, &block, sizeof(block));
    wgpu::BindGroupEntry entries[9];
    entries[0].binding = 0;
    entries[0].buffer = m_temporalUniform;
    entries[0].size = sizeof(block);
    entries[1].binding = 1;
    entries[1].textureView = current;
    entries[2].binding = 2;
    entries[2].sampler = m_linearSampler;
    entries[3].binding = 3;
    entries[3].textureView = history;
    entries[4].binding = 4;
    entries[4].sampler = m_linearSampler;
    entries[5].binding = 5;
    entries[5].textureView = m_depthColorView;
    entries[6].binding = 6;
    entries[6].sampler = m_nearestSampler;
    entries[7].binding = 7;
    entries[7].textureView = velocity ? m_motionView : current;
    entries[8].binding = 8;
    entries[8].sampler = m_nearestSampler;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_temporalPipeline, 0);
    groupDesc.entryCount = 9;
    groupDesc.entries = entries;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!acceptFrameObject("temporal bind") || !group)
    {
        return false;
    }
    wgpu::RenderPassColorAttachment color;
    color.view = m_offscreenView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 1.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_temporalPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    m_temporalPrevViewProj = m_viewProjPlain;
    m_temporalValid = true;
    m_temporalWrite = 1 - write;
    return true;
}
void WebGpuRenderSystem::setCameraPosition(const vector3& position)
{
    m_cameraPos = position;
}
void WebGpuRenderSystem::setLights(const LightData* lights, std::uint32_t count)
{
    std::memset(m_sceneLights.lightPosType, 0, sizeof(m_sceneLights.lightPosType));
    std::memset(m_sceneLights.lightColorIntensity, 0, sizeof(m_sceneLights.lightColorIntensity));
    std::memset(m_sceneLights.lightDirRange, 0, sizeof(m_sceneLights.lightDirRange));
    std::memset(m_sceneLights.lightSpot, 0, sizeof(m_sceneLights.lightSpot));
    std::memset(m_sceneLights.lightShadow, 0, sizeof(m_sceneLights.lightShadow));
    for (int i = 0; i < kMaxLights; ++i)
    {
        m_shadowSlot[i] = -1;
    }
    {
        // The first directional light of this frame is the sun of the sky. The scene sets the
        // sky before the lights.
        const SkyBlock skyBlock = buildSkyBlock(m_lightSky, lights, static_cast<int>(count));
        std::memcpy(m_sceneLights.sky, skyBlock.v, sizeof(m_sceneLights.sky));
        // The scene's fog, made now for the transparent draws that follow: its colour reads the
        // sky's picture, whose slots the lighting pass fills again for its camera.
        SkyBlock fogSky = skyBlock;
        const Texture* cube = skyCube();
        const bool picture = cube && cube->gpu() && cube->gpu()->isCube();
        fillSkyImage(fogSky, m_lightSky, picture ? &skyImage() : nullptr, 0.f);
        m_frameFog = buildFogBlock(
            fog(), fogSky, lights, static_cast<int>(count), m_cameraPos, fogForwardFromView(m_view.m));
        // The fog's own picture (fog.glsl, mhFogLit). The transparent draws are queued with
        // this block before the march runs, so it is said now, from what asks for one, and
        // the march leaves the picture empty when it has nothing to write (lightShaftsPass).
        m_fogPictureAsked = fog().enabled && (fog().shadow > 0.f || fog().lightGlow > 0.f) && m_shaftsPipeline && ensureShaftTargets();
        setFogPicture(m_frameFog, m_fogPictureAsked);
    }
    m_cascadeLightValid = false;
    m_sceneLights.lightCount[0] = 0.f;
    m_sceneLights.lightCount[1] = 0.f;
    m_sceneLights.lightCount[2] = -1.f;
    m_sceneLights.lightCount[3] = 0.f;
    m_tileLights.clear();
    if (!lights || count == 0)
    {
        return;
    }
    const std::uint32_t n = std::min(count, static_cast<std::uint32_t>(kMaxLights));
    recordLightCount(n);
    m_tileLights.assign(lights, lights + n);
    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    for (std::uint32_t i = 0; i < n; ++i)
    {
        const LightData& light = lights[i];
        m_sceneLights.lightPosType[i][0] = light.position.x;
        m_sceneLights.lightPosType[i][1] = light.position.y;
        m_sceneLights.lightPosType[i][2] = light.position.z;
        m_sceneLights.lightPosType[i][3] = static_cast<float>(static_cast<int>(light.type));
        m_sceneLights.lightColorIntensity[i][0] = light.color.x;
        m_sceneLights.lightColorIntensity[i][1] = light.color.y;
        m_sceneLights.lightColorIntensity[i][2] = light.color.z;
        m_sceneLights.lightColorIntensity[i][3] = light.intensity;
        m_sceneLights.lightDirRange[i][0] = light.direction.x;
        m_sceneLights.lightDirRange[i][1] = light.direction.y;
        m_sceneLights.lightDirRange[i][2] = light.direction.z;
        m_sceneLights.lightDirRange[i][3] = light.range;
        m_sceneLights.lightSpot[i][0] = std::cos(light.innerConeDegrees * kDegToRad);
        m_sceneLights.lightSpot[i][1] = std::cos(light.outerConeDegrees * kDegToRad);
        m_sceneLights.lightSpot[i][2] = light.castShadows ? 1.f : 0.f;
        m_sceneLights.lightSpot[i][3] = lightSunSpread(light);
        m_sceneLights.lightShadow[i][0] = light.shadowType == ShadowType::Soft ? 1.f : 0.f;
        m_sceneLights.lightShadow[i][1] = light.shadowStrength;
        m_sceneLights.lightShadow[i][2] = static_cast<float>(static_cast<int>(light.shadowQuality));
    }
    int* slots = m_shadowSlot;
    assignShadowCubeSlots(lights, static_cast<int>(n), slots, kMaxLights);
    for (std::uint32_t i = 0; i < n; ++i)
    {
        if (slots[i] >= 0)
        {
            m_sceneLights.lightShadow[i][3] = static_cast<float>(slots[i]);
        }
        else
        {
            // No map: the lighting shader skips the lookup.
            m_sceneLights.lightShadow[i][3] = -1.f;
        }
    }
    m_sceneLights.lightCount[0] = static_cast<float>(n);
    const int sun = firstDirectionalShadowIndex(lights, static_cast<int>(n), slots, kMaxLights);
    m_sceneLights.lightCount[2] = static_cast<float>(sun);
    if (sun >= 0)
    {
        m_cascadeLight = lights[sun];
        m_cascadeLightValid = true;
    }
}
std::unique_ptr<Texture> WebGpuRenderSystem::createTexture(const Image& image, GpuSamplerMode sampler)
{
    if (!m_device || image.width <= 0 || image.height <= 0)
    {
        logError("createTexture: empty or malformed image");
        return nullptr;
    }
    std::uint32_t bytes = 0;
    const std::uint8_t* pixels = mhImageBytes(&image, &bytes);
    const auto need = static_cast<std::uint32_t>(image.width) * static_cast<std::uint32_t>(image.height) * 4u;
    if (!pixels || bytes != need)
    {
        logError("createTexture: empty or malformed image");
        return nullptr;
    }
    return createTextureFromBytes(image.width, image.height, image.format, pixels, sampler);
}

std::unique_ptr<Texture> WebGpuRenderSystem::createTextureFromBytes(
    int width,
    int height,
    PixelFormat format,
    const std::uint8_t* pixels,
    GpuSamplerMode sampler)
{
    if (!m_device || width <= 0 || height <= 0 || !pixels)
    {
        return nullptr;
    }
    ensureSamplers();
    auto* gpu = new WebGpuTexture(m_device, m_queue);
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    const bool uploaded = gpu->allocate(width, height, gpuTextureFormatFromPixel(format), pixels, sampler);
    if (!acceptShader("texture") || !uploaded)
    {
        delete gpu;
        return nullptr;
    }
    Texture* texture = mhAdoptGpuTexture(gpu, format);
    if (!texture)
    {
        delete gpu;
        return nullptr;
    }
    return std::unique_ptr<Texture>(texture);
}
bool WebGpuRenderSystem::updateTexture(Texture* texture, const void* pixels)
{
    // Every GpuTexture this renderer makes is a WebGpuTexture.
    auto* gpu = texture ? static_cast<WebGpuTexture*>(texture->gpu()) : nullptr;
    if (!gpu || gpu->format() != GpuTextureFormat::RGBA8Srgb)
    {
        return false;
    }
    return gpu->overwrite(pixels);
}

void WebGpuRenderSystem::forgetMesh(const Mesh& mesh)
{
    // The buffers stay for whatever was already sent with them, and go when that is done.
    m_meshCache.erase(mesh.gpuId());
}

void WebGpuRenderSystem::forgetTexture(Texture* texture)
{
    // A kept bind group would hold the texture's memory past the engine letting go of it.
    dropCachedGroups();
    if (texture && texture == m_frameTarget)
    {
        // The frame that was to be put in it is no longer put anywhere.
        m_frameTarget = nullptr;
    }
    // The scene's colour table is read at the tonemap: do not keep one that is gone.
    if (texture && texture == colorGradeLut())
    {
        setColorGrade(nullptr, 0.f);
    }
    if (texture && texture == colorGradeBlendLut())
    {
        setColorGradeBlend(nullptr, 0.f, 0.f);
    }
    // Nor the sky's picture: the lighting pass would bind a view of it.
    if (texture && texture == skyCube())
    {
        setSkyImage(nullptr, SkyImageInfo{});
    }
}

std::unique_ptr<Texture> WebGpuRenderSystem::createSkyCube(
    const SkyImageInfo& info,
    const std::uint8_t* pixels,
    std::size_t byteCount)
{
    if (!m_device || !pixels || info.size <= 0 || info.levels <= 0 ||
        byteCount < skyCubeBytes(info.size, info.levels))
    {
        return nullptr;
    }
    auto* gpu = new WebGpuTexture(m_device, m_queue);
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    const bool uploaded = gpu->allocateCube(info.size, info.levels, pixels);
    if (!acceptShader("sky cube") || !uploaded)
    {
        delete gpu;
        return nullptr;
    }
    Texture* texture = mhAdoptGpuTexture(gpu, PixelFormat::RGBA8Srgb);
    if (!texture)
    {
        delete gpu;
        return nullptr;
    }
    return std::unique_ptr<Texture>(texture);
}

void WebGpuRenderSystem::drawMesh(
    const Mesh& mesh,
    const Material& material,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    const void* motionObject,
    std::uint32_t,
    float dissolve,
    float dissolveStyle,
    const vector3* dissolveEdge,
    float highlight,
    const vector3* highlightColor,
    bool outline,
    const vector3* outlineColor,
    bool water,
    const vector3* waterColor)
{
    // Albedo is the material texture times the vertex color times the material
    // color. A missing texture is the 1x1 white, so a cube that only has vertex
    // color stays that color. The normal is the vertex normal. Material strings
    // stay on the engine heap. The model matrix is world. A palette of at most
    // 128 bones skins in mesh space. A null palette or a count of 0 draws the
    // bind mesh. A decal stamps the G-buffer instead of this mesh.
    if (!m_frameOpen || indexCount == 0)
    {
        return;
    }
    // Read the material through the engine. Its inline accessors assume the engine's
    // std::string layout, which this DLL does not share in a Debug build.
    MaterialDrawInfo surface;
    mhMaterialDrawInfo(&material, &surface);
    // The shared planner decides visibility as for OpenGL and Vulkan. An off-screen decal or
    // transparent draws nothing; an off-screen solid still casts into the cascades.
    MeshDrawInput planInput;
    planInput.mesh = &mesh;
    planInput.material = &material;
    planInput.world = world;
    planInput.indexOffset = indexOffset;
    planInput.indexCount = indexCount;
    planInput.motionObject = motionObject;
    planInput.dissolve = dissolve;
    planInput.dissolveStyle = dissolveStyle;
    planInput.dissolveEdge = dissolveEdge;
    planInput.highlight = highlight;
    planInput.highlightColor = highlightColor;
    planInput.outline = outline;
    planInput.outlineColor = outlineColor;
    planInput.water = water;
    planInput.waterColor = waterColor;
    planInput.skinPalette = skinPalette;
    planInput.skinCount = skinCount;
    planInput.shadowOnly = m_shadowOnlyNext;
    planInput.shadowPush = m_shadowPushNext;
    MeshDrawView planView;
    planView.frustum = m_hasFrustum ? &m_frustum : nullptr;
    planView.viewProj = m_projection * m_view;
    planView.cameraPos = m_cameraPos;
    // noteVisualStyle keeps the style here: the base member is not written on this backend.
    planView.style = m_notedStyle;
    planView.softToon = &softToon();
    const MeshDrawPlan plan = planMeshDraw(planInput, planView);
    if (plan.route == MeshRoute::Skip)
    {
        return;
    }
    bool onScreen = plan.visible;
    if (!onScreen)
    {
        if (!plan.shadowOnly)
        {
            recordFrustumCull();
        }
        if (plan.route != MeshRoute::Surface)
        {
            return;
        }
    }
    else if (plan.route == MeshRoute::Surface)
    {
        // Occlusion culling (Occlusion.h), as the desktop's: a mesh a recent query found
        // behind the scene's depth leaves the G-buffer and its overlay passes and stays a
        // shadow caster, as one outside the view does. Every one in view asks again.
        const bool hidden = !plan.cameraInside && occlusionHides(plan.occlusionKey, plan.worldBounds);
        if (plan.requestOcclusion)
        {
            m_occlusionRequests.push_back({plan.occlusionKey, plan.worldBounds});
        }
        if (hidden)
        {
            recordOcclusionCull();
            onScreen = false;
        }
    }
    Aabb decalLocal;
    vector3 decalColor;
    Texture* decalAlbedo = nullptr;
    Texture* decalNormal = nullptr;
    const int decal = mhPrepareDecalDraw(
        &mesh, &material, motionObject, &decalLocal, &decalColor, &decalAlbedo, &decalNormal);
    if (decal == 2)
    {
        return;
    }
    if (decal == 1)
    {
        DecalItem item;
        item.world = world;
        item.local = decalLocal;
        item.color = decalColor;
        item.albedo = decalAlbedo;
        item.normal = decalNormal;
        m_decals.push_back(item);
        return;
    }
    // Vulkan keeps a transparent material out of the G-buffer. The fog sheet is
    // black with a per-vertex alpha; drawn here it would paint the ground black.
    // Water has no refraction pass here: it blends as its flat tint.
    if (plan.route == MeshRoute::Overlay)
    {
        runMeshOverlayPasses(*this, plan, planInput, whiteTexture(), skinPalette, skinCount);
        return;
    }
    if (!m_geometryPipeline)
    {
        return;
    }
    wgpu::Buffer vertices;
    wgpu::Buffer indices;
    std::uint32_t stored = 0;
    if (!meshBuffers(mesh, vertices, indices, stored) || indexOffset > stored || indexCount > stored - indexOffset)
    {
        return;
    }

    TerrainGpuDraw terrain{};
    if (mhPrepareTerrainDraw(&material, &terrain) == 1)
    {
        if (!m_terrainPipeline)
        {
            if (!m_terrainMissingLogged)
            {
                m_terrainMissingLogged = true;
                logError("WebGPU terrain pipeline is missing");
            }
            return;
        }
        struct TerrainBlock
        {
            float mvp[16];
            float model[16];
            float color[4];
            float terrain0[4];
            float terrain1[4];
        };
        static_assert(sizeof(TerrainBlock) == 176u, "terrain uniform is two matrices and three vectors");
        TerrainBlock block{};
        const Matrix4 terrainMvp = screenClip(m_projection) * m_view * world;
        std::memcpy(block.mvp, terrainMvp.m, sizeof(terrainMvp.m));
        std::memcpy(block.model, world.m, sizeof(world.m));
        block.color[0] = terrain.color[0];
        block.color[1] = terrain.color[1];
        block.color[2] = terrain.color[2];
        block.color[3] = 1.f;
        std::memcpy(block.terrain0, terrain.terrain0, sizeof(block.terrain0));
        std::memcpy(block.terrain1, terrain.terrain1, sizeof(block.terrain1));

        auto layerOf = [&](Texture* texture, wgpu::TextureView& view, wgpu::Sampler& sampler) {
            if (texture && texture->gpu())
            {
                auto* gpu = static_cast<WebGpuTexture*>(texture->gpu());
                view = gpu->view();
                sampler = samplerFor(gpu->sampler());
            }
            if (!view || !sampler)
            {
                ensureDecalWhite();
                view = m_decalWhiteView;
                sampler = m_nearestSampler;
            }
        };
        wgpu::TextureView grassView;
        wgpu::TextureView dirtView;
        wgpu::TextureView rockView;
        wgpu::TextureView snowView;
        wgpu::Sampler grassSampler;
        wgpu::Sampler dirtSampler;
        wgpu::Sampler rockSampler;
        wgpu::Sampler snowSampler;
        layerOf(terrain.grass, grassView, grassSampler);
        layerOf(terrain.dirt, dirtView, dirtSampler);
        layerOf(terrain.rock, rockView, rockSampler);
        layerOf(terrain.snow, snowView, snowSampler);
        if (!grassView || !dirtView || !rockView || !snowView)
        {
            return;
        }

        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(block);
        wgpu::Buffer uniform = frameUniform(uniformDesc.size);
        if (uniform)
        {
            m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
        }
        wgpu::BindGroupEntry entries[9]{};
        entries[0].binding = 0;
        entries[0].buffer = uniform;
        entries[0].offset = 0;
        entries[0].size = sizeof(block);
        auto bindLayer = [&](int textureBinding, wgpu::TextureView view, wgpu::Sampler sampler) {
            entries[textureBinding].binding = static_cast<std::uint32_t>(textureBinding);
            entries[textureBinding].textureView = view;
            entries[textureBinding + 1].binding = static_cast<std::uint32_t>(textureBinding + 1);
            entries[textureBinding + 1].sampler = sampler;
        };
        bindLayer(1, grassView, grassSampler);
        bindLayer(3, dirtView, dirtSampler);
        bindLayer(5, rockView, rockSampler);
        bindLayer(7, snowView, snowSampler);
        wgpu::BindGroupDescriptor groupDesc;
        groupDesc.layout = layoutOf(m_terrainPipeline, 0);
        groupDesc.entryCount = 9;
        groupDesc.entries = entries;
        wgpu::BindGroup group = uniform ? cachedGroup(groupDesc) : nullptr;
        if (!acceptFrameObject("terrain bind") || !uniform || !group)
        {
            return;
        }
        GeometryDraw draw;
        draw.vertices = vertices;
        draw.indices = indices;
        draw.uniform = uniform;
        draw.indexCount = indexCount;
        draw.firstIndex = indexOffset;
        draw.group = group;
        draw.world = world;
        draw.bounds = plan.worldBounds;
        draw.terrain = true;
        draw.visible = onScreen;
        m_geometry.push_back(draw);
        return;
    }

    queueSurfacePlan(mesh, surface, plan, planInput, skinPalette, skinCount, onScreen);
}

void WebGpuRenderSystem::queueSurfacePlan(
    const Mesh& mesh,
    const MaterialDrawInfo& surface,
    const MeshDrawPlan& plan,
    const MeshDrawInput& input,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool onScreen)
{
    // Fully dissolved: no surface and no shadow.
    if (input.dissolve >= 1.f)
    {
        return;
    }
    wgpu::Buffer vertices;
    wgpu::Buffer indices;
    std::uint32_t stored = 0;
    if (!meshBuffers(mesh, vertices, indices, stored))
    {
        return;
    }
    // A skinned mesh takes the effect passes through the skinned pipelines. Without them the
    // passes would draw the bind mesh, so it gets none and keeps its real dissolve: the ghost
    // clip would leave it with no shell.
    const bool skinnedFx = m_emissiveSkinPipe && m_fresnelSkinPipe && m_edgeSkinPipe && m_ghostSkinPipe;
    const bool skinned = skinPalette && skinCount > 0 && m_skinPipeline && !skinnedFx;
    const float clipAmount = skinned ? input.dissolve : plan.solidAmount;
    const float clipStyle = skinned ? input.dissolveStyle : plan.solidStyle;
    // A ghost leaves the G-buffer and stays in the list as a shadow caster.
    const bool drawn = onScreen && (skinned || !plan.solidGone);
    // Skin on screen: the skin scatter runs after the Disney light (skinScatterPass).
    if (drawn && plan.skinShader)
    {
        m_skinQueued = true;
    }

    // One G-buffer draw per LOD span the planner chose: the authored range, a coarse one,
    // or both while they cross-fade.
    if (plan.spanCount <= 0)
    {
        MeshLodDraw whole;
        whole.indexOffset = input.indexOffset;
        whole.indexCount = input.indexCount;
        queueSurfaceSpan(
            mesh, surface, plan, input.world, whole, skinPalette, skinCount, drawn, vertices, indices, clipAmount,
            clipStyle, input.dissolve, input.dissolveStyle, input.motionObject, input.motionSlot);
    }
    for (int i = 0; i < plan.spanCount; ++i)
    {
        const MeshLodDraw& span = plan.spans[i];
        if (span.indexCount == 0 || span.indexOffset > stored || span.indexCount > stored - span.indexOffset)
        {
            continue;
        }
        queueSurfaceSpan(
            mesh, surface, plan, input.world, span, skinPalette, skinCount, drawn, vertices, indices, clipAmount,
            clipStyle, input.dissolve, input.dissolveStyle, input.motionObject, input.motionSlot);
    }
    if (onScreen && !skinned)
    {
        m_overlayMotionObject = input.motionObject;
        m_overlayMotionSlot = input.motionSlot;
        m_overlayPlan = &plan;
        runMeshOverlayPasses(*this, plan, input, whiteTexture(), skinPalette, skinCount);
        m_overlayPlan = nullptr;
        m_overlayMotionObject = nullptr;
        if (plan.outline && m_outlinePipe)
        {
            queueOutline(mesh, plan, input, skinPalette, skinCount);
        }
    }
}

void WebGpuRenderSystem::queueSurfaceSpan(
    const Mesh& mesh,
    const MaterialDrawInfo& surface,
    const MeshDrawPlan& plan,
    const Matrix4& world,
    const MeshLodDraw& span,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool onScreen,
    const wgpu::Buffer& vertices,
    const wgpu::Buffer& indices,
    float clipAmount,
    float clipStyle,
    float shadowAmount,
    float shadowStyle,
    const void* object,
    std::uint32_t motionSlot)
{
    // A face casts pushed back along the light (FaceShade.h): it does not shade itself.
    const bool facePush = plan.faceShadow != FaceShadowCast::Full || m_shadowPushNext > 0.f;
    struct CubeBlock
    {
        float mvp[16];
        float model[16];
        float color[4];
        float surface0[4]; // metallic scale, roughness scale, alpha cutoff, style mode
        float surface1[4]; // x: read the normal map. y, z: LOD fade and invert. w: 1 + the object's key under Watercolor comic, else 0
        float surface2[4]; // dissolve amount, dissolve style, sweep min Y, sweep height
        float surface3[4]; // the face shade (FaceShade.h): centre, and how much
        float surface4[4]; // its forward, and how flat
    };
    static_assert(sizeof(CubeBlock) == 224u, "cube uniform is two matrices and six vectors");
    CubeBlock cube{};
    const Matrix4 mvp = screenClip(m_projection) * m_view * world;
    std::memcpy(cube.mvp, mvp.m, sizeof(cube.mvp));
    std::memcpy(cube.model, world.m, sizeof(cube.model));
    const vector3 tint = surface.albedoColor;
    cube.color[0] = tint.x;
    cube.color[1] = tint.y;
    cube.color[2] = tint.z;
    cube.color[3] = 1.f;
    fillSurfaceParams(cube.surface0, cube.surface1, plan.shaderName, plan.alphaTested, surface);
    // Two spans cross-fade with a dither: same fade, opposite invert.
    cube.surface1[1] = span.fade;
    cube.surface1[2] = span.invert;
    if (visualStyleIsPainted(m_notedStyle))
    {
        // That style keeps the object's key in the albedo alpha: each object wavers by itself
        // (watercolor.glsl). 1 is added so that 0 stays "no key".
        cube.surface1[3] =
            1.f + paintedSurfaceCode(m_notedStyle, watercolorObjectKey(object, world), watercolor(), pencil());
    }
    cube.surface2[0] = clipAmount;
    cube.surface2[1] = clipStyle;
    Aabb meshBounds;
    mhMeshBounds(&mesh, &meshBounds);
    dissolveSweepBounds(meshBounds, cube.surface2[2], cube.surface2[3]);
    // The plan sets it for a Toon shader only. The one shader here serves every style.
    std::memcpy(cube.surface3, plan.faceShade.v[0], sizeof(cube.surface3));
    std::memcpy(cube.surface4, plan.faceShade.v[1], sizeof(cube.surface4));

    if (skinPalette && skinCount > 0 && m_skinPipeline)
    {
        if (skinCount > kMaxSkinBones)
        {
            skinCount = kMaxSkinBones;
        }
        wgpu::Buffer skin;
        if (ensureSkinBuffer(mesh, skin))
        {
            SkinPaletteBlock block;
            fillSkinPaletteBlock(block, skinPalette, skinCount);
            // The pose, for the content key of the shadow tiles this mesh reaches.
            const std::uint64_t poseKey = shadowPoseKey(skinPalette, skinCount);
            wgpu::BufferDescriptor uniformDesc;
            uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
            uniformDesc.size = sizeof(cube);
            wgpu::BufferDescriptor paletteDesc;
            paletteDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
            paletteDesc.size = sizeof(block);
            wgpu::Buffer uniform = frameUniform(uniformDesc.size);
            wgpu::Buffer palette = frameUniform(paletteDesc.size);
            if (uniform)
            {
                m_queue.WriteBuffer(uniform, 0, &cube, sizeof(cube));
            }
            if (palette)
            {
                m_queue.WriteBuffer(palette, 0, &block, sizeof(block));
            }
            wgpu::BindGroupEntry entries[2];
            entries[0].binding = 0;
            entries[0].buffer = uniform;
            entries[0].offset = 0;
            entries[0].size = sizeof(cube);
            entries[1].binding = 1;
            entries[1].buffer = palette;
            entries[1].offset = 0;
            entries[1].size = sizeof(block);
            wgpu::BindGroupDescriptor groupDesc;
            groupDesc.layout = layoutOf(m_skinPipeline, 0);
            groupDesc.entryCount = 2;
            groupDesc.entries = entries;
            wgpu::BindGroup group = uniform && palette ? cachedGroup(groupDesc) : nullptr;
            wgpu::BindGroup albedoGroup = makeSurfaceBindGroup(m_skinPipeline, surface);
            if (acceptFrameObject("skin bind") && uniform && palette && group && albedoGroup)
            {
                GeometryDraw draw;
                draw.vertices = vertices;
                draw.indices = indices;
                draw.uniform = uniform;
                draw.indexCount = span.indexCount;
                draw.firstIndex = span.indexOffset;
                draw.group = group;
                draw.albedoGroup = albedoGroup;
                draw.world = world;
                draw.bounds = plan.worldBounds;
                draw.dissolve[0] = shadowAmount;
                draw.dissolve[1] = shadowStyle;
                draw.dissolve[2] = cube.surface2[2];
                draw.dissolve[3] = cube.surface2[3];
                draw.skinned = true;
                draw.mesh = &mesh;
                draw.lodFade = span.fade;
                draw.lodInvert = span.invert;
                draw.cutout = plan.alphaTested;
                draw.alphaCutoff = surface.alphaCutoff;
                draw.albedoTex = surface.albedo;
                draw.faceShade = plan.faceShadow == FaceShadowCast::Masked ? plan.faceShade.v[0][3] : 0.f;
                draw.faceMaskTex = surface.faceMask;
                draw.skin = skin;
                draw.skinPalette = palette;
                draw.poseKey = poseKey;
                draw.visible = onScreen;
                draw.facePush = facePush;
        draw.push = m_shadowPushNext;
        draw.castsShadow = !m_noShadowNext;
                draw.motionObject = object;
                draw.motionSlot = motionSlot;
                draw.clipMvp = mvp;
                draw.poseFirst = static_cast<std::uint32_t>(m_framePoses.size());
                draw.poseCount = skinCount;
                m_framePoses.insert(m_framePoses.end(), skinPalette, skinPalette + skinCount);
                m_geometry.push_back(draw);
                return;
            }
        }
    }

    if (!onScreen)
    {
        // Shadow caster only: the cascades read vertices, indices and world, never the bind
        // group, so skip the per-draw uniform buffer and bind group.
        GeometryDraw draw;
        draw.vertices = vertices;
        draw.indices = indices;
        draw.indexCount = span.indexCount;
        draw.firstIndex = span.indexOffset;
        draw.world = world;
        draw.bounds = plan.worldBounds;
        draw.dissolve[0] = shadowAmount;
        draw.dissolve[1] = shadowStyle;
        draw.dissolve[2] = cube.surface2[2];
        draw.dissolve[3] = cube.surface2[3];
        draw.visible = false;
        draw.facePush = facePush;
        draw.push = m_shadowPushNext;
        draw.castsShadow = !m_noShadowNext;
        draw.mesh = &mesh;
        draw.lodFade = span.fade;
        draw.lodInvert = span.invert;
        draw.cutout = plan.alphaTested;
        draw.alphaCutoff = surface.alphaCutoff;
        draw.albedoTex = surface.albedo;
        draw.faceShade = plan.faceShadow == FaceShadowCast::Masked ? plan.faceShade.v[0][3] : 0.f;
        draw.faceMaskTex = surface.faceMask;
        m_geometry.push_back(draw);
        return;
    }

    // Through the batches: the block is made in geometryPass, one for every draw that shares
    // these vectors, and the two matrices go in the draw's instance record.
    const bool batched = m_batchPipeline != nullptr;
    wgpu::Buffer uniform;
    wgpu::BindGroup group;
    if (!batched)
    {
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(cube);
        uniform = frameUniform(uniformDesc.size);
        if (uniform)
        {
            m_queue.WriteBuffer(uniform, 0, &cube, sizeof(cube));
        }
        wgpu::BindGroupEntry entry;
        entry.binding = 0;
        entry.buffer = uniform;
        entry.offset = 0;
        entry.size = sizeof(cube);
        wgpu::BindGroupDescriptor groupDesc;
        groupDesc.layout = layoutOf(m_geometryPipeline, 0);
        groupDesc.entryCount = 1;
        groupDesc.entries = &entry;
        group = uniform ? cachedGroup(groupDesc) : nullptr;
    }
    wgpu::BindGroup albedoGroup = makeSurfaceBindGroup(batched ? m_batchPipeline : m_geometryPipeline, surface);
    if (!acceptFrameObject("geometry bind") || (!batched && (!uniform || !group)) || !albedoGroup)
    {
        return;
    }

    GeometryDraw draw;
    draw.batched = batched;
    static_assert(sizeof(draw.tail) == sizeof(cube) - offsetof(CubeBlock, color), "the block after its matrices");
    std::memcpy(draw.tail, reinterpret_cast<const std::uint8_t*>(&cube) + offsetof(CubeBlock, color), sizeof(draw.tail));
    if (batched && cube.surface2[0] <= 0.f)
    {
        // Not dissolving: the shader reads none of surface2 (mhDissolveClip), and the sweep
        // in it is the mesh's own height, which would give every mesh a block of its own.
        const std::size_t surface2 = (offsetof(CubeBlock, surface2) - offsetof(CubeBlock, color)) / sizeof(float);
        draw.tail[surface2 + 1] = 0.f;
        draw.tail[surface2 + 2] = 0.f;
        draw.tail[surface2 + 3] = 0.f;
    }
    draw.vertices = vertices;
    draw.indices = indices;
    draw.uniform = uniform;
    draw.indexCount = span.indexCount;
    draw.firstIndex = span.indexOffset;
    draw.group = group;
    draw.albedoGroup = albedoGroup;
    draw.world = world;
    draw.bounds = plan.worldBounds;
    draw.dissolve[0] = shadowAmount;
    draw.dissolve[1] = shadowStyle;
    draw.dissolve[2] = cube.surface2[2];
    draw.dissolve[3] = cube.surface2[3];
    draw.facePush = facePush;
        draw.push = m_shadowPushNext;
        draw.castsShadow = !m_noShadowNext;
    draw.mesh = &mesh;
    draw.lodFade = span.fade;
    draw.lodInvert = span.invert;
    draw.cutout = plan.alphaTested;
    draw.alphaCutoff = surface.alphaCutoff;
    draw.albedoTex = surface.albedo;
    draw.faceShade = plan.faceShadow == FaceShadowCast::Masked ? plan.faceShade.v[0][3] : 0.f;
    draw.faceMaskTex = surface.faceMask;
    draw.motionObject = object;
    draw.motionSlot = motionSlot;
    draw.clipMvp = mvp;
    m_geometry.push_back(draw);
}
wgpu::RenderPipeline WebGpuRenderSystem::makeTransparentPipeline(
    const wgpu::ShaderModule& vertex,
    const wgpu::ShaderModule& fragment,
    int blendMode,
    const char* label,
    bool coplanar,
    bool skinned,
    bool backFaces,
    bool hullNormals)
{
    if (!vertex || !fragment)
    {
        return nullptr;
    }

    static_assert(sizeof(Vertex) % 4u == 0u, "vertex buffer size must be a multiple of 4");
    wgpu::VertexAttribute attributes[6];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x2;
    attributes[1].offset = offsetof(Vertex, texCoord);
    attributes[1].shaderLocation = 1;
    attributes[2].format = wgpu::VertexFormat::Float32x3;
    attributes[2].offset = offsetof(Vertex, normal);
    attributes[2].shaderLocation = 2;
    attributes[3].format = wgpu::VertexFormat::Float32x3;
    attributes[3].offset = offsetof(Vertex, tangent);
    attributes[3].shaderLocation = 3;
    attributes[4].format = wgpu::VertexFormat::Float32;
    attributes[4].offset = offsetof(Vertex, bitangentSign);
    attributes[4].shaderLocation = 4;
    attributes[5].format = wgpu::VertexFormat::Float32x4;
    attributes[5].offset = offsetof(Vertex, color);
    attributes[5].shaderLocation = 5;
    wgpu::VertexBufferLayout bufferLayout;
    bufferLayout.stepMode = wgpu::VertexStepMode::Vertex;
    bufferLayout.arrayStride = sizeof(Vertex);
    bufferLayout.attributeCount = 6;
    bufferLayout.attributes = attributes;
    // Slot 1 of a skinned pipeline, as in the G-buffer skin pipeline.
    wgpu::VertexAttribute skinAttributes[2];
    skinAttributes[0].format = wgpu::VertexFormat::Uint16x4;
    skinAttributes[0].offset = offsetof(SkinInfluence, joints);
    skinAttributes[0].shaderLocation = 6;
    skinAttributes[1].format = wgpu::VertexFormat::Float32x4;
    skinAttributes[1].offset = offsetof(SkinInfluence, weights);
    skinAttributes[1].shaderLocation = 7;
    wgpu::VertexBufferLayout layouts[2];
    layouts[0] = bufferLayout;
    layouts[1].stepMode = wgpu::VertexStepMode::Vertex;
    layouts[1].arrayStride = sizeof(SkinInfluence);
    layouts[1].attributeCount = 2;
    layouts[1].attributes = skinAttributes;

    const bool opaque = blendMode == 2;
    const bool multiply = blendMode == 3;
    // 5: the premultiplied colour taken away from what is there; its alpha left as it is.
    const bool subtract = blendMode == 5;
    // 4: the ink line's depth into the G-buffer's depth colour (hullDepthPass).
    const bool depthColor = blendMode == 4;
    // The ink line writes its depth, as on the desktop: what is drawn after it, behind it,
    // stays behind it.
    const bool inkLine = backFaces && hullNormals;
    wgpu::BlendState blend;
    blend.color.operation = wgpu::BlendOperation::Add;
    blend.alpha.operation = wgpu::BlendOperation::Add;
    if (multiply)
    {
        blend.color.srcFactor = wgpu::BlendFactor::Zero;
        blend.color.dstFactor = wgpu::BlendFactor::Src;
        blend.alpha.srcFactor = wgpu::BlendFactor::Zero;
        blend.alpha.dstFactor = wgpu::BlendFactor::Src;
    }
    else if (subtract)
    {
        blend.color.operation = wgpu::BlendOperation::ReverseSubtract;
        blend.color.srcFactor = wgpu::BlendFactor::One;
        blend.color.dstFactor = wgpu::BlendFactor::One;
        blend.alpha.srcFactor = wgpu::BlendFactor::Zero;
        blend.alpha.dstFactor = wgpu::BlendFactor::One;
    }
    else if (blendMode == 1)
    {
        blend.color.srcFactor = wgpu::BlendFactor::One;
        blend.color.dstFactor = wgpu::BlendFactor::One;
        blend.alpha.srcFactor = wgpu::BlendFactor::One;
        blend.alpha.dstFactor = wgpu::BlendFactor::One;
    }
    else
    {
        blend.color.srcFactor = wgpu::BlendFactor::One;
        blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        blend.alpha.srcFactor = wgpu::BlendFactor::One;
        blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    }

    wgpu::ColorTargetState target;
    target.format = depthColor ? wgpu::TextureFormat::RG16Float : wgpu::TextureFormat::RGBA16Float;
    target.writeMask = wgpu::ColorWriteMask::All;
    if (!opaque && !depthColor)
    {
        target.blend = &blend;
    }
    if (multiply)
    {
        target.writeMask = static_cast<wgpu::ColorWriteMask>(
            static_cast<std::uint64_t>(wgpu::ColorWriteMask::Red) |
            static_cast<std::uint64_t>(wgpu::ColorWriteMask::Green) |
            static_cast<std::uint64_t>(wgpu::ColorWriteMask::Blue));
    }
    wgpu::FragmentState fragmentState;
    fragmentState.module = fragment;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::DepthStencilState depth;
    depth.format = wgpu::TextureFormat::Depth32Float;
    depth.depthWriteEnabled = (opaque || inkLine) ? wgpu::OptionalBool::True : wgpu::OptionalBool::False;
    depth.depthCompare = wgpu::CompareFunction::Greater;
    if (coplanar)
    {
        // Reverse Z: a positive bias is toward the camera. It covers a last-bit difference
        // between this vertex stage and the G-buffer one.
        depth.depthCompare = wgpu::CompareFunction::GreaterEqual;
        depth.depthBias = 4;
        depth.depthBiasSlopeScale = 1.f;
    }

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = vertex;
    pipeline.vertex.entryPoint = "main";
    // The ink line's normals on the slot after the skin's (mhMeshHullNormals: 0, x, y, z).
    wgpu::VertexAttribute hullAttribute;
    hullAttribute.format = wgpu::VertexFormat::Snorm8x4;
    hullAttribute.offset = 0;
    hullAttribute.shaderLocation = 8;
    wgpu::VertexBufferLayout allLayouts[3] = {layouts[0], layouts[1], {}};
    std::uint32_t bufferCount = skinned ? 2u : 1u;
    if (hullNormals)
    {
        wgpu::VertexBufferLayout& hullLayout = allLayouts[bufferCount];
        hullLayout.stepMode = wgpu::VertexStepMode::Vertex;
        hullLayout.arrayStride = 4;
        hullLayout.attributeCount = 1;
        hullLayout.attributes = &hullAttribute;
        ++bufferCount;
    }
    pipeline.vertex.bufferCount = bufferCount;
    pipeline.vertex.buffers = allLayouts;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    // The transparent draws go through vulkanClip and the vertex compile then negates clip
    // Y, so a mesh's own front faces wind the other way here: culling Back leaves its
    // back faces, which is what the ink line draws.
    pipeline.primitive.cullMode = backFaces ? kHullCull : wgpu::CullMode::None;
    if (coplanar && blendMode == 1)
    {
        // An overlay added over its own mesh (emissive, fresnel, highlight, dissolve edge)
        // draws the front faces only, as on Vulkan and OpenGL. A back face that lies on a
        // front one (a panel modelled with two sides) passes the coplanar test, and a rim
        // seen from behind is at its brightest: the whole panel would take the full colour.
        pipeline.primitive.cullMode = kHullCull == wgpu::CullMode::Back ? wgpu::CullMode::Front : wgpu::CullMode::Back;
    }
    if (depthColor && backFaces)
    {
        // Its vertex stage skips the flip of Y the others get (CMakeLists.txt), so the
        // faces wind the other way and the back faces are the ones culling Front leaves.
        pipeline.primitive.cullMode = kHullCull == wgpu::CullMode::Back ? wgpu::CullMode::Front : wgpu::CullMode::Back;
    }
    pipeline.depthStencil = &depth;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    wgpu::RenderPipeline created = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader(label) || !created)
    {
        return nullptr;
    }
    // Every fragment shader of these fogs its draw but three.
    if (fragment.Get() != m_distortionFrag.Get() && fragment.Get() != m_outlineFrag.Get() && fragment.Get() != m_hullDepthFrag.Get())
    {
        m_foggedPipelines.push_back(created.Get());
    }
    return created;
}

bool WebGpuRenderSystem::fogsItsDraw(const wgpu::RenderPipeline& pipeline) const
{
    for (WGPURenderPipeline fogged : m_foggedPipelines)
    {
        if (fogged == pipeline.Get())
        {
            return true;
        }
    }
    return false;
}

wgpu::RenderPipeline WebGpuRenderSystem::pipelineForTransparent(
    const char* shader,
    TransparentBlend blend,
    bool opaque,
    bool skinned) const
{
    if (skinned)
    {
        // Null when this shader has no skinned pipeline: the caller draws the bind mesh.
        const char* skinName = shader ? shader : "";
        if (opaque)
        {
            return nullptr;
        }
        if (skinName[0] == 0 || std::strcmp(skinName, "transparent") == 0)
        {
            if (blend == TransparentBlend::Emissive)
            {
                return m_emissiveSkinPipe;
            }
            if (blend == TransparentBlend::Alpha)
            {
                return m_transSkinPipe[0];
            }
            return blend == TransparentBlend::Additive ? m_transSkinPipe[1] : nullptr;
        }
        if (std::strcmp(skinName, "fresnel") == 0 || std::strcmp(skinName, "highlight") == 0)
        {
            return m_fresnelSkinPipe;
        }
        if (std::strcmp(skinName, "dissolve_edge") == 0)
        {
            return m_edgeSkinPipe;
        }
        if (std::strcmp(skinName, "ghost") == 0)
        {
            return m_ghostSkinPipe;
        }
        if (std::strcmp(skinName, "outline_mask") == 0)
        {
            return m_outlineSkinPipe;
        }
        if (std::strcmp(skinName, "outline_hull") == 0)
        {
            return m_hullSkinPipe;
        }
        return nullptr;
    }
    int mode = 0;
    if (opaque)
    {
        mode = 2;
    }
    else if (blend == TransparentBlend::Additive || blend == TransparentBlend::Emissive)
    {
        mode = 1;
    }
    else if (blend == TransparentBlend::Multiply)
    {
        mode = 3;
    }
    const char* name = shader ? shader : "";
    if (name[0] == '\0' || std::strcmp(name, "transparent") == 0)
    {
        // The emissive glow of a mesh sits on the surface the G-buffer already holds.
        if (blend == TransparentBlend::Emissive && !opaque && m_emissivePipe)
        {
            return m_emissivePipe;
        }
        return m_transPipe[mode];
    }
    if (std::strcmp(name, "sprite_fx") == 0)
    {
        return m_spritePipe[mode];
    }
    if (std::strcmp(name, "particle") == 0)
    {
        if (!opaque && blend == TransparentBlend::Subtract && m_subtractPipe)
        {
            return m_subtractPipe;
        }
        return m_particlePipe[mode];
    }
    if (std::strcmp(name, "particle_multiply") == 0)
    {
        return m_multiplyPipe;
    }
    // Null without the copy of the picture it bends: the draw is left out, as on a backend
    // whose copy failed, and not drawn as its distortion texture.
    if (std::strcmp(name, "particle_distortion") == 0)
    {
        return m_sceneGrabView ? m_distortionPipe[0] : nullptr;
    }
    if (std::strcmp(name, "particle_distortion_additive") == 0)
    {
        return m_sceneGrabView ? m_distortionPipe[1] : nullptr;
    }
    if (std::strcmp(name, "fresnel") == 0 || std::strcmp(name, "highlight") == 0)
    {
        return m_fresnelPipe;
    }
    if (std::strcmp(name, "dissolve_edge") == 0)
    {
        return m_edgePipe;
    }
    if (std::strcmp(name, "ghost") == 0)
    {
        return m_ghostPipe;
    }
    if (std::strcmp(name, "outline_mask") == 0)
    {
        return m_outlinePipe;
    }
    // Null without its shaders: the mesh then has no line, and is not drawn a second time
    // as a plain transparent surface.
    if (std::strcmp(name, "outline_hull") == 0)
    {
        return m_hullPipe;
    }
    return m_transPipe[mode];
}

void WebGpuRenderSystem::createTransparentPipelines()
{
    m_transVert = nullptr;
    m_transFrag = nullptr;
    m_spriteVert = nullptr;
    m_spriteFrag = nullptr;
    m_particleFrag = nullptr;
    m_multiplyFrag = nullptr;
    m_multiplyPipe = nullptr;
    m_effectVert = nullptr;
    m_fresnelFrag = nullptr;
    m_ghostFrag = nullptr;
    m_edgeFrag = nullptr;
    m_emissivePipe = nullptr;
    m_fresnelPipe = nullptr;
    m_ghostPipe = nullptr;
    m_edgePipe = nullptr;
    m_transSkinPipe[0] = nullptr;
    m_transSkinPipe[1] = nullptr;
    m_emissiveSkinPipe = nullptr;
    m_fresnelSkinPipe = nullptr;
    m_ghostSkinPipe = nullptr;
    m_edgeSkinPipe = nullptr;
    m_outlineItems.clear();
    m_foggedPipelines.clear();
    m_outlinePipe = nullptr;
    m_outlineSkinPipe = nullptr;
    m_outlineRingPipe = nullptr;
    m_outlineFrag = nullptr;
    m_outlineRingFrag = nullptr;
    m_outlineMaskView = nullptr;
    m_outlineMask = nullptr;
    m_effectSkinVert = nullptr;
    m_transSkinVert = nullptr;
    for (int blend = 0; blend < 4; ++blend)
    {
        m_transPipe[blend] = nullptr;
        m_spritePipe[blend] = nullptr;
        m_particlePipe[blend] = nullptr;
    }
    m_subtractPipe = nullptr;
    m_distortionPipe[0] = nullptr;
    m_distortionPipe[1] = nullptr;
    m_distortionFrag = nullptr;
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string transVert = readText(dir / "transparent_view.vert.wgsl");
    const std::string transFrag = readText(dir / "transparent_view.frag.wgsl");
    const std::string spriteVert = readText(dir / "sprite_fx_view.vert.wgsl");
    const std::string spriteFrag = readText(dir / "sprite_fx_view.frag.wgsl");
    const std::string particleFrag = readText(dir / "particle_view.frag.wgsl");
    const std::string multiplyFrag = readText(dir / "particle_multiply_view.frag.wgsl");
    const std::string distortionFrag = readText(dir / "particle_distortion_view.frag.wgsl");
    if (transVert.empty() || transFrag.empty() || spriteVert.empty() || spriteFrag.empty() || particleFrag.empty() ||
        multiplyFrag.empty())
    {
        logError("WebGPU transparent WGSL missing beside the DLL");
        return;
    }

    auto moduleFrom = [&](const std::string& code, const char* step) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        if (!acceptShader(step) || !module)
        {
            return wgpu::ShaderModule{};
        }
        return module;
    };

    m_transVert = moduleFrom(transVert, "transparent vertex");
    m_transFrag = moduleFrom(transFrag, "transparent fragment");
    m_spriteVert = moduleFrom(spriteVert, "sprite vertex");
    m_spriteFrag = moduleFrom(spriteFrag, "sprite fragment");
    m_particleFrag = moduleFrom(particleFrag, "particle fragment");
    m_multiplyFrag = moduleFrom(multiplyFrag, "multiply fragment");
    if (!m_transVert || !m_transFrag || !m_spriteVert || !m_spriteFrag || !m_particleFrag || !m_multiplyFrag)
    {
        return;
    }

    const char* labels[4] = {"alpha", "additive", "opaque", "multiply"};
    for (int blend = 0; blend < 4; ++blend)
    {
        m_transPipe[blend] = makeTransparentPipeline(m_transVert, m_transFrag, blend, labels[blend]);
        m_spritePipe[blend] = makeTransparentPipeline(m_spriteVert, m_spriteFrag, blend, labels[blend]);
        m_particlePipe[blend] = makeTransparentPipeline(m_spriteVert, m_particleFrag, blend, labels[blend]);
    }
    m_multiplyPipe = makeTransparentPipeline(m_spriteVert, m_multiplyFrag, 3, "particle multiply");
    m_subtractPipe = makeTransparentPipeline(m_spriteVert, m_particleFrag, 5, "particle subtract");
    // The heat haze, alpha and additive, on the particles' vertex stage.
    if (!distortionFrag.empty())
    {
        m_distortionFrag = moduleFrom(distortionFrag, "distortion fragment");
    }
    else
    {
        logError("WebGPU distortion WGSL missing beside the DLL; heat haze particles are left out");
    }
    if (m_distortionFrag)
    {
        m_distortionPipe[0] = makeTransparentPipeline(m_spriteVert, m_distortionFrag, 0, "distortion");
        m_distortionPipe[1] = makeTransparentPipeline(m_spriteVert, m_distortionFrag, 1, "distortion additive");
    }
    createEffectPipelines(dir);
}

void WebGpuRenderSystem::createEffectPipelines(const std::filesystem::path& dir)
{
    // A missing file leaves the pipelines null, and those passes draw nothing.
    auto moduleFrom = [&](const char* file, const char* step) {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU effect WGSL missing beside the DLL");
            return wgpu::ShaderModule{};
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        if (!acceptShader(step) || !module)
        {
            return wgpu::ShaderModule{};
        }
        return module;
    };
    m_effectVert = moduleFrom("effect_view.vert.wgsl", "effect vertex");
    m_fresnelFrag = moduleFrom("fresnel_view.frag.wgsl", "fresnel fragment");
    m_ghostFrag = moduleFrom("ghost_view.frag.wgsl", "ghost fragment");
    m_edgeFrag = moduleFrom("dissolve_edge_view.frag.wgsl", "dissolve edge fragment");
    m_emissivePipe = makeTransparentPipeline(m_transVert, m_transFrag, 1, "emissive", true);
    m_fresnelPipe = makeTransparentPipeline(m_effectVert, m_fresnelFrag, 1, "fresnel", true);
    m_edgePipe = makeTransparentPipeline(m_effectVert, m_edgeFrag, 1, "dissolve edge", true);
    m_ghostPipe = makeTransparentPipeline(m_effectVert, m_ghostFrag, 0, "ghost", true);
    m_effectSkinVert = moduleFrom("effect_skin_view.vert.wgsl", "effect skin vertex");
    m_transSkinVert = moduleFrom("transparent_skin_view.vert.wgsl", "transparent skin vertex");
    m_transSkinPipe[0] = makeTransparentPipeline(m_transSkinVert, m_transFrag, 0, "skin alpha", false, true);
    m_transSkinPipe[1] = makeTransparentPipeline(m_transSkinVert, m_transFrag, 1, "skin additive", false, true);
    m_emissiveSkinPipe = makeTransparentPipeline(m_transSkinVert, m_transFrag, 1, "skin emissive", true, true);
    m_fresnelSkinPipe = makeTransparentPipeline(m_effectSkinVert, m_fresnelFrag, 1, "skin fresnel", true, true);
    m_edgeSkinPipe = makeTransparentPipeline(m_effectSkinVert, m_edgeFrag, 1, "skin dissolve edge", true, true);
    m_ghostSkinPipe = makeTransparentPipeline(m_effectSkinVert, m_ghostFrag, 0, "skin ghost", true, true);
    m_outlineFrag = moduleFrom("outline_mask_view.frag.wgsl", "outline mask fragment");
    m_outlineRingFrag = moduleFrom("outline_ring_view.frag.wgsl", "outline ring fragment");
    m_outlinePipe = makeTransparentPipeline(m_effectVert, m_outlineFrag, 2, "outline mask", true);
    m_outlineSkinPipe = makeTransparentPipeline(m_effectSkinVert, m_outlineFrag, 2, "skin outline mask", true, true);
    // The ink line: alpha blend, its fragments are opaque, and back faces only.
    m_hullVert = moduleFrom("outline_hull_view.vert.wgsl", "ink line vertex");
    m_hullSkinVert = moduleFrom("outline_hull_skin_view.vert.wgsl", "ink line skin vertex");
    m_hullFrag = moduleFrom("outline_hull_view.frag.wgsl", "ink line fragment");
    m_hullPipe = makeTransparentPipeline(m_hullVert, m_hullFrag, 0, "ink line", false, false, true, true);
    m_hullSkinPipe = makeTransparentPipeline(m_hullSkinVert, m_hullFrag, 0, "skin ink line", false, true, true, true);
    // And its depth for the depth of field. Without these the line blurs as what is behind it.
    m_hullDepthVert = moduleFrom("outline_hull_depth_view.vert.wgsl", "ink line depth vertex");
    m_hullDepthSkinVert = moduleFrom("outline_hull_depth_skin_view.vert.wgsl", "ink line depth skin vertex");
    m_hullDepthFrag = moduleFrom("outline_hull_depth_view.frag.wgsl", "ink line depth fragment");
    m_hullDepthPipe =
        makeTransparentPipeline(m_hullDepthVert, m_hullDepthFrag, 4, "ink line depth", false, false, true, true);
    m_hullDepthSkinPipe =
        makeTransparentPipeline(m_hullDepthSkinVert, m_hullDepthFrag, 4, "skin ink line depth", false, true, true, true);
}

wgpu::Buffer WebGpuRenderSystem::makeSkinPalette(const Matrix4* skinPalette, std::uint32_t skinCount)
{
    SkinPaletteBlock block;
    fillSkinPaletteBlock(block, skinPalette, skinCount > kMaxSkinBones ? kMaxSkinBones : skinCount);
    wgpu::BufferDescriptor desc;
    desc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    desc.size = sizeof(block);
    wgpu::Buffer buffer = frameUniform(desc.size);
    if (buffer)
    {
        m_queue.WriteBuffer(buffer, 0, &block, sizeof(block));
    }
    return buffer;
}

void WebGpuRenderSystem::queueOutline(
    const Mesh& mesh,
    const MeshDrawPlan& plan,
    const MeshDrawInput& input,
    const Matrix4* skinPalette,
    std::uint32_t skinCount)
{
    // The mask draw goes through the transparent queue code, then moves to its own list.
    const float color[4] = {plan.outlineColor.x, plan.outlineColor.y, plan.outlineColor.z, 1.f};
    MeshLodDraw whole;
    whole.indexOffset = input.indexOffset;
    whole.indexCount = input.indexCount;
    const int spans = plan.spanCount > 0 ? plan.spanCount : 1;
    for (int i = 0; i < spans; ++i)
    {
        const MeshLodDraw& span = plan.spanCount > 0 ? plan.spans[i] : whole;
        if (span.indexCount == 0)
        {
            continue;
        }
        queueTransparent(
            mesh, whiteTexture(), input.world, span.indexOffset, span.indexCount, TransparentBlend::Alpha, color,
            "outline_mask", plan.solidAmount, plan.solidStyle, false, skinPalette, skinCount);
        if (m_transparentPending && !m_transparent.empty())
        {
            m_outlineItems.push_back(m_transparent.back());
            m_transparent.pop_back();
        }
        m_transparentPending = false;
    }
}

bool WebGpuRenderSystem::ensureOutlineTargets()
{
    if (m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return false;
    }
    const auto width = static_cast<std::uint32_t>(m_renderWidth);
    const auto height = static_cast<std::uint32_t>(m_renderHeight);
    if (!m_outlineMaskView || m_outlineW != width || m_outlineH != height)
    {
        m_outlineMaskView = nullptr;
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {width, height, 1};
        desc.format = wgpu::TextureFormat::RGBA16Float;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_outlineMask = m_device.CreateTexture(&desc);
        if (!acceptShader("outline mask") || !m_outlineMask)
        {
            m_outlineMask = nullptr;
            return false;
        }
        m_outlineMaskView = m_outlineMask.CreateView();
        m_outlineW = width;
        m_outlineH = height;
    }
    if (!m_outlineRingPipe && m_tonemapVert && m_outlineRingFrag)
    {
        // Premultiplied: the ring shader writes color * hit and hit.
        wgpu::BlendState blend;
        blend.color.operation = wgpu::BlendOperation::Add;
        blend.color.srcFactor = wgpu::BlendFactor::One;
        blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        blend.alpha.operation = wgpu::BlendOperation::Add;
        blend.alpha.srcFactor = wgpu::BlendFactor::One;
        blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        wgpu::ColorTargetState target;
        target.format = wgpu::TextureFormat::RGBA8Unorm;
        target.blend = &blend;
        wgpu::FragmentState fragmentState;
        fragmentState.module = m_outlineRingFrag;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_tonemapVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_outlineRingPipe = m_device.CreateRenderPipeline(&pipeline);
        if (!acceptShader("outline ring pipeline"))
        {
            m_outlineRingPipe = nullptr;
        }
    }
    return m_outlineMaskView && m_outlineRingPipe;
}

void WebGpuRenderSystem::outlinePass(wgpu::CommandEncoder& encoder)
{
    // After the tonemap: the mask of the outlined meshes against the scene depth, then a
    // two-pixel ring around it on the finished picture.
    const bool virtualOutline = m_virtualDrawn && m_virtualDraw.outlines && m_virtualMaskPipeline;
    if (m_outlineItems.empty() && !virtualOutline)
    {
        return;
    }
    if (!ensureOutlineTargets() || !m_offscreenView)
    {
        m_outlineItems.clear();
        return;
    }
    wgpu::TextureView depthAttachment = m_depthView;
    if (mirrorTransparentDepth(encoder))
    {
        depthAttachment = m_depthMirrorView;
    }
    {
        wgpu::RenderPassColorAttachment color;
        color.view = m_outlineMaskView;
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
        wgpu::RenderPassDepthStencilAttachment depth;
        depth.view = depthAttachment;
        depth.depthLoadOp = wgpu::LoadOp::Load;
        depth.depthStoreOp = wgpu::StoreOp::Store;
        depth.depthClearValue = 0.f;
        depth.depthReadOnly = false;
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &color;
        pass.depthStencilAttachment = &depth;
        wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
        for (const TransparentItem& draw : m_outlineItems)
        {
            if (!draw.pipeline || !draw.blockGroup || draw.indexCount == 0)
            {
                continue;
            }
            renderPass.SetPipeline(draw.pipeline);
            renderPass.SetBindGroup(0, draw.blockGroup);
            renderPass.SetVertexBuffer(0, draw.vertices);
            if (draw.skin)
            {
                renderPass.SetVertexBuffer(1, draw.skin);
            }
            renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
            renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
            recordDraw(DrawBucket::Pass, draw.indexCount);
        }
        if (virtualOutline)
        {
            drawVirtualOverlay(renderPass, true);
        }
        renderPass.End();
    }
    m_outlineItems.clear();

    wgpu::BindGroupEntry entry;
    entry.binding = 0;
    entry.textureView = m_outlineMaskView;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_outlineRingPipe, 0);
    groupDesc.entryCount = 1;
    groupDesc.entries = &entry;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!acceptFrameObject("outline ring bind") || !group)
    {
        return;
    }
    wgpu::RenderPassColorAttachment color;
    color.view = m_offscreenView;
    color.loadOp = wgpu::LoadOp::Load;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    renderPass.SetPipeline(m_outlineRingPipe);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
}

void WebGpuRenderSystem::queueTransparent(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    TransparentBlend blend,
    const float* color,
    const char* shader,
    float dissolve,
    float dissolveStyle,
    bool opaque,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool halfRes)
{
    m_transparentPending = false;
    if (!m_frameOpen || indexCount == 0 || !texture || !texture->gpu())
    {
        return;
    }
    // Out of the camera's view: not queued, like an opaque mesh. A posed mesh is kept: its
    // box is the bind pose's.
    if (m_hasFrustum && !(skinPalette && skinCount > 0))
    {
        const Aabb& local = mesh.bounds();
        if (!local.empty && !frustumContains(m_frustum, transformAabb(world, local)))
        {
            recordFrustumCull();
            return;
        }
    }
    // A posed mesh takes the skinned pipeline when this shader has one.
    wgpu::Buffer skin;
    wgpu::RenderPipeline pipeline;
    if (skinPalette && skinCount > 0 && ensureSkinBuffer(mesh, skin))
    {
        pipeline = pipelineForTransparent(shader, blend, opaque, true);
    }
    const bool skinned = pipeline != nullptr;
    if (!skinned)
    {
        pipeline = pipelineForTransparent(shader, blend, opaque);
    }
    if (!pipeline)
    {
        return;
    }
    auto* gpu = static_cast<WebGpuTexture*>(texture->gpu());
    if (!gpu->view())
    {
        return;
    }
    wgpu::Buffer vertices;
    wgpu::Buffer indices;
    std::uint32_t stored = 0;
    if (!meshBuffers(mesh, vertices, indices, stored) || indexOffset > stored || indexCount > stored - indexOffset)
    {
        return;
    }
    const wgpu::Sampler sampler = samplerFor(gpu->sampler());
    if (!sampler)
    {
        return;
    }

    TransparentBlock block{};
    // The light pass reads the G-buffer with Y flipped, so the lit picture is the
    // Vulkan clip. screenClip would put fog and particles on the other side of it.
    // Dawn has no extra flip, and there vulkanClip is screenClip.
    const Matrix4 mvp = vulkanClip(m_projection) * m_view * world;
    std::memcpy(block.mvp, mvp.m, sizeof(block.mvp));
    std::memcpy(block.model, world.m, sizeof(block.model));
    block.color[0] = color ? color[0] : 1.f;
    block.color[1] = color ? color[1] : 1.f;
    block.color[2] = color ? color[2] : 1.f;
    block.color[3] = color ? color[3] : 1.f;
    if (m_renderWidth > 0 && m_renderHeight > 0)
    {
        block.invResolution[0] = 1.f / static_cast<float>(m_renderWidth);
        block.invResolution[1] = 1.f / static_cast<float>(m_renderHeight);
    }
    block.pad[0] = time();
    block.pad[1] =
        (!opaque && shader && std::strcmp(shader, "sprite_fx") == 0 && blend == TransparentBlend::Multiply) ? 1.f : 0.f;
    if (shader && std::strcmp(shader, "outline_hull") == 0)
    {
        // The ink line reads the projection's vertical scale here (outline_hull.glsl).
        block.pad[1] = m_projection.m[5];
    }
    block.camera[0] = m_cameraPos.x;
    block.camera[1] = m_cameraPos.y;
    block.camera[2] = m_cameraPos.z;
    block.camera[3] = 1.f;
    block.dissolve = dissolve;
    block.dissolveStyle = dissolveStyle;
    Aabb meshBounds;
    mhMeshBounds(&mesh, &meshBounds);
    dissolveSweepBounds(meshBounds, block.sweepMinY, block.sweepHeight);
    std::memcpy(block.fog, m_frameFog.v, sizeof(block.fog));
    block.fogBlend[0] = static_cast<float>(fogBlendCode(opaque, blend, shader));
    if (dissolve > 0.f && shader && std::strcmp(shader, "particle") == 0)
    {
        // Soft particles: a card's dissolve amount is its fade distance. The matrix is the
        // one the decals go back to the world with, from the same depth colour.
        const Matrix4 invViewProj = (vulkanClip(m_projection) * m_view).inverse();
        std::memcpy(block.invViewProj, invViewProj.m, sizeof(block.invViewProj));
    }
    // A pass drawn once per LOD span (highlight, dissolve edge) keeps the pixels its span's
    // G-buffer draw kept while two spans cross-fade. Vulkan and OpenGL get that from a depth
    // test for equality; here the coplanar bias lets both spans' passes through on every
    // pixel, so the pass dithers by its span's fade as the G-buffer draw does.
    if (m_overlayPlan && shader && (std::strcmp(shader, "highlight") == 0 || std::strcmp(shader, "dissolve_edge") == 0))
    {
        for (int i = 0; i < m_overlayPlan->spanCount; ++i)
        {
            const MeshLodDraw& span = m_overlayPlan->spans[i];
            if (span.indexOffset == indexOffset && span.indexCount == indexCount)
            {
                block.fogBlend[1] = span.fade;
                block.fogBlend[2] = span.invert;
                break;
            }
        }
    }

    wgpu::BufferDescriptor uniformDesc;
    uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    uniformDesc.size = sizeof(block);
    wgpu::Buffer uniform = frameUniform(uniformDesc.size);
    if (uniform)
    {
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
    }
    wgpu::Buffer palette;
    if (skinned)
    {
        palette = makeSkinPalette(skinPalette, skinCount);
    }
    // The block, a posed mesh's palette, and the fog's own picture for the shaders that fog
    // their draw (transparent_block.glsl, binding 6).
    const bool fogged = fogsItsDraw(pipeline);
    const wgpu::TextureView fogPicture = fogged ? fogPictureView() : wgpu::TextureView();
    if (fogged && !fogPicture)
    {
        return;
    }
    wgpu::BindGroupEntry blockEntries[3];
    blockEntries[0].binding = 0;
    blockEntries[0].buffer = uniform;
    blockEntries[0].offset = 0;
    blockEntries[0].size = sizeof(block);
    std::uint32_t blockEntryCount = 1;
    if (skinned)
    {
        blockEntries[blockEntryCount].binding = 1;
        blockEntries[blockEntryCount].buffer = palette;
        blockEntries[blockEntryCount].offset = 0;
        blockEntries[blockEntryCount].size = sizeof(SkinPaletteBlock);
        ++blockEntryCount;
    }
    // What the ink line's depth pipeline takes: it fogs nothing.
    const std::uint32_t plainEntryCount = blockEntryCount;
    if (fogged)
    {
        blockEntries[blockEntryCount].binding = 6;
        blockEntries[blockEntryCount].textureView = fogPicture;
        ++blockEntryCount;
    }
    wgpu::BindGroupDescriptor blockDesc;
    blockDesc.layout = layoutOf(pipeline, 0);
    blockDesc.entryCount = blockEntryCount;
    blockDesc.entries = blockEntries;
    wgpu::BindGroup blockGroup =
        (uniform && (!skinned || palette)) ? cachedGroup(blockDesc) : nullptr;

    // The rim and fringe shaders read no texture, so their pipeline has no group 1.
    const bool textured = pipeline.Get() != m_fresnelPipe.Get() && pipeline.Get() != m_edgePipe.Get() &&
        pipeline.Get() != m_fresnelSkinPipe.Get() && pipeline.Get() != m_edgeSkinPipe.Get() &&
        pipeline.Get() != m_outlinePipe.Get() && pipeline.Get() != m_outlineSkinPipe.Get();
    // What a card's second texture binding holds until a tag gives it one: the white.
    wgpu::TextureView secondView;
    wgpu::Sampler secondSampler;
    if (Texture* white = whiteTexture())
    {
        if (auto* whiteGpu = static_cast<WebGpuTexture*>(white->gpu()))
        {
            secondView = whiteGpu->view();
            secondSampler = samplerFor(whiteGpu->sampler());
        }
    }
    wgpu::BindGroupEntry textureEntries[4];
    textureEntries[0].binding = 0;
    textureEntries[0].textureView = gpu->view();
    textureEntries[1].binding = 1;
    textureEntries[1].sampler = sampler;
    wgpu::BindGroupDescriptor textureDesc;
    textureDesc.entryCount = 2;
    textureDesc.entries = textureEntries;
    // The heat haze also reads the copy of the lit picture (particle_distortion_view.frag).
    if (pipeline.Get() == m_distortionPipe[0].Get() || pipeline.Get() == m_distortionPipe[1].Get())
    {
        textureEntries[2].binding = 2;
        textureEntries[2].textureView = m_sceneGrabView;
        textureEntries[3].binding = 3;
        textureEntries[3].sampler = m_linearSampler;
        textureDesc.entryCount = 4;
    }
    // A particle card reads the G-buffer's depth colour by the pixel, with no sampler, to
    // fade where it nears the scene (particle_view.frag).
    bool particleCard = false;
    for (const wgpu::RenderPipeline& candidate : m_particlePipe)
    {
        particleCard = particleCard || (candidate && pipeline.Get() == candidate.Get());
    }
    particleCard = particleCard || (m_subtractPipe && pipeline.Get() == m_subtractPipe.Get());
    if (particleCard && (!m_depthColorView || !secondView || !secondSampler))
    {
        return;
    }
    wgpu::BindGroup textureGroup;
    if (particleCard)
    {
        textureGroup = particleTextureGroup(pipeline, gpu->view(), sampler, secondView, secondSampler);
    }
    else if (textured)
    {
        textureDesc.layout = layoutOf(pipeline, 1);
        textureGroup = cachedGroup(textureDesc);
    }
    if (!acceptFrameObject("transparent bind") || !uniform || !blockGroup || (textured && !textureGroup))
    {
        return;
    }
    // The ink line's pipelines read its normals on one more slot: without them, no line.
    wgpu::Buffer hull;
    const bool inkLine = pipeline.Get() == m_hullPipe.Get() || pipeline.Get() == m_hullSkinPipe.Get();
    if (inkLine && !ensureHullBuffer(mesh, hull))
    {
        return;
    }
    // The line's depth goes on into the G-buffer's depth colour, with the same block.
    wgpu::RenderPipeline depthPipeline;
    wgpu::BindGroup depthGroup;
    if (inkLine)
    {
        depthPipeline = skinned ? m_hullDepthSkinPipe : m_hullDepthPipe;
        if (depthPipeline)
        {
            blockDesc.layout = layoutOf(depthPipeline, 0);
            blockDesc.entryCount = plainEntryCount;
            depthGroup = cachedGroup(blockDesc);
            if (!acceptFrameObject("ink line depth bind") || !depthGroup)
            {
                depthPipeline = nullptr;
                depthGroup = nullptr;
            }
        }
    }

    TransparentItem draw;
    draw.hull = hull;
    draw.depthPipeline = depthPipeline;
    draw.depthGroup = depthGroup;
    draw.vertices = vertices;
    draw.indices = indices;
    draw.uniform = uniform;
    draw.blockGroup = blockGroup;
    draw.textureGroup = textureGroup;
    draw.pipeline = pipeline;
    if (skinned)
    {
        draw.skin = skin;
        draw.skinPalette = palette;
    }
    draw.indexCount = indexCount;
    draw.firstIndex = indexOffset;
    draw.world = world;
    draw.block = block;
    draw.shader = shader ? shader : "";
    draw.blend = blend;
    draw.opaque = opaque;
    if (m_overlayMotionObject && draw.shader == "outline_hull")
    {
        draw.motionObject = m_overlayMotionObject;
        draw.motionSlot = m_overlayMotionSlot;
    }
    // A forward or skinned draw stays full resolution, as on the desktop.
    draw.halfRes = halfRes && !opaque && !skinned;
    draw.albedoView = gpu->view();
    draw.albedoSampler = sampler;
    draw.secondView = secondView;
    draw.secondSampler = secondSampler;
    m_transparent.push_back(draw);
    m_transparentPending = true;
}

wgpu::BindGroup WebGpuRenderSystem::particleTextureGroup(
    const wgpu::RenderPipeline& pipeline,
    const wgpu::TextureView& albedo,
    const wgpu::Sampler& albedoSampler,
    const wgpu::TextureView& second,
    const wgpu::Sampler& secondSampler)
{
    wgpu::BindGroupEntry entries[5];
    entries[0].binding = 0;
    entries[0].textureView = albedo;
    entries[1].binding = 1;
    entries[1].sampler = albedoSampler;
    entries[2].binding = 2;
    entries[2].textureView = m_depthColorView;
    entries[3].binding = 3;
    entries[3].textureView = second;
    entries[4].binding = 4;
    entries[4].sampler = secondSampler;
    wgpu::BindGroupDescriptor desc;
    desc.layout = layoutOf(pipeline, 1);
    desc.entryCount = 5;
    desc.entries = entries;
    return cachedGroup(desc);
}

wgpu::BindGroup WebGpuRenderSystem::makeSurfaceBindGroup(
    const wgpu::RenderPipeline& pipeline,
    const MaterialDrawInfo& surface)
{
    if (!pipeline)
    {
        return nullptr;
    }
    // A missing map binds the 1x1 white. The shader multiplies it by the scalar, or skips
    // the normal map, so white is the neutral value for every slot.
    // The fifth is the face mask (FaceShade.h), whose red channel the shader multiplies the
    // face shade by.
    Texture* slots[5] = {surface.albedo, surface.normal, surface.metallicMap, surface.roughnessMap, surface.faceMask};
    wgpu::BindGroupEntry entries[10];
    for (int i = 0; i < 5; ++i)
    {
        Texture* texture = (slots[i] && slots[i]->gpu()) ? slots[i] : whiteTexture();
        if (!texture || !texture->gpu())
        {
            return nullptr;
        }
        auto* gpu = static_cast<WebGpuTexture*>(texture->gpu());
        const wgpu::TextureView view = gpu->view();
        const wgpu::Sampler sampler = samplerFor(gpu->sampler());
        if (!view || !sampler)
        {
            return nullptr;
        }
        // gbuffer_cube.frag declares the maps two bindings apart: texture, then its sampler.
        entries[i * 2].binding = static_cast<std::uint32_t>(i * 2);
        entries[i * 2].textureView = view;
        entries[i * 2 + 1].binding = static_cast<std::uint32_t>(i * 2 + 1);
        entries[i * 2 + 1].sampler = sampler;
    }
    wgpu::BindGroupDescriptor desc;
    desc.layout = layoutOf(pipeline, 1);
    desc.entryCount = 10;
    desc.entries = entries;
    return cachedGroup(desc);
}

bool WebGpuRenderSystem::mirrorTransparentDepth(wgpu::CommandEncoder& encoder)
{
    if (!m_depthMirrorView || !m_depthView || !m_depthMirrorPipeline)
    {
        return false;
    }
    wgpu::BindGroupEntry entry;
    entry.binding = 0;
    entry.textureView = m_depthView;
    wgpu::BindGroupDescriptor groupDesc;
    groupDesc.layout = layoutOf(m_depthMirrorPipeline, 0);
    groupDesc.entryCount = 1;
    groupDesc.entries = &entry;
    wgpu::BindGroup group = cachedGroup(groupDesc);
    if (!group)
    {
        if (!m_depthMirrorLogged)
        {
            m_depthMirrorLogged = true;
            logError("WebGPU depth mirror bind failed");
        }
        return false;
    }

    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view = m_depthMirrorView;
    depth.depthLoadOp = wgpu::LoadOp::Clear;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    depth.depthClearValue = sceneClearDepth(drawToFarPlane());
    depth.depthReadOnly = false;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 0;
    pass.depthStencilAttachment = &depth;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    renderPass.SetPipeline(m_depthMirrorPipeline);
    renderPass.SetBindGroup(0, group);
    renderPass.Draw(3);
    recordPassDraw();
    renderPass.End();
    return true;
}

namespace
{

// The Fog block of the fog shaders (std140: three mat4, four vec4). The column pass and the
// layers each get their own copy in one buffer, 256 bytes apart (the uniform offset alignment).
struct FogUniform
{
    float model[16];
    float viewProj[16];
    float invViewProj[16];
    float extents[4];
    float noise[4];
    float field[4];
    float color[4];
};
static_assert(sizeof(FogUniform) == 256, "FogUniform must match the fog shaders' Fog block");
constexpr std::uint64_t kFogUniformStride = 256;
constexpr int kFogGridCells = 64;
// Fogs that stopped drawing for this many frames drop their textures.
constexpr std::uint64_t kFogForgetFrames = 120;

wgpu::BlendState premultipliedBlend()
{
    wgpu::BlendState blend;
    blend.color.operation = wgpu::BlendOperation::Add;
    blend.color.srcFactor = wgpu::BlendFactor::One;
    blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    blend.alpha.operation = wgpu::BlendOperation::Add;
    blend.alpha.srcFactor = wgpu::BlendFactor::One;
    blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    return blend;
}

} // namespace

void WebGpuRenderSystem::drawReactiveFog(const ReactiveFogDraw& fog)
{
    if (!m_fogLayerPipeline || !m_device || !fog.world || !fog.fieldTexels || fog.fieldWidth < 2 ||
        fog.fieldHeight < 2 || fog.layerCount < 1)
    {
        return;
    }
    Matrix4 world;
    std::copy(fog.world, fog.world + 16, world.m);
    if (m_hasFrustum)
    {
        Aabb local;
        local.min = {-fog.extents[0], -fog.extents[1], -fog.extents[2]};
        local.max = {fog.extents[0], fog.extents[1] + fog.fogHeight, fog.extents[2]};
        local.empty = false;
        if (!frustumContains(m_frustum, transformAabb(world, local)))
        {
            return;
        }
    }

    FogResource& res = m_fogs[fog.fogId];
    if (res.fieldWidth != fog.fieldWidth || res.fieldHeight != fog.fieldHeight)
    {
        // The queue orders this after the work still reading the old textures.
        res = FogResource{};
        wgpu::TextureDescriptor desc;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        desc.size = {static_cast<std::uint32_t>(fog.fieldWidth), static_cast<std::uint32_t>(fog.fieldHeight), 1};
        desc.format = wgpu::TextureFormat::RGBA8Unorm;
        desc.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
        res.field = m_device.CreateTexture(&desc);
        // Twice the field resolution: the noise and shadows are finer than the simulation.
        res.columnWidth = std::clamp(fog.fieldWidth * 2, 32, 512);
        res.columnHeight = std::clamp(fog.fieldHeight * 2, 32, 512);
        desc.size = {static_cast<std::uint32_t>(res.columnWidth), static_cast<std::uint32_t>(res.columnHeight), 1};
        desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        desc.format = wgpu::TextureFormat::RGBA16Float;
        res.columnLight = m_device.CreateTexture(&desc);
        desc.format = wgpu::TextureFormat::R8Unorm;
        res.columnOpacity = m_device.CreateTexture(&desc);
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = kFogUniformStride * 2;
        res.uniform = m_device.CreateBuffer(&uniformDesc);
        if (!res.field || !res.columnLight || !res.columnOpacity || !res.uniform)
        {
            m_fogs.erase(fog.fogId);
            return;
        }
        res.fieldView = res.field.CreateView();
        res.columnLightView = res.columnLight.CreateView();
        res.columnOpacityView = res.columnOpacity.CreateView();
        res.fieldWidth = fog.fieldWidth;
        res.fieldHeight = fog.fieldHeight;
    }
    if (!res.written || res.version != fog.fieldVersion)
    {
        const std::uint32_t rowBytes = static_cast<std::uint32_t>(fog.fieldWidth) * 4u;
        const std::uint32_t bytesPerRow = (rowBytes + 255u) & ~255u;
        m_fogUpload.resize(static_cast<std::size_t>(bytesPerRow) * static_cast<std::size_t>(fog.fieldHeight));
        for (int y = 0; y < fog.fieldHeight; ++y)
        {
            std::memcpy(
                m_fogUpload.data() + static_cast<std::size_t>(y) * bytesPerRow,
                fog.fieldTexels + static_cast<std::size_t>(y) * rowBytes,
                rowBytes);
        }
        wgpu::TexelCopyTextureInfo dest;
        dest.texture = res.field;
        dest.aspect = wgpu::TextureAspect::All;
        wgpu::TexelCopyBufferLayout layout;
        layout.bytesPerRow = bytesPerRow;
        layout.rowsPerImage = static_cast<std::uint32_t>(fog.fieldHeight);
        const wgpu::Extent3D size = {
            static_cast<std::uint32_t>(fog.fieldWidth), static_cast<std::uint32_t>(fog.fieldHeight), 1};
        m_queue.WriteTexture(&dest, m_fogUpload.data(), m_fogUpload.size(), &layout, &size);
        res.version = fog.fieldVersion;
        res.written = true;
    }
    res.lastFrame = m_fogFrame;
    FogQueued queued;
    queued.params = fog;
    queued.params.world = nullptr;
    queued.params.fieldTexels = nullptr;
    queued.world = world;
    queued.fogId = fog.fogId;
    m_fogDraws.push_back(queued);
}

void WebGpuRenderSystem::createFogPipelines()
{
    m_fogColumnPipeline = nullptr;
    m_fogLayerPipeline = nullptr;
    m_fogCompositePipeline = nullptr;
    if (!m_device || !m_lightVert)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string columnCode = readText(dir / "reactive_fog_column_view.frag.wgsl");
    const std::string layerVertCode = readText(dir / "reactive_fog_view.vert.wgsl");
    const std::string layerFragCode = readText(dir / "reactive_fog_view.frag.wgsl");
    const std::string compositeCode = readText(dir / "reactive_fog_composite_view.frag.wgsl");
    if (columnCode.empty() || layerVertCode.empty() || layerFragCode.empty() || compositeCode.empty())
    {
        logError("WebGPU reactive fog WGSL missing beside the DLL; fog volumes will not draw");
        return;
    }
    auto moduleFrom = [&](const std::string& code, const char* label) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(label) ? module : wgpu::ShaderModule{};
    };
    const wgpu::ShaderModule column = moduleFrom(columnCode, "fog column");
    const wgpu::ShaderModule layerVert = moduleFrom(layerVertCode, "fog layer vertex");
    const wgpu::ShaderModule layerFrag = moduleFrom(layerFragCode, "fog layer fragment");
    const wgpu::ShaderModule composite = moduleFrom(compositeCode, "fog composite");
    if (!column || !layerVert || !layerFrag || !composite)
    {
        return;
    }

    // Explicit layouts: the bindings are fixed in the shaders (separate textures and samplers),
    // so one scene group serves the column pass and the layers.
    auto uniformEntry = [](std::uint32_t binding, wgpu::ShaderStage visibility, std::uint64_t size) {
        wgpu::BindGroupLayoutEntry entry;
        entry.binding = binding;
        entry.visibility = visibility;
        entry.buffer.type = wgpu::BufferBindingType::Uniform;
        entry.buffer.minBindingSize = size;
        return entry;
    };
    auto textureEntry = [](std::uint32_t binding, wgpu::ShaderStage visibility, wgpu::TextureSampleType type,
                           wgpu::TextureViewDimension dimension) {
        wgpu::BindGroupLayoutEntry entry;
        entry.binding = binding;
        entry.visibility = visibility;
        entry.texture.sampleType = type;
        entry.texture.viewDimension = dimension;
        return entry;
    };
    auto samplerEntry = [](std::uint32_t binding, wgpu::ShaderStage visibility, wgpu::SamplerBindingType type) {
        wgpu::BindGroupLayoutEntry entry;
        entry.binding = binding;
        entry.visibility = visibility;
        entry.sampler.type = type;
        return entry;
    };
    auto makeLayout = [&](const wgpu::BindGroupLayoutEntry* entries, std::size_t count) {
        wgpu::BindGroupLayoutDescriptor desc;
        desc.entryCount = count;
        desc.entries = entries;
        return m_device.CreateBindGroupLayout(&desc);
    };
    const wgpu::ShaderStage fragment = wgpu::ShaderStage::Fragment;
    const wgpu::ShaderStage both = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
    // The scene frame of scene_light_frame.glsl's separate objects: the frame block, the depth
    // colour, the shadow atlas, a nearest sampler, and the atlas's compare sampler.
    const wgpu::BindGroupLayoutEntry scene[] = {
        uniformEntry(0, fragment, 0),
        textureEntry(1, fragment, wgpu::TextureSampleType::UnfilterableFloat, wgpu::TextureViewDimension::e2D),
        textureEntry(kSeparateAtlasBinding, fragment, wgpu::TextureSampleType::Depth, wgpu::TextureViewDimension::e2D),
        samplerEntry(3, fragment, wgpu::SamplerBindingType::NonFiltering),
        samplerEntry(kSeparateCompareBinding, fragment, wgpu::SamplerBindingType::Comparison)};
    const wgpu::BindGroupLayoutEntry columnEntries[] = {
        uniformEntry(0, fragment, sizeof(FogUniform)),
        textureEntry(1, fragment, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e2D),
        samplerEntry(4, fragment, wgpu::SamplerBindingType::Filtering)};
    const wgpu::BindGroupLayoutEntry layerEntries[] = {
        uniformEntry(0, both, sizeof(FogUniform)),
        textureEntry(1, both, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e2D),
        textureEntry(2, fragment, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e2D),
        textureEntry(3, fragment, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e2D),
        samplerEntry(4, both, wgpu::SamplerBindingType::Filtering)};
    const wgpu::BindGroupLayoutEntry compositeEntries[] = {
        textureEntry(0, fragment, wgpu::TextureSampleType::Float, wgpu::TextureViewDimension::e2D),
        samplerEntry(1, fragment, wgpu::SamplerBindingType::Filtering)};
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_fogSceneLayout = makeLayout(scene, 5);
    m_fogColumnLayout = makeLayout(columnEntries, 3);
    m_fogLayerLayout = makeLayout(layerEntries, 5);
    m_fogCompositeLayout = makeLayout(compositeEntries, 2);
    if (!acceptShader("fog bind layouts"))
    {
        return;
    }
    auto pipelineLayout = [&](std::initializer_list<wgpu::BindGroupLayout> groups) {
        std::vector<wgpu::BindGroupLayout> list(groups);
        wgpu::PipelineLayoutDescriptor desc;
        desc.bindGroupLayoutCount = list.size();
        desc.bindGroupLayouts = list.data();
        return m_device.CreatePipelineLayout(&desc);
    };

    // Column pass: the scene frame and the field in, light + height and opacity out.
    {
        wgpu::ColorTargetState targets[2];
        targets[0].format = wgpu::TextureFormat::RGBA16Float;
        targets[1].format = wgpu::TextureFormat::R8Unorm;
        wgpu::FragmentState fragmentState;
        fragmentState.module = column;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 2;
        fragmentState.targets = targets;
        wgpu::RenderPipelineDescriptor desc;
        desc.layout = pipelineLayout({m_fogSceneLayout, m_fogColumnLayout});
        desc.vertex.module = m_lightVert;
        desc.vertex.entryPoint = "main";
        desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        desc.primitive.cullMode = wgpu::CullMode::None;
        desc.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_fogColumnPipeline = m_device.CreateRenderPipeline(&desc);
        if (!acceptShader("fog column pipeline"))
        {
            m_fogColumnPipeline = nullptr;
            return;
        }
    }
    // Layers: the grid, instanced once per layer, premultiplied into the half-res target.
    {
        wgpu::VertexAttribute attribute;
        attribute.format = wgpu::VertexFormat::Float32x2;
        attribute.offset = 0;
        attribute.shaderLocation = 0;
        wgpu::VertexBufferLayout buffer;
        buffer.arrayStride = sizeof(float) * 2;
        buffer.stepMode = wgpu::VertexStepMode::Vertex;
        buffer.attributeCount = 1;
        buffer.attributes = &attribute;
        const wgpu::BlendState blend = premultipliedBlend();
        wgpu::ColorTargetState target;
        target.format = wgpu::TextureFormat::RGBA16Float;
        target.blend = &blend;
        wgpu::FragmentState fragmentState;
        fragmentState.module = layerFrag;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        wgpu::RenderPipelineDescriptor desc;
        desc.layout = pipelineLayout({m_fogSceneLayout, m_fogLayerLayout});
        desc.vertex.module = layerVert;
        desc.vertex.entryPoint = "main";
        desc.vertex.bufferCount = 1;
        desc.vertex.buffers = &buffer;
        desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        desc.primitive.cullMode = wgpu::CullMode::None;
        desc.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_fogLayerPipeline = m_device.CreateRenderPipeline(&desc);
        if (!acceptShader("fog layer pipeline"))
        {
            m_fogLayerPipeline = nullptr;
            return;
        }
    }
    // Composite: over the HDR image, its alpha (the lighting luminance) left alone.
    {
        const wgpu::BlendState blend = premultipliedBlend();
        wgpu::ColorTargetState target;
        target.format = wgpu::TextureFormat::RGBA16Float;
        target.blend = &blend;
        target.writeMask = wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue;
        wgpu::FragmentState fragmentState;
        fragmentState.module = composite;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        wgpu::RenderPipelineDescriptor desc;
        desc.layout = pipelineLayout({m_fogCompositeLayout});
        desc.vertex.module = m_lightVert;
        desc.vertex.entryPoint = "main";
        desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        desc.primitive.cullMode = wgpu::CullMode::None;
        desc.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        m_fogCompositePipeline = m_device.CreateRenderPipeline(&desc);
        if (!acceptShader("fog composite pipeline"))
        {
            m_fogCompositePipeline = nullptr;
            m_fogLayerPipeline = nullptr;
            return;
        }
    }

    // One flat grid over the unit square; the vertex shader lifts it onto the ground.
    std::vector<float> positions;
    positions.reserve(static_cast<std::size_t>((kFogGridCells + 1) * (kFogGridCells + 1) * 2));
    for (int z = 0; z <= kFogGridCells; ++z)
    {
        for (int x = 0; x <= kFogGridCells; ++x)
        {
            positions.push_back(static_cast<float>(x) / kFogGridCells);
            positions.push_back(static_cast<float>(z) / kFogGridCells);
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(kFogGridCells * kFogGridCells * 6));
    for (int z = 0; z < kFogGridCells; ++z)
    {
        for (int x = 0; x < kFogGridCells; ++x)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(z * (kFogGridCells + 1) + x);
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + static_cast<std::uint32_t>(kFogGridCells + 1);
            const std::uint32_t d = c + 1;
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
    }
    wgpu::BufferDescriptor vertexDesc;
    vertexDesc.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
    vertexDesc.size = positions.size() * sizeof(float);
    m_fogGridVertices = m_device.CreateBuffer(&vertexDesc);
    wgpu::BufferDescriptor indexDesc;
    indexDesc.usage = wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst;
    indexDesc.size = indices.size() * sizeof(std::uint32_t);
    m_fogGridIndices = m_device.CreateBuffer(&indexDesc);
    if (!m_fogGridVertices || !m_fogGridIndices)
    {
        m_fogLayerPipeline = nullptr;
        return;
    }
    m_queue.WriteBuffer(m_fogGridVertices, 0, positions.data(), vertexDesc.size);
    m_queue.WriteBuffer(m_fogGridIndices, 0, indices.data(), indexDesc.size);
    m_fogGridIndexCount = static_cast<std::uint32_t>(indices.size());
}

bool WebGpuRenderSystem::ensureFogHalf()
{
    const int width = std::max(1, (m_renderWidth + 1) / 2);
    const int height = std::max(1, (m_renderHeight + 1) / 2);
    if (m_fogHalf && m_fogHalfWidth == width && m_fogHalfHeight == height)
    {
        return true;
    }
    m_fogHalfView = nullptr;
    m_fogHalf = nullptr;
    wgpu::TextureDescriptor desc;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
    desc.format = wgpu::TextureFormat::RGBA16Float;
    desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    m_fogHalf = m_device.CreateTexture(&desc);
    if (!m_fogHalf)
    {
        return false;
    }
    m_fogHalfView = m_fogHalf.CreateView();
    m_fogHalfWidth = width;
    m_fogHalfHeight = height;
    return true;
}

// Column passes, then the layers at half resolution, then the composite over the HDR image.
// Runs after the light pass (it reads this frame's scene uniform, depth and cascades) and
// before the transparents.
void WebGpuRenderSystem::fogPass(wgpu::CommandEncoder& encoder)
{
    // Under the reactive fog and the transparent draws.
    liquidPass(encoder);
    ++m_fogFrame;
    if ((m_fogFrame & 63u) == 0u)
    {
        for (auto it = m_fogs.begin(); it != m_fogs.end();)
        {
            if (m_fogFrame - it->second.lastFrame > kFogForgetFrames)
            {
                it = m_fogs.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    if (m_fogDraws.empty() || !m_fogColumnPipeline || !m_fogLayerPipeline || !m_fogCompositePipeline ||
        !m_lightUniform || !m_depthColorView || !m_shadowAtlasView || !m_shadowCompare || !m_hdrView ||
        !ensureFogHalf())
    {
        m_fogDraws.clear();
        return;
    }

    wgpu::BindGroupEntry sceneEntries[5];
    sceneEntries[0].binding = 0;
    sceneEntries[0].buffer = m_lightUniform;
    sceneEntries[0].size = m_lightUniform.GetSize();
    sceneEntries[1].binding = 1;
    sceneEntries[1].textureView = m_depthColorView;
    sceneEntries[2].binding = kSeparateAtlasBinding;
    sceneEntries[2].textureView = m_shadowAtlasView;
    sceneEntries[3].binding = 3;
    sceneEntries[3].sampler = m_nearestSampler;
    sceneEntries[4].binding = kSeparateCompareBinding;
    sceneEntries[4].sampler = m_shadowCompare;
    wgpu::BindGroupDescriptor sceneDesc;
    sceneDesc.layout = m_fogSceneLayout;
    sceneDesc.entryCount = 5;
    sceneDesc.entries = sceneEntries;
    const wgpu::BindGroup sceneGroup = cachedGroup(sceneDesc);
    if (!acceptFrameObject("fog scene bind") || !sceneGroup)
    {
        m_fogDraws.clear();
        return;
    }

    // The lit picture is in vulkanClip rows (the light pass reads the screenClip G-buffer at
    // 1 - v), so the fog draws like the transparents do. The layers read the depth mirrored.
    const Matrix4 viewProj = vulkanClip(m_projection) * m_view;
    const Matrix4 invViewProj = viewProj.inverse();
    struct Prepared
    {
        FogResource* res = nullptr;
        std::uint32_t layerCount = 0;
        wgpu::BindGroup column;
        wgpu::BindGroup layer;
    };
    std::vector<Prepared> prepared;
    prepared.reserve(m_fogDraws.size());
    for (const FogQueued& draw : m_fogDraws)
    {
        auto found = m_fogs.find(draw.fogId);
        if (found == m_fogs.end())
        {
            continue;
        }
        FogResource& res = found->second;
        const ReactiveFogDraw& fog = draw.params;
        FogUniform uniforms[2]{};
        for (FogUniform& u : uniforms)
        {
            std::memcpy(u.model, draw.world.m, sizeof(u.model));
            std::memcpy(u.viewProj, viewProj.m, sizeof(u.viewProj));
            std::memcpy(u.invViewProj, invViewProj.m, sizeof(u.invViewProj));
            u.extents[0] = fog.extents[0];
            u.extents[1] = fog.extents[1];
            u.extents[2] = fog.extents[2];
            u.extents[3] = fog.fogHeight;
            u.field[0] = 1.f / static_cast<float>(fog.fieldWidth);
            u.field[1] = 1.f / static_cast<float>(fog.fieldHeight);
            u.color[0] = fog.color[0];
            u.color[1] = fog.color[1];
            u.color[2] = fog.color[2];
            u.color[3] = static_cast<float>(fog.layerCount);
        }
        // Column pass: noise settings and the target's inverse size.
        uniforms[0].noise[0] = fog.noiseScale;
        uniforms[0].noise[1] = fog.noiseSpeed;
        uniforms[0].noise[2] = fog.edgeFade;
        uniforms[0].noise[3] = fog.time;
        uniforms[0].field[2] = 1.f / static_cast<float>(res.columnWidth);
        uniforms[0].field[3] = 1.f / static_cast<float>(res.columnHeight);
        // Layers: the half-res target's inverse size, the opacity per layer (a full column looks
        // the same whatever the layer count) and the drawing order.
        uniforms[1].noise[0] = 1.f / static_cast<float>(m_fogHalfWidth);
        uniforms[1].noise[1] = 1.f / static_cast<float>(m_fogHalfHeight);
        uniforms[1].field[2] =
            1.f - std::exp(-3.5f * std::max(0.f, fog.density) / static_cast<float>(fog.layerCount));
        const Matrix4 toLocal = draw.world.inverse();
        const float camLocalY = toLocal.m[1] * m_cameraPos.x + toLocal.m[5] * m_cameraPos.y +
                                toLocal.m[9] * m_cameraPos.z + toLocal.m[13];
        uniforms[1].field[3] = camLocalY < -fog.extents[1] ? 1.f : 0.f;
        m_queue.WriteBuffer(res.uniform, 0, &uniforms[0], sizeof(FogUniform));
        m_queue.WriteBuffer(res.uniform, kFogUniformStride, &uniforms[1], sizeof(FogUniform));

        wgpu::BindGroupEntry column[3];
        column[0].binding = 0;
        column[0].buffer = res.uniform;
        column[0].offset = 0;
        column[0].size = sizeof(FogUniform);
        column[1].binding = 1;
        column[1].textureView = res.fieldView;
        column[2].binding = 4;
        column[2].sampler = m_linearSampler;
        wgpu::BindGroupEntry layer[5];
        layer[0].binding = 0;
        layer[0].buffer = res.uniform;
        layer[0].offset = kFogUniformStride;
        layer[0].size = sizeof(FogUniform);
        layer[1].binding = 1;
        layer[1].textureView = res.fieldView;
        layer[2].binding = 2;
        layer[2].textureView = res.columnLightView;
        layer[3].binding = 3;
        layer[3].textureView = res.columnOpacityView;
        layer[4].binding = 4;
        layer[4].sampler = m_linearSampler;
        Prepared entry;
        entry.layerCount = static_cast<std::uint32_t>(fog.layerCount);
        entry.res = &res;
        wgpu::BindGroupDescriptor desc;
        desc.layout = m_fogColumnLayout;
        desc.entryCount = 3;
        desc.entries = column;
        entry.column = cachedGroup(desc);
        desc.layout = m_fogLayerLayout;
        desc.entryCount = 5;
        desc.entries = layer;
        entry.layer = cachedGroup(desc);
        if (entry.column && entry.layer)
        {
            prepared.push_back(entry);
        }
    }
    m_fogDraws.clear();
    if (prepared.empty())
    {
        return;
    }

    for (const Prepared& entry : prepared)
    {
        wgpu::RenderPassColorAttachment targets[2];
        targets[0].view = entry.res->columnLightView;
        targets[1].view = entry.res->columnOpacityView;
        for (wgpu::RenderPassColorAttachment& target : targets)
        {
            target.loadOp = wgpu::LoadOp::Clear;
            target.storeOp = wgpu::StoreOp::Store;
            target.clearValue = {0.0, 0.0, 0.0, 0.0};
        }
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 2;
        pass.colorAttachments = targets;
        wgpu::RenderPassEncoder encoderPass = beginPass(encoder, pass, GpuBucket::Geometry);
        encoderPass.SetPipeline(m_fogColumnPipeline);
        encoderPass.SetBindGroup(0, sceneGroup);
        encoderPass.SetBindGroup(1, entry.column);
        encoderPass.Draw(3);
        recordPassDraw();
        encoderPass.End();
    }

    {
        wgpu::RenderPassColorAttachment target;
        target.view = m_fogHalfView;
        target.loadOp = wgpu::LoadOp::Clear;
        target.storeOp = wgpu::StoreOp::Store;
        target.clearValue = {0.0, 0.0, 0.0, 0.0};
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &target;
        wgpu::RenderPassEncoder encoderPass = beginPass(encoder, pass, GpuBucket::Geometry);
        encoderPass.SetPipeline(m_fogLayerPipeline);
        encoderPass.SetBindGroup(0, sceneGroup);
        encoderPass.SetVertexBuffer(0, m_fogGridVertices);
        encoderPass.SetIndexBuffer(m_fogGridIndices, wgpu::IndexFormat::Uint32);
        for (const Prepared& entry : prepared)
        {
            encoderPass.SetBindGroup(1, entry.layer);
            encoderPass.DrawIndexed(
                m_fogGridIndexCount, entry.layerCount);
            recordDraw(DrawBucket::Pass, m_fogGridIndexCount * entry.layerCount);
        }
        encoderPass.End();
    }

    {
        wgpu::BindGroupEntry entries[2];
        entries[0].binding = 0;
        entries[0].textureView = m_fogHalfView;
        entries[1].binding = 1;
        entries[1].sampler = m_linearSampler;
        wgpu::BindGroupDescriptor desc;
        desc.layout = m_fogCompositeLayout;
        desc.entryCount = 2;
        desc.entries = entries;
        const wgpu::BindGroup group = cachedGroup(desc);
        wgpu::RenderPassColorAttachment target;
        target.view = m_hdrView;
        target.loadOp = wgpu::LoadOp::Load;
        target.storeOp = wgpu::StoreOp::Store;
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &target;
        wgpu::RenderPassEncoder encoderPass = beginPass(encoder, pass, GpuBucket::Geometry);
        encoderPass.SetPipeline(m_fogCompositePipeline);
        encoderPass.SetBindGroup(0, group);
        encoderPass.Draw(3);
        recordPassDraw();
        encoderPass.End();
    }
}

void WebGpuRenderSystem::transparentPass(wgpu::CommandEncoder& encoder)
{
    const bool virtualOverlay = m_virtualDrawn && m_virtualDraw.overlays && m_virtualOverlayPipeline;
    if ((m_transparent.empty() && !virtualOverlay) || !m_hdrView || !m_depthView)
    {
        return;
    }

    // Emissive overlays draw first. Alpha and Multiply then sort far to near
    // inside the slots they already occupy. Additive and opaque keep their slots, but
    // for an additive draw tagged sorted, which sorts with them (TransparentSort.h).
    partitionEmissiveFirst(m_transparent);
    sortTransparentByDistance(m_transparent, [this](const TransparentItem& draw) {
        const vector3 from = vector3{draw.world.m[12], draw.world.m[13], draw.world.m[14]} - m_cameraPos;
        return from.lengthSquared();
    });
    sortSpriteOrder(m_transparent);

    // The heat haze bends the lit picture as it stands now: one copy for all of it, as on
    // the desktop (copySceneForDistortion).
    const bool haze = std::any_of(m_transparent.begin(), m_transparent.end(), [this](const TransparentItem& draw) {
        return draw.pipeline &&
            (draw.pipeline.Get() == m_distortionPipe[0].Get() || draw.pipeline.Get() == m_distortionPipe[1].Get());
    });
    if (haze)
    {
        grabLitPicture(encoder);
    }
    // The large particles at half resolution, before this pass reads the lit picture as a target.
    const bool halfDrawn = halfResPass(encoder);
    wgpu::BindGroup halfGroup;
    if (halfDrawn)
    {
        const wgpu::BindGroupEntry entries[] = {
            viewEntry(0, m_halfColorView),
            samplerEntry(1, m_linearSampler),
        };
        halfGroup = screenGroup(m_halfCompositePipeline, entries, 2, "half composite bind");
        if (!halfGroup)
        {
            // Without the composite those draws go back to full resolution.
            for (TransparentItem& draw : m_transparent)
            {
                draw.halfConsumed = false;
            }
        }
    }

    wgpu::RenderPassColorAttachment color;
    color.view = m_hdrView;
    color.loadOp = wgpu::LoadOp::Load;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::TextureView depthAttachment = m_depthView;
    // vulkanClip lands on the lit picture. The geometry depth is still in
    // screenClip rows, so test the flipped copy (browser and desktop alike).
    if (mirrorTransparentDepth(encoder))
    {
        depthAttachment = m_depthMirrorView;
    }
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view = depthAttachment;
    depth.depthLoadOp = wgpu::LoadOp::Load;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    // Load keeps the geometry depth. The C++ default of this field is NaN, and
    // the browser rejects a non-finite clear even when the op is Load.
    depth.depthClearValue = 0.f;
    depth.depthReadOnly = false;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    pass.depthStencilAttachment = &depth;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    // The half-resolution particles first, as the desktop composites them.
    if (halfGroup)
    {
        renderPass.SetPipeline(m_halfCompositePipeline);
        renderPass.SetBindGroup(0, halfGroup);
        renderPass.Draw(3);
        recordPassDraw();
    }
    if (virtualOverlay)
    {
        drawVirtualOverlay(renderPass, false);
    }
    // As in geometryPass: only what changes from one draw to the next is set.
    PassState state;
    for (const TransparentItem& draw : m_transparent)
    {
        // A draw halfResPass took is in the composite; one it did not take draws here.
        if (!draw.pipeline || !draw.blockGroup || draw.indexCount == 0 || draw.halfConsumed)
        {
            continue;
        }
        state.pipeline(renderPass, draw.pipeline);
        renderPass.SetBindGroup(0, draw.blockGroup);
        if (draw.textureGroup)
        {
            state.group1(renderPass, draw.textureGroup);
        }
        state.vertices(renderPass, 0, draw.vertices);
        if (draw.skin)
        {
            state.vertices(renderPass, 1, draw.skin);
        }
        if (draw.hull)
        {
            state.vertices(renderPass, draw.skin ? 2 : 1, draw.hull);
        }
        state.indices(renderPass, draw.indices);
        renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        recordDraw(draw.opaque ? DrawBucket::Opaque : DrawBucket::Transparent, draw.indexCount);
    }
    renderPass.End();
    hullDepthPass(encoder);
    hullMotionPass(encoder);
}

void WebGpuRenderSystem::createHalfPipelines()
{
    for (int i = 0; i < 2; ++i)
    {
        m_halfParticlePipe[i] = nullptr;
        m_halfTransPipe[i] = nullptr;
        m_halfDistortionPipe[i] = nullptr;
    }
    m_halfMinMaxPipeline = nullptr;
    m_halfScenePipeline = nullptr;
    m_halfCompositePipeline = nullptr;
    if (!m_device || !m_tonemapVert || !m_spriteVert)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const auto moduleFrom = [&](const char* file, const char* step) -> wgpu::ShaderModule {
        const std::string code = readText(dir / file);
        if (code.empty())
        {
            logError("WebGPU %s missing beside the DLL", file);
            return nullptr;
        }
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        return acceptShader(step) ? module : nullptr;
    };
    m_halfMinMaxFrag = moduleFrom("half_minmax_view.frag.wgsl", "half depth range fragment");
    m_halfSceneFrag = moduleFrom("half_scene_view.frag.wgsl", "half picture fragment");
    m_halfCompositeFrag = moduleFrom("half_composite_view.frag.wgsl", "half composite fragment");
    m_halfParticleFrag = moduleFrom("particle_half_view.frag.wgsl", "half particle fragment");
    m_halfTransFrag = moduleFrom("transparent_half_view.frag.wgsl", "half transparent fragment");
    m_halfDistortionFrag = moduleFrom("particle_distortion_half_view.frag.wgsl", "half distortion fragment");

    // The downsamples: the light pass's full-screen triangle into a half-size target. The
    // composite goes into the transparent pass, whose depth it neither tests nor writes.
    const auto fullScreen = [&](const wgpu::ShaderModule& fragment, wgpu::TextureFormat format, bool composite, const char* step) {
        if (!fragment)
        {
            return wgpu::RenderPipeline();
        }
        wgpu::BlendState premultiplied;
        premultiplied.color.srcFactor = wgpu::BlendFactor::One;
        premultiplied.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        premultiplied.alpha.srcFactor = wgpu::BlendFactor::One;
        premultiplied.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        wgpu::ColorTargetState target;
        target.format = format;
        if (composite)
        {
            target.blend = &premultiplied;
        }
        wgpu::FragmentState fragmentState;
        fragmentState.module = fragment;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        wgpu::DepthStencilState depth;
        depth.format = wgpu::TextureFormat::Depth32Float;
        depth.depthWriteEnabled = wgpu::OptionalBool::False;
        depth.depthCompare = wgpu::CompareFunction::Always;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_tonemapVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.depthStencil = composite ? &depth : nullptr;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
        return acceptShader(step) ? made : wgpu::RenderPipeline();
    };
    m_halfMinMaxPipeline = fullScreen(m_halfMinMaxFrag, wgpu::TextureFormat::RG32Float, false, "half depth range pipeline");
    m_halfScenePipeline = fullScreen(m_halfSceneFrag, wgpu::TextureFormat::RGBA16Float, false, "half picture pipeline");
    m_halfCompositePipeline =
        fullScreen(m_halfCompositeFrag, wgpu::TextureFormat::RGBA16Float, true, "half composite pipeline");

    // The half draws: the particles' vertex stage (sprite_fx_view.vert, which the desktop's
    // half vertex stages match), no depth attachment (the coverage test reads the range),
    // premultiplied over the cleared target, or added with its alpha left.
    wgpu::VertexAttribute attributes[6];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x2;
    attributes[1].offset = offsetof(Vertex, texCoord);
    attributes[1].shaderLocation = 1;
    attributes[2].format = wgpu::VertexFormat::Float32x3;
    attributes[2].offset = offsetof(Vertex, normal);
    attributes[2].shaderLocation = 2;
    attributes[3].format = wgpu::VertexFormat::Float32x3;
    attributes[3].offset = offsetof(Vertex, tangent);
    attributes[3].shaderLocation = 3;
    attributes[4].format = wgpu::VertexFormat::Float32;
    attributes[4].offset = offsetof(Vertex, bitangentSign);
    attributes[4].shaderLocation = 4;
    attributes[5].format = wgpu::VertexFormat::Float32x4;
    attributes[5].offset = offsetof(Vertex, color);
    attributes[5].shaderLocation = 5;
    wgpu::VertexBufferLayout layout;
    layout.stepMode = wgpu::VertexStepMode::Vertex;
    layout.arrayStride = sizeof(Vertex);
    layout.attributeCount = 6;
    layout.attributes = attributes;
    const auto halfDraw = [&](const wgpu::ShaderModule& fragment, bool added, const char* step) {
        if (!fragment)
        {
            return wgpu::RenderPipeline();
        }
        wgpu::BlendState blend;
        blend.color.srcFactor = wgpu::BlendFactor::One;
        blend.color.dstFactor = added ? wgpu::BlendFactor::One : wgpu::BlendFactor::OneMinusSrcAlpha;
        blend.alpha.srcFactor = wgpu::BlendFactor::One;
        blend.alpha.dstFactor = added ? wgpu::BlendFactor::One : wgpu::BlendFactor::OneMinusSrcAlpha;
        wgpu::ColorTargetState target;
        target.format = wgpu::TextureFormat::RGBA16Float;
        target.blend = &blend;
        if (added)
        {
            target.writeMask = wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue;
        }
        wgpu::FragmentState fragmentState;
        fragmentState.module = fragment;
        fragmentState.entryPoint = "main";
        fragmentState.targetCount = 1;
        fragmentState.targets = &target;
        wgpu::RenderPipelineDescriptor pipeline;
        pipeline.vertex.module = m_spriteVert;
        pipeline.vertex.entryPoint = "main";
        pipeline.vertex.bufferCount = 1;
        pipeline.vertex.buffers = &layout;
        pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
        pipeline.primitive.cullMode = wgpu::CullMode::None;
        pipeline.fragment = &fragmentState;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::RenderPipeline made = m_device.CreateRenderPipeline(&pipeline);
        return acceptShader(step) ? made : wgpu::RenderPipeline();
    };
    for (int added = 0; added < 2; ++added)
    {
        m_halfParticlePipe[added] = halfDraw(m_halfParticleFrag, added != 0, "half particle pipeline");
        m_halfTransPipe[added] = halfDraw(m_halfTransFrag, added != 0, "half transparent pipeline");
        m_halfDistortionPipe[added] = halfDraw(m_halfDistortionFrag, added != 0, "half distortion pipeline");
    }
    if (!m_halfMinMaxPipeline || !m_halfCompositePipeline)
    {
        logError("WebGPU half-resolution passes are missing; large particles stay full resolution");
    }
}

bool WebGpuRenderSystem::ensureHalfTargets()
{
    const int width = halfExtent(m_renderWidth);
    const int height = halfExtent(m_renderHeight);
    if (m_halfColorView && m_halfMinMaxView && m_halfSceneView && m_halfWidth == width && m_halfHeight == height)
    {
        return true;
    }
    m_halfColorView = nullptr;
    m_halfColor = nullptr;
    m_halfMinMaxView = nullptr;
    m_halfMinMax = nullptr;
    m_halfSceneView = nullptr;
    m_halfScene = nullptr;
    m_halfWidth = 0;
    m_halfHeight = 0;
    if (!m_device || m_renderWidth <= 0 || m_renderHeight <= 0)
    {
        return false;
    }
    const auto make = [&](wgpu::Texture& texture, wgpu::TextureView& view, wgpu::TextureFormat format, const char* step) {
        wgpu::TextureDescriptor desc;
        desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        desc.dimension = wgpu::TextureDimension::e2D;
        desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
        desc.format = format;
        desc.mipLevelCount = 1;
        desc.sampleCount = 1;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        texture = m_device.CreateTexture(&desc);
        if (!acceptShader(step) || !texture)
        {
            texture = nullptr;
            return false;
        }
        view = texture.CreateView();
        return static_cast<bool>(view);
    };
    if (!make(m_halfColor, m_halfColorView, wgpu::TextureFormat::RGBA16Float, "half color") ||
        !make(m_halfMinMax, m_halfMinMaxView, wgpu::TextureFormat::RG32Float, "half depth range") ||
        !make(m_halfScene, m_halfSceneView, wgpu::TextureFormat::RGBA16Float, "half picture"))
    {
        m_halfColorView = nullptr;
        m_halfColor = nullptr;
        m_halfMinMaxView = nullptr;
        m_halfMinMax = nullptr;
        m_halfSceneView = nullptr;
        m_halfScene = nullptr;
        return false;
    }
    m_halfWidth = width;
    m_halfHeight = height;
    return true;
}

wgpu::RenderPipeline WebGpuRenderSystem::halfPipelineFor(const TransparentItem& draw) const
{
    if (!draw.halfRes || draw.opaque || draw.skin || !draw.pipeline || !draw.albedoView || !draw.albedoSampler)
    {
        return nullptr;
    }
    const char* half = halfResShaderName(draw.shader.c_str());
    if (!half)
    {
        return nullptr;
    }
    // By the draw's blend, as the desktop's: added and emissive add, the rest blend.
    const int added = (draw.blend == TransparentBlend::Additive || draw.blend == TransparentBlend::Emissive) ? 1 : 0;
    if (std::strcmp(half, "particle_half") == 0)
    {
        return m_halfParticlePipe[added];
    }
    if (std::strcmp(half, "transparent_half") == 0)
    {
        return m_halfTransPipe[added];
    }
    // Both heat hazes: one shader body, as the desktop's two.
    return m_halfDistortionPipe[added];
}

bool WebGpuRenderSystem::halfResPass(wgpu::CommandEncoder& encoder)
{
    bool wanted = false;
    bool haze = false;
    for (const TransparentItem& draw : m_transparent)
    {
        const wgpu::RenderPipeline pipeline = halfPipelineFor(draw);
        if (pipeline)
        {
            wanted = true;
            haze = haze || pipeline.Get() == m_halfDistortionPipe[0].Get() || pipeline.Get() == m_halfDistortionPipe[1].Get();
        }
    }
    if (!wanted)
    {
        return false;
    }
    if (!m_halfMinMaxPipeline || !m_halfCompositePipeline || !m_depthView || !m_hdrView || !m_linearSampler ||
        !ensureHalfTargets())
    {
        if (!m_halfLogged)
        {
            m_halfLogged = true;
            logError("WebGPU half-resolution targets are missing; large particles stay full resolution");
        }
        return false;
    }

    // A half-size full-screen pass into one target, its group 0 one texture.
    const auto downsample = [&](const wgpu::RenderPipeline& pipeline, const wgpu::TextureView& target,
                                const wgpu::TextureView& source, const char* step) {
        const wgpu::BindGroupEntry entry = viewEntry(0, source);
        const wgpu::BindGroup group = screenGroup(pipeline, &entry, 1, step);
        if (!group)
        {
            return false;
        }
        wgpu::RenderPassColorAttachment color;
        color.view = target;
        color.loadOp = wgpu::LoadOp::Clear;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0, 0.0, 0.0, 0.0};
        wgpu::RenderPassDescriptor pass;
        pass.colorAttachmentCount = 1;
        pass.colorAttachments = &color;
        wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
        renderPass.SetPipeline(pipeline);
        renderPass.SetBindGroup(0, group);
        renderPass.Draw(3);
        recordPassDraw();
        renderPass.End();
        return true;
    };
    // The full depths themselves (the Depth32Float attachment, loaded without a sampler).
    if (!downsample(m_halfMinMaxPipeline, m_halfMinMaxView, m_depthView, "half depth range bind"))
    {
        return false;
    }
    // Without the half picture a heat haze stays full resolution, on the full copy.
    const bool hazeHalf = haze && m_halfScenePipeline &&
        downsample(m_halfScenePipeline, m_halfSceneView, m_hdrView, "half picture bind");

    wgpu::RenderPassColorAttachment color;
    color.view = m_halfColorView;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    color.clearValue = {0.0, 0.0, 0.0, 0.0};
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    int consumed = 0;
    for (TransparentItem& draw : m_transparent)
    {
        const wgpu::RenderPipeline pipeline = halfPipelineFor(draw);
        if (!pipeline || draw.indexCount == 0)
        {
            continue;
        }
        const bool distortion =
            pipeline.Get() == m_halfDistortionPipe[0].Get() || pipeline.Get() == m_halfDistortionPipe[1].Get();
        if (distortion && !hazeHalf)
        {
            continue;
        }
        // The draw's block, its fx included, with the half target's size for the heat haze.
        TransparentBlock block = draw.block;
        block.invResolution[0] = 1.f / static_cast<float>(m_halfWidth);
        block.invResolution[1] = 1.f / static_cast<float>(m_halfHeight);
        wgpu::BufferDescriptor uniformDesc;
        uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
        uniformDesc.size = sizeof(block);
        wgpu::Buffer uniform = frameUniform(uniformDesc.size);
        if (!acceptFrameObject("half uniform") || !uniform)
        {
            continue;
        }
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
        // The block and, for what fogs its draw (all but the heat haze), the fog's own picture.
        const wgpu::TextureView fogPicture = fogPictureView();
        if (!distortion && !fogPicture)
        {
            continue;
        }
        const wgpu::BindGroupEntry blockEntries[2] = {bufferEntry(0, uniform, sizeof(block)), viewEntry(6, fogPicture)};
        // half_view.glsl: the albedo and its sampler, the half picture and its, the range.
        // A card's second texture and its sampler stand where the heat haze's picture
        // would (particle_half_view.frag: 5 and 6).
        const bool card = pipeline.Get() == m_halfParticlePipe[0].Get() || pipeline.Get() == m_halfParticlePipe[1].Get();
        if (card && (!draw.secondView || !draw.secondSampler))
        {
            continue;
        }
        wgpu::BindGroupEntry textureEntries[5] = {
            viewEntry(0, draw.albedoView),
            samplerEntry(1, draw.albedoSampler),
            viewEntry(4, m_halfMinMaxView),
            card ? viewEntry(5, draw.secondView) : viewEntry(2, m_halfSceneView),
            card ? samplerEntry(6, draw.secondSampler) : samplerEntry(3, m_linearSampler),
        };
        wgpu::BindGroupDescriptor blockDesc;
        blockDesc.layout = layoutOf(pipeline, 0);
        blockDesc.entryCount = distortion ? 1 : 2;
        blockDesc.entries = blockEntries;
        wgpu::BindGroupDescriptor textureDesc;
        textureDesc.layout = layoutOf(pipeline, 1);
        textureDesc.entryCount = (distortion || card) ? 5 : 3;
        textureDesc.entries = textureEntries;
        const wgpu::BindGroup blockGroup = cachedGroup(blockDesc);
        const wgpu::BindGroup textureGroup = cachedGroup(textureDesc);
        if (!acceptFrameObject("half bind") || !blockGroup || !textureGroup)
        {
            continue;
        }
        renderPass.SetPipeline(pipeline);
        renderPass.SetBindGroup(0, blockGroup);
        renderPass.SetBindGroup(1, textureGroup);
        renderPass.SetVertexBuffer(0, draw.vertices);
        renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
        renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        recordDraw(DrawBucket::Transparent, draw.indexCount);
        draw.halfConsumed = true;
        ++consumed;
    }
    renderPass.End();
    return consumed > 0;
}

void WebGpuRenderSystem::hullDepthPass(wgpu::CommandEncoder& encoder)
{
    // The depth of field reads depth from the G-buffer's depth colour, which the ink line,
    // drawn in this pass's rows, does not reach otherwise. Its hull goes there too,
    // against the geometry depth, nearest first by writing that depth.
    bool any = false;
    for (const TransparentItem& draw : m_transparent)
    {
        any = any || (draw.depthPipeline && draw.depthGroup && draw.hull);
    }
    if (!any || !m_depthColorView || !m_depthView)
    {
        return;
    }
    wgpu::RenderPassColorAttachment color;
    color.view = m_depthColorView;
    color.loadOp = wgpu::LoadOp::Load;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDepthStencilAttachment depth;
    depth.view = m_depthView;
    depth.depthLoadOp = wgpu::LoadOp::Load;
    depth.depthStoreOp = wgpu::StoreOp::Store;
    // Not read with Load, but the browser rejects a non-finite clear (transparentPass).
    depth.depthClearValue = 0.f;
    depth.depthReadOnly = false;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    pass.depthStencilAttachment = &depth;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Geometry);
    for (const TransparentItem& draw : m_transparent)
    {
        if (!draw.depthPipeline || !draw.depthGroup || !draw.hull || draw.indexCount == 0)
        {
            continue;
        }
        renderPass.SetPipeline(draw.depthPipeline);
        renderPass.SetBindGroup(0, draw.depthGroup);
        renderPass.SetVertexBuffer(0, draw.vertices);
        if (draw.skin)
        {
            renderPass.SetVertexBuffer(1, draw.skin);
        }
        renderPass.SetVertexBuffer(draw.skin ? 2 : 1, draw.hull);
        renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
        renderPass.DrawIndexed(draw.indexCount, 1, draw.firstIndex);
        recordDraw(DrawBucket::Pass, draw.indexCount);
    }
    renderPass.End();
}

void WebGpuRenderSystem::tagTransparentOrder(int order, float tie)
{
    if (!m_transparentPending || m_transparent.empty())
    {
        return;
    }
    m_transparentPending = false;
    TransparentItem& draw = m_transparent.back();
    draw.manualOrder = true;
    draw.sortOrder = order;
    draw.sortTie = tie;
}

void WebGpuRenderSystem::tagTransparentSorted()
{
    if (!m_transparentPending || m_transparent.empty())
    {
        return;
    }
    m_transparent.back().sorted = true;
}

void WebGpuRenderSystem::tagSecondTexture(Texture* texture, const SpriteFxBlock& how)
{
    if (!m_transparentPending || m_transparent.empty() || !texture || !texture->gpu())
    {
        return;
    }
    TransparentItem& draw = m_transparent.back();
    bool particleCard = false;
    for (const wgpu::RenderPipeline& candidate : m_particlePipe)
    {
        particleCard = particleCard || (candidate && draw.pipeline.Get() == candidate.Get());
    }
    particleCard = particleCard || (m_subtractPipe && draw.pipeline.Get() == m_subtractPipe.Get());
    auto* gpu = static_cast<WebGpuTexture*>(texture->gpu());
    const wgpu::Sampler sampler = samplerFor(gpu->sampler());
    if (!particleCard || !gpu->view() || !sampler)
    {
        return;
    }
    const wgpu::BindGroup group =
        particleTextureGroup(draw.pipeline, draw.albedoView, draw.albedoSampler, gpu->view(), sampler);
    if (!acceptFrameObject("second texture bind") || !group)
    {
        return;
    }
    draw.textureGroup = group;
    draw.secondView = gpu->view();
    draw.secondSampler = sampler;
    for (int i = 0; i < 4; ++i)
    {
        draw.block.fx0[i] = how.op[0][i];
        draw.block.fx1[i] = how.op[1][i];
    }
    if (draw.uniform)
    {
        m_queue.WriteBuffer(draw.uniform, 0, &draw.block, sizeof(draw.block));
    }
}

void WebGpuRenderSystem::tagSpriteFx(const SpriteFxBlock& fx)
{
    if (!m_transparentPending || m_transparent.empty())
    {
        return;
    }
    TransparentItem& draw = m_transparent.back();
    for (int i = 0; i < 4; ++i)
    {
        draw.block.fxColor[i] = fx.color[i];
        draw.block.fx0[i] = fx.op[0][i];
        draw.block.fx1[i] = fx.op[1][i];
        draw.block.fx2[i] = fx.op[2][i];
    }
    draw.block.pad[1] =
        (!draw.opaque && draw.shader == "sprite_fx" && draw.blend == TransparentBlend::Multiply) ? 1.f : 0.f;
    if (draw.uniform)
    {
        m_queue.WriteBuffer(draw.uniform, 0, &draw.block, sizeof(draw.block));
    }
}

void WebGpuRenderSystem::drawTransparent(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    TransparentBlend blend,
    const float* color,
    const char* shader,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool halfRes,
    float dissolve,
    float dissolveStyle)
{
    // A null color and a null shader is the clip-space sample quad. That draw
    // stays on the offscreen target. A color or a shader name enters the queue.
    if (!color && (!shader || shader[0] == '\0'))
    {
        m_transparentPending = false;
        if (!m_samplePipeline || !texture || !texture->gpu() || indexCount == 0)
        {
            return;
        }
    auto* gpu = static_cast<WebGpuTexture*>(texture->gpu());
    if (!gpu->view())
    {
        return;
    }
    wgpu::Buffer vertices;
    wgpu::Buffer indices;
    std::uint32_t stored = 0;
    if (!meshBuffers(mesh, vertices, indices, stored) || indexOffset > stored || indexCount > stored - indexOffset)
    {
        return;
    }
    const wgpu::Sampler sampler = samplerFor(gpu->sampler());
    if (!sampler)
    {
        return;
    }
    wgpu::BindGroupEntry entries[2];
    entries[0].binding = 0;
    entries[0].textureView = gpu->view();
    entries[1].binding = 1;
    entries[1].sampler = sampler;
    wgpu::BindGroupDescriptor desc;
    desc.layout = layoutOf(m_samplePipeline, 0);
    desc.entryCount = 2;
    desc.entries = entries;
    wgpu::BindGroup group = cachedGroup(desc);
    if (!acceptFrameObject("bind group") || !group)
    {
        return;
    }
    TexturedDraw draw;
    draw.vertices = vertices;
    draw.indices = indices;
    draw.indexCount = indexCount;
    draw.firstIndex = indexOffset;
    draw.group = group;
    m_pending.push_back(draw);
        return;
    }
    queueTransparent(
        mesh, texture, world, indexOffset, indexCount, blend, color, shader, dissolve, dissolveStyle, false, skinPalette,
        skinCount, halfRes);
}

bool WebGpuRenderSystem::isLowFrequency(const Matrix4& world, const Aabb& local) const
{
    // The matrix the transparent draws take; its clip xy and w are the G-buffer's.
    const float pixels = projectedMaxPixels(
        vulkanClip(m_projection) * m_view,
        transformAabb(world, local),
        static_cast<float>(m_renderWidth),
        static_cast<float>(m_renderHeight));
    return isLowFrequencyPixels(pixels);
}
void WebGpuRenderSystem::drawForward(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    const float* color,
    const char* shader,
    const Matrix4*,
    std::uint32_t)
{
    queueTransparent(mesh, texture, world, indexOffset, indexCount, TransparentBlend::Alpha, color, shader, 0.f, 0.f, true);
}
void WebGpuRenderSystem::createUiPipeline()
{
    m_uiVert = nullptr;
    m_uiFrag = nullptr;
    m_uiPipeline = nullptr;
    if (!m_device)
    {
        return;
    }
    const std::filesystem::path dir = moduleDirectory() / "shaders" / "webgpu";
    const std::string vertText = readText(dir / "ui_view.vert.wgsl");
    const std::string fragText = readText(dir / "ui_view.frag.wgsl");
    if (vertText.empty() || fragText.empty())
    {
        logError("WebGPU UI WGSL missing beside the DLL");
        return;
    }
    auto moduleFrom = [&](const std::string& code, const char* step) {
        wgpu::ShaderSourceWGSL wgsl;
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor desc;
        desc.nextInChain = &wgsl;
        m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
        wgpu::ShaderModule module = m_device.CreateShaderModule(&desc);
        if (!acceptShader(step) || !module)
        {
            return wgpu::ShaderModule{};
        }
        return module;
    };
    m_uiVert = moduleFrom(vertText, "ui vertex");
    m_uiFrag = moduleFrom(fragText, "ui fragment");
    if (!m_uiVert || !m_uiFrag)
    {
        return;
    }

    static_assert(sizeof(Vertex) % 4u == 0u, "vertex buffer size must be a multiple of 4");
    wgpu::VertexAttribute attributes[6];
    attributes[0].format = wgpu::VertexFormat::Float32x3;
    attributes[0].offset = offsetof(Vertex, position);
    attributes[0].shaderLocation = 0;
    attributes[1].format = wgpu::VertexFormat::Float32x2;
    attributes[1].offset = offsetof(Vertex, texCoord);
    attributes[1].shaderLocation = 1;
    attributes[2].format = wgpu::VertexFormat::Float32x3;
    attributes[2].offset = offsetof(Vertex, normal);
    attributes[2].shaderLocation = 2;
    attributes[3].format = wgpu::VertexFormat::Float32x3;
    attributes[3].offset = offsetof(Vertex, tangent);
    attributes[3].shaderLocation = 3;
    attributes[4].format = wgpu::VertexFormat::Float32;
    attributes[4].offset = offsetof(Vertex, bitangentSign);
    attributes[4].shaderLocation = 4;
    attributes[5].format = wgpu::VertexFormat::Float32x4;
    attributes[5].offset = offsetof(Vertex, color);
    attributes[5].shaderLocation = 5;
    wgpu::VertexBufferLayout bufferLayout;
    bufferLayout.stepMode = wgpu::VertexStepMode::Vertex;
    bufferLayout.arrayStride = sizeof(Vertex);
    bufferLayout.attributeCount = 6;
    bufferLayout.attributes = attributes;

    wgpu::BlendState blend;
    blend.color.operation = wgpu::BlendOperation::Add;
    blend.alpha.operation = wgpu::BlendOperation::Add;
    blend.color.srcFactor = wgpu::BlendFactor::One;
    blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    blend.alpha.srcFactor = wgpu::BlendFactor::One;
    blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;

    wgpu::ColorTargetState target;
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    target.blend = &blend;
    target.writeMask = wgpu::ColorWriteMask::All;
    wgpu::FragmentState fragmentState;
    fragmentState.module = m_uiFrag;
    fragmentState.entryPoint = "main";
    fragmentState.targetCount = 1;
    fragmentState.targets = &target;

    wgpu::RenderPipelineDescriptor pipeline;
    pipeline.vertex.module = m_uiVert;
    pipeline.vertex.entryPoint = "main";
    pipeline.vertex.bufferCount = 1;
    pipeline.vertex.buffers = &bufferLayout;
    pipeline.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    pipeline.primitive.frontFace = wgpu::FrontFace::CCW;
    pipeline.primitive.cullMode = wgpu::CullMode::None;
    pipeline.fragment = &fragmentState;
    m_device.PushErrorScope(wgpu::ErrorFilter::Validation);
    m_uiPipeline = m_device.CreateRenderPipeline(&pipeline);
    if (!acceptShader("ui pipeline") || !m_uiPipeline)
    {
        m_uiPipeline = nullptr;
    }
}

void WebGpuRenderSystem::queueUi(const Mesh& mesh, Texture* texture, const Matrix4& canvasProj, const UiScissor* scissor)
{
    m_uiFxPending = false;
    if (!m_frameOpen || meshIndexCount(mesh) == 0 || !texture || !texture->gpu() || !m_uiPipeline || !m_uiSampler)
    {
        return;
    }
    auto* gpu = static_cast<WebGpuTexture*>(texture->gpu());
    if (!gpu->view())
    {
        return;
    }
    wgpu::Buffer vertices;
    wgpu::Buffer indices;
    std::uint32_t stored = 0;
    if (!meshBuffers(mesh, vertices, indices, stored) || meshIndexCount(mesh) > stored)
    {
        return;
    }

    UiBlock block{};
    const Matrix4 mvp = uiClip(canvasProj);
    std::memcpy(block.mvp, mvp.m, sizeof(block.mvp));
    block.color[0] = 1.f;
    block.color[1] = 1.f;
    block.color[2] = 1.f;
    block.color[3] = 1.f;
    block.time = time();

    wgpu::BufferDescriptor uniformDesc;
    uniformDesc.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
    uniformDesc.size = sizeof(block);
    wgpu::Buffer uniform = frameUniform(uniformDesc.size);
    if (uniform)
    {
        m_queue.WriteBuffer(uniform, 0, &block, sizeof(block));
    }
    wgpu::BindGroupEntry blockEntry;
    blockEntry.binding = 0;
    blockEntry.buffer = uniform;
    blockEntry.offset = 0;
    blockEntry.size = sizeof(block);
    wgpu::BindGroupDescriptor blockDesc;
    blockDesc.layout = layoutOf(m_uiPipeline, 0);
    blockDesc.entryCount = 1;
    blockDesc.entries = &blockEntry;
    wgpu::BindGroup blockGroup = uniform ? cachedGroup(blockDesc) : nullptr;

    wgpu::BindGroupEntry textureEntries[2];
    textureEntries[0].binding = 0;
    textureEntries[0].textureView = gpu->view();
    textureEntries[1].binding = 1;
    textureEntries[1].sampler = m_uiSampler;
    wgpu::BindGroupDescriptor textureDesc;
    textureDesc.layout = layoutOf(m_uiPipeline, 1);
    textureDesc.entryCount = 2;
    textureDesc.entries = textureEntries;
    wgpu::BindGroup textureGroup = cachedGroup(textureDesc);
    if (!acceptFrameObject("ui bind") || !uniform || !blockGroup || !textureGroup)
    {
        return;
    }

    UiItem draw;
    draw.vertices = vertices;
    draw.indices = indices;
    draw.uniform = uniform;
    draw.blockGroup = blockGroup;
    draw.textureGroup = textureGroup;
    draw.indexCount = meshIndexCount(mesh);
    draw.block = block;
    if (scissor && scissor->width > 0 && scissor->height > 0)
    {
        draw.scissor = true;
        draw.scissorX = scissor->x;
        draw.scissorY = scissor->y;
        draw.scissorW = scissor->width;
        draw.scissorH = scissor->height;
    }
    m_ui.push_back(draw);
    m_uiFxPending = true;
}

void WebGpuRenderSystem::uiPass(wgpu::CommandEncoder& encoder)
{
    if (m_ui.empty() || !m_uiPipeline || !m_offscreenView || m_width <= 0 || m_height <= 0)
    {
        return;
    }
    wgpu::RenderPassColorAttachment color;
    color.view = m_offscreenView;
    color.loadOp = wgpu::LoadOp::Load;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor pass;
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    wgpu::RenderPassEncoder renderPass = beginPass(encoder, pass, GpuBucket::Post);
    const std::uint32_t fullW = static_cast<std::uint32_t>(m_width);
    const std::uint32_t fullH = static_cast<std::uint32_t>(m_height);
    for (const UiItem& draw : m_ui)
    {
        if (!draw.blockGroup || !draw.textureGroup || draw.indexCount == 0)
        {
            continue;
        }
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t w = fullW;
        std::uint32_t h = fullH;
        if (draw.scissor)
        {
            int sx = draw.scissorX;
            int sw = draw.scissorW;
            int sh = draw.scissorH;
            int yTop = m_height - draw.scissorY - draw.scissorH;
            if (sx < 0)
            {
                sw += sx;
                sx = 0;
            }
            if (yTop < 0)
            {
                sh += yTop;
                yTop = 0;
            }
            if (sx + sw > m_width)
            {
                sw = m_width - sx;
            }
            if (yTop + sh > m_height)
            {
                sh = m_height - yTop;
            }
            if (sw <= 0 || sh <= 0)
            {
                continue;
            }
            x = static_cast<std::uint32_t>(sx);
            y = static_cast<std::uint32_t>(yTop);
            w = static_cast<std::uint32_t>(sw);
            h = static_cast<std::uint32_t>(sh);
        }
        renderPass.SetPipeline(m_uiPipeline);
        renderPass.SetBindGroup(0, draw.blockGroup);
        renderPass.SetBindGroup(1, draw.textureGroup);
        renderPass.SetVertexBuffer(0, draw.vertices);
        renderPass.SetIndexBuffer(draw.indices, wgpu::IndexFormat::Uint32);
        renderPass.SetScissorRect(x, y, w, h);
        renderPass.DrawIndexed(draw.indexCount, 1, 0);
        recordDraw(DrawBucket::Ui, draw.indexCount);
    }
    renderPass.SetScissorRect(0, 0, fullW, fullH);
    renderPass.End();
}

void WebGpuRenderSystem::tagUiFx(const SpriteFxBlock& fx)
{
    if (!m_uiFxPending || m_ui.empty())
    {
        return;
    }
    m_uiFxPending = false;
    UiItem& draw = m_ui.back();
    for (int i = 0; i < 4; ++i)
    {
        draw.block.fxColor[i] = fx.color[i];
        draw.block.fx0[i] = fx.op[0][i];
        draw.block.fx1[i] = fx.op[1][i];
        draw.block.fx2[i] = fx.op[2][i];
    }
    if (draw.uniform)
    {
        m_queue.WriteBuffer(draw.uniform, 0, &draw.block, sizeof(draw.block));
    }
}

void WebGpuRenderSystem::drawUi(const Mesh& mesh, Texture* texture, const Matrix4& canvasProj, const UiScissor* scissor)
{
    queueUi(mesh, texture, canvasProj, scissor);
}

} // namespace mh

#if defined(_WIN32)
#define MH_WEBGPU_EXPORT __declspec(dllexport)
#elif defined(__linux__) || defined(__APPLE__)
#define MH_WEBGPU_EXPORT __attribute__((visibility("default")))
#else
#define MH_WEBGPU_EXPORT
#endif

extern "C" MH_WEBGPU_EXPORT mh::RenderSystem* mhCreateWebGpuRenderSystem()
{
    return new mh::WebGpuRenderSystem();
}

extern "C" MH_WEBGPU_EXPORT int mhWebGpuCopyFrame(
    mh::RenderSystem* system,
    int* width,
    int* height,
    std::uint8_t* dst,
    int dstBytes)
{
    mh::WebGpuRenderSystem* web = mh::findLive(system);
    if (!web)
    {
        return 0;
    }
    return web->copyFrame(width, height, dst, dstBytes) ? 1 : 0;
}

extern "C" MH_WEBGPU_EXPORT void mhWebGpuSetFrameReadback(mh::RenderSystem* system, int enabled)
{
    if (mh::WebGpuRenderSystem* web = mh::findLive(system))
    {
        web->setFrameReadback(enabled != 0);
    }
}
